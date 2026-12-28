#include "model/model_asset.hpp"

#include "cenda/model.h"
#include "cenda/model_shading.h"
#include "omformat/omanim.hpp"

#include <algorithm>
#include <cstring>
#include <map>
#include <stdexcept>
#include <unordered_map>

namespace mason::editor {

namespace {

using Doc = Handle<co_doc, co_doc_destroy>;
using cenda::omformat::RgbaImage;

constexpr std::uint32_t kMoves = CR_JOINT_HAS_GEOMETRY, kHidden = CR_JOINT_HIDDEN;

struct Range {
    int first = 0, count = 0;  // indices
};

[[noreturn]] void fail(const char* what, const char* why) { throw std::runtime_error(std::string(what) + ": " + why); }

std::string text(const char* s) { return s ? s : ""; }

template <typename T>
std::vector<T> array_of(const co_doc* doc, int which) {
    const void* data = nullptr;
    const std::int64_t n = co_doc_mesh_array(doc, which, &data);
    std::vector<T> out(n > 0 ? static_cast<std::size_t>(n) : 0);
    if (!out.empty()) std::memcpy(out.data(), data, out.size() * sizeof(T));
    return out;
}

template <typename T, typename Get>
std::vector<T> records(const co_doc* doc, Get get) {
    std::vector<T> out(static_cast<std::size_t>(std::max(0, get(doc, nullptr, 0))));
    get(doc, out.data(), static_cast<std::int32_t>(out.size()));
    return out;
}

RgbaImage decode(const std::uint8_t* data, std::int64_t size) {
    RgbaImage image;
    decode_image({reinterpret_cast<const std::byte*>(data), static_cast<std::size_t>(size)}, image);
    return image;
}

RgbaImage white() { return {1, 1, {255, 255, 255, 255}}; }

// An .omt, its layers flattened; empty when it shows nothing.
RgbaImage flattened(const std::uint8_t* bytes, std::int64_t size) {
    if (size <= 0) return {};
    const Handle<co_omt, co_omt_destroy> omt(co_omt_read(bytes, size, nullptr));
    co_omt_info info{};
    if (!omt || co_omt_info_get(omt.get(), &info) != CO_OK || info.width <= 0 || info.height <= 0) return {};
    std::vector<co_omt_layer> layers(static_cast<std::size_t>(std::max(0, co_omt_layers_get(omt.get(), nullptr, 0))));
    co_omt_layers_get(omt.get(), layers.data(), static_cast<std::int32_t>(layers.size()));
    std::vector<RgbaImage> pictures;
    std::vector<float> opacities;
    for (const co_omt_layer& l : layers) {
        if (!l.visible || l.png_size <= 0) continue;
        RgbaImage picture = decode(l.png, l.png_size);
        if (picture.width != info.width || picture.height != info.height) continue;
        pictures.push_back(std::move(picture));
        opacities.push_back(l.opacity);
    }
    if (pictures.empty()) return {};
    std::vector<const std::uint8_t*> pointers;
    for (const RgbaImage& p : pictures) pointers.push_back(p.pixels.data());
    RgbaImage out{info.width, info.height, {}};
    const std::int64_t pixels = std::int64_t{info.width} * info.height;
    out.pixels.resize(static_cast<std::size_t>(pixels * 4));
    if (co_omt_composite(pointers.data(), opacities.data(), static_cast<std::int32_t>(pointers.size()), pixels,
                         out.pixels.data()) != CO_OK) {
        return {};
    }
    return out;
}

// The model's own texture (texture.omt).
RgbaImage own_texture(const co_doc* doc) {
    const std::uint8_t* bytes = nullptr;
    const std::int64_t size = co_doc_texture(doc, &bytes);
    return flattened(bytes, size);
}

class Loader {
public:
    Loader(const co_doc* doc, Bare bare) : doc_(doc), bare_(bare) {}

