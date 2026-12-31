// From an .omo document to a model ready to draw (mason/model_load.h).

#include "mason/model_load.h"

#include "cenda/model_shading.h"
#include "omformat/image.hpp"
#include "omformat/omo.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

using cenda::omformat::RgbaImage;

template <auto Destroy>
struct Destroyer {
    template <typename T>
    void operator()(T* p) const {
        Destroy(p);
    }
};
template <typename T, auto Destroy>
using Handle = std::unique_ptr<T, Destroyer<Destroy>>;

using Morphs = Handle<cr_morphs, cr_morphs_destroy>;

constexpr std::int16_t kFlat = INT16_MIN;

struct Material {
    std::string name;
    RgbaImage image;
    std::array<float, 4> color{1, 1, 1, 1};
    bool has_color = false;
};

struct Socket {
    std::string id, name;
    std::optional<std::string> joint_id, joint_name;
    std::array<float, 3> pos{}, rot_deg{}, scale{};
};

// By vertex: [offsets[r], offsets[r + 1]) of joints and weights belong to vertices[r].
struct Weights {
    std::vector<std::int32_t> vertices, offsets{0}, joints;
    std::vector<float> weights;
};

}  // namespace

struct mml_model {
    std::vector<float> positions, uvs;
    std::vector<std::int32_t> indices;
    std::vector<std::int16_t> normals;  // empty = every corner flat
    std::vector<std::int32_t> parts;
    std::vector<std::uint32_t> skin_ranges;
    std::vector<std::uint16_t> influences;
    std::vector<mml_face> faces;
    std::int32_t part_count = 0;
    bool has_uvs = false;
    std::array<float, 3> low{}, high{};

    std::vector<cr_joint_desc> joints;
    std::vector<std::string> strings;            // each joint's id, then each one's name
    std::vector<const char*> ids, names;  // into them
    std::vector<Socket> sockets;
    Weights weights;
    std::map<std::int32_t, Material> materials;

    Handle<cr_rig, cr_rig_destroy> rig;
    Morphs morphs;
    Handle<co_mask_plan, co_mask_plan_destroy> groups;

    std::int32_t vertex_count() const { return static_cast<std::int32_t>(positions.size() / 3); }
    std::int32_t triangle_count() const { return static_cast<std::int32_t>(indices.size() / 3); }
};

namespace {

struct Run {
    std::int32_t face = 0;
    std::int32_t first = 0, count = 0;  // indices
    std::int32_t material = MML_OWN_TEXTURE;
};

// Equal ones stay in their order. Files are nearly always sorted already.
template <typename T, typename Key>
void sort_by(std::vector<T>& values, Key key) {
    if (!std::ranges::is_sorted(values, {}, key)) std::ranges::stable_sort(values, {}, key);
}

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

RgbaImage white() { return {1, 1, {255, 255, 255, 255}}; }

// The model's own texture (texture.omt); one that cannot be read shows nothing.
RgbaImage own_texture(const co_doc* doc) {
    const std::uint8_t* bytes = nullptr;
    const std::int64_t size = co_doc_texture(doc, &bytes);
    if (size <= 0) return {};
    try {
        namespace omt = cenda::omformat::omo::omt;
        return omt::flatten(omt::read(std::as_bytes(std::span(bytes, static_cast<std::size_t>(size)))));
    } catch (const cenda::omformat::format_error&) {
        return {};
    }
}

class Loader {
public:
    Loader(const co_doc* doc, bool bare) : doc_(doc), bare_(bare) {}

