#include "model/mesh_rig.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>

namespace mason::editor {

namespace {

using Edit = MeshDocument::Edit;

const char* or_null(const std::string& s) { return s.empty() ? nullptr : s.c_str(); }
std::int32_t size32(std::size_t n) { return static_cast<std::int32_t>(n); }

int needed(int place, std::string_view what, const std::string& name) {
    if (place < 0) throw std::runtime_error(std::format("no {} named '{}'", what, name));
    return place;
}
int bone_at(const MeshDocument& d, const std::string& id) { return needed(d.state()->bone(id), "bone", id); }
int part_at(const MeshDocument& d, const std::string& id) { return needed(d.state()->part(id), "part", id); }
int socket_at(const MeshDocument& d, const std::string& id) { return needed(d.state()->socket(id), "socket", id); }
int key_at(const MeshDocument& d, const std::string& name) { return needed(d.state()->key(name), "shape key", name); }
int group_at(const MeshDocument& d, const std::string& name) { return needed(d.state()->group(name), "vertex group", name); }

// One step around one call. Returns what that returned.
template <typename F>
std::int32_t step(MeshDocument& d, const std::string& label, F&& call, const std::string& merge_key = {}) {
    std::int32_t result = MED_NONE;
    d.edit(label, [&](Edit& e) { result = e.check(call(e)); }, merge_key);
    return result;
}

}  // namespace

// ---- Bones -----------------------------------------------------------------------------------------------------------------------

void put_bone(Edit& e, const MeshState::Bone& bone) {
    co_bone b{bone.id.c_str(), bone.name.c_str(), or_null(bone.parent), {}, {}, {}, {}};
    float* const to[] = {b.origin, b.pos, b.rot, b.endpoint};
    for (std::size_t k = 0; k < 12; ++k) to[k / 3][k % 3] = bone.placed[k];
    e.check(med_bone_put(e.model(), &b, e.change()));
}

std::string add_bone(MeshDocument& d, std::string name, const std::string& parent) {
    if (name.empty()) name = "bone_" + std::to_string(d.state()->bones.size() + 1);
    std::string id;
    d.edit("Add Bone", [&](Edit& e) {
        id = e.new_id();
        put_bone(e, {id, name, parent, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0}});
    });
    return id;
}

void change_bone(MeshDocument& d, const MeshState::Bone& to, const std::string& label, const std::string& merge_key) {
    d.edit(label, [&](Edit& e) { put_bone(e, to); }, merge_key);
}

bool attach_bone(MeshDocument& d, const std::string& bone, const std::string& parent) {
    const int place = bone_at(d, bone);
    if (d.state()->bones[static_cast<std::size_t>(place)].parent == parent) return true;
    return step(d, "Reparent Bone", [&](Edit& e) { return med_bone_attach(e.model(), place, or_null(parent), e.change()); }) != MED_NONE;
}

void bind_part(MeshDocument& d, const std::string& bone, const std::string& part) {
    const int from = bone_at(d, bone), what = part_at(d, part);
    step(d, "Bind Part to Bone", [&](Edit& e) { return med_bone_bind(e.model(), from, what, e.change()); });
}

void remove_bone(MeshDocument& d, const std::string& bone) {
    const int place = bone_at(d, bone);
    step(d, "Delete Bone", [&](Edit& e) { return med_bone_remove(e.model(), place, e.change()); });
}

Mat4 bone_frame(const MeshDocument& d, std::int32_t bone, bool tail) {
    Mat4 m = identity();
    if (med_bone_frame(d.model(), bone, tail ? 1 : 0, m.data()) != MED_OK) throw std::runtime_error(med_last_error());
    return m;
}

// ---- Sockets --------------------------------------------------------------------------------------------------------------------

void put_socket(Edit& e, const MeshState::Socket& socket) {
    co_attachment a{socket.id.c_str(), socket.name.c_str(), or_null(socket.part), or_null(socket.part_name), {}, {}, {}, 0};
    float* const to[] = {a.pos, a.rot, a.scale};
    for (std::size_t k = 0; k < 9; ++k) to[k / 3][k % 3] = socket.placed[k];
    e.check(med_socket_put(e.model(), &a, e.change()));
}

std::string add_socket(MeshDocument& d, const std::string& part) {
    const auto s = d.state();
    MeshState::Socket socket;
    socket.name = "socket_" + std::to_string(s->sockets.size() + 1);
    if (const int place = s->part(part); !part.empty() && place >= 0) {
        socket.part = part;
        socket.part_name = s->parts[static_cast<std::size_t>(place)].name;
        float world[16];
        if (med_part_world(d.model(), place, world) >= 0) std::copy_n(world + 12, 3, socket.placed.begin());
    }
    d.edit("Add Socket", [&](Edit& e) {
        socket.id = e.new_id();
        put_socket(e, socket);
    });
    return socket.id;
}

