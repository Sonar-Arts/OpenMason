// Paints a laid-out document (docs/ui-program/ui-runtime.md section 11): the rects are the ones layout placed and hits
// test, in the same order. The game's own things (draw providers, theme surfaces, symbols and widgets) draw through
// the host on the same surface, under the clips, transforms and layers of their element.
#pragma once

#include "input.hpp"
#include "ui_text_layout.hpp"

#include <functional>
#include <limits>
#include <optional>
#include <set>
#include <span>
#include <string>

namespace mason::ui {

// One thing the host draws, or prepares.
struct HostDraw {
    enum class Kind { kProvider, kSurface, kSymbol, kWidget } kind;
    const std::string& name;  // the provider's id, the theme's name, the widget's type
    const Element& element;
    Rect rect;
    float scale;
    uint32_t color = 0;   // symbols
    uint32_t shadow = 0;  // symbols: of the pass 1 px down-right; 0: none
};
enum class HostAnswer { kDone, kUnknown, kFailed };  // unknown: the host has nothing of that name

// What the input part knows of a text field, for one frame. Positions are in `shown`.
struct FieldState {
    std::u16string shown;  // the preedit included, a password masked
    float scroll_x = 0;
    std::size_t selection_start = 0, selection_end = 0;  // equal: nothing to show
    bool composing = false;
    std::size_t preedit_start = 0, preedit_end = 0;
    std::optional<std::size_t> caret;  // none: not visible now
};

// What a Canvas's script drew this frame.
struct CanvasCommands {
    std::span<const float> floats;
    std::span<const std::string> strings, textures;  // what commands name by index
};

struct PaintHost {
    // Draws on `surface` with whatever is in force there; restores nothing, the painter does. `problem` says what failed.
    std::function<HostAnswer(mp_surface& surface, const HostDraw& what, std::string& problem)> draw;
    // A provider's GL work before the frame.
    std::function<HostAnswer(const HostDraw& what, std::string& problem)> prepare;
    // None: a field nobody has edited, which shows its value.
    std::function<std::optional<FieldState>(const Element& field, const TextFieldGeometry& geometry, const TextLine& line)> field;
    std::function<std::optional<CanvasCommands>(const Element& canvas)> canvas;
};

struct PaintFrame {
    double clock = 0;             // UI time in seconds, which animated sprites follow
    bool reduced_motion = false;  // sprites hold their still region
    const Tooltip* tooltip = nullptr;
    float tooltip_scale = 1;  // the host's UI scale; a document may be laid out at another
};

// Sprites that move on their own: repaint `area` at UI time `at`.
struct NextChange {
    double at = std::numeric_limits<double>::infinity();
    Rect area;
};

// A number as a script canvas writes it: at most 6 decimals, halves away from zero.
std::string decimal(float value, int decimals);

class Painter {
public:
    Painter(Instance& ui, Assets& assets, Texts& texts, PaintHost host) : ui_(ui), assets_(assets), texts_(texts), host_(std::move(host)) {}

    std::set<std::string, std::less<>> provider_widgets;  // of the host's theme: types whose `provider` property names a draw provider

    // Every provider that will paint does its GL work. After layout, before the frame opens.
    void prepare();
    NextChange paint(mp_surface& surface, const PaintFrame& frame);
    // The element's draw provider. The host calls it back for a widget it is painting, at the widget's chosen moment.
    void draw_provider(const Element& e);

private:
    void entry(const PaintEntry& entry);
    void prepare(const Element& e, const Rect& clip);
    void subtree(const Element& e);
    void own(const Element& e, bool lone);
    void content(const Element& e, bool styled_background, bool auto_surface);
    void image(const Element& e, const std::string* reference, sk_sp<SkImageFilter> filter = nullptr);
    void surface(const Element& e, const std::string& name);
    void symbol(const Element& e, const std::string& name);
    void label(const Element& e);
    void text_field(const Element& e, bool styled_background);
    void script_canvas(const Element& e);
    void border(const Element& e, float radius);
    void scrollbars(const Element& e);
    void status(const Element& e);
    void placeholder(const Rect& r);
    void tooltip(const Tooltip& t);

    const std::string* provider_of(const Element& e) const;
    // Asks the host and restores the canvas; reports what fails.
    HostAnswer ask(const HostDraw& what);
    void report(Diagnostic::Severity severity, const char* code, const Element& e, const std::string& name, std::string message);
    void note(double at, const Rect& area);
    float px(const Element& e, std::string_view property) const { return e.computed.length(property).px(scale_, 0); }

    // When a play-once sprite started: with the element that shows it, and again when that one shows another.
    struct Start {
        std::optional<Sprite> sprite;
        double at = 0;
    };

    Instance& ui_;
    Assets& assets_;
    Texts& texts_;
    PaintHost host_;
    PerElement<Start> starts_;
    std::set<std::string> reported_;
    // Of the frame being painted.
    mp_surface* surface_ = nullptr;
    SkCanvas* canvas_ = nullptr;
    PaintFrame frame_;
    NextChange next_;
    float scale_ = 1;
    SpritePaint lone_;  // a lone image's own tint and opacity
};

}  // namespace mason::ui
