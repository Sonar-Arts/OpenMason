// What a view shows of a character over its model: joints by what their roles are, chains, sockets, the lines of its eyes and
// hips, and its capsule. Where they are is the engine's cc_overlay.
#pragma once

#include "model/character_document.hpp"

#include "mason/debug_draw.h"

namespace mason::editor {

struct CharacterShapes {
    bool bones = true, chains = true, sockets = true, capsule = true, lines = true;
    bool through = true;            // the model does not hide them
    int joint = -1, socket = -1;    // chosen; socket: of the character's
    float socket_size = 0.1f;       // the length of its axes
};

// Adds them to what a view shows next.
void draw_character(const CharacterDocument& character, const CharacterState& state, const CharacterShapes& shapes, mdd_buffer* into);

using Color = std::array<float, 4>;
Color role_color(std::uint32_t role_state);  // CC_ROLE_*
Color chain_color(std::size_t chain);

}  // namespace mason::editor
