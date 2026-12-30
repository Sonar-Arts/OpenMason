#include "view/viewport.hpp"

#include "core/embedded.hpp"
#include "view/edit_model.hpp"
#include "view/gl.hpp"
#include "view/program.hpp"

#include <miniz.h>

#include <algorithm>
#include <stdexcept>

namespace mason::editor {

namespace {

constexpr Vec3 kBackground{0.2f, 0.2f, 0.3f}, kPreviewBackground{0.07f, 0.08f, 0.11f};
constexpr float kGrey = 0.53f;
// The engine's texture units (model shaders 30 .. 39): shadow maps have their own, so that no two samplers of different
// kinds share one.
constexpr int kSunShadowUnit = 5, kPointShadowUnit = 6, kIndirectUnit = 8;

void check(int status, const char* what, const char* why) {
    if (status < 0) throw std::runtime_error(std::string(what) + ": " + why);
}

}  // namespace

GpuModel::GpuModel(const ModelAsset& a) : mesh_(mmd_mesh_create(0)) {
    if (!mesh_) throw std::runtime_error(mmd_last_error());
    const int n = a.vertex_count();
    plan_.reset(mmd_plan_create(a.faces.data(), static_cast<int>(a.faces.size()), static_cast<int>(a.parts.size()),
                                static_cast<int>(a.indices.size()), a.groups.get()));
    if (!plan_) throw std::runtime_error(mmd_last_error());
    check(mmd_mesh_positions(mesh_.get(), a.positions.data(), 0, n, n), "mesh", mmd_last_error());
    check(mmd_mesh_uvs(mesh_.get(), a.uvs.data(), 0, n, n), "mesh", mmd_last_error());
    check(mmd_mesh_indices(mesh_.get(), a.indices.data(), static_cast<int>(a.indices.size())), "mesh", mmd_last_error());
    check(mmd_mesh_skin(mesh_.get(), a.skin_ranges.data(), n, a.influences.data(), static_cast<int>(a.influences.size() / 2)), "skin",
          mmd_last_error());
    if (!a.normals.empty()) check(mmd_mesh_normals(mesh_.get(), a.normals.data(), 0, n, n), "normals", mmd_last_error());
    if (a.morphs) check(mmd_mesh_morphs(mesh_.get(), a.morphs.get()), "shape keys", mmd_last_error());
    for (const auto& [id, m] : a.materials) {
        mmd_material out{};
        out.id = id;
        out.texture = upload_picture(m.image);
        std::ranges::copy(m.color, out.color);
        materials_.push_back(out);
    }
}

GpuModel::~GpuModel() {
    for (const mmd_material& m : materials_) glDeleteTextures(1, &m.texture);
}

Viewport::Viewport() {
    // Without a host's additions the markers in the fragment shader stay the comments they are.
    const std::string lit_v = shader_source("/shaders/model/lit.vert"), lit_f = shader_source("/shaders/model/lit.frag"),
                      flat_v = shader_source("/shaders/model/flat.vert"), flat_f = shader_source("/shaders/model/flat.frag");
    const mmd_pass_desc desc{lit_v.c_str(), lit_f.c_str(), flat_v.c_str(), flat_f.c_str()};
    pass_.reset(mmd_pass_create(&desc));
    if (!pass_) throw std::runtime_error(std::string("model shaders: ") + mmd_last_error());
    lights_.reset(mlt_lights_create(1));
    const unsigned program = mmd_pass_program(pass_.get());
    if (!lights_) throw std::runtime_error(mlt_last_error());
    check(mlt_lights_attach(lights_.get(), program, kPointShadowUnit, kIndirectUnit), "lights", mlt_last_error());
    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "u_shadowMap"), kSunShadowUnit);
    glUniform1i(glGetUniformLocation(program, "u_shadowsEnabled"), 0);
    glUseProgram(0);

    lines_.reset(mdd_pass_create(shader_source("/shaders/debug/lines.vert").c_str(), shader_source("/shaders/debug/lines.frag").c_str()));
    shapes_.reset(mdd_buffer_create());
    if (!lines_ || !shapes_) throw std::runtime_error(std::string("line shaders: ") + mdd_last_error());

    grid_ = build_program("grid", shader_source("/shaders/viewer/grid.vert"), "", shader_source("/shaders/viewer/grid.frag"));
    floor_ = build_program("floor", shader_source("/shaders/editor/floor.vert"), "", shader_source("/shaders/editor/floor.frag"));
    constexpr float quad[] = {-1, -1, 0, 0, 0, 1, -1, 0, 1, 0, 1, 1, 0, 1, 1, -1, 1, 0, 0, 1};
    glGenVertexArrays(1, &quad_);
    glGenBuffers(1, &corners_);
    glBindVertexArray(quad_);
    glBindBuffer(GL_ARRAY_BUFFER, corners_);
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 20, nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 20, reinterpret_cast<const void*>(12));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

