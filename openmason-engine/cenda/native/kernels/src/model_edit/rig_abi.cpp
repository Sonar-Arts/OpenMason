// The C interface of what hangs on a model (mason/model_rig.h).
#include "abi.hpp"

#include "mason/model_rig.h"

#include <cstring>

using namespace mason::edit;

namespace mason::edit {
void load_bones(Model& m, const co_doc* doc);  // rig_files.cpp
void load_rig(Model& m, const co_doc* doc);
void save_rig(Model& m, co_doc* doc);
}  // namespace mason::edit

namespace {

const char* text(const std::optional<std::string>& s) { return s ? s->c_str() : nullptr; }
std::optional<std::string> text(const char* s) { return s != nullptr ? std::optional<std::string>(s) : std::nullopt; }

// A look at a model that changes nothing.
template <typename F>
int32_t look(const med_model* m, F&& body) {
    return guarded([&]() -> int32_t {
        need(m != nullptr, "no model");
        return body();
    });
}

// An edit of the rig. What it touched is reported, and which vertices the rows are for remembered.
template <typename F>
int32_t edit_rig(med_model* m, med_change* change, int32_t flag, F&& body) {
    return edit_model(m, change, [&](med_change& c) -> int32_t {
        const int32_t result = body(c);
        if (result != MED_NONE) c.flags |= flag;
        m->rig_follows(c);
        return result;
    });
}

// The n-th part's rows of a key or a group.
template <typename T>
const auto& rows_of(const T& named, int32_t n) {
    if (n < 0 || n >= size32(named.parts.size())) throw Refused(MED_ERR_RANGE, "'" + named.name + "' has no rows " + std::to_string(n));
    return *named.parts[static_cast<size_t>(n)];
}

std::string joint(const char* id) {
    need(id != nullptr && *id != 0, "no joint");
    return id;
}

}  // namespace

