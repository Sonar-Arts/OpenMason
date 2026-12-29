// Shape keys and vertex groups: named lists, each with rows by the vertices of the parts (mason/model_rig.h).
#pragma once

#include "common.hpp"
#include "shared.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mason::edit {

// One part's rows of a key.
struct Moves {
    std::string part;
    std::vector<int32_t> vertices;
    std::vector<float> moves, normals;  // 3 a row
    bool has_normals = false;
    bool operator==(const Moves& o) const;
};
struct Key {
    std::string name;
    float value = 0, low = 0, high = 1;
    std::vector<Shared<Moves>> parts;
    bool operator==(const Key& o) const;
    int32_t rows() const;
};

struct Members {
    std::string part;
    std::vector<int32_t> vertices;
    std::vector<float> weights;
    bool operator==(const Members& o) const;
};
struct Group {
    std::string name;
    std::vector<Shared<Members>> parts;
    bool operator==(const Group& o) const;
    int32_t rows() const;
};

class VertexData {
public:
    const std::vector<Key>& keys() const { return *state_.keys; }
    const std::vector<Group>& groups() const { return *state_.groups; }
    const Key& key(int32_t place) const;
    const Group& group(int32_t place) const;
    int32_t find_key(std::string_view name) const;  // -1: none
    int32_t find_group(std::string_view name) const;
    std::vector<std::string> parts() const;  // those that have rows

    // ---- Keys. What is refused throws and has changed nothing.
    // rows may have ones that move nothing: they are left out. Returns its place. replace: the rows of the one with this name.
    int32_t add_key(std::string_view name, float value, float low, float high, std::vector<Moves> rows, bool replace);
    void set_moves(int32_t key, Moves rows, bool merge);
    void rename_key(int32_t key, std::string_view name);
    void limit_key(int32_t key, float value, float low, float high);
    void move_key(int32_t key, int32_t to);
    void remove_key(int32_t key);

    // ---- Groups
    int32_t add_group(std::string_view name);
    void assign(int32_t group, const std::string& part, std::span<const int32_t> vertices, const float* weights, float weight);
    // Returns how many were in it. none = all of the part.
    int32_t unassign(int32_t group, const std::string& part, std::optional<std::span<const int32_t>> vertices);
    void rename_group(int32_t group, std::string_view name);
    void move_group(int32_t group, int32_t to);
    void remove_group(int32_t group);

    // ---- In step with the parts
    void renumber(const std::string& part, std::span<const int32_t> old_of_new);  // -1: a new vertex without an old one
    void drop(const std::string& part);

    void load(std::vector<Key> keys, std::vector<Group> groups);

    struct State {
        Shared<std::vector<Key>> keys;
        Shared<std::vector<Group>> groups;
        bool same_as(const State& o) const;
    };
    const State& capture() const { return state_; }
    void restore(const State& s) { state_ = s; }

private:
    State state_;
};

}  // namespace mason::edit
