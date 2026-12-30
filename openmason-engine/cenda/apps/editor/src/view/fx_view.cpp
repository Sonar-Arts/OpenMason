#include "view/fx_view.hpp"

#include "core/embedded.hpp"
#include "core/log.hpp"
#include "fx/sprite_files.hpp"
#include "omformat/image.hpp"
#include "view/gl.hpp"
#include "view/program.hpp"

#include "mason/compute.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <span>
#include <stdexcept>
#include <utility>

namespace mason::editor {

namespace {

constexpr float kFov = 55 * std::numbers::pi_v<float> / 180;
constexpr Vec3 kBackground{0.07f, 0.08f, 0.11f};
constexpr int kCell = 64;       // pixels of a sprite, each way
constexpr int kGroundHalf = 64;  // blocks

int check(int status) {
    if (status < 0) throw std::runtime_error(mfx_last_error());
    return status;
}

// Of an array of pictures and all its smaller copies.
std::int64_t bytes_of_sprites(int layers) {
    std::int64_t total = 0;
    for (std::int64_t s = kCell; s > 0; s /= 2) total += s * s * 4 * layers;
    return total;
}

std::vector<std::string> textures_shown(const fx::omfx::Document& d) {
    std::vector<std::string> out;
    for (const fx::omfx::Effect& e : d.effects) {
        if (e.sprite != fx::omfx::Sprite::texture) continue;
        for (const std::string& t : e.textures) {
            if (std::ranges::find(out, t) == out.end()) out.push_back(t);
        }
    }
    return out;
}

// Throws for one that cannot be read; nothing when there is none.
std::optional<cenda::omformat::RgbaImage> picture_of(const std::string& name, const fx::omfx::Document& d, const std::optional<fs::path>& folder) {
    const auto embedded = std::ranges::find(d.sprites, name, &fx::omfx::EmbeddedSprite::name);
    if (embedded != d.sprites.end()) return fx::omfx::decode_sprite(*embedded);
    const fs::path file = folder ? fx::sprite_file(name, *folder) : fs::path();
    std::error_code ec;
    const auto bytes = !file.empty() && fs::is_regular_file(file, ec) ? read_file(file) : std::nullopt;
    if (!bytes) return std::nullopt;
    cenda::omformat::RgbaImage image;
    if (!cenda::omformat::decode_image(std::as_bytes(std::span(*bytes)), image)) throw std::runtime_error("not a readable image");
    return image;
}

}  // namespace

bool FxView::runs_gpu_effects() { return mcp_supported() > 0; }

FxView::FxView() {
    // Without a host's light and colour, with the engine's own.
    const Handle<mfx_bytes, mfx_bytes_free> vertex(mfx_vertex_source(shader_source("/shaders/particles/particle.vert").c_str(), nullptr, 0));
    if (!vertex) throw std::runtime_error(mfx_last_error());
    const std::string source(reinterpret_cast<const char*>(mfx_bytes_data(vertex.get())), static_cast<std::size_t>(mfx_bytes_size(vertex.get())));
    renderer_.reset(mfx_renderer_create(source.c_str(), shader_source("/shaders/particles/particle.frag").c_str()));
    if (!renderer_) throw std::runtime_error(mfx_last_error());
    floor_ = build_program("floor", shader_source("/shaders/editor/floor.vert"), "", shader_source("/shaders/editor/floor.frag"));
    glGenVertexArrays(1, &corners_);  // the shader makes them itself
}

FxView::~FxView() {
    release_target();
    if (sprite_texture_) glDeleteTextures(1, &sprite_texture_);
    glDeleteVertexArrays(1, &corners_);
    glDeleteProgram(floor_);
}

void FxView::use_sprites(const std::shared_ptr<const fx::omfx::Document>& d, const std::optional<fs::path>& folder, bool reload) {
    if (looked_ && !reload && d == sprites_of_ && folder == sprites_from_) return;
    std::vector<std::string> names = textures_shown(*d);
    const bool same = looked_ && names == names_ && folder == sprites_from_ && sprites_of_->sprites == d->sprites;
    sprites_of_ = d;
    if (same && !reload) return;
    looked_ = true;
    names_ = std::move(names);
    sprites_from_ = folder;
    missing_.clear();
    Handle<mfx_sprites, mfx_sprites_destroy> next(mfx_sprites_create(kCell));
    if (!next) throw std::runtime_error(mfx_last_error());
    for (const std::string& name : names_) {
        std::optional<cenda::omformat::RgbaImage> image;
        try {
            image = picture_of(name, *d, folder);
        } catch (const std::exception& e) {
            log_warning("Particle sprite {}: {}", name, e.what());
        }
        if (!image) {
            missing_.push_back(name);
            continue;
        }
        std::vector<std::uint32_t> pixels(image->pixels.size() / 4);
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            for (std::size_t c = 0; c < 4; ++c) pixels[i] = pixels[i] << 8 | image->pixels[i * 4 + c];
        }
        check(mfx_sprites_add(next.get(), name.c_str(), image->width, image->height, pixels.data()));
    }
    const int layers = mfx_sprites_count(next.get());
    unsigned texture = 0;
    if (layers > 0) check(mfx_sprites_upload(next.get(), &texture));
    if (sprite_texture_) glDeleteTextures(1, &sprite_texture_);
    sprite_texture_ = texture;
    sprite_bytes_ = bytes_of_sprites(layers);
    sprites_ = std::move(next);
}

// --- Where it is seen from ---

void FxView::orbit(float dx, float dy) {
    look.yaw -= dx * 0.01f;
    look.pitch = std::clamp(look.pitch + dy * 0.01f, -1.45f, 1.45f);
}

