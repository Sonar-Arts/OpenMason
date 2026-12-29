#include "view/animation_shapes.hpp"

#include <algorithm>
#include <span>

namespace mason::editor {

namespace {

using Point = std::array<float, 3>;
using Color = std::array<float, 4>;

constexpr Color kJoint{0.55f, 0.85f, 1, 0.9f}, kChosen{1, 0.75f, 0.2f, 1}, kTarget{1, 0.9f, 0.2f, 1}, kPole{0.3f, 0.9f, 0.9f, 1};

Color with_alpha(Color c, float alpha) {
    c[3] = alpha;
    return c;
}

}  // namespace

Point shown_at(const AnimationPlayer& player, const Point& p) {
    const auto& m = player.base();
    Point out{};
    for (std::size_t r = 0; r < 3; ++r) out[r] = m[r] * p[0] + m[r + 4] * p[1] + m[r + 8] * p[2] + m[r + 12];
    return out;
}

Point model_point(const AnimationPlayer& player, const Point& shown) {
    const auto& m = player.base();  // turned and moved, no more
    Point out{};
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t r = 0; r < 3; ++r) out[c] += m[c * 4 + r] * (shown[r] - m[12 + r]);
    }
    return out;
}

void draw_animation(const AnimationPlayer& player, const CharacterDocument& model, const AnimationShapes& shapes, mdd_buffer* into) {
    const auto style = [&](const Color& c, float width) { return mdd_style{{c[0], c[1], c[2], c[3]}, width, 0, shapes.through ? std::uint32_t{MDD_THROUGH} : 0u, 0}; };
    const auto line = [&](const Point& a, const Point& b, const Color& color) {
        const double ends[] = {a[0], a[1], a[2], b[0], b[1], b[2]};
        const mdd_style s = style(color, 1);
        mdd_lines(into, ends, 1, &s);
    };
    const auto point = [&](const Point& p, const Color& color, float pixels) {
        const double at[] = {p[0], p[1], p[2]};
        const mdd_style s = style(color, pixels);
        mdd_points(into, at, 1, &s);
    };
    const cc_overlay* const o = player.overlay();
    if (!o) return;
    const std::span joints(cc_overlay_joints(o), static_cast<std::size_t>(cc_overlay_joint_count(o)));
    const auto& known = model.joints();
    // Points come after every line, so that none crosses them.
    for (std::size_t i = 0; shapes.joints && i < joints.size(); ++i) {
        const Color& color = static_cast<int>(i) == shapes.joint ? kChosen : kJoint;
        const Point at = shown_at(player, std::to_array(joints[i].point));
        const Point tail = shown_at(player, std::to_array(joints[i].tail));
        const float dx = tail[0] - at[0], dy = tail[1] - at[1], dz = tail[2] - at[2];
        if (dx * dx + dy * dy + dz * dz > 1e-10f) line(at, tail, color);
        // A line leads to a part, and to what is on one.
        if (const auto parent = static_cast<std::size_t>(known[i].parent); known[i].parent >= 0 && !(known[i].bone && known[parent].bone)) {
            line(shown_at(player, std::to_array(joints[parent].point)), at, with_alpha(color, 0.45f));
        }
    }
    for (const AnimationHandle& h : player.handles()) line(shown_at(player, h.end), shown_at(player, h.target), with_alpha(kTarget, 0.35f + 0.65f * h.weight));
    for (std::size_t i = 0; shapes.joints && i < joints.size(); ++i) {
        const bool chosen = static_cast<int>(i) == shapes.joint;
        point(shown_at(player, std::to_array(joints[i].point)), chosen ? kChosen : kJoint, chosen ? 9 : 5);
    }
    for (const AnimationHandle& h : player.handles()) {
        const bool chosen = h.effector == shapes.effector;
        point(shown_at(player, h.target), with_alpha(kTarget, 0.35f + 0.65f * h.weight), chosen ? 14 : 10);
        if (h.pole) point(shown_at(player, *h.pole), kPole, chosen ? 10 : 7);
    }
}

}  // namespace mason::editor