    ModelAsset load() {
        a_.name = text(co_doc_get_string(doc_, CO_FIELD_OBJECT_NAME));
        a_.positions = array_of<float>(doc_, CO_MESH_VERTICES);
        a_.uvs = array_of<float>(doc_, CO_MESH_TEX_COORDS);
        a_.indices = array_of<std::int32_t>(doc_, CO_MESH_INDICES);
        triangle_faces_ = array_of<std::int32_t>(doc_, CO_MESH_TRIANGLE_FACE_IDS);
        if (a_.positions.empty() || a_.indices.empty()) throw std::runtime_error("the model has no mesh");
        for (const std::int32_t i : a_.indices) {
            if (i < 0 || i >= a_.vertex_count()) throw std::runtime_error("the model's indices do not fit its vertices");
        }
        authored_vertices_ = a_.vertex_count();
        parts_ = records<co_part>(doc_, co_doc_parts_get);
        make_faces();
        make_materials();
        make_normals();
        split_shared_vertices();
        make_morphs();
        make_rig();
        make_groups();
        for (const co_attachment& s : records<co_attachment>(doc_, co_doc_attachments_get)) {
            a_.sockets.push_back({text(s.name), text(s.parent_part_id), text(s.parent_part_name), std::to_array(s.pos), std::to_array(s.rot), std::to_array(s.scale)});
        }
        measure();
        return std::move(a_);
    }

private:
    int triangles() const { return static_cast<int>(a_.indices.size() / 3); }

    // Calls each(part, triangle) for every triangle a part's faces draw.
    template <typename Each>
    void each_triangle(Each each) const {
        for (const mmd_face& f : a_.faces) {
            for (int t = f.first / 3; t < std::min(triangles(), (f.first + f.count) / 3); ++t) each(f.part, t);
        }
    }

    void make_faces() {
        std::unordered_map<int, int> material_of;
        for (const co_face_mapping& m : records<co_face_mapping>(doc_, co_doc_face_mappings_get)) material_of[m.face_id] = m.material_id;
        // A face's triangles follow each other. Without face ids there are no faces, as in the engine's loader; a bare model
        // still shows its triangles.
        std::map<int, Range> range_of;
        if (triangle_faces_.empty() && bare_ == Bare::yes) range_of[0] = {0, triangles() * 3};
        for (std::size_t t = 0; t < triangle_faces_.size(); ++t) {
            Range& r = range_of.try_emplace(triangle_faces_[t], Range{static_cast<int>(t) * 3, 0}).first->second;
            r.count += 3;
        }
        const auto add = [&](int part, int face, const Range& r) {
            const auto m = material_of.find(face);
            a_.faces.push_back({part, m == material_of.end() ? kOwnTexture : m->second, r.first, r.count, 0});
            a_.parts[static_cast<std::size_t>(part)].triangles += r.count / 3;
        };
        for (const co_part& p : parts_) {
            const int index = static_cast<int>(a_.parts.size());
            a_.parts.push_back({text(p.id), text(p.name), -1, p.visible != 0, 0});
            for (auto it = range_of.lower_bound(p.face_start); it != range_of.end() && it->first < p.face_start + p.face_count; ++it) {
                add(index, it->first, it->second);
            }
        }
        if (parts_.empty()) {
            // A model without parts is one part at rest, named after it so that clips made for it still bind.
            a_.parts.push_back({"synthetic:root", a_.name.empty() ? "root" : a_.name, -1, true, 0});
            for (const auto& [face, range] : range_of) add(0, face, range);
        }
        const int count = static_cast<int>(a_.indices.size());
        for (const mmd_face& f : a_.faces) {
            if (f.first + f.count > count) throw std::runtime_error("the model's faces do not fit its indices");
        }
    }

