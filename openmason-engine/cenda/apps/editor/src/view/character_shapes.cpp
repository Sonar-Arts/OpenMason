#include "view/character_shapes.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>

namespace mason::editor {

namespace {

using Point = std::array<float, 3>;

constexpr Color kMapped{0.35f, 0.85f, 0.45f, 1}, kFree{0.6f, 0.62f, 0.68f, 0.7f}, kWrong{0.95f, 0.35f, 0.3f, 1}, kUneven{0.95f, 0.8f, 0.3f, 1},
    kChosen{0.3f, 0.75f, 1, 1}, kSocket{1, 0.85f, 0.2f, 1}, kEyes{0.4f, 0.9f, 1, 0.9f}, kHips{1, 0.6f, 0.9f, 0.9f}, kCapsule{0.55f, 0.75f, 1, 0.55f};
constexpr Color kAxes[] = {{1, 0.3f, 0.3f, 1}, {0.3f, 1, 0.3f, 1}, {0.35f, 0.5f, 1, 1}};
constexpr Color kChains[] = {{1, 0.55f, 0.2f, 1}, {0.75f, 0.45f, 1, 1}, {0.2f, 0.9f, 0.85f, 1},
                             {1, 0.4f, 0.65f, 1}, {0.6f, 0.9f, 0.3f, 1}, {0.95f, 0.95f, 0.4f, 1}};

class Pen {
public:
    Pen(mdd_buffer* into, bool through) : into_(into), flags_(through ? std::uint32_t{MDD_THROUGH} : 0u) {}

    void line(const Point& a, const Point& b, const Color& color) {
        const double ends[] = {a[0], a[1], a[2], b[0], b[1], b[2]};
        const mdd_style s = style(color, 1);
        mdd_lines(into_, ends, 1, &s);
    }
    void point(const Point& p, const Color& color, float pixels) {
        const double at[] = {p[0], p[1], p[2]};
        const mdd_style s = style(color, pixels);
        mdd_points(into_, at, 1, &s);
    }
    void circle(const Point& center, float radius, const Color& color) {
        const double at[] = {center[0], center[1], center[2]};
        constexpr float up[] = {0, 1, 0};
        const mdd_style s = style(color, 1);
        mdd_circle(into_, at, up, static_cast<double>(radius), &s);
    }

private:
    mdd_style style(const Color& c, float width) const { return {{c[0], c[1], c[2], c[3]}, width, 0, flags_, 0}; }

    mdd_buffer* into_;
    std::uint32_t flags_;
};

void draw_capsule(Pen& pen, const cc_overlay_capsule& c) {
    if (c.radius <= 0 || c.height <= 0) return;
    const float x = c.base[0], z = c.base[2], r = c.radius;
    const float low = c.base[1] + std::min(r, c.height / 2), high = c.base[1] + std::max(c.height - r, c.height / 2);
    pen.circle({x, low, z}, r, kCapsule);
    pen.circle({x, high, z}, r, kCapsule);
    constexpr int steps = 8;  // of the arc from the rim to a pole
    for (int side = 0; side < 4; ++side) {
        const float dx = side == 0 ? r : side == 2 ? -r : 0, dz = side == 1 ? r : side == 3 ? -r : 0;
        pen.line({x + dx, low, z + dz}, {x + dx, high, z + dz}, kCapsule);
        for (int i = 0; i < steps; ++i) {
            const auto at = [&](int step, float from, float up) -> Point {
                const float a = std::numbers::pi_v<float> / 2 * static_cast<float>(step) / steps;
                return {x + dx * std::cos(a), from + up * r * std::sin(a), z + dz * std::cos(a)};
            };
            pen.line(at(i, high, 1), at(i + 1, high, 1), kCapsule);
            pen.line(at(i, low, -1), at(i + 1, low, -1), kCapsule);
        }
    }
}

void draw_socket(Pen& pen, const cc_overlay_socket& s, bool chosen, float size) {
    const float* const m = s.matrix;
    const Point at{m[12], m[13], m[14]};
    for (std::size_t a = 0; a < 3; ++a) {
        const float* const axis = m + a * 4;
        const float length = std::hypot(axis[0], axis[1], axis[2]);
        if (length < 1e-6f) continue;
        const float k = size / length;
        pen.line(at, {at[0] + axis[0] * k, at[1] + axis[1] * k, at[2] + axis[2] * k}, kAxes[a]);
    }
    pen.point(at, chosen ? kChosen : kSocket, chosen ? 11 : 8);
}

}  // namespace

Color role_color(std::uint32_t state) {
    if (state & CC_ROLE_ERROR) return kWrong;
    if (state & CC_ROLE_MIRROR_MISMATCH) return kUneven;
    return state & CC_ROLE_MAPPED ? kMapped : kFree;
}

Color chain_color(std::size_t chain) { return kChains[chain % std::size(kChains)]; }

void draw_character(const CharacterDocument& character, const CharacterState& state, const CharacterShapes& shapes, mdd_buffer* into) {
    const cc_overlay* const o = state.overlay.get();
    Pen pen(into, shapes.through);
    // Points come after every line, so that none crosses them.
    const std::span joints(cc_overlay_joints(o), static_cast<std::size_t>(cc_overlay_joint_count(o)));
    const auto each_joint = [&](const auto& draw) {
        for (std::size_t i = 0; shapes.bones && i < joints.size(); ++i) {
            const bool bone = character.joints()[i].bone;
            if (character.has_bones() && !bone) continue;
            const bool chosen = static_cast<int>(i) == shapes.joint, has_role = joints[i].role != -1;
            // A role the profile does not have has no state, but the joint is taken.
            draw(joints[i], bone, chosen ? kChosen : role_color(joints[i].state | (has_role ? std::uint32_t{CC_ROLE_MAPPED} : 0u)), chosen || has_role);
        }
    };
    each_joint([&](const cc_overlay_joint& j, bool bone, const Color& color, bool) {
        if (bone) pen.line(std::to_array(j.point), std::to_array(j.tail), color);
    });
    for (const cc_overlay_segment& s : std::span(cc_overlay_segments(o), static_cast<std::size_t>(cc_overlay_segment_count(o)))) {
        const bool chain = s.kind == CC_OVERLAY_CHAIN;
        if (chain ? !shapes.chains : !shapes.lines) continue;
        pen.line(std::to_array(s.a), std::to_array(s.b),
                 chain ? chain_color(static_cast<std::size_t>(std::max(0, s.index))) : s.kind == CC_OVERLAY_EYE_LINE ? kEyes : kHips);
    }
    if (shapes.capsule) draw_capsule(pen, *cc_overlay_get_capsule(o));
    each_joint([&](const cc_overlay_joint& j, bool, const Color& color, bool large) { pen.point(std::to_array(j.point), color, large ? 9 : 5); });
    for (const cc_overlay_socket& s : std::span(cc_overlay_sockets(o), static_cast<std::size_t>(cc_overlay_socket_count(o)))) {
        if (shapes.sockets) draw_socket(pen, s, s.index == shapes.socket, shapes.socket_size);
    }
}

}  // namespace mason::editor
