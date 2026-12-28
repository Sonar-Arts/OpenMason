#include "view/viewport.hpp"

#include "core/embedded.hpp"
#include "view/gl.hpp"

#include <miniz.h>

#include <algorithm>
#include <stdexcept>

namespace mason::editor {

namespace {

constexpr Vec3 kBackground{0.2f, 0.2f, 0.3f};
constexpr float kGrey = 0.53f;
// The engine's texture units (model shaders 30 .. 39): shadow maps have their own, so that no two samplers of different
// kinds share one.
constexpr int kSunShadowUnit = 5, kPointShadowUnit = 6, kIndirectUnit = 8;

void check(int status, const char* what, const char* why) {
    if (status < 0) throw std::runtime_error(std::string(what) + ": " + why);
}

unsigned upload(const cenda::omformat::RgbaImage& image) {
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

unsigned build(const std::string& vertex, const std::string& fragment) {
    const unsigned program = glCreateProgram();
    char log[2048] = "";
    int ok = 0;
    for (const auto& [kind, source] : {std::pair{GL_VERTEX_SHADER, &vertex}, std::pair{GL_FRAGMENT_SHADER, &fragment}}) {
        const unsigned shader = glCreateShader(static_cast<GLenum>(kind));
        const char* text = source->c_str();
        glShaderSource(shader, 1, &text, nullptr);
        glCompileShader(shader);
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok) glGetShaderInfoLog(shader, sizeof log, nullptr, log);
        else glAttachShader(program, shader);
        glDeleteShader(shader);
        if (!ok) break;
    }
    if (ok) {
        glLinkProgram(program);
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok) glGetProgramInfoLog(program, sizeof log, nullptr, log);
    }
    if (!ok) {
        glDeleteProgram(program);
        throw std::runtime_error(std::string("grid shader: ") + log);
    }
    return program;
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
        out.texture = upload(m.image);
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

    edges_.reset(mdd_pass_create(shader_source("/shaders/debug/lines.vert").c_str(), shader_source("/shaders/debug/lines.frag").c_str()));
    shapes_.reset(mdd_buffer_create());
    if (!edges_ || !shapes_) throw std::runtime_error(std::string("line shaders: ") + mdd_last_error());

    grid_ = build(shader_source("/shaders/viewer/grid.vert"), shader_source("/shaders/viewer/grid.frag"));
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

void Viewport::render(int width, int height, const Camera& camera, const Scene& scene, const ViewOptions& options) {
    resize(std::max(1, width), std::max(1, height));
    const Mat4 view = camera.view();
    const Mat4 projection = camera.projection(static_cast<float>(width_) / static_cast<float>(height_));
    glBindFramebuffer(GL_FRAMEBUFFER, frame_);
    glViewport(0, 0, width_, height_);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(kBackground[0], kBackground[1], kBackground[2], 1);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    if (options.grid) draw_grid(view, projection);
    if (scene.asset && scene.model) draw_model(view, projection, scene, options);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Viewport::draw_grid(const Mat4& view, const Mat4& projection) {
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
    glUniform3f(at("uAxisXColor"), 0.86f, 0.34f, 0.36f);
    glUniform3f(at("uAxisZColor"), 0.31f, 0.45f, 0.88f);
    glUniform3f(at("uFogColor"), kBackground[0], kBackground[1], kBackground[2]);
    glBindVertexArray(quad_);
    glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
    glBindVertexArray(0);
    glUseProgram(0);
}

void Viewport::draw_model(const Mat4& view, const Mat4& projection, const Scene& scene, const ViewOptions& options) {
    const ModelAsset& a = *scene.asset;
    std::vector<float> joints(static_cast<std::size_t>(a.joint_count()) * 16);
    const Mat4 base = identity();
    check(cr_rig_pose(a.rig.get(), scene.clip, scene.time, nullptr, 0, nullptr, 0, base.data(), joints.data(), nullptr, nullptr), "pose",
          cr_last_error());
    std::vector<std::uint64_t> parts(a.parts.size() / 64 + 1);
    for (std::size_t i = 0; i < a.parts.size(); ++i) {
        const bool shows = scene.parts && i < scene.parts->size() ? (*scene.parts)[i] : a.parts[i].visible;
        if (shows) parts[i / 64] |= std::uint64_t{1} << (i % 64);
    }
    std::vector<mmd_material> materials = scene.model->materials_;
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
    mmd_draw d{};
    d.mesh = scene.model->mesh_.get();
    d.plan = scene.model->plan_.get();
    d.instances = 1;
    d.joints = joints.data();
    d.joint_count = a.joint_count();
    d.material_count = static_cast<int>(materials.size());
    d.materials = materials.data();
    d.parts = parts.data();
    d.part_words = static_cast<int>(parts.size());
    check(mmd_draw_lit(pass_.get(), &v, &d), "drawing", mmd_last_error());
    if (options.wireframe) {
        const mdd_style style{{0.95f, 0.65f, 0.25f, 0.8f}, 1, 0, 0, 0};
        const double origin[3] = {};
        mdd_view lines{};
        std::ranges::copy(view, lines.view);
        std::ranges::copy(projection, lines.projection);
        check(mdd_model(shapes_.get(), &d, origin, &style), "edges", mdd_last_error());
        check(mdd_draw(edges_.get(), shapes_.get(), &lines, pass_.get()), "edges", mdd_last_error());
        mdd_advance(shapes_.get(), 1);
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

std::string encode_png(int width, int height, int channels, const unsigned char* pixels) {
    std::size_t size = 0;
    void* png = tdefl_write_image_to_png_file_in_memory(pixels, width, height, channels, &size);
    if (!png) throw std::runtime_error("no memory for a PNG");
    std::string out(static_cast<const char*>(png), size);
    mz_free(png);
    return out;
}

}  // namespace mason::editor
