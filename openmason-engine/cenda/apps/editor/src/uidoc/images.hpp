// The images of UI documents: what an image field can show, the textures and sprite sheets of the project, and the steps that add,
// make and save sheets. Pixels stay in the Texture Editor's files; a sheet only knows regions of them.
#pragma once

#include "assets.hpp"
#include "sprites.hpp"
#include "uidoc/project.hpp"

namespace mason::editor::uidoc {

struct ImageChoice {
    std::string ref;    // what is written: "id" or "sheet#name"
    std::string group;  // "Textures", or the sheet
    std::string label;
    ui::DependencyKind kind = ui::DependencyKind::kTexture;
    bool skin = false;  // regions by state
};
// The textures of the table, then the sprites and skins of every sheet that is found.
std::vector<ImageChoice> image_choices(const author::Archive& doc, const author::Sources& sources);
std::optional<author::SpriteSheet> find_sheet(const author::Resolver& resolver, const std::string& sheet);  // none: not there, or broken

struct ProjectImage {
    fs::path path;
    std::string relative;
    ui::DependencyKind kind = ui::DependencyKind::kTexture;
    std::string id;  // that it gets in a document
};
std::vector<ProjectImage> project_images(const ProjectContext& project);  // by path
std::optional<ui::DependencyKind> image_kind(std::string_view file_name, const Containers& known);  // none: no image
// By convention, else "project:<path>".
std::string image_id(const ProjectContext& project, const fs::path& file, ui::DependencyKind kind);

// Steps for a document. Those that read files now throw std::runtime_error, or Refused.
Command add_image(const ProjectContext& project, const ProjectImage& file);
Command add_sheet(const ProjectContext& project, const ProjectImage& sheet);  // with its texture
// An empty sheet for a texture of the document, in the file its id stands for; one that is there is taken as it is.
Command new_sheet(const author::Archive& doc, const ProjectContext& project, const std::string& texture);
Command save_sheet(const std::string& sheet, const author::SpriteSheet& content, const ProjectContext& project);
author::SpriteSheet read_sheet(const fs::path& file);  // throws std::runtime_error

struct EditableTexture {
    std::string texture;     // its id; "": none
    fs::path file;           // empty: `problem` says why there is none
    bool container = false;  // a file of the game: its .omt is what is edited
    std::string problem;
    bool ok() const { return !file.empty(); }
};
EditableTexture editable_texture(const author::Archive& doc, const std::string& ref, const ProjectContext& project);

}  // namespace mason::editor::uidoc
