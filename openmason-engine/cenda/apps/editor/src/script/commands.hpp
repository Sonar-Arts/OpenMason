// Everything one run of a script can do.
#pragma once

#include "script/anim_commands.hpp"
#include "script/model_commands.hpp"
#include "script/paint_commands.hpp"
#include "script/ui_commands.hpp"

namespace mason::editor::script {

// What a run works on besides the model.
struct Surroundings {
    bool live = false;     // in an editor: the pictures of the model can be painted
    fs::path folder = {};  // of relative paths; empty: they are refused
    std::shared_ptr<paint::TextureDocument> texture = {};
    UiTarget* ui = nullptr;
};

struct Commands {
    Commands(MeshDocument::Edit& edit, const Surroundings& s)
        : model(edit, trace), anim(edit.model(), trace, s.folder), textures(model, edit, trace, s.live), canvas(s.texture, trace), ui(s.ui) {}

    Trace trace;
    ModelCommands model;
    AnimCommands anim;
    TextureCommands textures;
    CanvasCommands canvas;
    UiCommands ui;
};

}  // namespace mason::editor::script
