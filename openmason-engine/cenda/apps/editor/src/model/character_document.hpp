// A character: an .omchar, the model it is of, the profile its roles come from, and the engine's undo history for it. The
// Character workspace edits through it; whatever else needs a posed, mapped model (animations, graphs) loads it here too.
//
// The rules are the engine's (cenda/character.h, cenda/character_edit.h): an edit is any of their cc_char_* setters inside
// edit(), and what a view asks every frame is in state().
#pragma once

#include "core/document.hpp"
#include "model/model_asset.hpp"
#include "plugin/contributions.hpp"

#include "cenda/character_edit.h"

#include <stdexcept>

namespace mason::editor {

struct CharacterProfile {
    struct Role {
        std::string name;
        int parent = -1;  // role
        bool required = false;
        std::array<float, 2> place{};  // in the picture of a body, 0 .. 1, y downwards
    };
    Handle<cc_profile, cc_profile_destroy> native;
    std::string id;
    std::vector<Role> roles;
    std::vector<std::string> poses;  // "T" first
    std::string problem;             // why it is not the one the character names; "" when it is
};

// A character as it is after an edit. Joints are named by their ids.
struct CharacterState {
    using Vector = std::array<float, 3>;
    struct Role {
        std::string name, joint;
    };
    struct Turned {
        std::string joint;
        Vector rotation{};  // degrees, instead of the one at rest
    };
    struct Chain {
        std::string name, start, end, goal;
    };
    struct Goal {
        std::string name, joint;
    };
    struct Socket {
        std::string name, joint;
        Vector position{}, rotation{}, scale{};  // in the model at rest
    };
    struct Issue {
        int severity = CC_SEVERITY_INFO;
        std::string subject, message;
        int code = 0;  // CC_CHECK_*
    };

    std::shared_ptr<const CharacterProfile> profile;
    std::string name, facing;
    bool locked = false;
    std::vector<Role> roles;
    std::vector<Turned> pose;
    std::vector<Chain> chains;
    std::vector<Goal> goals;
    std::vector<Socket> sockets;
    cc_metrics metrics{};
    std::vector<std::uint32_t> role_states;  // CC_ROLE_*, one for each of the profile's roles
    std::vector<Issue> issues;
    Handle<cc_overlay, cc_overlay_destroy> overlay;  // in the reference pose

    const std::string* joint_of(std::string_view role) const;  // null: not mapped
    int count(int severity) const;                             // of the issues
};

// The engine did not do it. what() says why, `said` with the name of its function in front, as the engine puts it.
struct Refused : std::runtime_error {
    Refused(const std::string& why, std::string all) : std::runtime_error(why), said(std::move(all)) {}
    std::string said;
};

// "cannot read a.txt (readable: .omo, .sbe)"
std::string cannot_read(const fs::path& model, const Contributions& known);

class CharacterDocument : public Document {
public:
    static constexpr std::string_view kExtension = ".omchar", kDefaultProfile = "humanoid";

    // Opens an .omchar; any other file is a model, and gets a new character. project: where a model may lie that the
    // .omchar names; "" = none. Throws std::runtime_error.
    CharacterDocument(const fs::path& file, const fs::path& project, const Contributions& known);

    struct Joint {
        std::string id, name;
        int parent = -1;
        bool bone = false;
        CharacterState::Vector rotation{};  // at rest
        const std::string& label() const { return name.empty() ? id : name; }
    };
    const std::vector<Joint>& joints() const { return joints_; }
    bool has_bones() const { return !model_.bones.empty(); }        // then roles go to bones alone
    int joint_index(std::string_view id) const;                     // -1: none
    std::string label(std::string_view id) const;                   // of a joint; the id when the model has none
    CharacterState::Vector rest_point(int joint) const;

    const ModelAsset& model() const { return model_; }
    const CharacterState::Vector& low() const { return low_; }  // the box around it at rest
    const CharacterState::Vector& high() const { return high_; }
    const fs::path& model_file() const { return model_file_; }      // "" when it lies in the .omchar
    const cc_char* definition() const { return character_.get(); }  // for the engine's functions; edits go through edit()
    const cr_rig* rig() const { return model_.rig.get(); }

    // Never null. It stays as it is when the character changes; the next call then gives another one.
    std::shared_ptr<const CharacterState> state() const;

    // One step to undo, whatever `change` does; it returns what the engine's functions do. When that is an error, or it
    // throws, nothing changes and Refused says why. Steps in a row with the same merge_key are one, until seal().
    int edit(const std::string& label, const std::string& merge_key, const std::function<int(cc_char*)>& change);
    void seal() { cc_charedit_seal(session_.get()); }

    // The edits that are more than a setter.
    struct Mapped {
        struct Match {
            std::string role, joint;
            float confidence = 0;
        };
        std::vector<Match> matches;
        std::vector<CharacterState::Issue> notes;
    };
    Mapped auto_map(const std::string& profile = {});  // "": the one it has
    struct Mirrored {
        int written = 0, skipped = 0;
        std::vector<CharacterState::Issue> notes;
    };
    Mirrored mirror(int from_side, std::uint32_t what, const std::string& label = "mirror");  // CC_SIDE_*, CC_MIRROR_*
    void lock(bool locked);
    int fit_pose(const std::string& pose);  // returns how many joints it turned
    void clear_pose();
    void compute_metrics();
    void add_socket(const std::string& name, int joint);  // where the joint is at rest

    // The profiles it could have: built in, and those beside its file.
    std::vector<std::string> profiles() const;

    std::string title() const override;
    std::string_view type() const override { return "omchar"; }
    // Names the model relative to the file while the two are close, so that they can move together.
    std::string bytes() const override;
    SaveResult save_as(const fs::path& file, std::string* error) override;

private:
    void open(const fs::path& file, const fs::path& project, const Contributions& known);
    void start(const fs::path& model, const Contributions& known);
    void take_model();
    std::string text(int field) const { return cc_char_get_string(character_.get(), field); }
    std::string model_reference() const;
    std::shared_ptr<const CharacterProfile> profile() const;

    Handle<cc_char, cc_char_destroy> character_;
    Handle<cc_charedit, cc_charedit_destroy> session_;
    ModelAsset model_;
    fs::path model_file_, folder_;  // folder_: of its file, or the one it is being saved to
    std::vector<Joint> joints_;
    std::vector<float> rest_;  // 9 a joint: position, rotation, scale
    CharacterState::Vector low_{}, high_{};

    mutable std::shared_ptr<const CharacterProfile> profile_;
    mutable std::string profile_id_;  // what profile_ was looked up for, and where
    mutable fs::path profile_folder_;
    mutable std::shared_ptr<const CharacterState> state_;
    mutable std::int64_t revision_ = 0;
};

}  // namespace mason::editor
