// glTF / OBJ import through the native model importer, without an editor window.
#pragma once

#include "core/files.hpp"

#include <string>
#include <vector>

namespace mason::editor {

struct ImportOptions {
    float unit_scale = 1;
    bool openmason_axes = true, merge_quads = true, part_per_node = true, animations = true, shape_keys = true,
         vertex_groups = true;
    int max_texture = 0;  // 0 = no limit
    bool save_clips = true;
};

struct Imported {
    std::string name, omo;
    struct Clip {
        std::string name, omanim;
    };
    std::vector<Clip> clips;
    std::vector<std::string> warnings;
    // co_import_counts, with morphs named as they are in the editor.
    int parts = 0, bones = 0, vertices = 0, triangles = 0, materials = 0, shape_keys = 0;
    int faces = 0, vertex_groups = 0, max_influences = 0;
};

// Throws std::runtime_error with the native importer's reason.
Imported import_model(const fs::path& file, const ImportOptions& options);

// Writes <model> - <clip>.omanim files without replacing an existing file.
std::vector<fs::path> write_clips(const Imported& model, const fs::path& folder);

}  // namespace mason::editor
