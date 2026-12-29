// How much the vertices of the parts follow which joint: a skin (cenda/rig.h) for each part that has one, over its own vertices.
// Joints in the skins are numbers of a list of ids that only grows, so they stay right whatever happens to the bones.
#pragma once

#include "skeleton.hpp"

#include <memory>
#include <string>
#include <vector>

namespace mason::edit {

// Which joints a joint swaps with when weights are mirrored: the same name on the other side. None when it has no side.
std::optional<std::string> mirrored_name(const std::string& name);

// The old vertex each new one stands for: itself while the beginning of the list is the same, else the nearest. -1 without any.
std::vector<int32_t> nearest_vertices(std::span<const float> old_xyz, std::span<const float> new_xyz);

class Weights {
public:
    // Rows of cr_skin_export.
    struct Rows {
        std::vector<int32_t> vertices, offsets, joints;
        std::vector<float> weights;
        bool operator==(const Rows&) const = default;
    };
    using Skin = std::shared_ptr<cr_skin>;
    struct Entry {
        std::string part;
        Skin skin;  // others may hold it: edit() before changing it
    };
    struct State {
        std::vector<std::string> joints;
        std::vector<Entry> skins;  // in the order they were made: files name joints in it
        bool same_as(const State& o) const;  // whatever the numbers of the joints
    };

    const std::vector<Entry>& all() const { return state_.skins; }
    const std::vector<std::string>& joints() const { return state_.joints; }
    const cr_skin* of(const std::string& part) const;  // null: none
    int32_t weighted(const std::string& part) const;
    int32_t joint(const std::string& id);              // its number, a new one when it has none yet
    int32_t find_joint(const std::string& id) const;   // -1: none

    static Rows rows(const cr_skin* skin);
    // The part's skin, to change it: made when it has none.
    cr_skin* edit(const std::string& part, int32_t vertices);
    void clear(cr_skin* skin) const;  // of every weight
    void drop(const std::string& part);
    // The part has other vertices now.
    void carry(const std::string& part, std::span<const float> old_xyz, std::span<const float> new_xyz);
    void reset() { state_ = {}; }

    const State& capture() const { return state_; }
    void restore(const State& s) { state_ = s; }

private:
    static Skin owned(cr_skin* skin);
    Entry* entry(const std::string& part);

    State state_;
};

}  // namespace mason::edit
