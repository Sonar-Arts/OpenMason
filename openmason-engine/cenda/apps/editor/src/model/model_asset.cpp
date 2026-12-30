#include "model/model_asset.hpp"

#include "cenda/model.h"
#include "mason/model_load.h"
#include "omformat/omanim.hpp"
#include "omformat/omo.hpp"

#include <algorithm>
#include <span>
#include <stdexcept>

namespace mason::editor {

namespace {

std::string text(const char* s) { return s ? s : ""; }

// What a character calls one of its joints; its id when it has no name for it.
const char* joint_name(const cc_char& character, const char* joint) {
    for (std::int32_t i = 0; i < cc_char_joint_count(&character); ++i) {
        const char *id = nullptr, *name = nullptr;
        if (cc_char_joint_get(&character, i, &id, &name, nullptr, nullptr) == CC_OK && std::string_view(id) == joint) return name && *name ? name : joint;
    }
    return joint;
}

}  // namespace

ModelAsset load_model(std::string_view omo, Bare bare) {
    const Handle<co_doc, co_doc_destroy> doc(
        co_doc_read(reinterpret_cast<const std::uint8_t*>(omo.data()), static_cast<std::int64_t>(omo.size()), nullptr));
    if (!doc) throw std::runtime_error(co_last_error());
    const Handle<mml_model, mml_destroy> model(mml_load(doc.get(), bare == Bare::yes ? MML_BARE : 0));
    if (!model) throw std::runtime_error(mml_last_error());
    mml_mesh mesh{};
    mml_mesh_get(model.get(), &mesh);
    const auto vertices = static_cast<std::size_t>(mesh.vertex_count);

    ModelAsset a;
    a.name = text(co_doc_get_string(doc.get(), CO_FIELD_OBJECT_NAME));
    a.positions.assign(mesh.positions, mesh.positions + vertices * 3);
    a.uvs.assign(mesh.uvs, mesh.uvs + vertices * 2);
    a.indices.assign(mesh.indices, mesh.indices + mesh.index_count);
    if (mesh.normals) a.normals.assign(mesh.normals, mesh.normals + vertices * 2);
    a.skin_ranges.assign(mesh.skin_ranges, mesh.skin_ranges + vertices * 2);
    a.influences.assign(mesh.influences, mesh.influences + mesh.influence_count * 2);
    a.low = std::to_array(mesh.low);
    a.high = std::to_array(mesh.high);

    const char *const *ids = nullptr, *const *names = nullptr;
    const cr_joint_desc* const joints = mml_joints(model.get(), &ids, &names);
    for (int j = 0; j < mesh.part_count; ++j) {
        a.parts.push_back({ids[j], names[j], joints[j].parent, (joints[j].flags & CR_JOINT_HIDDEN) == 0, 0});
    }
    for (int j = mesh.part_count; j < mesh.joint_count; ++j) a.bones.push_back({ids[j], names[j], joints[j].parent});
    for (const mml_face& f : std::span(mesh.faces, static_cast<std::size_t>(mesh.face_count))) {
        a.faces.push_back({f.part, f.material, f.first, f.count, f.lit});
        a.parts[static_cast<std::size_t>(f.part)].triangles += f.count / 3;
    }
    for (int i = 0; i < mesh.material_count; ++i) {
        mml_material m{};
        mml_material_get(model.get(), i, &m);
        a.materials[m.id] = {m.name, {m.width, m.height, {m.rgba, m.rgba + std::size_t{4} * static_cast<std::size_t>(m.width) * static_cast<std::size_t>(m.height)}},
                             std::to_array(m.color)};
    }
    std::vector<co_attachment> sockets(static_cast<std::size_t>(std::max(0, co_doc_attachments_get(doc.get(), nullptr, 0))));
    co_doc_attachments_get(doc.get(), sockets.data(), static_cast<std::int32_t>(sockets.size()));
    for (const co_attachment& s : sockets) {
        a.sockets.push_back({text(s.name), text(s.parent_part_id), text(s.parent_part_name), std::to_array(s.pos), std::to_array(s.rot), std::to_array(s.scale)});
    }
    a.rig.reset(mml_take_rig(model.get()));
    a.morphs.reset(mml_take_morphs(model.get()));
    a.groups.reset(mml_take_groups(model.get()));
    return a;
}

cenda::omformat::RgbaImage load_texture(std::string_view omt) {
    namespace om = cenda::omformat::omo::omt;
    if (omt.empty()) return {};
    try {
        return om::flatten(om::read(std::as_bytes(std::span(omt))));
    } catch (const cenda::omformat::format_error&) {
        return {};
    }
}

ModelClip load_clip(std::string_view omanim, const cc_char* character) {
    namespace om = cenda::omformat::omanim;
    const om::Clip clip = om::read(std::as_bytes(std::span(omanim)));
    std::vector<cr_track_desc> tracks;
    std::vector<cr_key> keys;
    std::vector<const char*> ids, names, mask;
    ModelClip out;
    for (const om::Track& t : clip.tracks) {
        const char *id = t.part_id.c_str(), *name = t.part_name.c_str();
        if (!t.role.empty()) {
            id = character ? cc_char_role_joint(character, t.role.c_str()) : nullptr;
            if (!id) {
                out.left_out.push_back(t.role);
                continue;
            }
            name = joint_name(*character, id);
        }
        tracks.push_back({static_cast<std::int32_t>(keys.size()), static_cast<std::int32_t>(t.keys.size())});
        ids.push_back(id);
        names.push_back(name);
        for (const om::Key& k : t.keys) {
            cr_key key{};
            key.time = k.time;
            std::ranges::copy(k.pos, key.pos);
            std::ranges::copy(k.rot, key.rot_deg);
            std::ranges::copy(k.scale, key.scale);
            key.easing = static_cast<std::int32_t>(k.easing);
            keys.push_back(key);
        }
    }
    for (const std::string& m : clip.layer.mask_parts) mask.push_back(m.c_str());
    const cr_clip_desc desc{clip.duration, clip.loop, clip.layer.type == "OVERLAY" ? CR_LAYER_OVERLAY : CR_LAYER_BASE,
                            clip.layer.priority, clip.layer.fade_in, clip.layer.fade_out};
    out.clip.reset(cr_clip_create(&desc, tracks.data(), static_cast<std::int32_t>(tracks.size()), keys.data(),
                                  static_cast<std::int32_t>(keys.size()), ids.data(), names.data(), mask.data(),
                                  static_cast<std::int32_t>(mask.size())));
    if (!out.clip) throw std::runtime_error(cr_last_error());
    out.duration = clip.duration;
    out.loop = clip.loop;
    return out;
}

}  // namespace mason::editor
