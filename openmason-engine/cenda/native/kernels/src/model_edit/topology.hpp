// Walks over a derived mesh's topology (med_edge_loop .. med_face_islands).
#pragma once

#include "common.hpp"

namespace mason::edit {

std::vector<int32_t> edge_loop(const co_mesh* mesh, int32_t edge);
std::vector<int32_t> edge_ring(const co_mesh* mesh, int32_t edge);
std::vector<int32_t> face_loop(const co_mesh* mesh, int32_t face, int32_t edge);
std::vector<int32_t> vertex_ring(const co_mesh* mesh, int32_t vertex);
std::vector<int32_t> border_chain(const co_mesh* mesh, int32_t vertex);
int32_t face_islands(const co_mesh* mesh, std::vector<int32_t>& out);
float face_bend(const co_mesh* mesh, int32_t face);

}  // namespace mason::edit