    std::unique_ptr<mml_model> load() {
        m_.positions = array_of<float>(doc_, CO_MESH_VERTICES);
        m_.uvs = array_of<float>(doc_, CO_MESH_TEX_COORDS);
        m_.indices = array_of<std::int32_t>(doc_, CO_MESH_INDICES);
        triangle_faces_ = array_of<std::int32_t>(doc_, CO_MESH_TRIANGLE_FACE_IDS);
        if (m_.positions.empty() || m_.indices.empty()) throw std::runtime_error("the model has no mesh");
        for (const std::int32_t i : m_.indices) {
            if (i < 0 || i >= m_.vertex_count()) throw std::runtime_error("the model's indices do not fit its vertices");
        }
        authored_vertices_ = m_.vertex_count();
        m_.has_uvs = !m_.uvs.empty();
        m_.uvs.resize(static_cast<std::size_t>(authored_vertices_) * 2);
        parts_ = records<co_part>(doc_, co_doc_parts_get);
        m_.part_count = std::max<std::int32_t>(1, static_cast<std::int32_t>(parts_.size()));
        make_faces();
        make_materials();
        make_normals();
        split_shared_vertices();
        make_morphs();
        make_rig();
        make_groups();
        make_sockets();
        measure();
        return std::move(model_);
    }

private:
    // Calls each(part, triangle) for every triangle a part's faces draw.
    template <typename Each>
    void each_triangle(Each each) const {
        for (const mml_face& f : m_.faces) {
            for (std::int32_t t = f.first / 3; t < (f.first + f.count) / 3; ++t) each(f.part, static_cast<std::size_t>(t));
        }
    }

    // The triangles and the material of each face id, in the order of the ids. A face's triangles follow each other.
    std::vector<Run> face_runs() const {
        std::vector<Run> runs;
        runs.reserve(triangle_faces_.size());
        for (std::size_t t = 0; t < triangle_faces_.size(); ++t) {
            if (runs.empty() || runs.back().face != triangle_faces_[t]) runs.push_back({triangle_faces_[t], static_cast<std::int32_t>(t) * 3});
            runs.back().count += 3;
        }
        // Without face ids there are no faces; a bare model still shows its triangles.
        if (runs.empty() && bare_) runs.push_back({.count = m_.triangle_count() * 3});
        sort_by(runs, &Run::face);
        std::size_t kept = 0;
        for (const Run& r : runs) {
            if (kept > 0 && runs[kept - 1].face == r.face) runs[kept - 1].count += r.count;
            else runs[kept++] = r;
        }
        runs.resize(kept);

        std::vector<co_face_mapping> mappings = records<co_face_mapping>(doc_, co_doc_face_mappings_get);
        sort_by(mappings, &co_face_mapping::face_id);
        auto m = mappings.begin();
        for (Run& r : runs) {
            while (m != mappings.end() && m->face_id < r.face) ++m;
            for (; m != mappings.end() && m->face_id == r.face; ++m) r.material = m->material_id;  // the last one counts
        }
        return runs;
    }

    void make_faces() {
        const std::vector<Run> runs = face_runs();
        const auto add = [&](std::int32_t part, const Run& r) { m_.faces.push_back({part, r.face, r.material, r.first, r.count, 0}); };
        m_.faces.reserve(runs.size());
        for (std::size_t p = 0; p < parts_.size(); ++p) {
            const std::int64_t end = std::int64_t{parts_[p].face_start} + parts_[p].face_count;
            for (auto r = std::ranges::lower_bound(runs, parts_[p].face_start, {}, &Run::face); r != runs.end() && r->face < end; ++r) {
                add(static_cast<std::int32_t>(p), *r);
            }
        }
        if (parts_.empty()) {
            for (const Run& r : runs) add(0, r);
        }
        for (const mml_face& f : m_.faces) {
            if (f.first + f.count > static_cast<std::int32_t>(m_.indices.size())) {
                throw std::runtime_error("the model's faces do not fit its indices");
            }
        }
    }

