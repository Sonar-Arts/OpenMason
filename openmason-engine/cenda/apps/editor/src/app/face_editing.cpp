#include "app/face_editing.hpp"

#include <algorithm>
#include <utility>

namespace mason::editor {

using paint::TextureDocument;

namespace {

bool is(const PaintedFace& f, const TextureDocument& texture) { return f.texture().get() == &texture; }

}  // namespace

FaceEditing::FaceEditing(MeshWorkspace& models, TextureWorkspace& textures, SaveFlow& saving, std::function<void()> on_open)
    : textures_(textures), saving_(saving), on_open_(std::move(on_open)) {
    models.on_edit_face = [this](const std::shared_ptr<OpenMesh>& model, int face) { open(model, face); };
    textures_.on_face_closed = [this](const TextureDocument& t) { closed(t); };
    textures_.on_resize_face = [this](const TextureDocument& t, int width, int height) { resize(t, width, height); };
}

void FaceEditing::open(const std::shared_ptr<OpenMesh>& model, int face) {
    const auto open = std::ranges::find_if(faces_, [&](const PaintedFace& f) { return f.model() == model && f.face() == face; });
    if (open != faces_.end()) {
        textures_.documents()->activate(open->texture().get());
    } else {
        auto texture = edit_face_texture(*model, face);
        faces_.emplace_back(model, face, texture);
        textures_.add(std::move(texture));
    }
    on_open_();
}

PaintedFace::Now FaceEditing::follow(PaintedFace& face) {
    const bool painted = textures_.painter().texture() == face.texture().get();
    if (painted && face.behind()) textures_.settle();
    const PaintedFace::Now now = face.follow(painted && textures_.unsettled());
    if (now == PaintedFace::Now::live) {
        const auto model = std::static_pointer_cast<OpenMesh>(face.model());
        if (model->gpu) model->gpu->show_picture(face.material(), *face.texture()->layers().composite());
    }
    return now;
}

void FaceEditing::follow() {
    std::vector<std::shared_ptr<TextureDocument>> gone;
    std::erase_if(faces_, [&](PaintedFace& f) {
        if (follow(f) != PaintedFace::Now::gone) return false;
        gone.push_back(f.texture());
        return true;
    });
    for (const auto& t : gone) textures_.close_face(*t);
    if (!to_save_.empty()) saving_.save(std::exchange(to_save_, {}));
}

// Several may close at once: their models are saved together, after the frame.
void FaceEditing::closed(const TextureDocument& texture) {
    const auto face = std::ranges::find_if(faces_, [&](const PaintedFace& f) { return is(f, texture); });
    if (face == faces_.end()) return;
    follow(*face);
    const auto model = face->model();
    if (model && (asks_ || !model->path().empty()) && !std::ranges::contains(to_save_, model)) to_save_.push_back(model);
    faces_.erase(face);
}

void FaceEditing::close(const std::shared_ptr<TextureDocument>& texture) {
    asks_ = false;
    textures_.let_go({texture});
    asks_ = true;
}

void FaceEditing::resize(const TextureDocument& texture, int width, int height) {
    const auto face = std::ranges::find_if(faces_, [&](const PaintedFace& f) { return is(f, texture); });
    if (face == faces_.end()) return;
    textures_.settle();
    if (const auto model = std::static_pointer_cast<OpenMesh>(face->model())) model->attempt([&] { face->resize(width, height); });
}

}  // namespace mason::editor
