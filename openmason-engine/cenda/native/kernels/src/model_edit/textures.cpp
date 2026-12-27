#include "textures.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mason::edit {

using namespace cenda::model;

bool Mapping::operator==(const Mapping& o) const {
    return map.face_id == o.map.face_id && map.material_id == o.map.material_id && jfloat_equals(map.u0, o.map.u0) &&
           jfloat_equals(map.v0, o.map.v0) && jfloat_equals(map.u1, o.map.u1) && jfloat_equals(map.v1, o.map.v1) &&
           map.uv_rotation_degrees == o.map.uv_rotation_degrees && (map.auto_resize != 0) == (o.map.auto_resize != 0) &&
           authored == o.authored;
}

bool Material::operator==(const Material& o) const {
    if (id != o.id || texture != o.texture || layer != o.layer || emissive != o.emissive || tint != o.tint ||
        name != o.name || base.has_value() != o.base.has_value()) {
        return false;
    }
    return !base || std::equal(base->begin(), base->end(), o.base->begin(), jfloat_equals);
}

namespace {

Mapping whole(int32_t face, int32_t material) {
    Mapping m;
    m.map.face_id = face;
    m.map.material_id = material;
    m.map.u1 = m.map.v1 = 1.0f;
    m.map.auto_resize = 1;
    return m;
}

template <typename V>
bool same_entries(const IntMap<V>& a, const IntMap<V>& b) {
    if (a.size() != b.size()) return false;
    bool same = true;
    a.each([&](int32_t key, const V& value) {
        const V* other = b.find(key);
        same = same && other != nullptr && value == *other;
    });
    return same;
}

}  // namespace

void Textures::clear() {
    mappings_.clear();
    materials_.clear();
    set({});
}

int32_t Textures::material_of(int32_t face) const {
    const Mapping* m = mappings_.find(face);
    return m != nullptr ? m->map.material_id : kDefault;
}

void Textures::map(const Mapping& mapping) {
    const int32_t turn = mapping.map.uv_rotation_degrees;
    if (turn != 0 && turn != 90 && turn != 180 && turn != 270) {
        throw Refused(MED_ERR_ARG, "Invalid UV rotation: " + std::to_string(turn) + " (must be 0, 90, 180, or 270)");
    }
    mappings_[mapping.map.face_id] = mapping;
}

bool Textures::map_whole(int32_t face, int32_t material) {
    const bool known = materials_.contains(material);
    mappings_[face] = whole(face, known ? material : kDefault);
    return known;
}

void Textures::split(int32_t face, int32_t first, int32_t second, float t, bool along_u) {
    const Mapping* found = mappings_.find(face);
    if (found == nullptr) {
        map_whole(first, kDefault);
        map_whole(second, kDefault);
        return;
    }
    const Mapping parent = *found;
    const float at = jclamp(t, 0.0f, 1.0f);
    auto piece = [&](int32_t id, float from, float to) {
        Mapping m = parent;
        m.map.face_id = id;
        m.authored = false;
        const float w = parent.map.u1 - parent.map.u0, h = parent.map.v1 - parent.map.v0;
        m.map.u0 = parent.map.u0 + (along_u ? from : 0.0f) * w;
        m.map.v0 = parent.map.v0 + (along_u ? 0.0f : from) * h;
        m.map.u1 = parent.map.u0 + (along_u ? to : 1.0f) * w;
        m.map.v1 = parent.map.v0 + (along_u ? 1.0f : to) * h;
        return m;
    };
    mappings_.erase(face);
    mappings_[first] = piece(first, 0.0f, at);
    mappings_[second] = piece(second, at, 1.0f);
}

void Textures::renumber(std::span<const Renumbered> faces) {
    // Every old id goes before any new one comes, so that a face can take over another's.
    IntMap<Mapping> moved;
    for (const Renumbered& r : faces) {
        const Mapping* found = mappings_.find(r.from);
        if (found == nullptr) continue;
        Mapping m = *found;
        mappings_.erase(r.from);
        if (r.to < 0) continue;
        m.map.face_id = r.to;
        moved[r.to] = m;
    }
    mappings_.put_all(moved);
}

void Textures::restore(const Textures& from) {
    clear();
    from.materials_.each([&](int32_t id, const Material& m) {
        if (id != kDefault) materials_[id] = m;
    });
    from.mappings_.each([&](int32_t face, const Mapping& m) { mappings_[face] = m; });
}

bool Textures::same_as(const Textures& o) const {
    return same_entries(mappings_, o.mappings_) && same_entries(materials_, o.materials_);
}