extern "C" {

// ---- Bones --------------------------------------------------------------------------------------------------------------------

int32_t med_bone_count(const med_model* m) { return m != nullptr ? m->rigging.skeleton.count() : 0; }

int32_t med_bone_at(const med_model* m, int32_t bone, co_bone* out) {
    return look(m, [&] {
        need(out != nullptr, "no bone");
        const Bone& b = m->rigging.skeleton.at(bone);
        *out = {b.id.c_str(), b.name.c_str(), text(b.parent), {}, {}, {}, {}};
        put(out->origin, 0, b.origin);
        put(out->pos, 0, b.position);
        put(out->rot, 0, b.rotation);
        put(out->endpoint, 0, b.endpoint);
        return MED_OK;
    });
}

int32_t med_bone_put(med_model* m, const co_bone* bone, med_change* change) {
    return edit_rig(m, change, MED_BONES, [&](med_change& c) {
        need(bone != nullptr && bone->id != nullptr, "a bone needs an id");
        const int32_t place = m->rigging.skeleton.put({bone->id, bone->name != nullptr ? bone->name : bone->id, text(bone->parent_bone_id), at(bone->origin, 0),
                                                       at(bone->pos, 0), at(bone->rot, 0), at(bone->endpoint, 0)});
        m->bones_changed(c);
        return place;
    });
}

int32_t med_bone_remove(med_model* m, int32_t bone, med_change* change) {
    return edit_rig(m, change, MED_BONES, [&](med_change& c) {
        m->rigging.skeleton.remove(bone);
        m->bones_changed(c);
        return MED_OK;
    });
}

int32_t med_bone_attach(med_model* m, int32_t bone, const char* parent, med_change* change) {
    return edit_rig(m, change, MED_BONES, [&](med_change& c) -> int32_t {
        Skeleton& s = m->rigging.skeleton;
        Bone moved = s.at(bone);
        const int32_t to = parent != nullptr ? s.find(parent) : -1;
        if (moved.parent == text(parent) || (to >= 0 && s.hangs_from(to, bone))) return MED_NONE;
        moved.parent = text(parent);
        s.put(std::move(moved));
        m->bones_changed(c);
        return MED_OK;
    });
}

int32_t med_bone_bind(med_model* m, int32_t bone, int32_t part, med_change* change) {
    return edit_rig(m, change, MED_BONES, [&](med_change& c) -> int32_t {
        Skeleton& s = m->rigging.skeleton;
        Bone reaching = s.at(bone);
        const V3 pivot = m->parts.world(part).point({0, 0, 0});
        reaching.endpoint = s.frame(bone, false, m->parts).inverse().point(pivot);
        s.put(reaching);
        // At the tail now; how it is turned and its size are kept, seen from there.
        Placement placed = m->parts.at(part).placement;
        placed.position = {0, 0, 0};
        m->parts.place(part, placed);
        m->parts.attach(part, reaching.id.c_str());
        m->bones_changed(c);
        return MED_OK;
    });
}

int32_t med_bone_frame(med_model* m, int32_t bone, int32_t tail, float out[16]) {
    return look(m, [&] {
        need(out != nullptr, "no matrix");
        const Matrix f = m->rigging.skeleton.frame(bone, tail != 0, m->parts);
        std::memcpy(out, f.m, sizeof f.m);
        return MED_OK;
    });
}

// ---- Sockets --------------------------------------------------------------------------------------------------------------------

int32_t med_socket_count(const med_model* m) { return m != nullptr ? size32(m->rigging.sockets().size()) : 0; }

int32_t med_socket_at(const med_model* m, int32_t socket, co_attachment* out) {
    return look(m, [&] {
        need(out != nullptr, "no socket");
        const Socket& s = m->rigging.socket(socket);
        *out = {s.id.c_str(), s.name.c_str(), text(s.part), text(s.part_name), {}, {}, {}, 0};
        put(out->pos, 0, s.position);
        put(out->rot, 0, s.rotation);
        put(out->scale, 0, s.scale);
        return MED_OK;
    });
}

int32_t med_socket_put(med_model* m, const co_attachment* socket, med_change* change) {
    return edit_rig(m, change, MED_BONES, [&](med_change&) {
        need(socket != nullptr && socket->id != nullptr, "a socket needs an id");
        return m->rigging.put_socket({socket->id, socket->name != nullptr ? socket->name : "", text(socket->parent_part_id), text(socket->parent_part_name),
                                      at(socket->pos, 0), at(socket->rot, 0), at(socket->scale, 0)});
    });
}

int32_t med_socket_remove(med_model* m, int32_t socket, med_change* change) {
    return edit_rig(m, change, MED_BONES, [&](med_change&) {
        m->rigging.remove_socket(socket);
        return MED_OK;
    });
}

int32_t med_socket_on_face(med_model* m, int32_t face, const char* id, med_change* change) {
    return edit_rig(m, change, MED_BONES, [&](med_change&) {
        need(id != nullptr, "a socket needs an id");
        const EditMesh::Face* const f = m->mesh.face(face);
        if (f == nullptr) throw Refused(MED_ERR_RANGE, "no face " + std::to_string(face));
        const std::vector<V3> outline = m->mesh.outline(*f);
        std::vector<float> xyz(outline.size() * 3);
        for (size_t i = 0; i < outline.size(); ++i) put(xyz.data(), static_cast<int64_t>(i), outline[i]);
        float normal[3] = {};
        med_polygon_normal(xyz.data(), size32(outline.size()), normal);
        const Part* owner = nullptr;
        for (const Part& p : m->parts.all()) {
            if (owner == nullptr && p.range && face >= p.range->face_start && face < p.range->face_start + p.range->face_count) owner = &p;
        }
        return m->rigging.add_socket_on(outline, at(normal, 0), id, "socket_face_" + std::to_string(face), owner);
    });
}

// ---- Weights --------------------------------------------------------------------------------------------------------------------

int32_t med_weighted_vertices(const med_model* m, int32_t part) {
    return look(m, [&] { return m->rigging.weights.weighted(m->parts.at(part).id); });
}

int32_t med_weights_at(const med_model* m, int32_t part, int32_t vertex, const char** joints, float* weights, int32_t capacity) {
    return look(m, [&] {
        const cr_skin* const skin = m->rigging.weights.of(m->parts.at(part).id);
        if (skin == nullptr) return 0;
        const int32_t n = cr_skin_influence_count(skin, vertex);
        std::vector<int32_t> numbers(static_cast<size_t>(std::max(0, n)));
        std::vector<float> all(numbers.size());
        cr_skin_get(skin, vertex, numbers.data(), all.data(), n);
        for (int32_t i = 0; i < std::min(n, capacity); ++i) {
            const auto k = static_cast<size_t>(i);
            if (joints != nullptr) joints[i] = m->rigging.weights.joints()[static_cast<size_t>(numbers[k])].c_str();
            if (weights != nullptr) weights[i] = all[k];
        }
        return n;
    });
}

int32_t med_weights_set(med_model* m, int32_t part, int32_t vertex, const char* const* joints, const float* weights, int32_t count,
                        med_change* change) {
    return edit_rig(m, change, MED_WEIGHTS, [&](med_change&) {
        const Part& p = m->parts.at(part);
        if (vertex < 0 || vertex >= p.geometry->vertex_count()) throw Refused(MED_ERR_RANGE, "no vertex " + std::to_string(vertex));
        given(weights, count);
        std::vector<int32_t> numbers;
        for (const char* id : given(joints, count)) numbers.push_back(m->rigging.weights.joint(joint(id)));
        if (cr_skin_set(m->rigging.weights.edit(p.id, p.geometry->vertex_count()), vertex, numbers.data(), weights, count) != CR_OK) {
            throw Refused(MED_ERR_ARG, cr_last_error());
        }
        return MED_OK;
    });
}

int32_t med_weights_of(med_model* m, int32_t part, const char* id) {
    return look(m, [&] {
        m->floats = m->rigging.weights_of(m->parts, part, joint(id));
        return size32(m->floats.size());
    });
}

int32_t med_weights_bind(med_model* m, const int32_t* parts, int32_t part_count, const int32_t* bones, int32_t bone_count, float falloff,
                         float min_weight, int32_t max_joints, med_change* change) {
    return edit_rig(m, change, MED_WEIGHTS, [&](med_change&) {
        std::optional<std::span<const int32_t>> chosen;
        if (bones != nullptr) chosen = given(bones, bone_count);
        return m->rigging.bind(m->parts, given(parts, part_count), chosen, falloff, min_weight, max_joints);
    });
}

int32_t med_weights_clear(med_model* m, const int32_t* parts, int32_t part_count, med_change* change) {
    return edit_rig(m, change, MED_WEIGHTS, [&](med_change&) { return m->rigging.clear(m->parts, given(parts, part_count)); });
}

int32_t med_weights_normalize(med_model* m, const int32_t* parts, int32_t part_count, med_change* change) {
    return edit_rig(m, change, MED_WEIGHTS, [&](med_change&) { return m->rigging.normalize(m->parts, given(parts, part_count)); });
}

int32_t med_weights_prune(med_model* m, const int32_t* parts, int32_t part_count, float below, med_change* change) {
    return edit_rig(m, change, MED_WEIGHTS, [&](med_change&) { return m->rigging.prune(m->parts, given(parts, part_count), below); });
}

int32_t med_weights_mirror(med_model* m, const int32_t* parts, int32_t part_count, int32_t axis, int32_t from_sign, float tolerance,
                           med_change* change) {
    return edit_rig(m, change, MED_WEIGHTS,
                    [&](med_change&) { return m->rigging.mirror(m->parts, given(parts, part_count), axis, from_sign, tolerance); });
}

int32_t med_weights_paint(med_model* m, const int32_t* parts, int32_t part_count, const float center[3], float radius, const char* id,
                          int32_t mode, float strength, med_change* change) {
    return edit_rig(m, change, MED_WEIGHTS, [&](med_change&) {
        need(center != nullptr, "no place");
        return m->rigging.paint(m->parts, given(parts, part_count), at(center, 0), radius, joint(id), mode, strength);
    });
}

const char* med_mirrored_name(const char* name) {
    static thread_local std::string other;
    return guarded([&]() -> const char* {
        const auto found = name != nullptr ? mirrored_name(name) : std::nullopt;
        if (!found) return nullptr;
        other = *found;
        return other.c_str();
    });
}

// ---- Shape keys -------------------------------------------------------------------------------------------------------------------

int32_t med_key_count(const med_model* m) { return m != nullptr ? size32(m->rigging.data.keys().size()) : 0; }

int32_t med_key_at(const med_model* m, int32_t key, med_key* out) {
    return look(m, [&] {
        need(out != nullptr, "no shape key");
        const Key& k = m->rigging.data.key(key);
        *out = {k.name.c_str(), k.value, k.low, k.high, k.rows(), size32(k.parts.size())};
        return MED_OK;
    });
}

int32_t med_key_find(const med_model* m, const char* name) {
    return look(m, [&] { return name != nullptr ? m->rigging.data.find_key(name) : MED_NONE; });
}

int32_t med_key_moves(const med_model* m, int32_t key, int32_t n, med_moves* out) {
    return look(m, [&] {
        need(out != nullptr, "no rows");
        const Moves& r = rows_of(m->rigging.data.key(key), n);
        *out = {r.part.c_str(), r.vertices.data(), r.moves.data(), r.has_normals ? r.normals.data() : nullptr, size32(r.vertices.size())};
        return MED_OK;
    });
}

int32_t med_key_add(med_model* m, const char* name, float value, float low, float high, med_change* change) {
    return edit_rig(m, change, MED_KEYS, [&](med_change&) { return m->rigging.data.add_key(name != nullptr ? name : "", value, low, high, {}, false); });
}

int32_t med_key_set(med_model* m, int32_t key, int32_t part, const int32_t* vertices, const float* moves, const float* normals, int32_t count,
                    int32_t merge, med_change* change) {
    return edit_rig(m, change, MED_KEYS, [&](med_change&) {
        const auto rows = given(vertices, count);
        given(moves, count);
        Moves add{m->parts.at(part).id, {rows.begin(), rows.end()}, {}, {}, normals != nullptr};
        const auto values = static_cast<size_t>(count) * 3;
        if (count > 0) add.moves.assign(moves, moves + values);
        if (count > 0 && normals != nullptr) add.normals.assign(normals, normals + values);
        m->rigging.data.set_moves(key, std::move(add), merge != 0);
        return MED_OK;
    });
}

int32_t med_key_rename(med_model* m, int32_t key, const char* name, med_change* change) {
    return edit_rig(m, change, MED_KEYS, [&](med_change&) {
        m->rigging.data.rename_key(key, name != nullptr ? name : "");
        return MED_OK;
    });
}

int32_t med_key_limit(med_model* m, int32_t key, float value, float low, float high, med_change* change) {
    return edit_rig(m, change, MED_KEYS, [&](med_change&) {
        m->rigging.data.limit_key(key, value, low, high);
        return MED_OK;
    });
}

int32_t med_key_move(med_model* m, int32_t key, int32_t to, med_change* change) {
    return edit_rig(m, change, MED_KEYS, [&](med_change&) {
        m->rigging.data.move_key(key, to);
        return MED_OK;
    });
}

int32_t med_key_remove(med_model* m, int32_t key, med_change* change) {
    return edit_rig(m, change, MED_KEYS, [&](med_change&) {
        m->rigging.data.remove_key(key);
        return MED_OK;
    });
}

int32_t med_key_begin(med_model* m) {
    return edit_model(m, nullptr, [&](med_change&) {
        m->rigging.begin_key(m->parts);
        return MED_OK;
    });
}
int32_t med_key_begun(const med_model* m) { return m != nullptr && m->rigging.begun() ? 1 : 0; }
void med_key_cancel(med_model* m) {
    if (m != nullptr) m->rigging.cancel_key();
}

int32_t med_key_capture(med_model* m, const char* name, int32_t replace, med_change* change) {
    return edit_rig(m, change, MED_KEYS, [&](med_change& c) {
        const int32_t made = m->rigging.capture_key(m->parts, name != nullptr ? name : "", replace != 0);
        m->bake(c);
        return made;
    });
}

cr_morphs* med_key_targets(med_model* m) {
    return guarded([&]() -> cr_morphs* {
        need(m != nullptr, "no model");
        const std::vector<Key>& keys = m->rigging.data.keys();
        if (keys.empty()) return nullptr;
        // By the vertices the parts were baked into, then for the corners made of those.
        int32_t baked = 0;
        for (const Part& p : m->parts.all()) baked = std::max(baked, p.range ? p.range->vertex_start + p.range->vertex_count : 0);
        std::vector<const char*> names;
        std::vector<float> limits, moves, normals;
        std::vector<int32_t> offsets{0}, vertices;
        for (const Key& k : keys) {
            names.push_back(k.name.c_str());
            limits.insert(limits.end(), {k.value, k.low, k.high});
            for (const auto& rows : k.parts) {
                const int32_t place = m->parts.find(rows->part);
                if (place < 0) continue;
                const Range range = m->parts.at(place).range.value_or(Range{});
                for (size_t r = 0; r < rows->vertices.size(); ++r) {
                    if (rows->vertices[r] >= range.vertex_count) continue;
                    vertices.push_back(range.vertex_start + rows->vertices[r]);
                    const auto from = static_cast<std::ptrdiff_t>(r * 3);
                    moves.insert(moves.end(), rows->moves.begin() + from, rows->moves.begin() + from + 3);
                    if (rows->has_normals) normals.insert(normals.end(), rows->normals.begin() + from, rows->normals.begin() + from + 3);
                    else normals.insert(normals.end(), 3, 0.0f);
                }
            }
            offsets.push_back(size32(vertices.size()));
        }
        vertices.push_back(0);  // never null, also without any
        moves.push_back(0);
        const bool any_normal = std::ranges::any_of(normals, [](float f) { return f != 0.0f; });
        struct Destroy {
            void operator()(cr_morphs* x) const { cr_morphs_destroy(x); }
        };
        const std::unique_ptr<cr_morphs, Destroy> of_baked(cr_morphs_create(baked, size32(names.size()), names.data(), limits.data(), offsets.data(),
                                                                            vertices.data(), moves.data(), any_normal ? normals.data() : nullptr));
        if (of_baked == nullptr) throw Refused(MED_ERR_ARG, cr_last_error());
        const int32_t corners = med_corner_sources(m);
        std::vector<int32_t> sources = m->results;
        for (int32_t& s : sources) s = s < baked ? s : -1;
        sources.push_back(-1);
        cr_morphs* const out = cr_morphs_remap(of_baked.get(), std::max(0, corners), sources.data());
        if (out == nullptr) throw Refused(MED_ERR_ARG, cr_last_error());
        return out;
    });
}

// ---- Vertex groups -----------------------------------------------------------------------------------------------------------------

int32_t med_group_count(const med_model* m) { return m != nullptr ? size32(m->rigging.data.groups().size()) : 0; }

int32_t med_group_at(const med_model* m, int32_t group, med_group* out) {
    return look(m, [&] {
        need(out != nullptr, "no vertex group");
        const Group& g = m->rigging.data.group(group);
        *out = {g.name.c_str(), g.rows(), size32(g.parts.size())};
        return MED_OK;
    });
}

int32_t med_group_find(const med_model* m, const char* name) {
    return look(m, [&] { return name != nullptr ? m->rigging.data.find_group(name) : MED_NONE; });
}

int32_t med_group_members(const med_model* m, int32_t group, int32_t n, med_members* out) {
    return look(m, [&] {
        need(out != nullptr, "no rows");
        const Members& r = rows_of(m->rigging.data.group(group), n);
        *out = {r.part.c_str(), r.vertices.data(), r.weights.data(), size32(r.vertices.size())};
        return MED_OK;
    });
}

int32_t med_group_add(med_model* m, const char* name, med_change* change) {
    return edit_rig(m, change, MED_KEYS, [&](med_change&) { return m->rigging.data.add_group(name != nullptr ? name : ""); });
}

int32_t med_group_assign(med_model* m, int32_t group, int32_t part, const int32_t* vertices, const float* weights, float weight, int32_t count,
                         med_change* change) {
    return edit_rig(m, change, MED_KEYS, [&](med_change&) {
        const Part& p = m->parts.at(part);
        const auto rows = given(vertices, count);
        for (int32_t v : rows) {
            if (v >= p.geometry->vertex_count()) throw Refused(MED_ERR_RANGE, "no vertex " + std::to_string(v));
        }
        m->rigging.data.assign(group, p.id, rows, weights, weight);
        return count;
    });
}

int32_t med_group_unassign(med_model* m, int32_t group, int32_t part, const int32_t* vertices, int32_t count, med_change* change) {
    return edit_rig(m, change, MED_KEYS, [&](med_change&) {
        std::optional<std::span<const int32_t>> rows;
        if (vertices != nullptr) rows = given(vertices, count);
        return m->rigging.data.unassign(group, m->parts.at(part).id, rows);
    });
}

int32_t med_group_rename(med_model* m, int32_t group, const char* name, med_change* change) {
    return edit_rig(m, change, MED_KEYS, [&](med_change&) {
        m->rigging.data.rename_group(group, name != nullptr ? name : "");
        return MED_OK;
    });
}

int32_t med_group_move(med_model* m, int32_t group, int32_t to, med_change* change) {
    return edit_rig(m, change, MED_KEYS, [&](med_change&) {
        m->rigging.data.move_group(group, to);
        return MED_OK;
    });
}

int32_t med_group_remove(med_model* m, int32_t group, med_change* change) {
    return edit_rig(m, change, MED_KEYS, [&](med_change&) {
        m->rigging.data.remove_group(group);
        return MED_OK;
    });
}

int32_t med_part_vertices(med_model* m, const int32_t* vertices, int32_t count) {
    return edit_model(m, nullptr, [&](med_change&) {
        std::vector<std::pair<int32_t, int32_t>> pairs;
        for (int32_t v : given(vertices, count)) {
            for (int32_t s : m->sources().of(v)) {
                for (int32_t p = 0; p < m->parts.count(); ++p) {
                    const auto& range = m->parts.at(p).range;
                    if (!range || !range->has_vertex(s)) continue;
                    pairs.emplace_back(p, s - range->vertex_start);
                    break;
                }
            }
        }
        std::ranges::sort(pairs);
        pairs.erase(std::ranges::unique(pairs).begin(), pairs.end());
        m->results.clear();
        for (const auto& [part, own] : pairs) m->results.insert(m->results.end(), {part, own});
        return size32(pairs.size());
    });
}

int32_t med_group_vertices(med_model* m, int32_t group) {
    return edit_model(m, nullptr, [&](med_change&) {
        std::vector<bool> member;
        for (const auto& rows : m->rigging.data.group(group).parts) {
            const int32_t place = m->parts.find(rows->part);
            if (place < 0 || !m->parts.at(place).range) continue;
            const Range& range = *m->parts.at(place).range;
            member.resize(std::max(member.size(), static_cast<size_t>(range.vertex_start + range.vertex_count)));
            for (size_t r = 0; r < rows->vertices.size(); ++r) {
                if (rows->weights[r] > 0.0f && rows->vertices[r] < range.vertex_count) member[static_cast<size_t>(range.vertex_start + rows->vertices[r])] = true;
            }
        }
        m->results.clear();
        // Only those a face uses can be chosen.
        const auto corners = view<int32_t>(m->derived(), CO_MESH_A_VERTEX_CORNER_OFFSETS);
        for (int32_t v = 0; v + 1 < size32(corners.size()); ++v) {
            if (corners[static_cast<size_t>(v)] == corners[static_cast<size_t>(v) + 1]) continue;
            if (std::ranges::any_of(m->sources().of(v), [&](int32_t s) { return static_cast<size_t>(s) < member.size() && member[static_cast<size_t>(s)]; })) {
                m->results.push_back(v);
            }
        }
        return size32(m->results.size());
    });
}

co_mask_plan* med_group_mask(med_model* m, const int32_t* indices, int32_t index_count, const int32_t* keys) {
    return guarded([&]() -> co_mask_plan* {
        need(m != nullptr, "no model");
        given(indices, index_count);
        const std::vector<Group>& groups = m->rigging.data.groups();
        if (groups.empty() || index_count == 0) return nullptr;
        const int32_t corners = med_corner_sources(m);
        std::unordered_multimap<int32_t, int32_t> corners_of;  // by baked vertex
        for (int32_t c = 0; c < corners; ++c) corners_of.emplace(m->results[static_cast<size_t>(c)], c);
        std::vector<const char*> names;
        std::vector<int32_t> offsets{0}, vertices;
        std::vector<float> weights;
        for (const Group& g : groups) {
            names.push_back(g.name.c_str());
            for (const auto& rows : g.parts) {
                const int32_t place = m->parts.find(rows->part);
                if (place < 0 || !m->parts.at(place).range) continue;
                const Range& range = *m->parts.at(place).range;
                for (size_t r = 0; r < rows->vertices.size(); ++r) {
                    if (rows->vertices[r] >= range.vertex_count) continue;
                    const auto [first, last] = corners_of.equal_range(range.vertex_start + rows->vertices[r]);
                    for (auto c = first; c != last; ++c) {
                        vertices.push_back(c->second);
                        weights.push_back(rows->weights[r]);
                    }
                }
            }
            offsets.push_back(size32(vertices.size()));
        }
        vertices.push_back(0);
        weights.push_back(0);
        co_mask_plan* const plan = co_mask_plan_create(indices, index_count, corners, keys, size32(names.size()), names.data(), offsets.data(), vertices.data(),
                                                       weights.data());
        if (plan == nullptr) throw Refused(MED_ERR_ARG, co_last_error());
        return plan;
    });
}

// ---- Files --------------------------------------------------------------------------------------------------------------------------

int32_t med_rig_load_bones(med_model* m, const co_doc* doc, med_change* change) {
    return edit_rig(m, change, MED_BONES, [&](med_change& c) {
        need(doc != nullptr, "no document");
        load_bones(*m, doc);
        m->bones_changed(c);
        return MED_OK;
    });
}

int32_t med_rig_load(med_model* m, const co_doc* doc, med_change* change) {
    return edit_rig(m, change, MED_BONES | MED_WEIGHTS | MED_KEYS, [&](med_change& c) {
        need(doc != nullptr, "no document");
        load_rig(*m, doc);
        m->rigging.adopt(m->parts);
        m->bones_changed(c);
        return MED_OK;
    });
}

int32_t med_rig_save(med_model* m, co_doc* doc) {
    return edit_model(m, nullptr, [&](med_change&) {
        need(doc != nullptr, "no document");
        save_rig(*m, doc);
        return MED_OK;
    });
}

}  // extern "C"
