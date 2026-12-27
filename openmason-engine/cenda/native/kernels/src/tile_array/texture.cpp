// The tile array's GL texture.

#include "tile_array.hpp"

#include "../render/gl_guard.hpp"
#include "../render/gl_util.hpp"

#include <algorithm>

namespace mason::tile_array {

namespace gl = cenda::gl;

namespace {
constexpr float kAnisotropy = 8.0F;
}

int32_t Texture::upload(const std::vector<uint8_t>& layers, int32_t layer_count, int32_t tile) {
    if (!cenda::render::require_gl()) return fail(MTA_ERR_GL, cenda::render::last_error());
    const gl::Api& g = gl::api();
    gl::GLint most = 0;
    g.glGetIntegerv(gl::MAX_ARRAY_TEXTURE_LAYERS, &most);
    if (layer_count > most) {
        return fail(MTA_ERR_FULL, "the tiles need " + std::to_string(layer_count) + " texture layers, this GL has "
                                      + std::to_string(most));
    }
    const mason::StateGuard guard("tile array upload");
    const cenda::render::TextureScope scope(gl::TEXTURE_2D_ARRAY);
    if (name_ == 0) g.glGenTextures(1, &name_);
    g.glBindTexture(gl::TEXTURE_2D_ARRAY, name_);
    g.glTexImage3D(gl::TEXTURE_2D_ARRAY, 0, static_cast<gl::GLint>(gl::RGBA8), tile, tile, layer_count, 0, gl::RGBA,
                   gl::UNSIGNED_BYTE, layers.data());
    g.glGenerateMipmap(gl::TEXTURE_2D_ARRAY);
    // Crisp texels near, no shimmer far. A layer holds one tile, so faces merged into one quad can repeat it.
    const auto set = [&g](gl::GLenum name, gl::GLenum value) {
        g.glTexParameteri(gl::TEXTURE_2D_ARRAY, name, static_cast<gl::GLint>(value));
    };
    set(gl::TEXTURE_MIN_FILTER, gl::NEAREST_MIPMAP_LINEAR);
    set(gl::TEXTURE_MAG_FILTER, gl::NEAREST);
    set(gl::TEXTURE_WRAP_S, gl::REPEAT);
    set(gl::TEXTURE_WRAP_T, gl::REPEAT);
    gl::GLfloat anisotropy = 0.0F;
    g.glGetFloatv(gl::MAX_TEXTURE_MAX_ANISOTROPY, &anisotropy);
    if (anisotropy >= 1.0F) {
        anisotropy = std::min(anisotropy, kAnisotropy);
        g.glTexParameterfv(gl::TEXTURE_2D_ARRAY, gl::TEXTURE_MAX_ANISOTROPY, &anisotropy);
    } else {
        g.glGetError();  // a GL without the extension calls the question an error
    }
    return MTA_OK;
}

void Texture::destroy() {
    if (name_ != 0 && gl::loaded()) gl::api().glDeleteTextures(1, &name_);
    name_ = 0;
}

}  // namespace mason::tile_array
