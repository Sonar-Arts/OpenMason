#include "palette.hpp"

#include <algorithm>
#include <cstring>
#include <map>

namespace mason::edit {

void Palette::bind(const co_mesh* derived, std::span<const int32_t> soup_offsets, std::span<const int32_t> soup,
                   const Parts& parts, std::span<const med_part_skin> skins) {
    const auto corner_faces = edit::view<int32_t>(derived, CO_MESH_A_CORNER_FACES);
    const auto face_ids = edit::view<int32_t>(derived, CO_MESH_A_FACE_IDS);
    const auto loops = edit::view<int32_t>(derived, CO_MESH_A_LOOP_VERTICES);
    const size_t corners = corner_faces.size();

    std::vector<int32_t> part_of(edit::view<int32_t>(derived, CO_MESH_A_FACE_SLOTS).size(), -1);
    slots_.assign(1, {-1, -1});
    for (int32_t i = 0; i < parts.count(); ++i) {
        slots_.push_back({i, -1});
        const auto& range = parts.at(i).range;
        if (!range || range->vertex_count == 0) continue;
        for (int32_t f = range->face_start; f < std::min(range->face_start + range->face_count, size32(part_of.size())); ++f) {
            part_of[static_cast<size_t>(f)] = i;
        }
    }

    // The part's own vertex at a corner.
    auto local_vertex = [&](size_t corner, const Range& range) {
        const auto v = static_cast<size_t>(loops[corner]);
        if (v + 1 >= soup_offsets.size()) return -1;
        for (int32_t k = soup_offsets[v]; k < soup_offsets[v + 1]; ++k) {
            const int32_t s = soup[static_cast<size_t>(k)];
            if (range.has_vertex(s)) return s - range.vertex_start;
        }
        return -1;
    };

    std::map<std::pair<int32_t, int32_t>, uint16_t> joint_slots;
    ranges_.clear();
    influences_.clear();
    for (size_t c = 0; c < corners; ++c) {
        const int32_t part = part_of[static_cast<size_t>(face_ids[static_cast<size_t>(corner_faces[c])])];
        const auto own = static_cast<uint16_t>(part + 1);
        const med_part_skin* skin = part >= 0 && part < size32(skins.size()) ? &skins[static_cast<size_t>(part)] : nullptr;
        if (skin != nullptr && (skin->ranges == nullptr || skin->vertex_count != parts.at(part).geometry->vertex_count() ||
                                skin->vertex_count != parts.at(part).range->vertex_count)) {
            skin = nullptr;
        }
        const int32_t v = skin != nullptr ? local_vertex(c, *parts.at(part).range) : -1;
        ranges_.push_back(size32(influences_.size() / 2));
        if (v < 0) {
            influences_.insert(influences_.end(), {own, uint16_t{65535}});
            ranges_.push_back(1);
            continue;
        }
        const int32_t first = skin->ranges[v * 2], count = skin->ranges[v * 2 + 1];
        for (int32_t k = first; k < first + count; ++k) {
            const uint16_t joint = skin->influences[k * 2];
            uint16_t slot = own;
            if (joint != kRigid) {
                const auto [it, made] = joint_slots.try_emplace({part, joint}, static_cast<uint16_t>(slots_.size()));
                if (made) slots_.push_back({part, joint});
                slot = it->second;
            }
            influences_.insert(influences_.end(), {slot, skin->influences[k * 2 + 1]});
        }
        ranges_.push_back(count);
    }
}

med_binding Palette::view() const {
    return {ranges_.data(), influences_.data(), size32(ranges_.size() / 2), size32(influences_.size() / 2), size32(slots_.size()), 0};
}

int32_t Palette::fill(Parts& parts, const Matrix& base, const med_pose* pose, float* out, int32_t capacity) const {
    if (capacity < size32(slots_.size())) throw Refused(MED_ERR_ARG, "the palette has " + std::to_string(slots_.size()) + " slots");
    int32_t moved = 0;
    for (size_t s = 0; s < slots_.size(); ++s) {
        const auto [part, joint] = slots_[s];
        Matrix m = base;
        const bool posed = joint >= 0;
        if (part >= 0 && part < parts.count() && parts.at(part).baked) {
            const Part& p = parts.at(part);
            const Matrix& world = parts.world(part);
            if (!posed) {
                if (!world.same(*p.baked)) {
                    m = base * world * *p.unbaked;
                    moved = 1;
                }
            } else if (pose != nullptr && part < pose->part_count && pose->part_properties[part] >= 0) {
                if (joint < pose->joint_count && pose->joint_properties[joint] >= 0) {
                    m = m * Matrix::of(pose->joint_skin + joint * 16, pose->joint_properties[joint]);
                }
                m = m * Matrix::of(pose->part_rest + part * 16, pose->part_properties[part]) * *p.unbaked;
            } else {
                m = base * world * *p.unbaked;
            }
        }
        if (posed) moved = 1;
        std::memcpy(out + s * 16, m.m, sizeof m.m);
    }
    return moved;
}

}  // namespace mason::edit
