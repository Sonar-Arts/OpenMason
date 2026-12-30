// The picture of an FX system that plays (fx/player.hpp): its particles over the previews' floor, drawn with the engine's own
// particle renderer, in a texture. Needs the GL context, also to go.
#pragma once

#include "core/files.hpp"
#include "fx/player.hpp"
#include "view/camera.hpp"

#include <vector>

namespace mason::editor {

class FxView {
public:
    static bool runs_gpu_effects();  // whether this graphics card can

    FxView();  // throws std::runtime_error when a shader does not build
    ~FxView();
    FxView(const FxView&) = delete;
    FxView& operator=(const FxView&) = delete;

    // The pictures its effects show: those in the document, then files in `folder` or by their whole path. Looked at again only when
    // the names, the pictures or the folder are others, or `reload`. folder none: only those in the document.
    void use_sprites(const std::shared_ptr<const fx::omfx::Document>& d, const std::optional<fs::path>& folder, bool reload);
    const std::vector<std::string>& missing() const { return missing_; }  // shown as a checker

    // At least 8 pixels each way; else the last picture stays. What the engine refuses is thrown as std::runtime_error.
    void render(fx::Player& player, int width, int height) { render(player.particles(), player.floor(), width, height); }
    void render(std::shared_ptr<mfx_system> particles, bool floor, int width, int height);
    unsigned texture() const { return color_; }

    // The camera of the Java editor's FX preview.
    struct Look {
        float yaw = 0.6f, pitch = 0.35f, distance = 5;
        Vec3 target{0, 0.8f, 0};
    } look;
    bool soft = true;  // particles fade where they meet the floor
    void orbit(float dx, float dy);
    void zoom(float wheel);
    void frame(const fx::Player::Box& box);

    mfx_renderer_info stats() const;
    std::int64_t gpu_bytes() const { return stats().ring_bytes + sprite_bytes_; }

private:
    void resize(int width, int height);
    void release_target();
    void draw_floor(const Mat4& view_projection);
    void tell_floor(bool floor);

    Handle<mfx_renderer, mfx_renderer_destroy> renderer_;
    Handle<mfx_sprites, mfx_sprites_destroy> sprites_;
    unsigned sprite_texture_ = 0;
    std::int64_t sprite_bytes_ = 0;
    std::vector<std::string> names_, missing_;
    std::shared_ptr<const fx::omfx::Document> sprites_of_;
    std::optional<fs::path> sprites_from_;
    bool looked_ = false;

    unsigned floor_ = 0, corners_ = 0;
    unsigned frame_ = 0, color_ = 0, depth_ = 0, depth_copy_frame_ = 0, depth_copy_ = 0;
    int width_ = 0, height_ = 0;
    std::optional<bool> floor_told_;  // what the effects on the graphics card know of the floor
    std::shared_ptr<mfx_system> drawn_;   // the last one
};

}  // namespace mason::editor
