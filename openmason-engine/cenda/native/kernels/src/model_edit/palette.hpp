// Drawing parts where they are now over a mesh baked where they were: every render corner is skinned to a slot of a
// palette, and only the palette changes while a part or a bone moves.
#pragma once

#include "parts.hpp"

namespace mason::edit {

class Palette {
public:
    // `sources`: the baked vertices behind each vertex of the mesh (offsets, vertices), or empty.
    void bind(const co_mesh* derived, std::span<const int32_t> soup_offsets, std::span<const int32_t> soup,
              const Parts& parts, std::span<const med_part_skin> skins);
    med_binding view() const;
    // 1 when a slot is not `base`.
    int32_t fill(Parts& parts, const Matrix& base, const med_pose* pose, float* out, int32_t capacity) const;

private:
    static constexpr uint16_t kRigid = 65535;  // the joint that means the part itself
    struct Slot {
        int32_t part, joint;  // joint -1 = the part
    };
    std::vector<Slot> slots_{{-1, -1}};  // slot 0: what belongs to no part
    std::vector<int32_t> ranges_;
    std::vector<uint16_t> influences_;
};

}  // namespace mason::edit
