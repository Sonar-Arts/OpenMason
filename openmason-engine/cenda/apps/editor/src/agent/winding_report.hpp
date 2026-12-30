// Which way the faces of a piece of geometry point, and what is wrong with them: for model_check_winding, model_describe and asset_check_winding.
// The rules are the engine's (med_analyze_winding).
#pragma once

#include "agent/tool.hpp"
#include "model/handle.hpp"

#include "mason/model_edit.h"

#include <array>
#include <span>

namespace mason::editor::agent {

// Triangles, as a part or a file has them. No faces: every triangle is one.
struct Soup {
    std::span<const float> positions, uvs;
    std::span<const std::int32_t> indices, triangle_faces;
};

struct WindingReport {
    struct Face {
        int face = 0, orientation = MED_UNKNOWN, method = MED_BY_NOTHING;
        std::array<float, 3> normal{};
        float area = 0;
        bool degenerate = false, bent = false, broken = false;  // broken: its triangles are no simple polygon
    };
    std::string part;
    std::vector<Face> faces;  // by id
    int outward = 0, inward = 0, unknown = 0;  // without the degenerate ones
    bool closed = false;
    float volume = 0;
    int reason = MED_SOLID;  // why there is no inside

    bool mixed() const { return outward > 0 && inward > 0; }
    const Face* find(int face) const;
    std::string status() const;  // "ok", "mixed", "inverted", "open_mesh" ...
};

struct Polygons {
    Handle<med_model, med_destroy> mesh;  // its faces as polygons over shared vertices
    WindingReport winding;
};
Polygons polygons_of(const std::string& name, const Soup& soup);

std::string_view orientation_name(int orientation);  // "outward"
std::string_view method_name(int method);            // "parity"
// {status, parts, totals, hints}
Value winding_json(std::span<const WindingReport> reports);

// Rounded as answers have it, so that they stay short.
Value round3(std::span<const float> numbers);
Value round4(float number);

}  // namespace mason::editor::agent