    void make_materials() {
        const auto used = [&](int id) {
            return std::ranges::any_of(a_.faces, [&](const mmd_face& f) { return f.material == id && f.count > 0; });
        };
        for (const co_material& m : records<co_material>(doc_, co_doc_materials_get)) {
            if (!used(m.material_id)) continue;
            ModelMaterial out{text(m.name), {}, {1, 1, 1, 1}};
            if (m.has_base_color) std::ranges::copy(m.base_color, out.color.begin());
            const std::string file = m.texture_file ? m.texture_file : "material_" + std::to_string(m.material_id) + ".png";
            const std::uint8_t* png = nullptr;
            std::int64_t size = 0;
            const std::int32_t entry = co_doc_entry_find(doc_, CO_ENTRIES_IMAGES, file.c_str());
            if (entry >= 0 && co_doc_entry_get(doc_, CO_ENTRIES_IMAGES, entry, nullptr, &png, &size) == CO_OK) {
                out.image = decode(png, size);
                if (out.image.pixels.empty()) throw std::runtime_error("the picture of material '" + out.name + "' cannot be read");
            } else if (m.has_base_color) {
                out.image = white();  // a colour alone
            } else {
                continue;
            }
            a_.materials[m.material_id] = std::move(out);
        }
        if (bare_ == Bare::yes) {
            for (mmd_face& f : a_.faces) {
                if (!a_.materials.contains(f.material)) f.material = kOwnTexture;
            }
            if (used(kOwnTexture)) {
                RgbaImage own = own_texture(doc_);
                a_.materials[kOwnTexture] = {"Model texture", own.pixels.empty() ? white() : std::move(own), {1, 1, 1, 1}};
            }
        }
        for (mmd_face& f : a_.faces) f.lit = a_.materials.contains(f.material) ? 1 : 0;
    }

    // Parts shade apart. A flat face's corners carry the mark (-32768, -32768): the shader then takes the drawn face's own.
    void make_normals() {
        const std::uint32_t *smooth = nullptr, *sharp = nullptr;
        const std::int32_t* custom = nullptr;
        const std::int16_t* custom_oct = nullptr;
        const std::int64_t words = co_doc_shading_smooth(doc_, &smooth);
        const std::int64_t edges = co_doc_shading_sharp_edges(doc_, &sharp);
        const std::int64_t customs = co_doc_shading_custom_normals(doc_, &custom, &custom_oct);
        if (customs <= 0 && std::none_of(smooth, smooth + std::max<std::int64_t>(0, words), [](std::uint32_t w) { return w != 0; })) return;
        const auto n = static_cast<std::size_t>(triangles());
        const bool ids = triangle_faces_.size() >= n;
        std::vector<std::int32_t> group(n, static_cast<std::int32_t>(a_.parts.size()));
        each_triangle([&](int part, int t) { group[static_cast<std::size_t>(t)] = part; });
        float angle = 0;
        co_doc_shading_auto_smooth(doc_, &angle);
        std::vector<float> xyz(a_.positions.size());
        a_.normals.resize(a_.positions.size() / 3 * 2);
        const std::uint32_t none = 0;
        if (co_mesh_normals(a_.positions.data(), a_.vertex_count(), a_.indices.data(), static_cast<std::int64_t>(n * 3),
                            ids ? triangle_faces_.data() : nullptr, group.data(), smooth ? smooth : &none, words, sharp, edges, angle,
                            custom, custom_oct, customs, 0, xyz.data(), a_.normals.data()) != CO_OK) {
            fail("normals", co_last_error());
        }
        std::vector<int> face_of(static_cast<std::size_t>(a_.vertex_count()), -1);
        for (std::size_t c = 0; c < n * 3; ++c) {
            int& face = face_of[static_cast<std::size_t>(a_.indices[c])];
            if (face < 0) face = ids ? triangle_faces_[c / 3] : static_cast<int>(c / 3);
        }
        std::vector<bool> keep(face_of.size());
        for (std::int64_t i = 0; i < customs; ++i) {
            if (custom[i] >= 0 && custom[i] < a_.vertex_count()) keep[static_cast<std::size_t>(custom[i])] = true;
        }
        for (std::size_t v = 0; v < face_of.size(); ++v) {
            const int f = face_of[v];
            const bool is_smooth = f >= 0 && (f >> 5) < words && ((smooth[f >> 5] >> (f & 31)) & 1u);
            if (!is_smooth && !keep[v]) a_.normals[v * 2] = a_.normals[v * 2 + 1] = INT16_MIN;
        }
    }

