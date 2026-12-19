#pragma once

// SMAA's precomputed lookup textures (smaa_textures.cpp).
namespace cenda::render::smaa {

inline constexpr int kAreaWidth = 160;   // RG8
inline constexpr int kAreaHeight = 560;
inline constexpr int kSearchWidth = 64;  // R8
inline constexpr int kSearchHeight = 16;

const unsigned char* area_bytes();
const unsigned char* search_bytes();

}  // namespace cenda::render::smaa
