// SMAA's precomputed textures (Jimenez et al. 2013, MIT): the area texture (160 x 560, RG8) and the
// search texture (64 x 16, R8), as the reference repository's C headers have them (downloaded and pinned
// by CMakeLists.txt). Rows are stored top first, as SMAA.hlsl reads them; uploading them unchanged with
// glTexImage2D puts that first row at v = 0, which is where the shader's lookups expect it.

#include "smaa_textures.hpp"

#include <cstddef>

#include "AreaTex.h"
#include "SearchTex.h"

namespace cenda::render::smaa {

static_assert(sizeof(areaTexBytes) == static_cast<std::size_t>(AREATEX_SIZE), "AreaTex.h size");
static_assert(sizeof(searchTexBytes) == static_cast<std::size_t>(SEARCHTEX_SIZE), "SearchTex.h size");

const unsigned char* area_bytes() { return areaTexBytes; }
const unsigned char* search_bytes() { return searchTexBytes; }

}  // namespace cenda::render::smaa