    // A vertex moves with one part: one that two parts draw is doubled.
    void split_shared_vertices() {
        owner_.assign(static_cast<std::size_t>(authored_vertices_), -1);
        source_.resize(owner_.size());
        for (std::size_t v = 0; v < source_.size(); ++v) source_[v] = static_cast<std::int32_t>(v);
        std::map<std::pair<int, int>, int> copies;
        const bool uvs = a_.uvs.size() >= source_.size() * 2;
        each_triangle([&](int part, int t) {
            for (int k = 0; k < 3; ++k) {
                std::int32_t& index = a_.indices[static_cast<std::size_t>(t * 3 + k)];
                const auto v = static_cast<std::size_t>(index);
                if (owner_[v] < 0) owner_[v] = part;
                if (owner_[v] == part) continue;
                const auto [it, fresh] = copies.try_emplace({index, part}, a_.vertex_count());
                if (fresh) {
                    source_.push_back(index);
                    owner_.push_back(part);
                    for (std::size_t c = 0; c < 3; ++c) a_.positions.push_back(a_.positions[v * 3 + c]);
                    for (std::size_t c = 0; uvs && c < 2; ++c) a_.uvs.push_back(a_.uvs[v * 2 + c]);
                    for (std::size_t c = 0; !a_.normals.empty() && c < 2; ++c) a_.normals.push_back(a_.normals[v * 2 + c]);
                }
                index = it->second;
            }
        });
        a_.uvs.resize(a_.positions.size() / 3 * 2);
        for (std::int32_t& o : owner_) o = std::max(o, 0);
    }

    void make_morphs() {
        std::vector<const char*> ids;
        std::vector<std::int32_t> first, count;
        for (const co_part& p : parts_) {
            ids.push_back(p.id);
            first.push_back(p.vertex_start);
            count.push_back(p.vertex_count);
        }
        Handle<cr_morphs, cr_morphs_destroy> authored(cr_morphs_from_doc(doc_, authored_vertices_, static_cast<std::int32_t>(ids.size()),
                                                                        ids.data(), first.data(), count.data(), nullptr));
        if (!authored) fail("shape keys", cr_last_error());
        if (cr_morphs_target_count(authored.get()) == 0) return;
        if (a_.vertex_count() != authored_vertices_) authored.reset(cr_morphs_remap(authored.get(), a_.vertex_count(), source_.data()));
        a_.morphs = std::move(authored);
    }

