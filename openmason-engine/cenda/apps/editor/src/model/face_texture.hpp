// The texture of one face of a model: which material it shows, what "Edit Texture" makes of that, and how the document somebody paints in
// and the model keep to each other. Without a window.
#pragma once

#include "model/mesh_document.hpp"
#include "paint/texture_document.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mason::editor {

// ---- Materials and the faces that show them
struct MaterialRecord {
    std::int32_t id = 0;
    std::int32_t texture = 0;
    std::int32_t layer = 0;
    bool emissive = false;
    std::uint32_t tint = 0xFFFFFFFFu;
    std::optional<std::array<float, 4>> base;
    std::string name;

    bool is_default() const { return name.empty() || name == "Default"; }  // its faces show the model's own texture
};
struct MappingRecord {
    co_face_mapping map{};
    std::int32_t flags = 0;
};

std::shared_ptr<const MeshPicture> picture_of(const paint::Pixels& pixels);  // for MeshFile::pictures
std::optional<MaterialRecord> material_at(const med_model* model, std::int32_t id);
void set_material(MeshDocument::Edit& e, const MaterialRecord& material);
std::int32_t next_material_id(const med_model* model, std::int32_t first = 101);
std::optional<MappingRecord> mapping_at(const med_model* model, std::int32_t face);
std::vector<MaterialRecord> materials_of(const med_model* model);
std::vector<MappingRecord> mappings_of(const med_model* model);
// The whole picture of a material for each of the faces.
void show_material(MeshDocument::Edit& e, const std::vector<std::int32_t>& faces, std::int32_t material);

// ---- The texture of a face
// By the size of the face: 16 pixels for a unit, even, 4 to 256 a side. None for a face that has no direction.
std::optional<std::array<int, 2>> face_texture_size(med_model* model, std::int32_t face);
std::optional<std::array<int, 2>> face_texture_size(const std::vector<float>& outline);
// x, y, z of each corner, by face; empty for a number no face has.
std::vector<std::vector<float>> face_outlines(med_model* model);
// Its corners within its rectangle of the texture, 0 .. 1: every x, then every y. Empty when it has no area.
std::vector<float> face_polygon(med_model* model, std::int32_t face);

// "Edit Texture": the face gets a material of its own, if it has none or shares it, and a picture of the face's size, if it may be resized.
// One step in the model's history, or none when all of that is so. What to paint on. Throws std::runtime_error.
std::shared_ptr<paint::TextureDocument> edit_face_texture(MeshDocument& model, std::int32_t face);

// ---- The texture of a face that is not open, for agents. Each is one step.
struct NewFaceTexture {
    std::int32_t face = 0;
    int width = 16, height = 16;
    paint::Color color = paint::kBlack;
};
// A material of its own for each of the faces. Somebody chose the size: it does not follow the face's. The ids of the materials.
std::vector<std::int32_t> create_face_textures(MeshDocument& model, const std::vector<NewFaceTexture>& faces);
void paint_material(MeshDocument& model, const std::string& label, std::int32_t material, const paint::Pixels& pixels);
// To the nearest pixels; every face with this material shows it. From then on the size does not follow the face's. False when it had this size.
bool resize_face_texture(MeshDocument& model, std::int32_t face, int width, int height);

// An open face and its model.
//
// The rule for their two histories: strokes are steps of the texture. The model has all that was painted since something else was done to it
// as one step, "Paint Face n", and takes that back when the texture is undone to where it began. When the model is undone or redone, the
// texture goes through its own steps to the picture the model shows then; a picture it never had replaces it and ends its history.
class PaintedFace {
public:
    PaintedFace(const std::shared_ptr<MeshDocument>& model, std::int32_t face, std::shared_ptr<paint::TextureDocument> texture);

    std::shared_ptr<MeshDocument> model() const { return model_.lock(); }
    const std::shared_ptr<paint::TextureDocument>& texture() const { return texture_; }
    std::int32_t face() const { return face_; }  // edits of the model may give it another number
    std::int32_t material() const { return material_; }

    // The model shows another picture than it got from here: what is under way in the texture has to end before follow().
    bool behind() const;
    enum class Now {
        same,
        live,  // the picture on the graphics card has to be the texture's; the model does not know it, or has that picture already
        gone   // the model, the face, or the material it had
    };
    // Once a frame. painting: in the middle of a stroke, which is not the model's yet.
    Now follow(bool painting);
    // False when it has this size.
    bool resize(int width, int height);

private:
    std::shared_ptr<const MeshPicture> picture(const MeshDocument& m) const;
    bool find_face(const MeshDocument& m);
    void go_along();
    void replace(paint::Pixels pixels);
    bool give(MeshDocument& m, const paint::Pixels& now);
    bool is(const paint::Pixels& now, const std::shared_ptr<const MeshPicture>& picture) const;

    std::weak_ptr<MeshDocument> model_;
    std::shared_ptr<paint::TextureDocument> texture_;
    std::int32_t face_, material_;
    std::shared_ptr<const MeshPicture> has_, began_;  // what the model shows; the same before its last "Paint Face n"
    // The texture began with this picture, but shows nothing of it beside the face.
    std::shared_ptr<const MeshPicture> first_;
    std::shared_ptr<const paint::Pixels> first_shown_;
    std::uint64_t given_ = 0, shown_ = 0;             // revisions of the texture: that the model has, that is on the graphics card
    std::int64_t looked_ = -1, painted_ = -1;         // revisions of the model: where the face was found, after its last "Paint Face n"
};

}  // namespace mason::editor
