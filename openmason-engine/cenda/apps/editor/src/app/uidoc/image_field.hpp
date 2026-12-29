// The field for a picture of a UI document (`background-image`, `Image.source`): text, a picker of its textures and of every sprite and skin of its
// sprite sheets, files of the project to add, and buttons that open the texture in the Texture Editor or the sheet in the Sprites panel. Java: ImagePicker.
#pragma once

#include "app/uidoc/shared.hpp"
#include "app/uidoc/value_fields.hpp"

namespace mason::editor::uiwork {

class ImageField {
public:
    explicit ImageField(Shared& shared) : s_(shared) {}
    // Several items below each other: where one follows on the same line, put a group around it. A pick that needs a new row in the table of
    // dependencies adds it first, as a step of its own.
    fields::Result draw(const std::string& id, const fields::Authored& authored, const fields::Maybe& effective, float width);

private:
    void buttons(const std::string& ref);
    std::optional<fields::Result> popup(const std::string* current);
    std::optional<fields::Result> add(const ProjectImage& file);
    void new_sheet(const std::string& texture);

    Shared& s_;
    std::vector<ImageChoice> choices_;
    ArchivePtr choices_of_;  // null: look again
    std::uint64_t choices_epoch_ = 0;
    std::vector<ProjectImage> files_;
    double scanned_at_ = -1e9;
};

}  // namespace mason::editor::uiwork
