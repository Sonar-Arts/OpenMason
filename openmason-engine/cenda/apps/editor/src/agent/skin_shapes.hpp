// The tools of core.skin that work on shape keys and vertex groups, and what they share with those for weights.
#pragma once

#include "agent/model_desk.hpp"
#include "agent/services.hpp"

namespace mason::editor::agent {

inline constexpr std::size_t kMostRows = 512;  // of vertices in one answer

// A part by its id, its name, or its name in any case. Throws Refusal.
int skinned_part(const MeshState& s, std::string_view given);
// What a part is called; its id when it is gone.
std::string part_called(const MeshState& s, std::string_view id);
void need_vertices(const MeshState& s, int part, std::string_view given, const std::vector<int>& vertices, std::string_view list_tool);
std::string without_blanks(std::string_view s);  // around it
// As Java rounds one: half of a step goes up.
float rounded(float number, float steps);

void handle_shape_keys(ToolGroup& g, const Services& s);      // morph_*
void handle_vertex_groups(ToolGroup& g, const Services& s);   // vgroup_*

}  // namespace mason::editor::agent