    void make_rig() {
        const std::vector<co_bone> bones = records<co_bone>(doc_, co_doc_bones_get);
        std::unordered_map<std::string, int> part_of, bone_of;
        for (std::size_t i = 0; i < a_.parts.size(); ++i) part_of.try_emplace(a_.parts[i].id, static_cast<int>(i));
        for (std::size_t b = 0; b < bones.size(); ++b) bone_of.try_emplace(text(bones[b].id), static_cast<int>(a_.parts.size() + b));
        const auto joint = [&](const std::string& id) {
            if (const auto p = part_of.find(id); p != part_of.end()) return p->second;
            const auto b = bone_of.find(id);
            return b == bone_of.end() ? -1 : b->second;
        };
        const auto parent = [&](const char* id, int self) {
            const int j = id && *id ? joint(id) : -1;
            return j == self ? -1 : j;
        };

        const Handle<cr_skin, cr_skin_destroy> skin(cr_skin_create(a_.vertex_count()));
        if (!skin) fail("skin", cr_last_error());
        std::vector<bool> moves(a_.parts.size() + bones.size());
        add_weights(skin.get(), joint, moves);

        std::vector<cr_joint_desc> joints;
        std::vector<const char*> ids, names;
        for (std::size_t i = 0; i < a_.parts.size(); ++i) {
            ModelPart& part = a_.parts[i];
            cr_joint_desc d{};
            d.parent = -1;
            d.kind = CR_JOINT_PART;
            std::ranges::fill(d.scale, 1.f);
            if (i < parts_.size()) {
                const co_part& p = parts_[i];
                d.parent = part.parent = parent(p.parent_id, static_cast<int>(i));
                std::ranges::copy(p.origin, d.origin);
                std::ranges::copy(p.pos, d.pos);
                std::ranges::copy(p.rot, d.rot_deg);
                std::ranges::copy(p.scale, d.scale);
            }
            d.flags = (part.triangles > 0 || moves[i] ? kMoves : 0u) | (part.visible ? 0u : kHidden);
            joints.push_back(d);
            ids.push_back(part.id.c_str());
            names.push_back(part.name.c_str());
        }
        for (std::size_t b = 0; b < bones.size(); ++b) {
            const std::size_t self = a_.parts.size() + b;
            cr_joint_desc d{};
            d.parent = parent(bones[b].parent_bone_id, static_cast<int>(self));
            d.kind = CR_JOINT_BONE;
            d.flags = moves[self] ? kMoves : 0u;
            std::ranges::copy(bones[b].origin, d.origin);
            std::ranges::copy(bones[b].pos, d.pos);
            std::ranges::copy(bones[b].rot, d.rot_deg);
            std::ranges::fill(d.scale, 1.f);
            std::ranges::copy(bones[b].endpoint, d.endpoint);
            joints.push_back(d);
            ids.push_back(bones[b].id);
            names.push_back(bones[b].name);
            a_.bones.push_back({text(bones[b].id), text(bones[b].name), d.parent});
        }
        a_.rig.reset(cr_rig_create(joints.data(), static_cast<std::int32_t>(joints.size()), ids.data(), names.data()));
        if (!a_.rig) fail("skeleton", cr_last_error());
        if (a_.morphs && cr_rig_set_morph_channels_from(a_.rig.get(), a_.morphs.get()) != CR_OK) fail("shape keys", cr_last_error());

        a_.skin_ranges.resize(static_cast<std::size_t>(a_.vertex_count()) * 2);
        a_.influences.resize(static_cast<std::size_t>(std::max(0, cr_skin_pack_size(skin.get()))) * 2);
        if (cr_skin_pack(skin.get(), owner_.data(), static_cast<std::int32_t>(a_.influences.size() / 2), a_.skin_ranges.data(),
                         a_.influences.data()) != CR_OK) {
            fail("skin", cr_last_error());
        }
    }

