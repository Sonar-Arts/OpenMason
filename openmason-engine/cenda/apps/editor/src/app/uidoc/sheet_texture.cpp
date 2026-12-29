#include "app/uidoc/sheet_texture.hpp"

#include "view/gl.hpp"

namespace mason::editor::uiwork {

SheetTexture::~SheetTexture() {
    if (texture_) glDeleteTextures(1, &texture_);
}

void SheetTexture::show(uidoc::TexturePtr picture) {
    if (shown_ == picture) return;
    shown_ = std::move(picture);
    const auto image = uidoc::pixels_of(*shown_);
    if (!texture_) glGenTextures(1, &texture_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);  // it has no smaller pictures
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, image.width, image.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, image.pixels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
}

ImTextureID SheetTexture::begin(ImDrawList* dl) const {
    dl->AddCallback(ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest, nullptr);
    return texture_;
}

void SheetTexture::end(ImDrawList* dl) const { dl->AddCallback(ImGui::GetPlatformIO().DrawCallback_SetSamplerLinear, nullptr); }

}  // namespace mason::editor::uiwork