    void make_materials() {
        const auto used = [&](std::int32_t id) { return std::ranges::contains(m_.faces, id, &mml_face::material); };
        for (const co_material& m : records<co_material>(doc_, co_doc_materials_get)) {
            if (!used(m.material_id)) continue;
            Material out;
            out.name = text(m.name);
            out.has_color = m.has_base_color != 0;
            if (out.has_color) std::ranges::copy(m.base_color, out.color.begin());
            const std::uint8_t* data = nullptr;
            std::int64_t size = 0;
            const std::int32_t entry = m.texture_file ? co_doc_entry_find(doc_, CO_ENTRIES_IMAGES, m.texture_file) : -1;
            if (entry >= 0 && co_doc_entry_get(doc_, CO_ENTRIES_IMAGES, entry, nullptr, &data, &size) == CO_OK) {
                if (!decode_image(std::as_bytes(std::span(data, static_cast<std::size_t>(size))), out.image)) {
                    throw std::runtime_error("the picture of material '" + out.name + "' cannot be read");
                }
            } else if (out.has_color) {
                out.image = white();
            } else {
                continue;
            }
            m_.materials[m.material_id] = std::move(out);
        }
        if (bare_) {
            for (mml_face& f : m_.faces) {
                if (!m_.materials.contains(f.material)) f.material = MML_OWN_TEXTURE;
            }
            if (used(MML_OWN_TEXTURE) && !m_.materials.contains(MML_OWN_TEXTURE)) {
                RgbaImage own = own_texture(doc_);
                m_.materials[MML_OWN_TEXTURE] = {"Model texture", own.pixels.empty() ? white() : std::move(own), {1, 1, 1, 1}, false};
            }
        }
        for (mml_face& f : m_.faces) f.lit = m_.materials.contains(f.material) ? 1 : 0;
    }

    void make_normals() {
        const std::uint32_t *smooth = nullptr, *sharp = nullptr;
        const std::int32_t* custom = nullptr;
        const std::int16_t* custom_oct = nullptr;
        const std::int64_t words = std::max<std::int64_t>(0, co_doc_shading_smooth(doc_, &smooth));
        const std::int64_t edges = co_doc_shading_sharp_edges(doc_, &sharp);
        const std::int64_t customs = co_doc_shading_custom_normals(doc_, &custom, &custom_oct);
        if (customs <= 0 && std::none_of(smooth, smooth + words, [](std::uint32_t w) { return w != 0; })) return;

        const auto triangles = static_cast<std::size_t>(m_.triangle_count());
        const bool ids = triangle_faces_.size() >= triangles;
        std::vector<std::int32_t> group(triangles, m_.part_count);
        each_triangle([&](std::int32_t part, std::size_t t) { group[t] = part; });
        float angle = 0;
        co_doc_shading_auto_smooth(doc_, &angle);
        std::vector<float> xyz(m_.positions.size());
        m_.normals.resize(static_cast<std::size_t>(authored_vertices_) * 2);
        const std::uint32_t none = 0;
        if (co_mesh_normals(m_.positions.data(), authored_vertices_, m_.indices.data(), static_cast<std::int64_t>(triangles * 3),
                            ids ? triangle_faces_.data() : nullptr, group.data(), smooth ? smooth : &none, words, sharp, edges, angle,
                            custom, custom_oct, customs, 0, xyz.data(), m_.normals.data()) != CO_OK) {
            fail("normals", co_last_error());
        }

        // A vertex belongs to the face of its first triangle.
        std::vector<std::int32_t> face_of(static_cast<std::size_t>(authored_vertices_), -1);
        for (std::size_t c = 0; c < triangles * 3; ++c) {
            std::int32_t& face = face_of[static_cast<std::size_t>(m_.indices[c])];
            if (face < 0) face = ids ? triangle_faces_[c / 3] : static_cast<std::int32_t>(c / 3);
        }
        std::vector<bool> keep(face_of.size());
        for (std::int64_t i = 0; i < customs; ++i) {
            if (custom[i] >= 0 && custom[i] < authored_vertices_) keep[static_cast<std::size_t>(custom[i])] = true;
        }
        for (std::size_t v = 0; v < face_of.size(); ++v) {
            const std::int32_t f = face_of[v];
            const bool is_smooth = f >= 0 && (f >> 5) < words && ((smooth[f >> 5] >> (f & 31)) & 1u);
            if (!is_smooth && !keep[v]) m_.normals[v * 2] = m_.normals[v * 2 + 1] = kFlat;
        }
    }

