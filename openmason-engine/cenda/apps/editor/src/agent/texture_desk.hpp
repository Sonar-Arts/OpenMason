// The Texture Editor, as tools see it: the textures that are open there, the hand that paints, and the palettes.
#pragma once

#include "agent/tool.hpp"
#include "model/mesh_document.hpp"
#include "paint/painter.hpp"
#include "paint/palette.hpp"

#include <memory>
#include <string>
#include <vector>

namespace mason::editor::agent {

class TextureDesk {
public:
    virtual ~TextureDesk() = default;

    using Texture = std::shared_ptr<paint::TextureDocument>;
    virtual DocumentSet& documents() = 0;  // textures alone, in the order of their tabs
    Texture front();                       // null: nothing is open
    // What agents call one, for as long as it is open: "t1", in the order they were opened.
    std::string id_of(const Texture& texture);
    Texture find(std::string_view id);  // null: there is none

    virtual bool shown() = 0;  // somebody can see it
    // What is painted is no step yet: in the middle of a stroke, or noise that is tried. Nothing else may edit then.
    virtual bool busy() = 0;
    virtual void settle() = 0;  // what floats over the texture in front is put down

    // ---- Each brings the Texture Editor to the front, and what was opened to the front there.
    virtual void create(int width, int height) = 0;
    virtual bool open(const fs::path& omt, std::string* error) = 0;
    virtual void open_face(const std::shared_ptr<MeshDocument>& model, int face) = 0;  // "Edit Texture". Throws std::runtime_error
    virtual void show() = 0;
    // As it is, without asking: a face's model is saved when it has a file, anything else that is unsaved is lost.
    virtual void close(const Texture& texture) = 0;
    virtual void saved(const Texture& texture) = 0;  // it was: whoever shows the file has to know

    // ---- Open faces and their models
    virtual void flush() = 0;  // what was painted is the model's, and the other way round
    virtual void resize_face(const Texture& texture, int width, int height) = 0;

    // ---- What is painted with
    virtual paint::Painter& painter() = 0;
    virtual void take_color(paint::Color c) = 0;
    virtual const paint::Palettes& palettes() = 0;
    virtual void set_palettes(paint::Palettes palettes) = 0;  // and keeps them

private:
    std::vector<std::pair<std::weak_ptr<paint::TextureDocument>, std::string>> ids_;
    int opened_ = 0;
    void name_all();
};

// The one with this id, else the one in front. Throws Refusal.
TextureDesk::Texture need_texture(TextureDesk* desk, const std::optional<std::string>& id);
// The same for an edit: nobody paints on it now, and nothing floats over it.
TextureDesk::Texture need_texture_to_edit(TextureDesk* desk, const std::optional<std::string>& id);
// For undo and redo with the domain "texture": false when there is nothing to take back.
bool step_texture(TextureDesk* desk, bool redo);

}  // namespace mason::editor::agent
