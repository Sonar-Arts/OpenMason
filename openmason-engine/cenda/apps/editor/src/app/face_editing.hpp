// The faces of models that are open in the Texture Editor: "Edit Texture" opens one, what is painted shows on the model at once, and
// closing one saves the model, as in the Java editor. How the two histories go together: model/face_texture.hpp.
#pragma once

#include "app/mesh_workspace.hpp"
#include "app/texture_workspace.hpp"
#include "model/face_texture.hpp"

namespace mason::editor {

class FaceEditing {
public:
    // Sets what the two workspaces ask for. on_open: the Texture Editor comes to the front.
    FaceEditing(MeshWorkspace& models, TextureWorkspace& textures, SaveFlow& saving, std::function<void()> on_open);
    FaceEditing(const FaceEditing&) = delete;
    FaceEditing& operator=(const FaceEditing&) = delete;

    // Brings the texture of this face to the front, opened if it is not. Throws std::runtime_error.
    void open(const std::shared_ptr<OpenMesh>& model, int face);
    void follow();  // once a frame, after the workspaces
    // For an agent: a model that has a file is saved there, any other stays unsaved. Nobody is asked for a place.
    void close(const std::shared_ptr<paint::TextureDocument>& texture);
    const std::vector<PaintedFace>& faces() const { return faces_; }

private:
    PaintedFace::Now follow(PaintedFace& face);
    void closed(const paint::TextureDocument& texture);
    void resize(const paint::TextureDocument& texture, int width, int height);

    TextureWorkspace& textures_;
    SaveFlow& saving_;
    std::function<void()> on_open_;
    std::vector<PaintedFace> faces_;
    std::vector<std::shared_ptr<Savable>> to_save_;
    bool asks_ = true;  // where a model without a file goes
};

}  // namespace mason::editor