Viewport::~Viewport() {
    glDeleteFramebuffers(1, &frame_);
    glDeleteTextures(1, &color_);
    glDeleteRenderbuffers(1, &depth_);
    glDeleteVertexArrays(1, &quad_);
    glDeleteBuffers(1, &corners_);
    glDeleteProgram(grid_);
    glDeleteProgram(floor_);
}

void Viewport::resize(int width, int height) {
    if (width == width_ && height == height_) return;
    if (!frame_) {
        glGenFramebuffers(1, &frame_);
        glGenTextures(1, &color_);
        glGenRenderbuffers(1, &depth_);
    }
    glBindTexture(GL_TEXTURE_2D, color_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, width, height, 0, GL_RGB, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindRenderbuffer(GL_RENDERBUFFER, depth_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT, width, height);
    glBindFramebuffer(GL_FRAMEBUFFER, frame_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color_, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth_);
    const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!complete) throw std::runtime_error("the viewport's framebuffer is incomplete");
    width_ = width;
    height_ = height;
}

void Viewport::render(int width, int height, const Camera& camera, std::span<const Scene> scenes, const ViewOptions& options) {
    resize(std::max(1, width), std::max(1, height));
    const Mat4 view = view_ = options.lens ? options.lens->view : camera.view();
    const Mat4 projection = projection_ = options.lens ? options.lens->projection : camera.projection(static_cast<float>(width_) / static_cast<float>(height_));
    glBindFramebuffer(GL_FRAMEBUFFER, frame_);
    glViewport(0, 0, width_, height_);
    glDisable(GL_SCISSOR_TEST);
    const Vec3& back = options.preview ? kPreviewBackground : kBackground;
    glClearColor(back[0], back[1], back[2], 1);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    if (options.grid && options.preview) draw_floor(view, projection, options.ground);
    else if (options.grid) draw_grid(view, projection, options.ground, options.axes);
    drawn_.resize(scenes.size());
    for (std::size_t i = 0; i < scenes.size(); ++i) {
        drawn_[i] = {};
        const bool there = scenes[i].edited ? !scenes[i].edited->empty() : scenes[i].asset && scenes[i].model;
        if (there) draw_model(view, options.lens ? options.lens->models : projection, scenes[i], options, drawn_[i]);
    }
    for (const Scene& s : scenes) {
        // While a part is dragged its vertices are not where it shows.
        if (s.edited && s.overlay && s.marks && !s.edited->parts_moved()) s.overlay->draw(view, projection, s.placed, width_, height_, *s.marks);
        if (s.edited && s.heat && !s.edited->parts_moved()) s.heat->draw(view, projection, s.placed, s.brush);
    }
    if (int lines = 0, models = 0; mdd_count(shapes_.get(), &lines, &models) == MDD_OK && lines + models > 0) {
        mdd_view v{};
        std::ranges::copy(view, v.view);
        std::ranges::copy(projection, v.projection);
        check(mdd_draw(lines_.get(), shapes_.get(), &v, pass_.get()), "lines", mdd_last_error());
        mdd_advance(shapes_.get(), options.seconds);
    }
    for (const Scene& s : scenes) {
        if (s.rig.empty()) continue;
        if (!rig_) rig_ = std::make_unique<RigMarks>();
        rig_->draw(product(projection, product(view, s.placed)), s.rig);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Viewport::outline(const Scene& scene, const std::vector<bool>& parts, const mdd_style& style) {
    if (!scene.asset || !scene.model) return;
    const Pickable p = posed(scene, &parts);
    const mmd_draw d = draw_of(scene, p);
    const double origin[3] = {};
    check(mdd_model(shapes_.get(), &d, origin, &style), "outline", mdd_last_error());
}

PickPass::Picture Viewport::picture() {
    if (!pick_) pick_ = std::make_unique<PickPass>();
    // Everything that decides what is where; an answer for the same number is still true.
    std::uint64_t h = 0xcbf29ce484222325;
    const auto mix = [&](const void* data, std::size_t bytes) {
        for (std::size_t i = 0; i < bytes; ++i) h = (h ^ static_cast<const unsigned char*>(data)[i]) * 0x100000001b3;
    };
    for (const Pickable& p : drawn_) {
        mix(&p.mesh, sizeof p.mesh);
        mix(&p.table, sizeof p.table);
        mix(p.joints.data(), p.joints.size() * sizeof(float));
        mix(p.parts.data(), p.parts.size() * sizeof(std::uint64_t));
        mix(p.placed.data(), sizeof p.placed);
        mix(&p.mask, sizeof p.mask);
        mix(&p.version, sizeof p.version);
    }
    return {view_, projection_, width_, height_, drawn_, h};
}

Picked Viewport::pick(const PickQuery& query) {
    const PickPass::Picture p = picture();
    return pick_->at(p, query);
}

std::optional<Picked> Viewport::hover(const PickQuery& query) {
    const PickPass::Picture p = picture();
    return pick_->soon(p, query);
}

void Viewport::draw_grid(const Mat4& camera, const Mat4& projection, float height, bool axes) {
    // The shader's ground is y = 0.
    Mat4 view = camera;
    for (std::size_t r = 0; r < 3; ++r) view[12 + r] += camera[4 + r] * height;
    const auto at = [this](const char* name) { return glGetUniformLocation(grid_, name); };
    glUseProgram(grid_);
    glUniformMatrix4fv(at("uViewMatrix"), 1, GL_FALSE, view.data());
    glUniformMatrix4fv(at("uProjectionMatrix"), 1, GL_FALSE, projection.data());
    glUniform1f(at("uGridScale"), 1);
    glUniform1f(at("uLineWidthPx"), 1);
    glUniform1f(at("uFadeDistance"), 400);
    glUniform1f(at("uMaxDistance"), 500);
    glUniform3f(at("uMinorColor"), 0.34f, 0.34f, 0.38f);
    glUniform3f(at("uMajorColor"), 0.48f, 0.48f, 0.53f);
    const Vec3 x = axes ? Vec3{0.86f, 0.34f, 0.36f} : Vec3{0.48f, 0.48f, 0.53f}, z = axes ? Vec3{0.31f, 0.45f, 0.88f} : x;
    glUniform3f(at("uAxisXColor"), x[0], x[1], x[2]);
    glUniform3f(at("uAxisZColor"), z[0], z[1], z[2]);
    glUniform3f(at("uFogColor"), kBackground[0], kBackground[1], kBackground[2]);
    glBindVertexArray(quad_);
    glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
    glBindVertexArray(0);
    glUseProgram(0);
}

void Viewport::draw_floor(const Mat4& view, const Mat4& projection, float height) {
    glDisable(GL_BLEND);
    glUseProgram(floor_);
    glUniformMatrix4fv(glGetUniformLocation(floor_, "u_viewProj"), 1, GL_FALSE, product(projection, view).data());
    glUniform1f(glGetUniformLocation(floor_, "u_height"), height);
    glUniform3f(glGetUniformLocation(floor_, "u_background"), kPreviewBackground[0], kPreviewBackground[1], kPreviewBackground[2]);
    glBindVertexArray(quad_);  // the shader makes the corners itself
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    glUseProgram(0);
    glEnable(GL_BLEND);
}

Pickable Viewport::posed(const Scene& scene, const std::vector<bool>* parts) const {
    if (scene.edited) return scene.edited->pickable(scene.placed);
    const ModelAsset& a = *scene.asset;
    Pickable p;
    p.mesh = scene.model->mesh_.get();
    p.plan = scene.model->plan_.get();
    p.table = scene.table;
    p.placed = scene.placed;
    if (scene.skin) {
        p.joints.assign(scene.skin, scene.skin + a.joint_count() * 16);
    } else {
        p.joints.resize(static_cast<std::size_t>(a.joint_count()) * 16);
        const Mat4 base = identity();
        check(cr_rig_pose(a.rig.get(), scene.clip, scene.time, nullptr, 0, nullptr, 0, base.data(), p.joints.data(), nullptr, nullptr), "pose",
              cr_last_error());
    }
    p.parts.resize(a.parts.size() / 64 + 1);
    for (std::size_t i = 0; i < a.parts.size(); ++i) {
        const bool shows = parts && i < parts->size() ? (*parts)[i] : a.parts[i].visible;
        if (shows) p.parts[i / 64] |= std::uint64_t{1} << (i % 64);
    }
    if (!scene.hidden.empty()) {
        p.mask = mmd_plan_mask(scene.model->plan_.get(), scene.hidden.data(), static_cast<std::int32_t>(scene.hidden.size()), nullptr, 0);
        check(p.mask, "vertex groups", mmd_last_error());
    }
    return p;
}

mmd_draw Viewport::draw_of(const Scene& scene, const Pickable& p) {
    if (scene.edited) return scene.edited->draw(p);
    mmd_draw d{};
    d.mesh = p.mesh;
    d.plan = p.plan;
    d.instances = 1;
    d.joints = p.joints.data();
    d.joint_count = scene.asset->joint_count();
    d.model = p.placed.data();
    d.parts = p.parts.data();
    d.part_words = static_cast<int>(p.parts.size());
    d.mask = p.mask;
    if (!scene.shapes.empty()) {
        d.weights = scene.shapes.data();
        d.weight_count = static_cast<int>(scene.shapes.size());
    }
    return d;
}

void Viewport::draw_model(const Mat4& view, const Mat4& projection, const Scene& scene, const ViewOptions& options, Pickable& drawn) {
    drawn = posed(scene, scene.parts);
    std::vector<mmd_material> materials = scene.edited ? scene.edited->materials() : scene.model->materials_;
    if (options.unrendered) {
        for (mmd_material& m : materials) {
            m.texture = 0;
            std::fill_n(m.color, 3, kGrey);
            m.color[3] = 1;
        }
    }
    mmd_view v{};
    std::ranges::copy(view, v.view);
    std::ranges::copy(projection, v.projection);
    v.ambient = 1;
    std::ranges::copy(preview_light(view), v.key_direction);
    mmd_draw d = draw_of(scene, drawn);
    d.material_count = static_cast<int>(materials.size());
    d.materials = materials.data();
    check(scene.flat ? mmd_draw_flat(pass_.get(), &v, &d, scene.flat->data(), 0) : mmd_draw_lit(pass_.get(), &v, &d), "drawing", mmd_last_error());
    if (options.wireframe) {
        const mdd_style style{{0.95f, 0.65f, 0.25f, 0.8f}, 1, 0, 0, 0};
        const double origin[3] = {};
        check(mdd_model(shapes_.get(), &d, origin, &style), "edges", mdd_last_error());
    }
}

std::vector<unsigned char> Viewport::pixels() const {
    const auto row = static_cast<std::size_t>(width_) * 3;
    std::vector<unsigned char> up(row * static_cast<std::size_t>(height_)), out(up.size());
    glBindFramebuffer(GL_FRAMEBUFFER, frame_);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width_, height_, GL_RGB, GL_UNSIGNED_BYTE, up.data());
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    for (std::size_t y = 0; y < static_cast<std::size_t>(height_); ++y) {
        std::copy_n(up.begin() + static_cast<std::ptrdiff_t>((static_cast<std::size_t>(height_) - 1 - y) * row), row,
                    out.begin() + static_cast<std::ptrdiff_t>(y * row));
    }
    return out;
}

unsigned upload_picture(const cenda::omformat::RgbaImage& image) {
    unsigned t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, image.width, image.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, image.pixels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return t;
}

unsigned Viewport::copy() const {
    unsigned t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, frame_);
    glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, 0, 0, width_, height_, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    return t;
}

std::string encode_png(int width, int height, int channels, const unsigned char* pixels) {
    std::size_t size = 0;
    void* png = tdefl_write_image_to_png_file_in_memory(pixels, width, height, channels, &size);
    if (!png) throw std::runtime_error("no memory for a PNG");
    std::string out(static_cast<const char*>(png), size);
    mz_free(png);
    return out;
}

}  // namespace mason::editor
