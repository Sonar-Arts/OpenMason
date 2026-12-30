// Clips a script makes. They are apart from what is open in the Animation workspace, and their files are written when the whole script went well.
#pragma once

#include "core/files.hpp"
#include "model/handle.hpp"
#include "script/command.hpp"

#include "cenda/anim_clip.h"
#include "mason/model_rig.h"

namespace mason::editor::script {

class AnimCommands {
public:
    // folder: that relative paths are in; empty: there is none, and they are refused.
    AnimCommands(const med_model* model, Trace& trace, fs::path folder) : model_(model), trace_(trace), folder_(std::move(folder)) {}

    // It is the current one from then on. In all of them no clip means that one.
    std::string create(const Text& name, const Number& duration, const Number& fps, const Flag& loop);
    // joint: a part or a bone. What is left out is where it is now, or at rest. A key at this time is replaced.
    void key(const Text& clip, const Text& joint, float time, const Vector& position, const Vector& rotation, const Vector& scale, const Text& easing);
    void layer(const Text& clip, const Text& type, const std::optional<std::vector<std::string>>& mask, const Number& fade_in, const Number& fade_out, const Whole& priority);
    void save(const Text& clip, const Text& path);
    Value info(const Text& clip) const;  // {name, duration, fps, loop, tracks, keyframes}

    std::vector<std::string> write_files();  // what was saved, in that order. Throws CommandError at the first that cannot be written

private:
    struct Clip {
        std::string name;
        Handle<cm_clip, cm_clip_destroy> clip;
        cm_header header() const;
        void set(const cm_header& h) const;
    };
    struct Joint {
        std::string id, name;
        bool bone = false;
        Vec3 position{}, rotation{}, scale{1, 1, 1};
    };
    const Clip& clip(const Text& name) const;
    Joint joint(const Text& id_or_name) const;

    const med_model* model_;
    Trace& trace_;
    fs::path folder_;
    std::vector<Clip> clips_;
    std::string current_;
    std::vector<std::pair<std::string, fs::path>> saves_;
};

}  // namespace mason::editor::script