std::string add_socket_on(MeshDocument& d, std::int32_t face) {
    std::string id;
    d.edit("Add Socket", [&](Edit& e) {
        id = e.new_id();
        e.check(med_socket_on_face(e.model(), face, id.c_str(), e.change()));
    });
    return id;
}

void change_socket(MeshDocument& d, const MeshState::Socket& to, const std::string& label, const std::string& merge_key) {
    d.edit(label, [&](Edit& e) { put_socket(e, to); }, merge_key);
}

void remove_socket(MeshDocument& d, const std::string& socket) {
    const int place = socket_at(d, socket);
    step(d, "Delete Socket", [&](Edit& e) { return med_socket_remove(e.model(), place, e.change()); });
}

// ---- Weights ----------------------------------------------------------------------------------------------------------------------

int bind_weights(MeshDocument& d, const Places& parts, const Places& bones, float falloff, float min_weight, int max_joints) {
    return step(d, "Auto Weights", [&](Edit& e) {
        return med_weights_bind(e.model(), parts.data(), size32(parts.size()), bones.empty() ? nullptr : bones.data(), size32(bones.size()), falloff,
                                min_weight, max_joints, e.change());
    });
}
int normalize_weights(MeshDocument& d, const Places& parts) {
    return step(d, "Normalize Weights", [&](Edit& e) { return med_weights_normalize(e.model(), parts.data(), size32(parts.size()), e.change()); });
}
int clear_weights(MeshDocument& d, const Places& parts) {
    return step(d, "Clear Weights", [&](Edit& e) { return med_weights_clear(e.model(), parts.data(), size32(parts.size()), e.change()); });
}
int prune_weights(MeshDocument& d, const Places& parts, float below) {
    return step(d, "Prune Weights", [&](Edit& e) { return med_weights_prune(e.model(), parts.data(), size32(parts.size()), below, e.change()); });
}
int mirror_weights(MeshDocument& d, const Places& parts, int axis, int from_sign, float tolerance) {
    return step(d, "Mirror Weights", [&](Edit& e) {
        return med_weights_mirror(e.model(), parts.data(), size32(parts.size()), axis, from_sign, tolerance, e.change());
    });
}

// ---- Shape keys -------------------------------------------------------------------------------------------------------------------

std::string capture_key(MeshDocument& d, const std::string& name) {
    std::string free = name;
    for (int i = 1; med_key_find(d.model(), free.c_str()) >= 0; ++i) free = std::format("{}.{:03}", name, i);
    const int place = step(d, "Capture Shape Key", [&](Edit& e) { return med_key_capture(e.model(), free.c_str(), 0, e.change()); });
    return d.state()->keys.at(static_cast<std::size_t>(place)).name;
}

void rename_key(MeshDocument& d, const std::string& key, const std::string& name) {
    const int place = key_at(d, key);
    step(d, "Rename Shape Key", [&](Edit& e) { return med_key_rename(e.model(), place, name.c_str(), e.change()); });
}

void set_key_value(MeshDocument& d, const std::string& key, float value) {
    const int place = key_at(d, key);
    const MeshState::Key k = d.state()->keys[static_cast<std::size_t>(place)];
    step(d, "Shape Key Default", [&](Edit& e) { return med_key_limit(e.model(), place, value, k.low, k.high, e.change()); });
}

void set_key_range(MeshDocument& d, const std::string& key, float low, float high) {
    const int place = key_at(d, key);
    const float value = std::max(low, std::min(high, d.state()->keys[static_cast<std::size_t>(place)].value));
    step(d, "Shape Key Range", [&](Edit& e) { return med_key_limit(e.model(), place, value, low, high, e.change()); });
}

void move_key(MeshDocument& d, const std::string& key, int by) {
    const int place = key_at(d, key);
    step(d, "Move Shape Key", [&](Edit& e) { return med_key_move(e.model(), place, place + by, e.change()); });
}

void remove_key(MeshDocument& d, const std::string& key) {
    const int place = key_at(d, key);
    step(d, "Remove Shape Key", [&](Edit& e) { return med_key_remove(e.model(), place, e.change()); });
}

// ---- Vertex groups ------------------------------------------------------------------------------------------------------------------

namespace {

// The vertices as the parts have them: f(part, its vertices).
template <typename F>
void each_part(const MeshDocument& d, const std::vector<std::int32_t>& vertices, F&& f) {
    const std::int32_t pairs = med_part_vertices(d.model(), vertices.data(), size32(vertices.size()));
    const std::int32_t* found = nullptr;
    if (pairs < 0 || med_results(d.model(), &found) < pairs * 2) throw std::runtime_error(med_last_error());
    std::map<std::int32_t, std::vector<std::int32_t>> by_part;
    for (std::int32_t i = 0; i < pairs; ++i) by_part[found[i * 2]].push_back(found[i * 2 + 1]);
    for (const auto& [part, own] : by_part) f(part, own);
}

int assign(MeshDocument& d, Edit& e, std::int32_t group, const std::vector<std::int32_t>& vertices, float weight) {
    int written = 0;
    each_part(d, vertices, [&](std::int32_t part, const std::vector<std::int32_t>& own) {
        written += e.check(med_group_assign(e.model(), group, part, own.data(), nullptr, weight, size32(own.size()), e.change()));
    });
    return written;
}

}  // namespace