    void split_shared_vertices() {
        std::vector<std::int32_t>& owner = m_.parts;
        owner.assign(static_cast<std::size_t>(authored_vertices_), -1);
        source_.resize(owner.size());
        std::iota(source_.begin(), source_.end(), 0);
        std::map<std::pair<std::int32_t, std::int32_t>, std::int32_t> copies;
        const auto again = [](auto& values, std::size_t v, std::size_t each) {
            for (std::size_t c = 0; c < each; ++c) values.push_back(values[v * each + c]);
        };
        each_triangle([&](std::int32_t part, std::size_t t) {
            for (std::size_t k = 0; k < 3; ++k) {
                std::int32_t& index = m_.indices[t * 3 + k];
                const auto v = static_cast<std::size_t>(index);
                if (owner[v] < 0) owner[v] = part;
                if (owner[v] == part) continue;
                const auto [it, fresh] = copies.try_emplace({index, part}, m_.vertex_count());
                if (fresh) {
                    source_.push_back(index);
                    owner.push_back(part);
                    again(m_.positions, v, 3);
                    again(m_.uvs, v, 2);
                    if (!m_.normals.empty()) again(m_.normals, v, 2);
                }
                index = it->second;
            }
        });
        for (std::int32_t& o : owner) o = std::max(o, 0);
    }

    void make_morphs() {
        std::vector<const char*> ids;
        std::vector<std::int32_t> first, count;
        for (const co_part& p : parts_) {
            ids.push_back(p.id);
            first.push_back(p.vertex_start);
            count.push_back(p.vertex_count);
        }
        Morphs authored(cr_morphs_from_doc(doc_, authored_vertices_, static_cast<std::int32_t>(ids.size()), ids.data(), first.data(),
                                           count.data(), nullptr));
        if (!authored) fail("shape keys", cr_last_error());
        if (parts_.empty() || cr_morphs_target_count(authored.get()) == 0) return;
        if (m_.vertex_count() != authored_vertices_) {
            authored.reset(cr_morphs_remap(authored.get(), m_.vertex_count(), source_.data()));
            if (!authored) fail("shape keys", cr_last_error());
        }
        m_.morphs = std::move(authored);
    }

    void make_rig() {
        const std::vector<co_bone> bones = records<co_bone>(doc_, co_doc_bones_get);
        const auto part_count = static_cast<std::size_t>(m_.part_count);
        const std::size_t count = part_count + bones.size();
        for (const co_part& p : parts_) m_.strings.push_back(text(p.id));
        if (parts_.empty()) m_.strings.push_back("synthetic:root");
        for (const co_bone& b : bones) m_.strings.push_back(text(b.id));
        for (const co_part& p : parts_) m_.strings.push_back(text(p.name));
        if (parts_.empty()) {
            const std::string name = text(co_doc_get_string(doc_, CO_FIELD_OBJECT_NAME));
            m_.strings.push_back(name.empty() ? "root" : name);
        }
        for (const co_bone& b : bones) m_.strings.push_back(text(b.name));
        for (const std::string& s : m_.strings) (m_.ids.size() < count ? m_.ids : m_.names).push_back(s.c_str());

        std::unordered_map<std::string_view, std::int32_t> joint_of;  // a part before a bone of the same id
        for (std::size_t j = 0; j < count; ++j) joint_of.try_emplace(m_.ids[j], static_cast<std::int32_t>(j));
        const auto joint = [&](const char* id) {
            const auto it = id && *id ? joint_of.find(id) : joint_of.end();
            return it == joint_of.end() ? -1 : it->second;
        };

        for (std::size_t j = 0; j < count; ++j) {
            cr_joint_desc d{};
            d.parent = -1;
            d.kind = j < part_count ? CR_JOINT_PART : CR_JOINT_BONE;
            std::ranges::fill(d.scale, 1.f);
            if (j < parts_.size()) {
                const co_part& p = parts_[j];
                d.parent = joint(p.parent_id);
                d.flags = p.visible ? 0u : static_cast<std::uint32_t>(CR_JOINT_HIDDEN);
                std::ranges::copy(p.origin, d.origin);
                std::ranges::copy(p.pos, d.pos);
                std::ranges::copy(p.rot, d.rot_deg);
                std::ranges::copy(p.scale, d.scale);
            } else if (j >= part_count) {
                const co_bone& b = bones[j - part_count];
                d.parent = joint(b.parent_bone_id);
                std::ranges::copy(b.origin, d.origin);
                std::ranges::copy(b.pos, d.pos);
                std::ranges::copy(b.rot, d.rot_deg);
                std::ranges::copy(b.endpoint, d.endpoint);
            }
            if (d.parent == static_cast<std::int32_t>(j)) d.parent = -1;
            m_.joints.push_back(d);
        }
        for (const mml_face& f : m_.faces) moves(f.part);

        const Handle<cr_skin, cr_skin_destroy> skin(cr_skin_create(m_.vertex_count()));
        if (!skin) fail("skin", cr_last_error());
        add_weights(joint);
        const Weights& w = m_.weights;
        if (!w.vertices.empty() && cr_skin_import(skin.get(), static_cast<std::int32_t>(w.vertices.size()), w.vertices.data(),
                                                  w.offsets.data(), w.joints.data(), w.weights.data()) != CR_OK) {
            fail("skin", cr_last_error());
        }
        const std::int32_t influences = cr_skin_pack_size(skin.get());
        if (influences < 0) fail("skin", cr_last_error());
        m_.skin_ranges.resize(static_cast<std::size_t>(m_.vertex_count()) * 2);
        m_.influences.resize(static_cast<std::size_t>(influences) * 2);
        if (cr_skin_pack(skin.get(), m_.parts.data(), influences, m_.skin_ranges.data(), m_.influences.data()) != CR_OK) {
            fail("skin", cr_last_error());
        }

        m_.rig.reset(cr_rig_create(m_.joints.data(), static_cast<std::int32_t>(count), m_.ids.data(), m_.names.data()));
        if (!m_.rig) fail("skeleton", cr_last_error());
        if (m_.morphs && cr_rig_set_morph_channels_from(m_.rig.get(), m_.morphs.get()) != CR_OK) fail("shape keys", cr_last_error());
    }

