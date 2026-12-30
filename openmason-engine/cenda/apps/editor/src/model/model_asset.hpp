// A model ready to draw, from .omo bytes, without a GL context: what the engine's model pass (mason/model_draw.h) needs of
// it. The engine loads it (mason/model_load.h), so a model looks here as it does in a game.
#pragma once

#include "model/handle.hpp"

#include "cenda/character.h"
#include "cenda/model_mask.h"
#include "cenda/rig.h"
#include "mason/model_draw.h"
#include "omformat/image.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mason::editor {

struct ModelPart {
    std::string id, name;
    int parent = -1;  // joint
    bool visible = true;
    int triangles = 0;
};

struct ModelBone {
    std::string id, name;
    int parent = -1;  // joint
};

// A place on the model where something can be held or worn.
struct ModelSocket {
    std::string name, joint, joint_name;  // the joint by its id, else by its name; both "": the model's root
    std::array<float, 3> position{}, rotation{}, scale{1, 1, 1};
};

struct ModelMaterial {
    std::string name;
    cenda::omformat::RgbaImage image;
    std::array<float, 4> color{1, 1, 1, 1};
};

struct ModelAsset {
    std::string name;
    std::vector<float> positions, uvs;
    std::vector<std::int32_t> indices;
    std::vector<std::int16_t> normals;  // empty = every corner flat
    std::vector<std::uint32_t> skin_ranges;
    std::vector<std::uint16_t> influences;
    std::vector<ModelPart> parts;    // joint i = part i
    std::vector<ModelBone> bones;    // the joints after them
    std::vector<mmd_face> faces;
    std::map<std::int32_t, ModelMaterial> materials;  // those with a picture that a face uses
    std::vector<ModelSocket> sockets;
    std::array<float, 3> low{}, high{};
    Handle<cr_rig, cr_rig_destroy> rig;
    Handle<cr_morphs, cr_morphs_destroy> morphs;       // or null
    Handle<co_mask_plan, co_mask_plan_destroy> groups;  // or null

    int vertex_count() const { return static_cast<int>(positions.size() / 3); }
    int joint_count() const { return static_cast<int>(parts.size() + bones.size()); }
};

// The material number of faces without a picture of their own in a bare .omo: they show the model's own texture, or white.
inline constexpr std::int32_t kOwnTexture = -1;

enum class Bare {
    no,  // from a game's container: a face without a picture is not drawn, as in the game
    yes  // a model being made: it is
};

// Throws std::runtime_error with the reason.
ModelAsset load_model(std::string_view omo, Bare bare);

// The picture of an .omt: its visible layers over each other. Empty (width 0) when there is none or it cannot be read.
cenda::omformat::RgbaImage load_texture(std::string_view omt);

struct ModelClip {
    Handle<cr_clip, cr_clip_destroy> clip;
    float duration = 0;
    bool loop = false;
    std::vector<std::string> left_out;  // the roles whose tracks nothing plays, in the clip's order
};
// Tracks for a character's roles move the joints `character` has for them; without one (null) they are left out.
ModelClip load_clip(std::string_view omanim, const cc_char* character);

}  // namespace mason::editor