    // Weights are stored by part and its own vertices. A doubled vertex follows its part.
    template <typename Joint>
    void add_weights(cr_skin* skin, const Joint& joint, std::vector<bool>& moves) {
        std::int32_t joints = 0, parts = 0, rows = 0, total = 0;
        if (co_doc_skin_counts(doc_, &joints, &parts, &rows, &total) != CO_OK || rows == 0) return;
        std::vector<const char*> joint_ids(static_cast<std::size_t>(joints)), part_ids(static_cast<std::size_t>(parts));
        std::vector<std::int32_t> part_rows(static_cast<std::size_t>(parts) + 1), vertices(static_cast<std::size_t>(rows)),
            offsets(static_cast<std::size_t>(rows) + 1), js(static_cast<std::size_t>(total));
        std::vector<float> ws(static_cast<std::size_t>(total));
        co_doc_skin_get(doc_, joint_ids.data(), part_ids.data(), part_rows.data(), vertices.data(), offsets.data(), js.data(), ws.data());
        std::vector<int> own;
        for (const char* id : joint_ids) own.push_back(joint(text(id)));
        for (std::size_t p = 0; p < part_ids.size(); ++p) {
            const int part = joint(text(part_ids[p]));
            if (part < 0 || part >= static_cast<int>(parts_.size())) continue;
            for (int r = part_rows[p]; r < part_rows[p + 1]; ++r) {
                const auto row = static_cast<std::size_t>(r);
                const int v = parts_[static_cast<std::size_t>(part)].vertex_start + vertices[row];
                if (vertices[row] < 0 || v < 0 || v >= a_.vertex_count()) continue;
                std::vector<std::int32_t> j;
                std::vector<float> w;
                for (int k = offsets[row]; k < offsets[row + 1]; ++k) {
                    const int bound = own[static_cast<std::size_t>(js[static_cast<std::size_t>(k)])];
                    if (bound < 0) continue;
                    moves[static_cast<std::size_t>(bound)] = true;
                    j.push_back(bound);
                    w.push_back(ws[static_cast<std::size_t>(k)]);
                }
                if (!j.empty()) cr_skin_set(skin, v, j.data(), w.data(), static_cast<std::int32_t>(j.size()));
            }
        }
    }

    // Vertex groups reorder the triangles inside each run of one part and material; the faces' ranges stay true.
    void make_groups() {
        std::int32_t groups = 0, parts = 0, rows = 0;
        if (co_doc_vertex_group_counts(doc_, &groups, &parts, &rows) != CO_OK || groups == 0) return;
        std::vector<const char*> names(static_cast<std::size_t>(groups)), part_ids(static_cast<std::size_t>(parts));
        std::vector<std::int32_t> group_parts(static_cast<std::size_t>(groups) + 1), part_rows(static_cast<std::size_t>(parts) + 1),
            local(static_cast<std::size_t>(rows));
        std::vector<float> weights(static_cast<std::size_t>(rows));
        co_doc_vertex_groups_get(doc_, names.data(), group_parts.data(), part_ids.data(), part_rows.data(), local.data(), weights.data());
        std::unordered_multimap<int, int> copies;
        for (int v = authored_vertices_; v < a_.vertex_count(); ++v) copies.emplace(source_[static_cast<std::size_t>(v)], v);
        std::vector<std::int32_t> group_rows{0}, vertices;
        std::vector<float> row_weights;
        for (std::size_t g = 0; g < names.size(); ++g) {
            for (int gp = group_parts[g]; gp < group_parts[g + 1]; ++gp) {
                const std::string id = text(part_ids[static_cast<std::size_t>(gp)]);
                const auto p = std::ranges::find_if(parts_, [&](const co_part& c) { return text(c.id) == id; });
                if (p == parts_.end()) continue;
                for (int r = part_rows[static_cast<std::size_t>(gp)]; r < part_rows[static_cast<std::size_t>(gp) + 1]; ++r) {
                    const int l = local[static_cast<std::size_t>(r)], v = p->vertex_start + l;
                    if (l < 0 || l >= p->vertex_count || v >= authored_vertices_) continue;
                    const auto add = [&](int vertex) {
                        vertices.push_back(vertex);
                        row_weights.push_back(weights[static_cast<std::size_t>(r)]);
                    };
                    add(v);
                    for (auto [it, end] = copies.equal_range(v); it != end; ++it) add(it->second);
                }
            }
            group_rows.push_back(static_cast<std::int32_t>(vertices.size()));
        }
        std::vector<std::int32_t> keys(static_cast<std::size_t>(triangles()), -1);
        std::map<std::pair<int, int>, int> key_of;
        for (const mmd_face& f : a_.faces) {
            const int key = key_of.try_emplace({f.part, f.material}, static_cast<int>(key_of.size())).first->second;
            for (int t = f.first / 3; t < std::min(triangles(), (f.first + f.count) / 3); ++t) keys[static_cast<std::size_t>(t)] = key;
        }
        a_.groups.reset(co_mask_plan_create(a_.indices.data(), static_cast<std::int64_t>(a_.indices.size()), a_.vertex_count(), keys.data(),
                                            groups, names.data(), group_rows.data(), vertices.data(), row_weights.data()));
        const std::int32_t* reordered = nullptr;
        const std::int64_t n = co_mask_indices(a_.groups.get(), &reordered);
        if (n < 0) fail("vertex groups", co_last_error());
        a_.indices.assign(reordered, reordered + n);
    }

