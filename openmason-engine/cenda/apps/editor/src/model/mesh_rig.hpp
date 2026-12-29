// What the Rigging panel does to a model, without a window: bones, sockets, weights, shape keys and vertex groups. The rules are the engine's
// (mason/model_rig.h). Each function that changes the model is one step to undo; what is refused throws std::runtime_error and changes nothing.
#pragma once

#include "model/mesh_document.hpp"
#include "view/camera.hpp"

#include <map>
#include <set>

namespace mason::editor {

using Places = std::vector<std::int32_t>;  // of parts or bones in the model's lists

// ---- Bones
// One block long. name "" = by its number; parent: a bone or a part, "" = none. Returns its id.
std::string add_bone(MeshDocument& d, std::string name, const std::string& parent = {});
// The bone with this id becomes this one. Steps in a row with the same merge_key are one.
void change_bone(MeshDocument& d, const MeshState::Bone& to, const std::string& label, const std::string& merge_key = {});
void put_bone(MeshDocument::Edit& e, const MeshState::Bone& bone);  // the same inside a step
bool attach_bone(MeshDocument& d, const std::string& bone, const std::string& parent);  // parent "" = none. False: it would hang from itself
// The part hangs from the bone, whose tail goes to where the part is.
void bind_part(MeshDocument& d, const std::string& bone, const std::string& part);
void remove_bone(MeshDocument& d, const std::string& bone);
Mat4 bone_frame(const MeshDocument& d, std::int32_t bone, bool tail);

// ---- Sockets
std::string add_socket(MeshDocument& d, const std::string& part);  // where the part is; "" = in the middle of the model. Returns its id
std::string add_socket_on(MeshDocument& d, std::int32_t face);
void change_socket(MeshDocument& d, const MeshState::Socket& to, const std::string& label, const std::string& merge_key = {});
void put_socket(MeshDocument::Edit& e, const MeshState::Socket& socket);
void remove_socket(MeshDocument& d, const std::string& socket);

// ---- Weights. They return how many vertices, for prune how many weights, were written or taken away.
int bind_weights(MeshDocument& d, const Places& parts, const Places& bones, float falloff, float min_weight, int max_joints);  // falloff 0: rigid
int normalize_weights(MeshDocument& d, const Places& parts);
int clear_weights(MeshDocument& d, const Places& parts);
int prune_weights(MeshDocument& d, const Places& parts, float below);
int mirror_weights(MeshDocument& d, const Places& parts, int axis, int from_sign, float tolerance);

// ---- Shape keys and vertex groups, by name
std::string capture_key(MeshDocument& d, const std::string& name);  // of what moved since med_key_begin; .001 behind a taken name. Returns its name
void rename_key(MeshDocument& d, const std::string& key, const std::string& name);
void set_key_value(MeshDocument& d, const std::string& key, float value);
void set_key_range(MeshDocument& d, const std::string& key, float low, float high);  // the value goes along
void move_key(MeshDocument& d, const std::string& key, int by);
void remove_key(MeshDocument& d, const std::string& key);

// Vertices of the mesh, as they are chosen. new_group and assign: at this weight.
void new_group(MeshDocument& d, const std::string& name, const std::vector<std::int32_t>& vertices, float weight);
int assign_group(MeshDocument& d, const std::string& group, const std::vector<std::int32_t>& vertices, float weight);
int unassign_group(MeshDocument& d, const std::string& group, const std::vector<std::int32_t>& vertices);
std::vector<std::int32_t> group_vertices(const MeshDocument& d, const std::string& group);
void rename_group(MeshDocument& d, const std::string& group, const std::string& name);
void move_group(MeshDocument& d, const std::string& group, int by);
void remove_group(MeshDocument& d, const std::string& group);

// What the picture shows of the keys and groups. It is no part of the model: not saved, not undone.
class ShapePreview {
public:
    float value(const MeshState::Key& key) const;  // the key's own until one was set
    void set(const std::string& key, float value) { values_[key] = value; }
    void reset() { values_.clear(); }
    bool hides(const std::string& group) const { return hidden_.contains(group); }
    void hide(const std::string& group, bool on);
    const std::set<std::string>& hidden() const { return hidden_; }
    std::vector<float> values(const MeshState& s) const;  // one a key
    void renamed(const std::string& from, const std::string& to);
    void keep(const MeshState& s);  // forgets what is gone

private:
    std::map<std::string, float> values_;
    std::set<std::string> hidden_;
};

// Paints weights: dabs along the way of the mouse on the mesh, a step to undo from press to release.
class WeightBrush {
public:
    std::string joint;                 // the bone or part whose weights; "" = none
    float radius = 0.25f, strength = 0.5f;
    int mode = CR_PAINT_ADD;
    std::optional<Vec3> at;            // on the mesh, in the space of the model

    bool on() const { return on_; }
    void toggle(MeshDocument& d);
    bool painting() const { return painting_; }
    void press(MeshDocument& d);       // where it is; without a joint nothing happens
    void move(MeshDocument& d);
    void release(MeshDocument& d);

private:
    void dab(MeshDocument& d);
    bool on_ = false, painting_ = false;
    std::optional<Vec3> last_;
};

}  // namespace mason::editor
