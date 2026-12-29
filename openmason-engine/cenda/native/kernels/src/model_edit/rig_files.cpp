// The rig in documents (cenda/model.h): bones, attachments, skin, morphs and vertex groups, by the parts' own vertices.
#include "model.hpp"

#include "cenda/model.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace mason::edit {

namespace {

void need(int32_t result) {
    if (result < 0) throw Refused(MED_ERR_ARG, co_last_error());
}

std::string text(const char* s) { return s != nullptr ? s : ""; }
std::optional<std::string> maybe(const char* s) { return s != nullptr ? std::optional<std::string>(s) : std::nullopt; }
const char* pointer(const std::optional<std::string>& s) { return s ? s->c_str() : nullptr; }

size_t size(int32_t n) { return static_cast<size_t>(std::max(0, n)); }

template <typename T, typename Get>
std::vector<T> records(const co_doc* doc, Get get) {
    const int32_t n = get(doc, nullptr, 0);
    need(n);
    std::vector<T> out(size(n));
    if (n > 0) need(get(doc, out.data(), n));
    return out;
}

// Offsets of a document, made sure of: they start at 0 and never go down.
void check(const std::vector<int32_t>& offsets, size_t limit) {
    if (offsets.front() != 0 || !std::ranges::is_sorted(offsets) || static_cast<size_t>(offsets.back()) > limit) {
        throw Refused(MED_ERR_ARG, "the document's vertex data is inconsistent");
    }
}

void load_weights(Model& m, const co_doc* doc) {
    int32_t joints = 0, parts = 0, rows = 0, influences = 0;
    need(co_doc_skin_counts(doc, &joints, &parts, &rows, &influences));
    std::vector<const char*> joint_ids(size(joints)), part_ids(size(parts));
    std::vector<int32_t> part_rows(size(parts) + 1), vertices(size(rows)), row_influences(size(rows) + 1), numbers(size(influences));
    std::vector<float> weights(size(influences));
    need(co_doc_skin_get(doc, joint_ids.data(), part_ids.data(), part_rows.data(), vertices.data(), row_influences.data(), numbers.data(),
                         weights.data()));
    check(part_rows, vertices.size());
    check(row_influences, numbers.size());
    Weights& w = m.rigging.weights;
    w.reset();
    std::vector<int32_t> joint;
    for (const char* id : joint_ids) joint.push_back(w.joint(text(id)));
    for (int32_t& n : numbers) {
        if (n < 0 || n >= joints) throw Refused(MED_ERR_ARG, "the document's weights name a joint that is not listed");
        n = joint[static_cast<size_t>(n)];
    }
    for (size_t p = 0; p < part_ids.size(); ++p) {
        const int32_t place = m.parts.find(text(part_ids[p]));
        const int32_t count = place >= 0 ? m.parts.at(place).geometry->vertex_count() : 0;
        if (count <= 0) continue;
        cr_skin* const skin = w.edit(text(part_ids[p]), count);
        w.clear(skin);
        for (auto r = static_cast<size_t>(part_rows[p]); r < static_cast<size_t>(part_rows[p + 1]); ++r) {
            if (vertices[r] < 0 || vertices[r] >= count) continue;
            const int32_t first = row_influences[r];
            if (cr_skin_set(skin, vertices[r], numbers.data() + first, weights.data() + first, row_influences[r + 1] - first) != CR_OK) {
                throw Refused(MED_ERR_ARG, cr_last_error());
            }
        }
    }
}

std::vector<Key> read_keys(const co_doc* doc) {
    int32_t keys = 0, parts = 0, rows = 0;
    need(co_doc_morph_counts(doc, &keys, &parts, &rows));
    std::vector<const char*> names(size(keys)), part_ids(size(parts));
    std::vector<float> limits(size(keys) * 3), moves(size(rows) * 3), normals(size(rows) * 3);
    std::vector<int32_t> key_parts(size(keys) + 1), flags(size(parts)), part_rows(size(parts) + 1), vertices(size(rows));
    need(co_doc_morphs_get(doc, names.data(), limits.data(), key_parts.data(), part_ids.data(), flags.data(), part_rows.data(), vertices.data(),
                           moves.data(), normals.data()));
    check(key_parts, part_ids.size());
    check(part_rows, vertices.size());
    std::vector<Key> out;
    for (size_t k = 0; k < names.size(); ++k) {
        Key key{text(names[k]), limits[k * 3], limits[k * 3 + 1], limits[k * 3 + 2], {}};
        for (auto p = static_cast<size_t>(key_parts[k]); p < static_cast<size_t>(key_parts[k + 1]); ++p) {
            const std::ptrdiff_t from = part_rows[p], to = part_rows[p + 1];
            Moves m{text(part_ids[p]), {vertices.begin() + from, vertices.begin() + to}, {moves.begin() + from * 3, moves.begin() + to * 3}, {},
                    (flags[p] & CO_MORPH_PART_NORMALS) != 0};
            if (m.has_normals) m.normals.assign(normals.begin() + from * 3, normals.begin() + to * 3);
            key.parts.emplace_back(std::move(m));
        }
        out.push_back(std::move(key));
    }
    return out;
}

std::vector<Group> read_groups(const co_doc* doc) {
    int32_t groups = 0, parts = 0, rows = 0;
    need(co_doc_vertex_group_counts(doc, &groups, &parts, &rows));
    std::vector<const char*> names(size(groups)), part_ids(size(parts));
    std::vector<int32_t> group_parts(size(groups) + 1), part_rows(size(parts) + 1), vertices(size(rows));
    std::vector<float> weights(size(rows));
    need(co_doc_vertex_groups_get(doc, names.data(), group_parts.data(), part_ids.data(), part_rows.data(), vertices.data(), weights.data()));
    check(group_parts, part_ids.size());
    check(part_rows, vertices.size());
    std::vector<Group> out;
    for (size_t g = 0; g < names.size(); ++g) {
        Group group{text(names[g]), {}};
        for (auto p = static_cast<size_t>(group_parts[g]); p < static_cast<size_t>(group_parts[g + 1]); ++p) {
            const std::ptrdiff_t from = part_rows[p], to = part_rows[p + 1];
            group.parts.emplace_back(
                Members{text(part_ids[p]), {vertices.begin() + from, vertices.begin() + to}, {weights.begin() + from, weights.begin() + to}});
        }
        out.push_back(std::move(group));
    }
    return out;
}

// Joints are listed in the order the rows first name them.
void save_weights(const Model& m, co_doc* doc) {
    std::unordered_set<std::string> live;
    for (const Part& p : m.parts.all()) live.insert(p.id);
    for (const Bone& b : m.rigging.skeleton.all()) live.insert(b.id);
    const std::vector<std::string>& ids = m.rigging.weights.joints();
    std::unordered_map<int32_t, int32_t> listed;
    std::vector<const char*> joint_ids, part_ids;
    std::vector<int32_t> part_rows{0}, vertices, row_influences{0}, numbers;
    std::vector<float> weights;
    for (const Weights::Entry& e : m.rigging.weights.all()) {
        const Weights::Rows rows = Weights::rows(e.skin.get());
        for (size_t r = 0; r < rows.vertices.size(); ++r) {
            for (auto k = static_cast<size_t>(rows.offsets[r]); k < static_cast<size_t>(rows.offsets[r + 1]); ++k) {
                const std::string& id = ids[static_cast<size_t>(rows.joints[k])];
                if (!live.contains(id)) continue;
                const auto [place, fresh] = listed.try_emplace(rows.joints[k], size32(joint_ids.size()));
                if (fresh) joint_ids.push_back(id.c_str());
                numbers.push_back(place->second);
                weights.push_back(rows.weights[k]);
            }
            if (size32(numbers.size()) == row_influences.back()) continue;
            vertices.push_back(rows.vertices[r]);
            row_influences.push_back(size32(numbers.size()));
        }
        if (size32(vertices.size()) == part_rows.back()) continue;
        part_ids.push_back(e.part.c_str());
        part_rows.push_back(size32(vertices.size()));
    }
    if (part_ids.empty()) {
        need(co_doc_skin_set(doc, 0, nullptr, 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr));
        return;
    }
    need(co_doc_skin_set(doc, size32(joint_ids.size()), joint_ids.data(), size32(part_ids.size()), part_ids.data(), part_rows.data(), vertices.data(),
                         row_influences.data(), numbers.data(), weights.data()));
}

void save_keys(const std::vector<Key>& keys, co_doc* doc) {
    std::vector<const char*> names, part_ids;
    std::vector<float> limits, moves, normals;
    std::vector<int32_t> key_parts{0}, flags, part_rows{0}, vertices;
    for (const Key& k : keys) {
        names.push_back(k.name.c_str());
        limits.insert(limits.end(), {k.value, k.low, k.high});
        for (const auto& p : k.parts) {
            part_ids.push_back(p->part.c_str());
            flags.push_back(p->has_normals ? CO_MORPH_PART_NORMALS : 0);
            vertices.insert(vertices.end(), p->vertices.begin(), p->vertices.end());
            moves.insert(moves.end(), p->moves.begin(), p->moves.end());
            if (p->has_normals) normals.insert(normals.end(), p->normals.begin(), p->normals.end());
            normals.resize(moves.size(), 0.0f);
            part_rows.push_back(size32(vertices.size()));
        }
        key_parts.push_back(size32(part_ids.size()));
    }
    normals.push_back(0);  // never null, also without any
    need(co_doc_morphs_set(doc, size32(names.size()), names.data(), limits.data(), key_parts.data(), part_ids.data(), flags.data(), part_rows.data(),
                           vertices.data(), moves.data(), normals.data()));
}

void save_groups(const std::vector<Group>& groups, co_doc* doc) {
    std::vector<const char*> names, part_ids;
    std::vector<int32_t> group_parts{0}, part_rows{0}, vertices;
    std::vector<float> weights;
    for (const Group& g : groups) {
        names.push_back(g.name.c_str());
        for (const auto& p : g.parts) {
            part_ids.push_back(p->part.c_str());
            vertices.insert(vertices.end(), p->vertices.begin(), p->vertices.end());
            weights.insert(weights.end(), p->weights.begin(), p->weights.end());
            part_rows.push_back(size32(vertices.size()));
        }
        group_parts.push_back(size32(part_ids.size()));
    }
    need(co_doc_vertex_groups_set(doc, size32(names.size()), names.data(), group_parts.data(), part_ids.data(), part_rows.data(), vertices.data(),
                                  weights.data()));
}

}  // namespace

