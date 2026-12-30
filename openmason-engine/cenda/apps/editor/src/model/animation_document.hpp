// An animation: an .omanim, the model it moves, and the engine's undo history for it. The Animation workspace edits through it.
//
// The rules are the engine's (cenda/anim_author.h): an edit is a list of its operations, which omformat/omanim_author.hpp
// describes. Layers and the keys of the control rig lie in the file; what a game plays is baked from them with every edit.
#pragma once

#include "core/value.hpp"
#include "model/character_document.hpp"
#include "model/graph_document.hpp"  // operation()

#include "cenda/anim_author.h"

#include <stdexcept>

namespace mason::editor {

// An animation as it is after an edit. Times are seconds.
struct AnimationState {
    using Vector = std::array<float, 3>;
    struct Key {
        float time = 0, value = 0;
    };
    struct Track {
        std::string target;  // what the operations call it: a joint's id, or "role:<name>"
        std::string label;
        int joint = -1;  // of the model; -1: it has none like that
        std::vector<float> keys;
    };
    struct Curve {
        std::string name;
        std::vector<Key> keys;
    };
    struct Masked {
        std::string joint, role;  // one of them
        float weight = 1;
        bool branch = true;  // and what is below it
        std::string target() const { return role.empty() ? joint : "role:" + role; }
    };
    struct Layer {
        std::string name;
        bool additive = false, mute = false, solo = false, passthrough = true, mesh_space = false;
        float weight = 1;
        std::vector<Masked> mask;  // empty: the whole body
        std::vector<Key> weights;  // the keys of its weight
        std::vector<Track> tracks;
        std::vector<Curve> shapes;  // of shape keys
    };
    struct EffectorKey {
        float time = 0, weight = 1;
        Vector position{};
        std::optional<Vector> rotation, pole;
    };
    struct Effector {
        std::string name, kind;  // "twoBone", "aim"
        std::vector<EffectorKey> keys;
    };
    struct Notify {
        std::string name, payload;  // payload: JSON; "" = none
        float time = 0, duration = 0;
    };
    struct Marker {
        std::string name;
        float time = 0;
    };

    std::string name, model;  // model: what the file calls it; "" = it does not say
    float fps = 30, duration = 1;
    bool loop = false;
    // How a game plays it.
    bool overlay = false;
    float fade_in = 0.1f, fade_out = 0.1f;
    int priority = 0;
    std::vector<std::string> mask;  // joints; empty: all
    std::string root_joint;         // whose way is the root motion; "" = there is none
    std::vector<std::string> root_axes;
    std::string reference = "none";  // of an additive clip: "none", "frame", "clip", "character"
    float reference_time = 0;

    std::vector<Layer> layers;  // the first is the base
    std::vector<Effector> effectors;
    std::vector<Notify> notifies;
    std::vector<Marker> markers;
    std::vector<Curve> curves;

    const Effector* effector(std::string_view name) const;
};

// A clip that names no model, or one that is not there: somebody has to say which.
class ModelWanted : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class AnimationDocument : public Document {
public:
    static constexpr std::string_view kExtension = ".omanim";

    // What to open: a file; or a clip that somebody else keeps, with a name for it; or, with neither, a new one.
    struct Source {
        fs::path file;
        std::string bytes, name = "New Clip";
        float fps = 30, duration = 1;  // of a new one
    };
    // model: a character file, or a model; "" = the one the clip names, beside it or in the project. Throws ModelWanted when that
    // cannot be found, and std::runtime_error.
    AnimationDocument(const Source& source, const fs::path& model, const fs::path& project, const Contributions& known);

    const CharacterDocument& model() const { return *model_; }
    const fs::path& model_path() const { return model_path_; }
    const cm_author* session() const { return session_.get(); }  // for the engine's functions; edits go through edit()

    // Never null. It stays as it is when the clip changes; the next call then gives another one.
    std::shared_ptr<const AnimationState> state() const;
    std::int64_t revision() const { return cm_author_revision(session_.get()); }

    // One step to undo, all of them or, with std::runtime_error, none. Steps in a row with the same merge_key are one, until
    // seal().
    void edit(const std::string& label, const std::string& merge_key, Array operations);
    void seal() { cm_author_seal(session_.get()); }
    Array results() const;  // of the last edit: a line for each operation

    // A joint's own value on a layer: position, rotation in degrees, scale; at rest where the layer has no track of it.
    using Local = std::array<float, 9>;
    Local layer_value(int layer, int joint, float time) const;

    // The edits that are more than an operation.
    void key(int layer, int joint, float time);                      // where it is now
    std::string add_layer(const std::string& name, bool additive);   // name "": one is made up. Returns it.
    std::string add_limb(int end);                                   // IK for a joint and the two above it; of a bone, bones. Returns its name.
    std::string add_look_at(int joint);
    bool has_limb(int end) const;                                    // two are above it
    void bake(const cm_clip* source, cc_retargeter* way, const std::string& layer);  // another character's clip, into a layer

    std::string title() const override;
    std::string_view type() const override { return "omanim"; }
    // As it was read, to the byte, while nothing in it differs from that and it stays where it is. Else it names its model relative
    // to the file while the two are close.
    std::string bytes() const override;
    std::string clip() const;  // for whoever keeps it instead of a file: as it was given while nothing differs, and the model is named as it was
    SaveResult save_as(const fs::path& file, std::string* error) override;

private:
    int above(int joint) const;  // -1: none
    std::string model_reference() const;
    std::string written() const;  // as the engine writes it

    std::shared_ptr<const CharacterDocument> model_;  // lives longer than the session
    fs::path model_path_, folder_, read_from_;        // folder_: of its file, or the one it is being saved to
    Handle<cm_author, cm_author_destroy> session_;
    std::string read_, read_as_;  // what was opened, and how the engine writes the same clip
    bool own_model_ = false;      // the model is the one the file names

    mutable std::shared_ptr<const AnimationState> state_;
    mutable std::int64_t revision_ = 0;
};

}  // namespace mason::editor