    // It moves something that is drawn.
    void moves(std::int32_t joint) { m_.joints[static_cast<std::size_t>(joint)].flags |= CR_JOINT_HAS_GEOMETRY; }

    // Weights are stored by part and its own vertices.
    template <typename Joint>
    void add_weights(const Joint& joint) {
        std::int32_t joints = 0, parts = 0, rows = 0, total = 0;
        if (co_doc_skin_counts(doc_, &joints, &parts, &rows, &total) != CO_OK || rows == 0) return;
        std::vector<const char*> joint_ids(static_cast<std::size_t>(joints)), part_ids(static_cast<std::size_t>(parts));
        std::vector<std::int32_t> part_rows(static_cast<std::size_t>(parts) + 1), vertices(static_cast<std::size_t>(rows)),
            offsets(static_cast<std::size_t>(rows) + 1), js(static_cast<std::size_t>(total));
        std::vector<float> ws(static_cast<std::size_t>(total));
        co_doc_skin_get(doc_, joint_ids.data(), part_ids.data(), part_rows.data(), vertices.data(), offsets.data(), js.data(), ws.data());
        std::vector<std::int32_t> own;
        for (const char* id : joint_ids) own.push_back(joint(id));
        Weights& out = m_.weights;
        for (std::size_t p = 0; p < part_ids.size(); ++p) {
            const std::int32_t part = joint(part_ids[p]);
            if (part < 0 || static_cast<std::size_t>(part) >= parts_.size()) continue;
            for (auto r = static_cast<std::size_t>(part_rows[p]); r < static_cast<std::size_t>(part_rows[p + 1]); ++r) {
                const std::int32_t v = parts_[static_cast<std::size_t>(part)].vertex_start + vertices[r];
                if (vertices[r] < 0 || v < 0 || v >= m_.vertex_count()) continue;
                for (auto k = static_cast<std::size_t>(offsets[r]); k < static_cast<std::size_t>(offsets[r + 1]); ++k) {
                    const std::int32_t bound = own[static_cast<std::size_t>(js[k])];
                    if (bound < 0) continue;
                    moves(bound);
                    out.joints.push_back(bound);
                    out.weights.push_back(ws[k]);
                }
                const auto end = static_cast<std::int32_t>(out.joints.size());
                if (end == out.offsets.back()) continue;
                out.vertices.push_back(v);
                out.offsets.push_back(end);
            }
        }
    }