Textures::Table Textures::table() const {
    Table t;
    mappings_.each([&](int32_t, const Mapping& m) {
        t.maps.push_back(m.map);
        t.flags.push_back(m.authored ? CO_MESH_MAPPING_AUTHORED_UVS : 0);
    });
    return t;
}

namespace {

struct Box {
    int32_t face;
    float w, h;
    float x = 0, y = 0;
};

// Left to right on shelves, tallest first, on a sheet about as wide as high; then scaled to 0 .. 1.
Textures::Packed shelve(std::vector<Box>& boxes) {
    std::stable_sort(boxes.begin(), boxes.end(), [](const Box& a, const Box& b) { return a.h > b.h; });
    float area = 0.0f, widest = 0.0f;
    for (const Box& b : boxes) {
        area += b.w * b.h;
        widest = jmax(widest, b.w);
    }
    const float sheet = jmax(static_cast<float>(std::sqrt(static_cast<double>(area))) * 1.1f, widest);
    Textures::Packed out{size32(boxes.size()), 1, 0.0f};
    float x = 0.0f, y = 0.0f, shelf = 0.0f, right = 0.0f, bottom = 0.0f;
    for (Box& b : boxes) {
        if (x + b.w > sheet && x > 0.0f) {
            y += shelf;
            x = shelf = 0.0f;
            ++out.shelves;
        }
        b.x = x;
        b.y = y;
        x += b.w;
        shelf = jmax(shelf, b.h);
        right = jmax(right, b.x + b.w);
        bottom = jmax(bottom, b.y + b.h);
    }
    float scale = jmax(right, bottom);
    if (scale < kPositionEpsilon) scale = 1.0f;
    for (Box& b : boxes) {
        b.x /= scale;
        b.y /= scale;
        b.w /= scale;
        b.h /= scale;
    }
    out.used = right * bottom > 0.0f ? area / (right * bottom) : 0.0f;
    return out;
}

}  // namespace

Textures::Packed Textures::pack(const co_mesh* derived) {
    const auto positions = view<float>(derived, CO_MESH_A_VERTEX_POSITIONS);
    const auto slots = view<int32_t>(derived, CO_MESH_A_FACE_SLOTS);
    const auto offsets = view<int32_t>(derived, CO_MESH_A_LOOP_OFFSETS);
    const auto loops = view<int32_t>(derived, CO_MESH_A_LOOP_VERTICES);
    const auto normals = view<float>(derived, CO_MESH_A_FACE_NORMALS);

    IntMap<std::vector<int32_t>> by_material;
    mappings_.each([&](int32_t face, const Mapping& m) { by_material[m.map.material_id].push_back(face); });

    Packed total;
    int32_t sheets = 0;
    by_material.each([&](int32_t material, const std::vector<int32_t>& faces) {
        std::vector<Box> boxes;
        for (int32_t face : faces) {
            if (face < 0 || face >= size32(slots.size()) || slots[static_cast<size_t>(face)] < 0) continue;
            V3 across, down;
            if (!tangent_frame(at(normals.data(), face), across, down)) continue;
            const auto slot = static_cast<size_t>(slots[static_cast<size_t>(face)]);
            const V3 ref = at(positions.data(), loops[static_cast<size_t>(offsets[slot])]);
            float lo_s = std::numeric_limits<float>::max(), hi_s = -lo_s, lo_t = lo_s, hi_t = -lo_s;
            for (int32_t c = offsets[slot]; c < offsets[slot + 1]; ++c) {
                const V3 d = at(positions.data(), loops[static_cast<size_t>(c)]) - ref;
                const float s = d.x * across.x + d.y * across.y + d.z * across.z;
                const float t = d.x * down.x + d.y * down.y + d.z * down.z;
                lo_s = jmin(lo_s, s);
                hi_s = jmax(hi_s, s);
                lo_t = jmin(lo_t, t);
                hi_t = jmax(hi_t, t);
            }
            boxes.push_back({face, jmax(hi_s - lo_s, kPositionEpsilon), jmax(hi_t - lo_t, kPositionEpsilon)});
        }
        if (boxes.empty()) return;
        const Packed sheet = shelve(boxes);
        for (const Box& b : boxes) {
            Mapping m = whole(b.face, material);
            m.map.u0 = b.x;
            m.map.v0 = b.y;
            m.map.u1 = b.x + b.w;
            m.map.v1 = b.y + b.h;
            mappings_[b.face] = m;
        }
        total.faces += sheet.faces;
        total.shelves += sheet.shelves;
        total.used += sheet.used;
        ++sheets;
    });
    if (sheets > 0) total.used /= static_cast<float>(sheets);
    return total;
}

}  // namespace mason::edit
