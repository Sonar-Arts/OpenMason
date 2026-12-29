// The bones of a model, and where they are. Parts and bones are one hierarchy: a bone may hang from a part, and a part from a bone,
// at whose tail it is then.
#pragma once

#include "parts.hpp"

#include "cenda/rig.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace mason::edit {

struct Bone {
    std::string id, name;
    std::optional<std::string> parent;
    V3 origin{0, 0, 0}, position{0, 0, 0}, rotation{0, 0, 0}, endpoint{0, 0, 0};

    bool operator==(const Bone& o) const;
};

struct DestroyRig {
    void operator()(cr_rig* r) const { cr_rig_destroy(r); }
};
using Rig = std::unique_ptr<cr_rig, DestroyRig>;

class Skeleton final : public ParentFrames {
public:
    const std::vector<Bone>& all() const { return *bones_; }
    int32_t count() const { return size32(bones_->size()); }
    const Bone& at(int32_t bone) const;
    int32_t find(std::string_view id) const;  // -1: none

    void replace(std::vector<Bone> bones);
    int32_t put(Bone bone);  // its place
    void remove(int32_t bone);
    // Is `bone` the other one, or does it hang from it? Only over bones.
    bool hangs_from(int32_t bone, int32_t other) const;

    Matrix frame(int32_t bone, bool tail, Parts& parts);
    std::optional<Matrix> parent_frame(const std::string& id, Parts& parts) override;

    // Parts first, then bones, as they are at rest.
    Rig rest_rig(const Parts& parts) const;

    using State = Shared<std::vector<Bone>>;
    const State& capture() const { return bones_; }
    void restore(const State& s);

private:
    void solve();

    State bones_;
    // Frames relative to what the first bone of each chain hangs from.
    bool solved_ = true;
    std::vector<int32_t> first_;
    std::vector<Matrix> heads_, tails_;
    std::unordered_set<std::string> resolving_;  // chains whose outer parent is being asked: a circle ends there
};

}  // namespace mason::edit