    void make_groups() {
        std::int32_t groups = 0, parts = 0, rows = 0;
        if (co_doc_vertex_group_counts(doc_, &groups, &parts, &rows) != CO_OK || groups == 0) return;
        std::vector<const char*> names(static_cast<std::size_t>(groups)), part_ids(static_cast<std::size_t>(parts));
        std::vector<std::int32_t> group_parts(static_cast<std::size_t>(groups) + 1), part_rows(static_cast<std::size_t>(parts) + 1),
            local(static_cast<std::size_t>(rows));
        std::vector<float> weights(static_cast<std::size_t>(rows));
        co_doc_vertex_groups_get(doc_, names.data(), group_parts.data(), part_ids.data(), part_rows.data(), local.data(), weights.data());
        std::multimap<std::int32_t, std::int32_t> copies;
        for (std::int32_t v = authored_vertices_; v < m_.vertex_count(); ++v) copies.emplace(source_[static_cast<std::size_t>(v)], v);
        std::vector<std::int32_t> group_rows{0}, vertices;
        std::vector<float> row_weights;
        for (std::size_t g = 0; g < names.size(); ++g) {
            for (auto gp = static_cast<std::size_t>(group_parts[g]); gp < static_cast<std::size_t>(group_parts[g + 1]); ++gp) {
                const auto p = std::ranges::find_if(parts_, [&](const co_part& c) { return text(c.id) == text(part_ids[gp]); });
                if (p == parts_.end()) continue;
                for (auto r = static_cast<std::size_t>(part_rows[gp]); r < static_cast<std::size_t>(part_rows[gp + 1]); ++r) {
                    const std::int32_t v = p->vertex_start + local[r];
                    if (local[r] < 0 || local[r] >= p->vertex_count || v < 0 || v >= authored_vertices_) continue;
                    vertices.push_back(v);
                    for (auto [it, end] = copies.equal_range(v); it != end; ++it) vertices.push_back(it->second);
                    row_weights.resize(vertices.size(), weights[r]);
                }
            }
            group_rows.push_back(static_cast<std::int32_t>(vertices.size()));
        }
        std::vector<std::int32_t> keys(static_cast<std::size_t>(m_.triangle_count()), -1);
        std::map<std::pair<std::int32_t, std::int32_t>, std::int32_t> key_of;
        for (const mml_face& f : m_.faces) {
            const std::int32_t key = key_of.try_emplace({f.part, f.material}, static_cast<std::int32_t>(key_of.size())).first->second;
            std::fill(keys.begin() + f.first / 3, keys.begin() + (f.first + f.count) / 3, key);
        }
        m_.groups.reset(co_mask_plan_create(m_.indices.data(), static_cast<std::int64_t>(m_.indices.size()), m_.vertex_count(), keys.data(),
                                            groups, names.data(), group_rows.data(), vertices.data(), row_weights.data()));
        const std::int32_t* reordered = nullptr;
        const std::int64_t n = co_mask_indices(m_.groups.get(), &reordered);
        if (n < 0) fail("vertex groups", co_last_error());
        m_.indices.assign(reordered, reordered + n);
    }

    void make_sockets() {
        const auto said = [](const char* s) { return s ? std::optional<std::string>(s) : std::nullopt; };
        for (const co_attachment& a : records<co_attachment>(doc_, co_doc_attachments_get)) {
            Socket& out = m_.sockets.emplace_back(Socket{text(a.id), text(a.name), said(a.parent_part_id), said(a.parent_part_name)});
            std::ranges::copy(a.pos, out.pos.begin());
            std::ranges::copy(a.rot, out.rot_deg.begin());
            std::ranges::copy(a.scale, out.scale.begin());
        }
    }

    void measure() {
        m_.low.fill(1e30f);
        m_.high.fill(-1e30f);
        for (const std::int32_t i : m_.indices) {
            for (std::size_t c = 0; c < 3; ++c) {
                const float x = m_.positions[static_cast<std::size_t>(i) * 3 + c];
                m_.low[c] = std::min(m_.low[c], x);
                m_.high[c] = std::max(m_.high[c], x);
            }
        }
    }