    void measure() {
        a_.low.fill(1e30f);
        a_.high.fill(-1e30f);
        for (const std::int32_t i : a_.indices) {
            for (std::size_t c = 0; c < 3; ++c) {
                const float x = a_.positions[static_cast<std::size_t>(i) * 3 + c];
                a_.low[c] = std::min(a_.low[c], x);
                a_.high[c] = std::max(a_.high[c], x);
            }
        }
    }

    const co_doc* doc_;
    Bare bare_;
    ModelAsset a_;
    std::vector<std::int32_t> triangle_faces_;
    std::vector<co_part> parts_;
    int authored_vertices_ = 0;
    std::vector<std::int32_t> owner_;   // the part each vertex moves with
    std::vector<std::int32_t> source_;  // the authored vertex each is
};

}  // namespace

ModelAsset load_model(std::string_view omo, Bare bare) {
    const Doc doc(co_doc_read(reinterpret_cast<const std::uint8_t*>(omo.data()), static_cast<std::int64_t>(omo.size()), nullptr));
    if (!doc) throw std::runtime_error(co_last_error());
    return Loader(doc.get(), bare).load();
}

RgbaImage load_texture(std::string_view omt) {
    return flattened(reinterpret_cast<const std::uint8_t*>(omt.data()), static_cast<std::int64_t>(omt.size()));
}

ModelClip load_clip(std::string_view omanim) {
    namespace om = cenda::omformat::omanim;
    const om::Clip clip = om::read(std::as_bytes(std::span(omanim)));
    std::vector<cr_track_desc> tracks;
    std::vector<cr_key> keys;
    std::vector<const char*> ids, names, mask;
    for (const om::Track& t : clip.tracks) {
        if (!t.role.empty()) continue;  // addresses a character's role, which only a character can resolve
        tracks.push_back({static_cast<std::int32_t>(keys.size()), static_cast<std::int32_t>(t.keys.size())});
        ids.push_back(t.part_id.c_str());
        names.push_back(t.part_name.c_str());
        for (const om::Key& k : t.keys) {
            cr_key out{};
            out.time = k.time;
            std::ranges::copy(k.pos, out.pos);
            std::ranges::copy(k.rot, out.rot_deg);
            std::ranges::copy(k.scale, out.scale);
            out.easing = static_cast<std::int32_t>(k.easing);
            keys.push_back(out);
        }
    }
    for (const std::string& m : clip.layer.mask_parts) mask.push_back(m.c_str());
    const cr_clip_desc desc{clip.duration, clip.loop, clip.layer.type == "OVERLAY" ? CR_LAYER_OVERLAY : CR_LAYER_BASE,
                            clip.layer.priority, clip.layer.fade_in, clip.layer.fade_out};
    ModelClip out;
    out.clip.reset(cr_clip_create(&desc, tracks.data(), static_cast<std::int32_t>(tracks.size()), keys.data(),
                                  static_cast<std::int32_t>(keys.size()), ids.data(), names.data(), mask.data(),
                                  static_cast<std::int32_t>(mask.size())));
    if (!out.clip) throw std::runtime_error(cr_last_error());
    out.duration = clip.duration;
    out.loop = clip.loop;
    return out;
}

}  // namespace mason::editor
