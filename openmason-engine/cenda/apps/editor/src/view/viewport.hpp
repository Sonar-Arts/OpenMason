// A picture of a model in a texture: grid, model, edges. Drawn with the engine's own passes and shaders, in the state and
// with the preview light of the Java viewer.
#pragma once

#include "model/model_asset.hpp"
#include "view/camera.hpp"

#include "mason/debug_draw.h"
#include "mason/lights.h"

#include <memory>

namespace mason::editor {

// A model on the GPU. Needs the GL context, also to go.
class GpuModel {
public:
    explicit GpuModel(const ModelAsset& asset);
    ~GpuModel();
    GpuModel(const GpuModel&) = delete;
    GpuModel& operator=(const GpuModel&) = delete;

private:
    friend class Viewport;
    Handle<mmd_mesh, mmd_mesh_destroy> mesh_;
    Handle<mmd_plan, mmd_plan_destroy> plan_;
    std::vector<mmd_material> materials_;
};

struct ViewOptions {
    bool grid = true;
    bool unrendered = false;  // plain grey, to judge the shape
    bool wireframe = false;
};

struct Scene {
    const ModelAsset* asset = nullptr;
    const GpuModel* model = nullptr;
    const std::vector<bool>* parts = nullptr;  // which show; null = as the model says
    const cr_clip* clip = nullptr;             // null = at rest
    float time = 0;
};

class Viewport {
public:
    Viewport();  // throws std::runtime_error when a shader does not build
    ~Viewport();
    Viewport(const Viewport&) = delete;
    Viewport& operator=(const Viewport&) = delete;

    void render(int width, int height, const Camera& camera, const Scene& scene, const ViewOptions& options);
    unsigned texture() const { return color_; }
    // The last picture, 3 bytes a pixel, top row first.
    std::vector<unsigned char> pixels() const;
    int width() const { return width_; }
    int height() const { return height_; }

private:
    void resize(int width, int height);
    void draw_grid(const Mat4& view, const Mat4& projection);
    void draw_model(const Mat4& view, const Mat4& projection, const Scene& scene, const ViewOptions& options);

    Handle<mmd_pass, mmd_pass_destroy> pass_;
    Handle<mlt_lights, mlt_lights_destroy> lights_;
    Handle<mdd_pass, mdd_pass_destroy> edges_;
    Handle<mdd_buffer, mdd_buffer_destroy> shapes_;
    unsigned grid_ = 0, quad_ = 0, corners_ = 0;
    unsigned frame_ = 0, color_ = 0, depth_ = 0;
    int width_ = 0, height_ = 0;
};

std::string encode_png(int width, int height, int channels, const unsigned char* pixels);  // top row first

}  // namespace mason::editor
