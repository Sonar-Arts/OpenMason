// An .omo as something to edit: the engine's model document (mason/model_edit.h) and what else the file holds. Without a window.
//
// Reading cuts the file's one mesh into its parts, each in its own space; writing puts them together again. What is not edited here
// (bones, sockets, weights, shape keys, vertex groups, sections nobody knows) stays in the document that was read, and a file is
// written into a copy of that.
#pragma once

#include "model/handle.hpp"

#include "cenda/model.h"
#include "mason/model_edit.h"
#include "omformat/image.hpp"

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace mason::editor {

// The picture of a material, as the file has it and as it is drawn.
struct MeshPicture {
    std::string png;
    cenda::omformat::RgbaImage image;
};

struct BoneFrames;  // where the bones are: parts can hang from them (mesh_file.cpp)

struct MeshFile {
    using Pictures = std::map<std::int32_t, std::shared_ptr<const MeshPicture>>;  // by material

    std::shared_ptr<BoneFrames> bones;  // before the model, which asks it for matrices
    Handle<med_model, med_destroy> model;
    Handle<co_doc, co_doc_destroy> read;  // the document as it was read; never changed
    Pictures pictures;
    // The model's own texture, for faces without a material: an .omt, or empty.
    std::shared_ptr<const std::string> own_texture = std::make_shared<const std::string>();
    std::string name;                                             // the object's
    std::array<float, 9> placed{0, 0, 0, 0, 0, 0, 1, 1, 1};      // the whole model: position, rotation in degrees, scale
    std::vector<std::string> lost;                                // names of parts that could not be read
};

// Ids for new parts, never the same twice. Files keep them: animations go by them.
using NewId = std::function<std::string()>;
std::string random_id();

// Throws std::runtime_error with the reason.
MeshFile read_mesh(std::string_view omo, const NewId& new_id = random_id);
// A file with the model as it is now. Hidden parts are written too. The model is the same afterwards, though it may have been derived again.
std::string write_mesh(const MeshFile& file);

}  // namespace mason::editor
