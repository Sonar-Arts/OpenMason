#include "app/uidoc/ui_thumbnails.hpp"

#include "uidoc/picture.hpp"

namespace mason::editor::uiwork {

namespace {

// The folder above the "UI" that holds the file: the project's. Empty: it is in none.
fs::path project_of(const fs::path& file) {
    std::error_code ec;
    for (fs::path p = fs::absolute(file, ec).parent_path(); p.has_relative_path(); p = p.parent_path()) {
        if (to_utf8(p.filename()) == uidoc::kUiFolder) return p.parent_path();
    }
    return {};
}

}  // namespace

Thumbnails::Maker ui_thumbnails(std::shared_ptr<const uidoc::GameUi> game) {
    return [game = std::move(game), widgets = uidoc::widget_table()](const fs::path& file, std::string bytes) -> Thumbnails::Content {
        const uidoc::ProjectContext project([root = project_of(file)] { return root; }, [&] { return &game->game(); });
        return uidoc::thumbnail_of(bytes, {.sources = project.sources(), .textures = game->game().textures, .look = game->look(), .widgets = widgets});
    };
}

}  // namespace mason::editor::uiwork
