// The weights of one joint as colours over the model, blue 0 to red 1, and the brush that paints them. A dab sends the weights it changed, and nothing
// else.
#pragma once

#include "model/mesh_document.hpp"
#include "view/camera.hpp"

namespace mason::editor {

class WeightHeat {
public:
    WeightHeat();  // GL; throws std::runtime_error when a shader does not build
    ~WeightHeat();
    WeightHeat(const WeightHeat&) = delete;
    WeightHeat& operator=(const WeightHeat&) = delete;

    // Once a frame, before it is drawn, with the changes EditModel::follow got. joint: "" = none, all of it is blue.
    void follow(const MeshDocument& d, const MeshDocument::Changes& changes, const std::string& joint);
    // Over the picture of the model, which has its depth. brush: where it is on the mesh and how large, in the space of the model.
    struct Brush {
        Vec3 at;
        float radius;
    };
    void draw(const Mat4& view, const Mat4& projection, const Mat4& placed, const std::optional<Brush>& brush);

    std::size_t sent() const { return sent_; }  // bytes, since it was made

private:
    void rebuild(const MeshDocument& d);
    void send_weights(const MeshDocument& d);
    std::vector<float> weights(const MeshDocument& d) const;
    void send(unsigned buffer, std::size_t first, std::size_t bytes, const void* data);

    unsigned program_ = 0, mesh_ = 0, positions_ = 0, weights_ = 0, indices_ = 0, circle_ = 0, circle_points_ = 0;
    int index_count_ = 0;
    std::optional<std::string> joint_;  // that is shown; none = nothing is there yet
    std::vector<float> shown_;          // the weights on the graphics card
    std::size_t sent_ = 0;
};

}  // namespace mason::editor
