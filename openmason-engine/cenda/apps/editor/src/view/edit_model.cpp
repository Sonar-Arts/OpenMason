#include "view/edit_model.hpp"

#include "view/gl.hpp"
#include "view/viewport.hpp"

#include <algorithm>
#include <stdexcept>
#include <unordered_map>

namespace mason::editor {

namespace {

constexpr std::int32_t kOwn = 0;  // the material of faces without one: they show the model's own texture, or white

void check(int status) {
    if (status < 0) throw std::runtime_error(std::string("mesh: ") + mmd_last_error());
}

std::int32_t size32(std::size_t n) { return static_cast<std::int32_t>(n); }

}  // namespace

EditModel::EditModel() : mesh_(mmd_mesh_create(1)) {
    if (!mesh_) throw std::runtime_error(mmd_last_error());
}

EditModel::~EditModel() { clear_pictures(); }

void EditModel::clear_pictures() {
    for (const mmd_material& m : materials_) glDeleteTextures(1, &m.texture);
    materials_.clear();
}

void EditModel::follow(const MeshDocument& d, const MeshDocument::Changes& changes) {
    if (changes.pictures) send_pictures(d);
    const bool derived = (changes.flags & MED_DERIVED) != 0, keys = (changes.flags & MED_KEYS) != 0;
    if (derived) check(mmd_mesh_morphs(mesh_.get(), nullptr));  // they are for corners that go now
    if (derived || (changes.flags & MED_MOVED)) send_corners(d, changes, derived);
    // The order of the triangles goes by material.
    if (derived || changes.pictures || keys || (changes.flags & (MED_TRIANGLES | MED_TEXTURES))) send_triangles(d);
    if (derived || keys) send_keys(d);
    if (derived || (changes.flags & MED_BAKED)) bind_parts(d);
    if (derived || (changes.flags & MED_NORMALS)) send_normals(d);
    if (changes.flags) ++version_;

    if (slots_ > 0) {
        const Mat4 base = identity();
        joints_.resize(static_cast<std::size_t>(slots_) * 16);
        const std::int32_t moved = med_palette_fill(d.model(), base.data(), 0, nullptr, joints_.data(), slots_);
        if (moved < 0) throw std::runtime_error(med_last_error());
        moved_ = moved == 1;
    }
}

void EditModel::send_corners(const MeshDocument& d, const MeshDocument::Changes& changes, bool structure) {
    const auto xyz = d.derived<float>(CO_MESH_A_CORNER_POSITIONS), uv = d.derived<float>(CO_MESH_A_CORNER_UVS);
    const std::int32_t total = size32(xyz.size() / 3);
    if (structure || (changes.flags & MED_WHOLE)) {
        check(mmd_mesh_positions(mesh_.get(), xyz.data(), 0, total, total));
        check(mmd_mesh_uvs(mesh_.get(), uv.data(), 0, total, total));
        return;
    }
    for (const auto& [first, count] : changes.moved) {
        check(mmd_mesh_positions(mesh_.get(), xyz.data() + first * 3, first, count, total));
        if (changes.flags & MED_UVS) check(mmd_mesh_uvs(mesh_.get(), uv.data() + first * 2, first, count, total));
    }
}

void EditModel::send_triangles(const MeshDocument& d) {
    const auto indices = d.derived<std::int32_t>(CO_MESH_A_TRI_INDICES), faces = d.derived<std::int32_t>(CO_MESH_A_TRI_FACE_IDS);
    plan_.reset();
    table_.reset();
    groups_.reset();
    mask_ = 0;
    if (faces.empty()) return check(mmd_mesh_indices(mesh_.get(), nullptr, 0));

    std::vector<co_face_mapping> mappings(static_cast<std::size_t>(med_mappings(d.model(), nullptr, nullptr, 0)));
    med_mappings(d.model(), mappings.data(), nullptr, size32(mappings.size()));
    std::unordered_map<std::int32_t, std::int32_t> material_of;
    for (const co_face_mapping& m : mappings) {
        // One without a picture or a colour shows the model's own.
        if (std::ranges::contains(materials_, m.material_id, &mmd_material::id)) material_of[m.face_id] = m.material_id;
    }
    std::vector<std::int32_t> materials(faces.size()), order(faces.size());
    for (std::size_t t = 0; t < faces.size(); ++t) {
        const auto m = material_of.find(faces[t]);
        materials[t] = m == material_of.end() ? kOwn : m->second;
    }
    plan_.reset(mmd_plan_sorted(materials.data(), size32(materials.size()), nullptr, order.data()));
    if (!plan_) throw std::runtime_error(mmd_last_error());
    if (med_group_count(d.model()) > 0) {
        // The triangles of a group together, within those of a material: then a hidden one is a few runs less.
        std::vector<std::int32_t> by_material, keys;
        for (const std::int32_t t : order) {
            const auto from = static_cast<std::size_t>(t);
            by_material.insert(by_material.end(), {indices[from * 3], indices[from * 3 + 1], indices[from * 3 + 2]});
            keys.push_back(materials[from]);
        }
        groups_.reset(med_group_mask(d.model(), by_material.data(), size32(by_material.size()), keys.data()));
        const std::int32_t* moved = nullptr;
        if (groups_ && co_mask_permutation(groups_.get(), &moved) == size32(order.size())) {
            plan_.reset(mmd_plan_sorted(materials.data(), size32(materials.size()), groups_.get(), order.data()));
            if (!plan_) throw std::runtime_error(mmd_last_error());
            const std::vector<std::int32_t> sorted = order;
            for (std::size_t t = 0; t < order.size(); ++t) order[t] = sorted[static_cast<std::size_t>(moved[t])];
        }
    }

    const auto loops = d.derived<std::int32_t>(CO_MESH_A_LOOP_VERTICES), offsets = d.derived<std::int32_t>(CO_MESH_A_LOOP_OFFSETS),
               slots = d.derived<std::int32_t>(CO_MESH_A_CORNER_FACES), edges = d.derived<std::int32_t>(CO_MESH_A_CORNER_EDGES);
    const auto next = [&](std::int32_t corner) {
        const auto slot = static_cast<std::size_t>(slots[static_cast<std::size_t>(corner)]);
        return corner + 1 < offsets[slot + 1] ? corner + 1 : offsets[slot];
    };
    const auto edge = [&](std::int32_t a, std::int32_t b) {  // of the outline; none for a cut through the face
        if (next(a) == b) return edges[static_cast<std::size_t>(a)];
        return next(b) == a ? edges[static_cast<std::size_t>(b)] : -1;
    };
    std::vector<std::int32_t> sorted(indices.size());
    PickTable table;
    table.vertices.assign(loops.begin(), loops.end());
    table.triangles.resize(faces.size());
    for (std::size_t t = 0; t < faces.size(); ++t) {
        const auto from = static_cast<std::size_t>(order[t]);
        const std::int32_t a = indices[from * 3], b = indices[from * 3 + 1], c = indices[from * 3 + 2];
        sorted[t * 3] = a;
        sorted[t * 3 + 1] = b;
        sorted[t * 3 + 2] = c;
        table.triangles[t] = {faces[from], {edge(a, b), edge(b, c), edge(c, a)}};
    }
    check(mmd_mesh_indices(mesh_.get(), sorted.data(), size32(sorted.size())));
    table_ = std::make_unique<GpuPickTable>(table);
}

void EditModel::bind_parts(const MeshDocument& d) {
    med_binding b{};
    if (med_palette_bind(d.model(), nullptr, 0, &b) != MED_OK) throw std::runtime_error(med_last_error());
    slots_ = b.slot_count;
    const std::int32_t corners = size32(d.derived<float>(CO_MESH_A_CORNER_POSITIONS).size() / 3);
    if (corners == 0 || b.corner_count != corners) return check(mmd_mesh_skin(mesh_.get(), nullptr, 0, nullptr, 0));
    check(mmd_mesh_skin(mesh_.get(), reinterpret_cast<const std::uint32_t*>(b.ranges), corners, b.influences, b.influence_count));
}

void EditModel::send_keys(const MeshDocument& d) {
    check(mmd_mesh_morphs(mesh_.get(), nullptr));
    keys_.reset(med_key_targets(d.model()));
    if (keys_ && cr_morphs_vertex_count(keys_.get()) > 0) check(mmd_mesh_morphs(mesh_.get(), keys_.get()));
}

void EditModel::show(const MeshDocument& d, const ShapePreview& preview) {
    std::vector<float> values = preview.values(*d.state());
    std::vector<const char*> hidden;
    for (const std::string& group : preview.hidden()) hidden.push_back(group.c_str());
    const std::int32_t mask = plan_ && groups_ ? mmd_plan_mask(plan_.get(), hidden.data(), size32(hidden.size()), nullptr, 0) : 0;
    check(mask);
    if (values != values_ || mask != mask_) ++version_;
    values_ = std::move(values);
    mask_ = mask;
}

void EditModel::send_normals(const MeshDocument& d) {
    const std::int16_t* normals = nullptr;
    std::int32_t changed[2] = {};
    const std::int32_t corners = med_corner_normals(d.model(), &normals, changed);
    if (corners < MED_NONE) throw std::runtime_error(med_last_error());
    if (corners <= 0) return check(mmd_mesh_normals(mesh_.get(), nullptr, 0, 0, 0));
    mmd_mesh_info has{};
    check(mmd_mesh_info_of(mesh_.get(), &has));
    if (!(has.has & MMD_MESH_NORMALS)) {
        changed[0] = 0;
        changed[1] = corners;
    }
    if (changed[1] > 0) check(mmd_mesh_normals(mesh_.get(), normals + changed[0] * 2, changed[0], changed[1], corners));
}

void EditModel::send_pictures(const MeshDocument& d) {
    clear_pictures();
    const auto add = [&](std::int32_t id, const cenda::omformat::RgbaImage* picture, const float* color) {
        mmd_material out{};
        out.id = id;
        if (picture && picture->width > 0) out.texture = upload_picture(*picture);
        std::fill_n(out.color, 4, 1.f);
        if (color) std::copy_n(color, 4, out.color);
        materials_.push_back(out);
    };
    const cenda::omformat::RgbaImage own = load_texture(*d.file().own_texture);
    add(kOwn, &own, nullptr);
    for (std::int32_t i = 0; i < med_material_count(d.model()); ++i) {
        med_material m{};
        if (med_material_at(d.model(), i, &m) != MED_OK || m.id == kOwn) continue;
        const auto picture = d.file().pictures.find(m.id);
        if (picture == d.file().pictures.end() && !m.has_base) continue;
        add(m.id, picture == d.file().pictures.end() ? nullptr : &picture->second->image, m.has_base ? m.base : nullptr);
    }
}

void EditModel::show_picture(std::int32_t material, const paint::Pixels& picture) {
    const auto it = std::ranges::find(materials_, material, &mmd_material::id);
    if (it == materials_.end() || !it->texture) return;  // it has none yet: what is painted shows when the model gets it
    glBindTexture(GL_TEXTURE_2D, it->texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, picture.width(), picture.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, picture.all().data());
    glBindTexture(GL_TEXTURE_2D, 0);
}

Pickable EditModel::pickable(const Mat4& placed) const {
    Pickable p;
    p.mesh = mesh_.get();
    p.plan = plan_.get();
    p.table = table_.get();
    p.joints = joints_;
    if (p.joints.empty()) {
        const Mat4 still = identity();
        p.joints.assign(still.begin(), still.end());
    }
    p.parts = {1};
    p.placed = placed;
    p.mask = mask_;
    p.cage = mask_ != 0 || keys_ != nullptr;
    p.version = version_;
    return p;
}

mmd_draw EditModel::draw(const Pickable& p) const {
    mmd_draw d{};
    d.mesh = p.mesh;
    d.plan = p.plan;
    d.mask = p.mask;
    if (keys_ && values_.size() == static_cast<std::size_t>(cr_morphs_target_count(keys_.get()))) {
        d.weights = values_.data();
        d.weight_count = size32(values_.size());
    }
    d.instances = 1;
    d.joints = p.joints.data();
    d.joint_count = size32(p.joints.size() / 16);
    d.model = p.placed.data();
    d.parts = p.parts.data();
    d.part_words = size32(p.parts.size());
    return d;
}

}  // namespace mason::editor
