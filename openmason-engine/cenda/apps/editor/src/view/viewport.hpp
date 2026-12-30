// A picture of models in a texture: grid, models, and lines and shapes over them. Drawn with the engine's own passes and
// shaders, in the state and with the preview light of the Java viewer. What it shows can be picked.
#pragma once

#include "model/model_asset.hpp"
#include "view/camera.hpp"
#include "view/mesh_overlay.hpp"
#include "view/pick.hpp"
#include "view/rig_marks.hpp"
#include "view/weight_heat.hpp"

#include "mason/debug_draw.h"
#include "mason/lights.h"

#include <array>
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
    bool axes = true;  // X and Z of the grid in colours
    bool preview = false;  // as the characters, graphs and animations show a model: a dark floor instead of the grid, on a dark background
    bool unrendered = false;  // plain grey, to judge the shape
    bool wireframe = false;
    float ground = 0;  // the height the grid lies at
    float seconds = 0;  // since the last picture: shapes that stay for a while are that much older then
    const Lens* lens = nullptr;  // instead of the camera
};

class EditModel;

struct Scene {
    const ModelAsset* asset = nullptr;
    const GpuModel* model = nullptr;
    const std::vector<bool>* parts = nullptr;  // which show; null = as the model says
    const cr_clip* clip = nullptr;             // null = at rest
    float time = 0;
    Mat4 placed = identity();
    const GpuPickTable* table = nullptr;  // for a model that can be picked
    const float* skin = nullptr;          // a pose of the caller's, 16 a joint, instead of the clip's
    std::span<const float> shapes{};      // the weights of its shape keys; empty = as the model says
    std::span<const char* const> hidden{};  // vertex groups that are left out
    std::optional<std::array<float, 4>> flat{};  // all of it in this colour, unlit
    // A model that is edited, instead of all this but `placed`, and what is marked on it.
    const EditModel* edited = nullptr;
    MeshOverlay* overlay = nullptr;
    const MeshMarks* marks = nullptr;
    WeightHeat* heat = nullptr;                 // over it
    std::optional<WeightHeat::Brush> brush{};
    std::span<const RigCorner> rig{};           // its bones and sockets, over everything
};

class Viewport {
public:
    Viewport();  // throws std::runtime_error when a shader does not build
    ~Viewport();
    Viewport(const Viewport&) = delete;
    Viewport& operator=(const Viewport&) = delete;

    void render(int width, int height, const Camera& camera, std::span<const Scene> scenes, const ViewOptions& options);

    // Lines, boxes, circles, a gizmo: what is added shows in the next picture, over the models, and once.
    mdd_buffer* shapes() const { return shapes_.get(); }
    // The edges of some of a model's parts. The model must live until the next picture.
    void outline(const Scene& scene, const std::vector<bool>& parts, const mdd_style& style);

    // What is there in the last picture. pick waits for the graphics card (a click), hover does not (view/pick.hpp).
    Picked pick(const PickQuery& query);
    std::optional<Picked> hover(const PickQuery& query);

    unsigned texture() const { return color_; }
    unsigned copy() const;  // the last picture as a texture of the caller's
    // The last picture, 3 bytes a pixel, top row first.
    std::vector<unsigned char> pixels() const;
    int width() const { return width_; }
    int height() const { return height_; }

private:
    void resize(int width, int height);
    void draw_grid(const Mat4& view, const Mat4& projection, float height, bool axes);
    void draw_floor(const Mat4& view, const Mat4& projection, float height);
    void draw_model(const Mat4& view, const Mat4& projection, const Scene& scene, const ViewOptions& options, Pickable& drawn);
    Pickable posed(const Scene& scene, const std::vector<bool>* parts) const;
    static mmd_draw draw_of(const Scene& scene, const Pickable& p);  // borrows from both
    PickPass::Picture picture();

    Handle<mmd_pass, mmd_pass_destroy> pass_;
    Handle<mlt_lights, mlt_lights_destroy> lights_;
    Handle<mdd_pass, mdd_pass_destroy> lines_;
    Handle<mdd_buffer, mdd_buffer_destroy> shapes_;
    unsigned grid_ = 0, floor_ = 0, quad_ = 0, corners_ = 0;
    unsigned frame_ = 0, color_ = 0, depth_ = 0;
    int width_ = 0, height_ = 0;
    Mat4 view_ = identity(), projection_ = identity();
    std::vector<Pickable> drawn_;
    std::unique_ptr<RigMarks> rig_;   // made for the first bone
    std::unique_ptr<PickPass> pick_;  // made when somebody first asks
};

unsigned upload_picture(const cenda::omformat::RgbaImage& image);  // a texture; its pixels stay sharp
std::string encode_png(int width, int height, int channels, const unsigned char* pixels);  // top row first

}  // namespace mason::editor