    const co_doc* doc_;
    bool bare_;
    std::unique_ptr<mml_model> model_ = std::make_unique<mml_model>();
    mml_model& m_ = *model_;
    std::vector<std::int32_t> triangle_faces_;
    std::vector<co_part> parts_;
    std::int32_t authored_vertices_ = 0;
    std::vector<std::int32_t> source_;  // the authored vertex each is
};

thread_local std::string t_error;

const char* or_null(const std::optional<std::string>& s) { return s ? s->c_str() : nullptr; }

bool blank(std::string_view s) { return s.find_first_not_of(" \t\r\n") == std::string_view::npos; }

// What `body` returns; `failed`, and why, when it throws.
template <typename T, typename Body>
T contained(T failed, Body body) {
    try {
        return body();
    } catch (const std::exception& e) {
        t_error = e.what();
    } catch (...) {
        t_error = "unknown error";
    }
    return failed;
}

cr_sockets* sockets_of(const mml_model& m) {
    Handle<cr_sockets, cr_sockets_destroy> set(cr_sockets_create(m.rig.get()));
    if (!set) fail("sockets", cr_last_error());
    std::vector<std::string> seen;  // also those that were left out: a later one does not take their place
    for (const Socket& s : m.sockets) {
        std::string name = s.name;
        for (char& c : name) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
        if (blank(name) || std::ranges::contains(seen, name)) continue;
        seen.push_back(std::move(name));
        const std::int32_t index = cr_sockets_add_ref(set.get(), s.name.c_str(), or_null(s.joint_id), or_null(s.joint_name),
                                                      s.pos.data(), s.rot_deg.data(), s.scale.data(), CR_SOCKET_OMO);
        if (index < 0 && index != CR_ERR_RANGE) fail("sockets", cr_last_error());
    }
    return set.release();
}

// The rest positions moved by a pose, into `out`.
void pose_vertices(const mml_model* model, const float* joints, std::int32_t joint_count, float* out) {
    if (!model || !joints || !out) throw std::runtime_error("no model, pose or room for the result");
    const mml_model& m = *model;
    if (static_cast<std::size_t>(joint_count) != m.joints.size()) throw std::runtime_error("the pose is of another rig");
    const Weights& w = m.weights;
    Handle<cr_skin, cr_skin_destroy> skin;
    if (!w.vertices.empty()) {
        skin.reset(cr_skin_create(m.vertex_count()));
        if (!skin || cr_skin_import(skin.get(), static_cast<std::int32_t>(w.vertices.size()), w.vertices.data(), w.offsets.data(),
                                    w.joints.data(), w.weights.data()) != CR_OK) {
            fail("skin", cr_last_error());
        }
    }
    if (cr_skin_deform(skin.get(), m.parts.data(), m.positions.data(), m.vertex_count(), joints, joint_count, out) != CR_OK) {
        fail("skin", cr_last_error());
    }
}

void grow(float low[3], float high[3], const float* point) {
    for (std::size_t c = 0; c < 3; ++c) {
        low[c] = std::min(low[c], point[c]);
        high[c] = std::max(high[c], point[c]);
    }
}

}  // namespace

