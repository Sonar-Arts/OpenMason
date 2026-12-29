#include "vertex_data.hpp"

#include "mason/model_rig.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <unordered_map>

namespace mason::edit {

using cenda::model::jfloat_equals;

namespace {

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
bool same_word(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) { return lower(x) == lower(y); });
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && static_cast<unsigned char>(s.front()) <= ' ') s.remove_prefix(1);
    while (!s.empty() && static_cast<unsigned char>(s.back()) <= ' ') s.remove_suffix(1);
    return s;
}

// Channels and drivers write a key with this in front.
std::string_view without_prefix(std::string_view s) {
    constexpr std::string_view prefix = "morph:";
    return s.size() >= prefix.size() && same_word(s.substr(0, prefix.size()), prefix) ? s.substr(prefix.size()) : s;
}

[[noreturn]] void refuse(const std::string& why) { throw Refused(MED_ERR_ARG, why); }

// As text for a user: always with a point.
std::string number(float v) {
    char buffer[32];
    const auto end = std::to_chars(buffer, buffer + sizeof buffer, v).ptr;
    std::string s(buffer, end);
    return s.find_first_of(".en") == std::string::npos ? s + ".0" : s;
}

std::string key_name(std::string_view name) {
    const std::string_view n = trimmed(without_prefix(trimmed(name)));
    if (n.empty()) refuse("a shape key needs a name");
    if (same_word(n, "basis")) refuse("'Basis' is the mesh itself, not a shape key");
    return std::string(n);
}

std::string group_name(std::string_view name) {
    const std::string_view n = trimmed(name);
    if (n.empty()) refuse("a vertex group needs a name");
    return std::string(n);
}

void check_limits(float value, float low, float high) {
    if (!std::isfinite(value) || !std::isfinite(low) || !std::isfinite(high)) refuse("default, min and max must be finite");
    if (low > high) refuse("min " + number(low) + " is above max " + number(high));
    if (low < -MED_KEY_LIMIT || high > MED_KEY_LIMIT) refuse("the range is limited to -" + number(MED_KEY_LIMIT) + " .. " + number(MED_KEY_LIMIT));
}

bool same_floats(const std::vector<float>& a, const std::vector<float>& b) { return std::ranges::equal(a, b, jfloat_equals); }

template <typename T>
bool same_parts(const std::vector<Shared<T>>& a, const std::vector<Shared<T>>& b) {
    return std::ranges::equal(a, b, [](const Shared<T>& x, const Shared<T>& y) { return x.is(y) || *x == *y; });
}

template <typename T>
int32_t find_named(const std::vector<T>& list, std::string_view name) {
    auto found = std::ranges::find(list, name, &T::name);
    if (found == list.end()) found = std::ranges::find_if(list, [&](const T& x) { return same_word(x.name, name); });
    return found != list.end() ? static_cast<int32_t>(found - list.begin()) : -1;
}

template <typename T>
void move_to(std::vector<T>& list, int32_t from, int32_t to) {
    T moved = std::move(list[static_cast<size_t>(from)]);
    list.erase(list.begin() + from);
    list.insert(list.begin() + std::clamp(to, 0, size32(list.size())), std::move(moved));
}

void push3(std::vector<float>& out, const std::vector<float>& from, size_t row) {
    out.insert(out.end(), from.begin() + static_cast<std::ptrdiff_t>(row * 3), from.begin() + static_cast<std::ptrdiff_t>(row * 3 + 3));
}

// Without the rows that move nothing.
Moves sparse(Moves m) {
    for (float f : m.moves) {
        if (!std::isfinite(f)) refuse("deltas must be finite");
    }
    const auto still = [&](const std::vector<float>& v, size_t r) { return v[r * 3] == 0.0f && v[r * 3 + 1] == 0.0f && v[r * 3 + 2] == 0.0f; };
    Moves out{m.part, {}, {}, {}, m.has_normals};
    for (size_t r = 0; r < m.vertices.size(); ++r) {
        if (m.vertices[r] < 0) refuse("negative vertex " + std::to_string(m.vertices[r]));
        if (still(m.moves, r) && (!m.has_normals || still(m.normals, r))) continue;
        out.vertices.push_back(m.vertices[r]);
        push3(out.moves, m.moves, r);
        if (m.has_normals) push3(out.normals, m.normals, r);
    }
    return out.vertices.size() == m.vertices.size() ? std::move(m) : out;
}

// Rows of `b` instead of those of `a` for the same vertices.
Moves merged(const Moves& a, const Moves& b) {
    const bool normals = a.has_normals || b.has_normals;
    std::map<int32_t, std::pair<const Moves*, size_t>> rows;
    for (const Moves* m : {&a, &b}) {
        for (size_t r = 0; r < m->vertices.size(); ++r) rows[m->vertices[r]] = {m, r};
    }
    Moves out{a.part, {}, {}, {}, normals};
    for (const auto& [vertex, row] : rows) {
        out.vertices.push_back(vertex);
        push3(out.moves, row.first->moves, row.second);
        if (!normals) continue;
        if (row.first->has_normals) push3(out.normals, row.first->normals, row.second);
        else out.normals.insert(out.normals.end(), 3, 0.0f);
    }
    return out;
}

