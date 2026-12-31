// What a plugin says about the UI of the game the editor works for (contract kind `uiHosts`, openmason-engine/docs/plugins.md): the game
// itself does not run here.
#pragma once

#include "uidoc/host_look.hpp"
#include "uidoc/looks.hpp"
#include "uidoc/project.hpp"
#include "uidoc/stage.hpp"
#include "uidoc/widgets.hpp"

namespace mason::editor::uidoc {

// The widgets of games, by every plugin. publish() puts them in place of those before (widgets.hpp), from the thread of the window.
struct GameWidgets {
    std::vector<Widget> widgets = {};
    WidgetAliases aliases = {};
    std::vector<std::string> provider_widgets = {};  // types whose `provider` names a draw provider

    // What cannot be read is logged and left out.
    static GameWidgets of(const Contributions& known);
    void publish() const { set_game_widgets(widgets, aliases); }
};

class GameUi {
public:
    // Of the active target. Widgets, surfaces, symbols and texture files are those of every plugin, whatever the target is. What cannot
    // be read is logged and left out. `known` and `targets` have to outlive it and everything it gives.
    GameUi(const Contributions& known, const GameTargets& targets);

    // For documents and their assets: what the game ships and offers.
    const Game& game() const { return game_; }

    // For documents that run: its font and what it paints. It may be kept, and used from any thread.
    HostLook look() const;
    // The bytes of that font: the game's, else the editor's.
    const std::string& font() const { return font_; }
    // The game's own data for a document that declares one of its contracts; none for others, or when the game has none.
    std::optional<StageGame::Fixture> fixture(const author::Archive& document) const;

    // What a picker offers for -sb-surface and -sb-symbol, sorted; empty for any other property.
    std::vector<std::string> theme_names(std::string_view property) const;

    const std::vector<Widget>& widgets() const { return widgets_.widgets; }
    const WidgetAliases& widget_aliases() const { return widgets_.aliases; }
    void publish() const { widgets_.publish(); }

private:
    Game game_;
    std::string font_;
    std::optional<StageGame::Fixture> fixture_;
    GameWidgets widgets_;
    struct Painters {
        std::vector<std::shared_ptr<Looks>> all;
        std::shared_ptr<Looks> own;  // of the active target: only its draw providers are asked
    };
    std::shared_ptr<const Painters> painters_;
    Typeface typeface_;
};

// The one of the active target: read when it is first asked for, and again after forget(), which is to be called when the target or its
// folder changes (GameTargets::on_change).
class GameUis {
public:
    GameUis(const Contributions& known, const GameTargets& targets) : known_(known), targets_(targets) {}
    const std::shared_ptr<const GameUi>& now();  // published
    void forget() { now_.reset(); }

private:
    const Contributions& known_;
    const GameTargets& targets_;
    std::shared_ptr<const GameUi> now_;
};

}  // namespace mason::editor::uidoc
