#include "view/rig_shapes.hpp"

#include "model/mesh_rig.hpp"
#include "view/gizmo.hpp"

#include <cmath>
#include <map>

namespace mason::editor {

namespace {

constexpr Vec3 kJoint{1, 0.85f, 0.30f}, kShaft{0.78f, 0.65f, 0.30f}, kSocket{0.35f, 0.80f, 0.95f}, kChosen{0.65f, 0.95f, 1};
constexpr float kJointRadius = 0.06f, kShaftWidth = 0.035f, kSocketRadius = 0.07f, kTickLength = 0.25f, kTickWidth = 0.02f;
constexpr float kWidest = 0.18f;  // of a shaft's length, where it is

// Two tips and four corners between them.
constexpr int kSpike[8][3] = {{0, 2, 4}, {0, 4, 3}, {0, 3, 5}, {0, 5, 2}, {1, 4, 2}, {1, 3, 4}, {1, 5, 3}, {1, 2, 5}};
constexpr Vec3 kDiamond[] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};

template <typename Place>
void add(std::vector<RigCorner>& out, const Vec3 (&corners)[6], const Vec3& color, const Place& place) {
    Vec3 at[6];
    for (std::size_t i = 0; i < 6; ++i) at[i] = place(corners[i]);
    for (const auto& triangle : kSpike) {
        for (const int corner : triangle) out.push_back({at[corner], color});
    }
}

// From y = 0 to 1.
struct Spike {
    Vec3 corners[6];
    explicit Spike(float w) : corners{{0, 0, 0}, {0, 1, 0}, {w, kWidest, 0}, {-w, kWidest, 0}, {0, kWidest, w}, {0, kWidest, -w}} {}
};

void joint(std::vector<RigCorner>& out, const Vec3& at) {
    add(out, kDiamond, kJoint, [&](const Vec3& p) { return Vec3{at[0] + p[0] * kJointRadius, at[1] + p[1] * kJointRadius, at[2] + p[2] * kJointRadius}; });
}

void shaft(std::vector<RigCorner>& out, const Vec3& from, const Vec3& to) {
    const Vec3 way{to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    const float length = std::hypot(way[0], way[1], way[2]);
    if (length < 1e-5f) return;
    const Vec3 dir{way[0] / length, way[1] / length, way[2] / length};
    static const Spike spike(kShaftWidth);
    add(out, spike.corners, kShaft, [&](const Vec3& corner) {
        Vec3 p{corner[0], corner[1] * length, corner[2]};
        if (dir[1] < -0.9999f) {
            p = {-p[0], -p[1], p[2]};
        } else if (dir[1] <= 0.9999f) {
            // The turn of +Y to the way, about what is square to both.
            const float s = std::hypot(dir[0], dir[2]), c = dir[1], x = dir[2] / s, z = -dir[0] / s;
            const float along = (x * p[0] + z * p[2]) * (1 - c);
            p = {p[0] * c + (0 - z * p[1]) * s + x * along, p[1] * c + (z * p[0] - x * p[2]) * s, p[2] * c + x * p[1] * s + z * along};
        }
        return Vec3{from[0] + p[0], from[1] + p[1], from[2] + p[2]};
    });
}

Vec3 origin(const Mat4& m) { return {m[12], m[13], m[14]}; }

}  // namespace

std::vector<RigCorner> rig_shapes(const MeshDocument& d, std::string_view socket) {
    const auto s = d.state();
    std::vector<RigCorner> out;
    std::vector<Vec3> heads, tails;
    for (std::size_t i = 0; i < s->bones.size(); ++i) {
        heads.push_back(origin(bone_frame(d, static_cast<std::int32_t>(i), false)));
        tails.push_back(origin(bone_frame(d, static_cast<std::int32_t>(i), true)));
    }
    for (std::size_t i = 0; i < heads.size(); ++i) {
        joint(out, heads[i]);
        if (std::abs(heads[i][0] - tails[i][0]) >= 1e-5f || std::abs(heads[i][1] - tails[i][1]) >= 1e-5f || std::abs(heads[i][2] - tails[i][2]) >= 1e-5f) {
            joint(out, tails[i]);
        }
    }
    for (std::size_t i = 0; i < heads.size(); ++i) shaft(out, heads[i], tails[i]);
    // To what hangs from them.
    for (std::size_t i = 0; i < heads.size(); ++i) {
        if (const int parent = s->bone(s->bones[i].parent); parent >= 0) shaft(out, tails[static_cast<std::size_t>(parent)], heads[i]);
    }
    for (std::size_t p = 0; p < s->parts.size(); ++p) {
        const int parent = s->parts[p].parent.empty() ? -1 : s->bone(s->parts[p].parent);
        Mat4 world = identity();
        if (parent < 0 || med_part_world(d.model(), static_cast<std::int32_t>(p), world.data()) < 0) continue;
        shaft(out, tails[static_cast<std::size_t>(parent)], origin(world));
    }

    static const Spike tick(kTickWidth);
    for (const MeshState::Socket& k : s->sockets) {
        const Vec3 color = k.id == socket ? kChosen : kSocket;
        const Mat4 m = matrix_of({{k.placed[0], k.placed[1], k.placed[2]}, {k.placed[3], k.placed[4], k.placed[5]}, {1, 1, 1}});
        const auto put = [&](float x, float y, float z) { return transformed(m, {x, y, z}); };
        add(out, kDiamond, color, [&](const Vec3& p) { return put(p[0] * kSocketRadius, p[1] * kSocketRadius, p[2] * kSocketRadius); });
        add(out, tick.corners, color, [&](const Vec3& p) { return put(p[0], -p[2], p[1] * kTickLength); });  // its y along +Z
    }
    return out;
}

}  // namespace mason::editor