void load_bones(Model& m, const co_doc* doc) {
    std::vector<Bone> bones;
    for (const co_bone& b : records<co_bone>(doc, co_doc_bones_get)) {
        bones.push_back({text(b.id), text(b.name != nullptr ? b.name : b.id), maybe(b.parent_bone_id), at(b.origin, 0), at(b.pos, 0), at(b.rot, 0),
                         at(b.endpoint, 0)});
    }
    m.rigging.skeleton.replace(std::move(bones));
}

void load_rig(Model& m, const co_doc* doc) {
    load_bones(m, doc);
    std::vector<Socket> sockets;
    for (const co_attachment& a : records<co_attachment>(doc, co_doc_attachments_get)) {
        sockets.push_back({text(a.id), text(a.name), maybe(a.parent_part_id), maybe(a.parent_part_name), at(a.pos, 0), at(a.rot, 0), at(a.scale, 0)});
    }
    m.rigging.load_sockets(std::move(sockets));
    load_weights(m, doc);
    m.rigging.data.load(read_keys(doc), read_groups(doc));
}

void save_rig(Model& m, co_doc* doc) {
    std::vector<co_bone> bones;
    for (const Bone& b : m.rigging.skeleton.all()) {
        co_bone& out = bones.emplace_back(co_bone{b.id.c_str(), b.name.c_str(), pointer(b.parent), {}, {}, {}, {}});
        put(out.origin, 0, b.origin);
        put(out.pos, 0, b.position);
        put(out.rot, 0, b.rotation);
        put(out.endpoint, 0, b.endpoint);
    }
    need(co_doc_bones_set(doc, bones.data(), size32(bones.size())));
    std::vector<co_attachment> sockets;
    for (const Socket& s : m.rigging.sockets()) {
        co_attachment& out = sockets.emplace_back(co_attachment{s.id.c_str(), s.name.c_str(), pointer(s.part), pointer(s.part_name), {}, {}, {}, 0});
        put(out.pos, 0, s.position);
        put(out.rot, 0, s.rotation);
        put(out.scale, 0, s.scale);
    }
    need(co_doc_attachments_set(doc, sockets.data(), size32(sockets.size())));
    save_weights(m, doc);
    save_keys(m.rigging.data.keys(), doc);
    save_groups(m.rigging.data.groups(), doc);
}

}  // namespace mason::edit