void FxView::zoom(float wheel) { look.distance = std::clamp(look.distance * static_cast<float>(std::pow(0.88, static_cast<double>(wheel))), 0.6f, 60.f); }

void FxView::frame(const fx::Player::Box& box) {
    double across = 0;
    for (std::size_t c = 0; c < 3; ++c) {
        look.target[c] = static_cast<float>(box.low[c] + box.high[c]) / 2;
        across += (box.high[c] - box.low[c]) * (box.high[c] - box.low[c]);
    }
    const float radius = static_cast<float>(std::max(0.3, std::sqrt(across) / 2));
    look.distance = std::clamp(radius / std::tan(kFov / 2) * 1.25f, 1.2f, 60.f);
}

// --- The picture ---

void FxView::release_target() {
    glDeleteFramebuffers(1, &frame_);
    glDeleteFramebuffers(1, &depth_copy_frame_);
    glDeleteTextures(1, &color_);
    glDeleteTextures(1, &depth_copy_);
    glDeleteRenderbuffers(1, &depth_);
    frame_ = depth_copy_frame_ = color_ = depth_copy_ = depth_ = 0;
}

void FxView::resize(int width, int height) {
    if (frame_ && width == width_ && height == height_) return;
    release_target();
    width_ = width;
    height_ = height;
    const auto texture = [&](int format, unsigned from, unsigned type, int filter) {
        unsigned t = 0;
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, format, width, height, 0, from, type, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        return t;
    };
    color_ = texture(GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, GL_LINEAR);
    depth_copy_ = texture(GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenRenderbuffers(1, &depth_);
    glBindRenderbuffer(GL_RENDERBUFFER, depth_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glGenFramebuffers(1, &frame_);
    glBindFramebuffer(GL_FRAMEBUFFER, frame_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color_, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth_);
    const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glGenFramebuffers(1, &depth_copy_frame_);
    glBindFramebuffer(GL_FRAMEBUFFER, depth_copy_frame_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth_copy_, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!complete) throw std::runtime_error("the preview's framebuffer is incomplete");
}

void FxView::draw_floor(const Mat4& view_projection) {
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glUseProgram(floor_);
    glUniformMatrix4fv(glGetUniformLocation(floor_, "u_viewProj"), 1, GL_FALSE, view_projection.data());
    glUniform1f(glGetUniformLocation(floor_, "u_height"), 0);
    glUniform3f(glGetUniformLocation(floor_, "u_background"), kBackground[0], kBackground[1], kBackground[2]);
    glBindVertexArray(corners_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    glUseProgram(0);
}

void FxView::render(std::shared_ptr<mfx_system> system, bool floor, int width, int height) {
    if (width < 8 || height < 8) return;
    resize(width, height);
    const Vec3 eye{static_cast<float>(std::sin(static_cast<double>(look.yaw)) * std::cos(static_cast<double>(look.pitch))) * look.distance + look.target[0],
                   static_cast<float>(std::sin(static_cast<double>(look.pitch))) * look.distance + look.target[1],
                   static_cast<float>(std::cos(static_cast<double>(look.yaw)) * std::cos(static_cast<double>(look.pitch))) * look.distance + look.target[2]};
    const Mat4 view = look_at(eye, look.target, {0, 1, 0});
    const Mat4 projection = perspective(kFov, static_cast<float>(width) / static_cast<float>(height), 0.05f, 400);
    if (drawn_ != system) floor_told_.reset();
    drawn_ = std::move(system);
    mfx_system* const particles = drawn_.get();
    check(mfx_system_viewer(particles, static_cast<double>(eye[0]), static_cast<double>(eye[1]), static_cast<double>(eye[2])));
    check(mfx_system_sprites(particles, sprites_.get()));

    glBindFramebuffer(GL_FRAMEBUFFER, frame_);
    glViewport(0, 0, width_, height_);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(kBackground[0], kBackground[1], kBackground[2], 1);
    glClearDepth(1);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    if (floor) draw_floor(product(projection, view));
    if (soft) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, frame_);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, depth_copy_frame_);
        glBlitFramebuffer(0, 0, width_, height_, 0, 0, width_, height_, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, frame_);
    }
    mfx_frame f{};
    std::ranges::copy(view, f.view);
    std::ranges::copy(projection, f.projection);
    std::ranges::copy(eye, f.camera);
    f.ambient = 1;
    f.max_distance = std::numeric_limits<float>::infinity();
    f.depth = soft ? depth_copy_ : 0;
    f.sprites = sprite_texture_;
    check(mfx_renderer_prepare(renderer_.get(), particles, &f));
    if (check(mfx_renderer_begin(renderer_.get(), MFX_DRAW_ALL, f.depth)) > 0) check(mfx_renderer_end(renderer_.get()));
    tell_floor(floor);
    glDisable(GL_DEPTH_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

// Effects on the graphics card cannot ask the player's collider: they get the floor as ground of height 0.
void FxView::tell_floor(bool floor) {
    if (floor_told_ == floor || stats().gpu == 0) return;
    constexpr int size = kGroundHalf * 2;
    const std::vector<float> ground(static_cast<std::size_t>(size) * size);
    check(mfx_renderer_ground(renderer_.get(), -kGroundHalf, -kGroundHalf, 1, size, size, floor ? ground.data() : nullptr));
    floor_told_ = floor;
}

mfx_renderer_info FxView::stats() const {
    mfx_renderer_info out{};
    check(mfx_renderer_get(renderer_.get(), &out));
    return out;
}

}  // namespace mason::editor
