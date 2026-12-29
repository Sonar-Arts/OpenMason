// The things a game paints itself in its UI documents, for an editor that cannot run the game: a plugin's Lua script (openmason-engine/
// docs/plugins.md, "UI hosts") that paints the game's surfaces, symbols, widgets and draw providers with the calls of mason/paint.h.
#pragma once

#include "uidoc/paint_objects.hpp"

#include <functional>
#include <vector>

namespace mason::editor::uidoc {

class Looks {
public:
    enum class Kind { surface, symbol, widget, provider };
    using ReadFile = std::function<std::optional<std::string>(std::string_view path)>;
    struct Files {
        ReadFile read;             // of the game's resources
        Containers textures = {};  // its own texture files
        Typeface font = {};        // null: the editor's
    };
    struct Box {
        float x = 0, y = 0, width = 0, height = 0;  // device pixels
    };
    struct Task {
        Kind kind;
        std::string_view name;
        Box box;
        float scale = 1;                  // device pixels a logical one
        std::uint32_t color = 0, shadow = 0;  // of a symbol; no shadow: 0
        // About the element, asked only when the script asks: "prop", "custom" (a custom style property) with a name -> its value;
        // "state", "class" with a name -> whether it has it; "provider" paints the draw provider a widget names.
        std::function<ui::Value(std::string_view what, const std::string& name)> element = {};
    };

    // Runs the script. Throws std::runtime_error when that fails. `file`: what messages call it.
    Looks(const std::string& script, std::string file, Files files);
    ~Looks();
    Looks(const Looks&) = delete;
    Looks& operator=(const Looks&) = delete;

    // The names it paints, sorted, without the short ones.
    const std::vector<std::string>& names(Kind kind) const;
    bool paints(Kind kind, std::string_view name) const;  // by a name or a short one

    // Paints on the surface under its current matrix and clip, which are as before afterwards. False: it paints nothing of that name.
    // Throws std::runtime_error when the script fails or takes too long; then it is not asked for that again. From any thread.
    bool paint(mp_surface& surface, const Task& task);

    // What time it is for what moves by itself; the system's clock unless a test says something else.
    struct Time {
        double seconds;       // since the editor started
        std::int64_t millis;  // since 1970
    };
    std::function<Time()> time;

private:
    struct State;
    std::unique_ptr<State> state_;
};

}  // namespace mason::editor::uidoc