extern "C" {

int32_t mml_abi_version(void) { return MML_ABI_VERSION; }
const char* mml_last_error(void) { return t_error.c_str(); }

mml_model* mml_load(const co_doc* doc, uint32_t flags) {
    return contained<mml_model*>(nullptr, [&] {
        if (!doc) throw std::runtime_error("no document");
        return Loader(doc, (flags & MML_BARE) != 0).load().release();
    });
}

mml_model* mml_read(const uint8_t* omo, int64_t size, uint32_t flags) {
    const Handle<co_doc, co_doc_destroy> doc(co_doc_read(omo, size, nullptr));
    if (doc) return mml_load(doc.get(), flags);
    t_error = co_last_error();
    return nullptr;
}

void mml_destroy(mml_model* model) { delete model; }

int32_t mml_mesh_get(const mml_model* m, mml_mesh* out) {
    if (!m || !out) return -1;
    *out = {m->positions.data(), m->uvs.data(), m->indices.data(), m->normals.empty() ? nullptr : m->normals.data(), m->parts.data(),
            m->skin_ranges.data(), m->influences.data(), m->faces.data(), m->vertex_count(), static_cast<int32_t>(m->indices.size()),
            static_cast<int32_t>(m->influences.size() / 2), static_cast<int32_t>(m->faces.size()), m->part_count,
            static_cast<int32_t>(m->joints.size()), static_cast<int32_t>(m->materials.size()), m->has_uvs ? 1 : 0, {}, {}};
    std::ranges::copy(m->low, out->low);
    std::ranges::copy(m->high, out->high);
    return 0;
}

const cr_joint_desc* mml_joints(const mml_model* m, const char* const** ids, const char* const** names) {
    if (ids) *ids = m ? m->ids.data() : nullptr;
    if (names) *names = m ? m->names.data() : nullptr;
    return m ? m->joints.data() : nullptr;
}

int32_t mml_weights(const mml_model* m, const int32_t** vertices, const int32_t** offsets, const int32_t** joints,
                    const float** weights) {
    if (!m || !vertices || !offsets || !joints || !weights) return 0;
    *vertices = m->weights.vertices.data();
    *offsets = m->weights.offsets.data();
    *joints = m->weights.joints.data();
    *weights = m->weights.weights.data();
    return static_cast<int32_t>(m->weights.vertices.size());
}

int32_t mml_material_get(const mml_model* m, int32_t index, mml_material* out) {
    if (!m || !out || index < 0 || static_cast<std::size_t>(index) >= m->materials.size()) return -1;
    const auto& [id, material] = *std::next(m->materials.begin(), index);
    *out = {material.name.c_str(), material.image.pixels.data(), id, material.image.width, material.image.height,
            material.has_color ? 1 : 0, {}};
    std::ranges::copy(material.color, out->color);
    return 0;
}

int32_t mml_socket_count(const mml_model* m) { return m ? static_cast<int32_t>(m->sockets.size()) : 0; }

int32_t mml_socket_get(const mml_model* m, int32_t index, mml_socket* out) {
    if (!m || !out || index < 0 || static_cast<std::size_t>(index) >= m->sockets.size()) return -1;
    const Socket& s = m->sockets[static_cast<std::size_t>(index)];
    *out = {s.id.c_str(), s.name.c_str(), or_null(s.joint_id), or_null(s.joint_name), {}, {}, {}};
    std::ranges::copy(s.pos, out->pos);
    std::ranges::copy(s.rot_deg, out->rot_deg);
    std::ranges::copy(s.scale, out->scale);
    return 0;
}

cr_sockets* mml_sockets(const mml_model* m) {
    return contained<cr_sockets*>(nullptr, [&] {
        if (!m || !m->rig) throw std::runtime_error("no model, or its rig was taken");
        return sockets_of(*m);
    });
}

int32_t mml_posed_vertices(const mml_model* m, const float* joints, int32_t joint_count, float* out) {
    return contained<int32_t>(-1, [&] {
        pose_vertices(m, joints, joint_count, out);
        return 0;
    });
}

int32_t mml_posed_box(const mml_model* m, const float* joints, int32_t joint_count, float low[3], float high[3]) {
    return contained<int32_t>(-1, [&] {
        if (!low || !high) throw std::runtime_error("no room for the box");
        std::vector<float> points(m ? m->positions.size() : 0);
        pose_vertices(m, joints, joint_count, points.data());
        std::fill_n(low, 3, std::numeric_limits<float>::infinity());
        std::fill_n(high, 3, -std::numeric_limits<float>::infinity());
        for (const mml_face& f : m->faces) {
            for (std::int32_t i = f.first; i < f.first + f.count; ++i) {
                grow(low, high, points.data() + static_cast<std::size_t>(m->indices[static_cast<std::size_t>(i)]) * 3);
            }
        }
        if (low[0] > high[0]) throw std::runtime_error("nothing of the model is drawn");
        return 0;
    });
}

const cr_rig* mml_rig(const mml_model* m) { return m ? m->rig.get() : nullptr; }
const cr_morphs* mml_morphs(const mml_model* m) { return m ? m->morphs.get() : nullptr; }
const co_mask_plan* mml_groups(const mml_model* m) { return m ? m->groups.get() : nullptr; }
cr_rig* mml_take_rig(mml_model* m) { return m ? m->rig.release() : nullptr; }
cr_morphs* mml_take_morphs(mml_model* m) { return m ? m->morphs.release() : nullptr; }
co_mask_plan* mml_take_groups(mml_model* m) { return m ? m->groups.release() : nullptr; }

}  // extern "C"
