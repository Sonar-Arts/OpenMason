// Small pictures of UI documents for the project browser: painted as the game would, with its font and its own looks.
#pragma once

#include "app/thumbnails.hpp"
#include "uidoc/game_ui.hpp"

namespace mason::editor::uiwork {

// For Thumbnails::set_maker("omui", ...). It keeps the game, and paints on any thread; another game needs another one. Made on the thread of
// the window.
Thumbnails::Maker ui_thumbnails(std::shared_ptr<const uidoc::GameUi> game);

}  // namespace mason::editor::uiwork