void new_group(MeshDocument& d, const std::string& name, const std::vector<std::int32_t>& vertices, float weight) {
    d.edit("New Vertex Group", [&](Edit& e) {
        const std::int32_t group = e.check(med_group_add(e.model(), name.c_str(), e.change()));
        assign(d, e, group, vertices, weight);
    });
}

int assign_group(MeshDocument& d, const std::string& group, const std::vector<std::int32_t>& vertices, float weight) {
    const int place = group_at(d, group);
    int written = 0;
    d.edit("Assign Vertex Group", [&](Edit& e) { written = assign(d, e, place, vertices, weight); });
    return written;
}

int unassign_group(MeshDocument& d, const std::string& group, const std::vector<std::int32_t>& vertices) {
    const int place = group_at(d, group);
    int gone = 0;
    d.edit("Remove From Vertex Group", [&](Edit& e) {
        each_part(d, vertices, [&](std::int32_t part, const std::vector<std::int32_t>& own) {
            gone += e.check(med_group_unassign(e.model(), place, part, own.data(), size32(own.size()), e.change()));
        });
    });
    return gone;
}

std::vector<std::int32_t> group_vertices(const MeshDocument& d, const std::string& group) {
    const std::int32_t n = med_group_vertices(d.model(), group_at(d, group));
    const std::int32_t* found = nullptr;
    if (n < 0 || med_results(d.model(), &found) < n) throw std::runtime_error(med_last_error());
    return {found, found + n};
}

void rename_group(MeshDocument& d, const std::string& group, const std::string& name) {
    const int place = group_at(d, group);
    step(d, "Rename Vertex Group", [&](Edit& e) { return med_group_rename(e.model(), place, name.c_str(), e.change()); });
}

void move_group(MeshDocument& d, const std::string& group, int by) {
    const int place = group_at(d, group);
    step(d, "Move Vertex Group", [&](Edit& e) { return med_group_move(e.model(), place, place + by, e.change()); });
}

void remove_group(MeshDocument& d, const std::string& group) {
    const int place = group_at(d, group);
    step(d, "Delete Vertex Group", [&](Edit& e) { return med_group_remove(e.model(), place, e.change()); });
}

// ---- What the picture shows ----------------------------------------------------------------------------------------------------------

float ShapePreview::value(const MeshState::Key& key) const {
    const auto set = values_.find(key.name);
    return set != values_.end() ? set->second : key.value;
}

void ShapePreview::hide(const std::string& group, bool on) {
    if (on) hidden_.insert(group);
    else hidden_.erase(group);
}

std::vector<float> ShapePreview::values(const MeshState& s) const {
    std::vector<float> out;
    for (const MeshState::Key& k : s.keys) out.push_back(value(k));
    return out;
}

void ShapePreview::renamed(const std::string& from, const std::string& to) {
    if (auto value = values_.extract(from)) {
        value.key() = to;
        values_.insert(std::move(value));
    }
    if (hidden_.erase(from) > 0) hidden_.insert(to);
}

void ShapePreview::keep(const MeshState& s) {
    std::erase_if(values_, [&](const auto& v) { return s.key(v.first) < 0; });
    std::erase_if(hidden_, [&](const std::string& g) { return s.group(g) < 0; });
}

// ---- The brush --------------------------------------------------------------------------------------------------------------------------

void WeightBrush::toggle(MeshDocument& d) {
    release(d);
    on_ = !on_;
    at.reset();
}

void WeightBrush::dab(MeshDocument& d) {
    Places parts;
    const auto s = d.state();
    for (std::size_t i = 0; i < s->parts.size(); ++i) {
        if (s->parts[i].vertices > 0) parts.push_back(size32(i));
    }
    last_ = at;
    d.go_on([&](Edit& e) {
        e.check(med_weights_paint(e.model(), parts.data(), size32(parts.size()), at->data(), std::max(0.001f, radius), joint.c_str(), mode,
                                  std::clamp(strength, 0.f, 1.f), e.change()));
    });
}

void WeightBrush::press(MeshDocument& d) {
    if (!at || joint.empty() || painting_) return;
    d.begin("Paint Weights");
    painting_ = true;
    dab(d);
}

void WeightBrush::move(MeshDocument& d) {
    constexpr float apart = 0.25f;  // dabs, in radii
    if (!painting_ || !at) return;
    const float moved = last_ ? std::hypot((*at)[0] - (*last_)[0], (*at)[1] - (*last_)[1], (*at)[2] - (*last_)[2]) : radius;
    if (moved >= radius * apart) dab(d);
}

void WeightBrush::release(MeshDocument& d) {
    if (!std::exchange(painting_, false)) return;
    last_.reset();
    d.end();
}

}  // namespace mason::editor