std::map<int32_t, float> members_of(const Group& g, const std::string& part) {
    std::map<int32_t, float> out;
    for (const auto& p : g.parts) {
        if (p->part != part) continue;
        for (size_t r = 0; r < p->vertices.size(); ++r) out[p->vertices[r]] = p->weights[r];
    }
    return out;
}

// A part keeps its place among those of the group.
void put_members(Group& g, const std::string& part, const std::map<int32_t, float>& rows) {
    Members m{part, {}, {}};
    for (const auto& [vertex, weight] : rows) {
        m.vertices.push_back(vertex);
        m.weights.push_back(weight);
    }
    std::vector<Shared<Members>> parts;
    bool placed = false;
    for (auto& p : g.parts) {
        if (p->part != part) {
            parts.push_back(std::move(p));
        } else if (!std::exchange(placed, true) && !rows.empty()) {
            parts.emplace_back(m);
        }
    }
    if (!placed && !rows.empty()) parts.emplace_back(std::move(m));
    g.parts = std::move(parts);
}

template <typename T>
int32_t count_rows(const T& named) {
    size_t n = 0;
    for (const auto& p : named.parts) n += p->vertices.size();
    return size32(n);
}

}  // namespace

bool Moves::operator==(const Moves& o) const {
    return part == o.part && vertices == o.vertices && same_floats(moves, o.moves) && same_floats(normals, o.normals) && has_normals == o.has_normals;
}
bool Key::operator==(const Key& o) const {
    return name == o.name && jfloat_equals(value, o.value) && jfloat_equals(low, o.low) && jfloat_equals(high, o.high) && same_parts(parts, o.parts);
}
int32_t Key::rows() const { return count_rows(*this); }
bool Members::operator==(const Members& o) const { return part == o.part && vertices == o.vertices && same_floats(weights, o.weights); }
bool Group::operator==(const Group& o) const { return name == o.name && same_parts(parts, o.parts); }
int32_t Group::rows() const { return count_rows(*this); }

const Key& VertexData::key(int32_t place) const {
    if (place < 0 || place >= size32(keys().size())) throw Refused(MED_ERR_RANGE, "no shape key " + std::to_string(place));
    return keys()[static_cast<size_t>(place)];
}

const Group& VertexData::group(int32_t place) const {
    if (place < 0 || place >= size32(groups().size())) throw Refused(MED_ERR_RANGE, "no vertex group " + std::to_string(place));
    return groups()[static_cast<size_t>(place)];
}

int32_t VertexData::find_key(std::string_view name) const { return find_named(keys(), without_prefix(name)); }
int32_t VertexData::find_group(std::string_view name) const { return find_named(groups(), name); }

std::vector<std::string> VertexData::parts() const {
    std::vector<std::string> out;
    const auto add = [&](const std::string& part) {
        if (std::ranges::find(out, part) == out.end()) out.push_back(part);
    };
    for (const Key& k : keys()) {
        for (const auto& p : k.parts) add(p->part);
    }
    for (const Group& g : groups()) {
        for (const auto& p : g.parts) add(p->part);
    }
    return out;
}

// ---- Keys --------------------------------------------------------------------------------------------------------------------

int32_t VertexData::add_key(std::string_view name, float value, float low, float high, std::vector<Moves> rows, bool replace) {
    Key made{key_name(name), value, low, high, {}};
    check_limits(value, low, high);
    for (Moves& m : rows) {
        Moves kept = sparse(std::move(m));
        if (!kept.vertices.empty()) made.parts.emplace_back(std::move(kept));
    }
    const int32_t there = find_key(made.name);
    if (there >= 0 && !replace) refuse("a shape key named '" + key(there).name + "' exists");
    std::vector<Key>& all = state_.keys.edit();
    if (there >= 0) {
        all[static_cast<size_t>(there)].parts = std::move(made.parts);
        return there;
    }
    all.push_back(std::move(made));
    return size32(all.size()) - 1;
}

void VertexData::set_moves(int32_t place, Moves rows, bool merge) {
    const Key& k = key(place);
    std::vector<Shared<Moves>> parts;
    for (const auto& p : k.parts) {
        if (p->part != rows.part) parts.push_back(p);
        else if (merge) rows = merged(*p, rows);
    }
    rows = sparse(std::move(rows));
    if (!rows.vertices.empty()) parts.emplace_back(std::move(rows));
    state_.keys.edit()[static_cast<size_t>(place)].parts = std::move(parts);
}

void VertexData::rename_key(int32_t place, std::string_view name) {
    key(place);
    std::string to = key_name(name);
    if (const int32_t other = find_key(to); other >= 0 && other != place) refuse("a shape key named '" + to + "' exists");
    state_.keys.edit()[static_cast<size_t>(place)].name = std::move(to);
}

void VertexData::limit_key(int32_t place, float value, float low, float high) {
    key(place);
    check_limits(value, low, high);
    Key& k = state_.keys.edit()[static_cast<size_t>(place)];
    k.value = value;
    k.low = low;
    k.high = high;
}

void VertexData::move_key(int32_t place, int32_t to) {
    key(place);
    move_to(state_.keys.edit(), place, to);
}

void VertexData::remove_key(int32_t place) {
    key(place);
    std::vector<Key>& all = state_.keys.edit();
    all.erase(all.begin() + place);
}

// ---- Groups --------------------------------------------------------------------------------------------------------------------

int32_t VertexData::add_group(std::string_view name) {
    std::string n = group_name(name);
    if (find_group(n) >= 0) refuse("a vertex group named '" + n + "' exists");
    std::vector<Group>& all = state_.groups.edit();
    all.push_back({std::move(n), {}});
    return size32(all.size()) - 1;
}

void VertexData::assign(int32_t place, const std::string& part, std::span<const int32_t> vertices, const float* weights, float weight) {
    std::map<int32_t, float> rows = members_of(group(place), part);
    if (vertices.empty()) return;
    for (size_t i = 0; i < vertices.size(); ++i) {
        if (vertices[i] < 0) refuse("negative vertex " + std::to_string(vertices[i]));
        const float w = weights != nullptr ? weights[i] : weight;
        if (!std::isfinite(w)) refuse("weights must be finite");
        rows[vertices[i]] = w > 0.0f ? std::min(w, 1.0f) : 0.0f;
    }
    put_members(state_.groups.edit()[static_cast<size_t>(place)], part, rows);
}

int32_t VertexData::unassign(int32_t place, const std::string& part, std::optional<std::span<const int32_t>> vertices) {
    std::map<int32_t, float> rows = members_of(group(place), part);
    const size_t before = rows.size();
    if (!vertices) rows.clear();
    else for (int32_t v : *vertices) rows.erase(v);
    if (rows.size() != before) put_members(state_.groups.edit()[static_cast<size_t>(place)], part, rows);
    return size32(before - rows.size());
}

void VertexData::rename_group(int32_t place, std::string_view name) {
    group(place);
    std::string to = group_name(name);
    if (const int32_t other = find_group(to); other >= 0 && other != place) refuse("a vertex group named '" + to + "' exists");
    state_.groups.edit()[static_cast<size_t>(place)].name = std::move(to);
}

void VertexData::move_group(int32_t place, int32_t to) {
    group(place);
    move_to(state_.groups.edit(), place, to);
}

void VertexData::remove_group(int32_t place) {
    group(place);
    std::vector<Group>& all = state_.groups.edit();
    all.erase(all.begin() + place);
}

// ---- In step with the parts --------------------------------------------------------------------------------------------------------

namespace {

template <typename T>
bool concerns(const std::vector<T>& list, const std::string& part) {
    return std::ranges::any_of(list, [&](const T& x) { return std::ranges::any_of(x.parts, [&](const auto& p) { return p->part == part; }); });
}

}  // namespace

void VertexData::renumber(const std::string& part, std::span<const int32_t> old_of_new) {
    if (concerns(keys(), part)) {
        for (Key& k : state_.keys.edit()) {
            for (auto& p : k.parts) {
                if (p->part != part) continue;
                std::unordered_map<int32_t, size_t> row_of;
                for (size_t r = 0; r < p->vertices.size(); ++r) row_of.try_emplace(p->vertices[r], r);
                Moves next{part, {}, {}, {}, p->has_normals};
                for (size_t v = 0; v < old_of_new.size(); ++v) {
                    const auto row = row_of.find(old_of_new[v]);
                    if (row == row_of.end()) continue;
                    next.vertices.push_back(size32(v));
                    push3(next.moves, p->moves, row->second);
                    if (p->has_normals) push3(next.normals, p->normals, row->second);
                }
                p = Shared(std::move(next));
            }
            std::erase_if(k.parts, [](const auto& p) { return p->vertices.empty(); });
        }
    }
    if (concerns(groups(), part)) {
        for (Group& g : state_.groups.edit()) {
            const std::map<int32_t, float> old = members_of(g, part);
            if (old.empty()) continue;
            std::map<int32_t, float> rows;
            for (size_t v = 0; v < old_of_new.size(); ++v) {
                if (const auto row = old.find(old_of_new[v]); row != old.end()) rows[size32(v)] = row->second;
            }
            put_members(g, part, rows);
        }
    }
}

void VertexData::drop(const std::string& part) {
    const auto of_part = [&](const auto& p) { return p->part == part; };
    if (concerns(keys(), part)) {
        for (Key& k : state_.keys.edit()) std::erase_if(k.parts, of_part);
    }
    if (concerns(groups(), part)) {
        for (Group& g : state_.groups.edit()) std::erase_if(g.parts, of_part);
    }
}

void VertexData::load(std::vector<Key> keys, std::vector<Group> groups) { state_ = {Shared(std::move(keys)), Shared(std::move(groups))}; }

bool VertexData::State::same_as(const State& o) const {
    return (keys.is(o.keys) || *keys == *o.keys) && (groups.is(o.groups) || *groups == *o.groups);
}

}  // namespace mason::edit
