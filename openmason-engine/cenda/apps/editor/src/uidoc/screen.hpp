// A document that runs: the native runtime (mason/ui.h) with everything it asks its host for. Without a window; it is painted on whatever
// surface it is given. One thread at a time.
#pragma once

#include "script.hpp"
#include "uidoc/fixtures.hpp"
#include "uidoc/host_look.hpp"
#include "uidoc/widgets.hpp"

namespace mason::editor::uidoc {

class Screen;

// One element of a running document, or none. A reload makes all of them anew: asking one that is not in the tree any more throws
// std::invalid_argument.
class Element {
public:
    Element() = default;
    explicit operator bool() const { return about_ != nullptr; }
    friend bool operator==(const Element& a, const Element& b) { return a.about_ == b.about_; }

    const std::string& key() const { return about_->key; }  // ids joined through component instances: "resume/label"
    const std::string& id() const { return about_->id; }
    const std::string& name() const { return about_->name; }  // "": none
    const std::string& type() const { return about_->type; }
    const std::string& component() const { return about_->component; }  // it was made in; "": the document
    std::string label() const { return name().empty() ? id() : name(); }

    bool alive() const;
    Element parent() const;
    std::vector<Element> children() const;

    // Where it is now, in device pixels.
    ui::Rect rect() const;         // where it is painted and hit
    ui::Rect layout_rect() const;  // before scrolling and moving
    ui::Rect bounds() const;       // everything it paints, after its transforms
    struct Scroll {
        float x = 0, y = 0, max_x = 0, max_y = 0;
    };
    Scroll scroll() const;
    void scroll_to(float x, float y) const;
    void scroll_into_view() const;
    bool visible() const;
    bool collapsed() const;
    bool enabled() const;  // it and what it is in

    std::vector<std::string> classes() const, states() const;
    bool has_state(std::string_view state) const;
    void set_state(const std::string& state, bool on) const;

    // What it shows: animation over what scripts wrote over bindings over overrides over the document; `property` without the widget's
    // own is the fallback of its type.
    ui::Value prop(const std::string& property) const;
    std::string text(const std::string& property) const;  // "" for anything else
    ui::ComputedStyle style() const;
    ui::ComputedStyle base_style() const;  // without animations
    // Of one layer ("override", "binding", "local", "animation"); null: that leaves it alone.
    ui::Value layer_prop(const char* layer, const std::string& property) const;
    ui::Value layer_style(const char* layer, const std::string& property) const;
    bool write_prop(const std::string& property, const ui::Value& value) const;  // as scripts write; false: refused
    bool write_style(const std::string& property, const ui::Value& value) const;
    void clear_style(const std::string& property) const;  // what was written so
    bool bound(const std::string& target) const;          // "prop:text"
    std::optional<ui::BindingStatus> binding(const std::string& target) const;

private:
    friend class Screen;
    struct About {
        Screen* screen;
        double handle;
        std::string key, id, name, type, component;
    };
    explicit Element(std::shared_ptr<const About> about) : about_(std::move(about)) {}
    ui::Value call(const char* operation, ui::Array more = {}) const;
    ui::Value fact(const char* name) const;

    std::shared_ptr<const About> about_;
};

// Why an element looks as it does: the rules that fit it, and which declaration of each property wins.
struct StyleTrace {
    enum class Layer { rule, inline_style, override_style, binding, local, animation };
    struct Rule {
        std::string sheet;    // "demo:ui/screen#main" of one in an archive, or the id of a dependency
        int index = 0;        // in the sheet
        std::string selector;
        int specificity = 0, rank = 0;
        ui::ValueMap style;
    };
    struct Winner {
        Layer layer = Layer::rule;
        int rule = -1;  // in `rules`, of a rule
        ui::Value value;
    };
    std::vector<Rule> rules;  // the strongest last
    std::map<std::string, Winner, std::less<>> winners;

    bool contributes(int rule) const;
    bool overridden(int rule, std::string_view property) const;
};

struct ScriptDiagnostic {
    ui::Diagnostic::Severity severity = ui::Diagnostic::Severity::kError;
    std::string code;   // "SYNTAX", "HANDLER_DISABLED": as the Java UiScriptDiagnostic.Code
    std::string chunk;  // "pause.lua", "stonebreak:ui/scripts/common", "behaviors.graph.lua"
    int line = 0;       // 0: unknown
    std::string element, message;  // the message may go on with a traceback
    std::string node;   // of a graph, that it comes from: "behaviors#count", "behaviors#fn:f/print"

    static ScriptDiagnostic of(const ui::ScriptDiagnostic& d);  // of the checker (script_check.hpp)
    std::string location() const;  // "pause.lua:12"
    std::string headline() const;  // the first line of the message, without the place
    std::string text() const;      // all of it in one line
};

struct Clipboard {  // unset: one that only documents see
    std::function<std::string()> read = {};
    std::function<void(const std::string&)> write = {};
};

struct ScreenOptions {
    author::Sources sources = {};
    Containers textures = {};  // the game's own texture files
    HostLook look = {};
    ui::Value widgets = {};  // widget_table() of before, for a screen on another thread than the window's; null: that of now
    // With one the document runs: its data, scripts and graphs. Without, it only shows.
    std::shared_ptr<Fixtures> fixtures = {};
    bool scripts = true;       // with fixtures
    bool graph_debug = false;  // graphs can be watched and stopped
    std::optional<ui::ScriptOptions> script_limits = {};  // none: the game's for such a document
    // What a script asks for beyond its document: "ui.sound(click)", "ui.navigate(settings)", "ui.close()". Unset: there is nothing.
    std::function<void(const std::string& what)> request = {};
    Clipboard clipboard = {};
};
ui::ScriptOptions script_limits(const author::Archive& document);  // the game's for it

class Screen {
public:
    // Throws std::runtime_error when it cannot run, on a platform without libmason_paint always.
    Screen(ArchivePtr document, ScreenOptions options);
    Screen(std::shared_ptr<const author::SbuiArchive> exported, ScreenOptions options);
    ~Screen();
    Screen(const Screen&) = delete;
    Screen& operator=(const Screen&) = delete;

    const ArchivePtr& document() const { return document_; }
    std::uint64_t serial() const { return serial_; }  // no two screens have the same
    AssetsInUse& assets() { return *assets_; }
    Fixtures* fixtures() const { return options_.fixtures.get(); }

    // Those whose key is still there go on with what they are doing. Refuses nothing: what is wrong is among the diagnostics.
    ui::ReloadReport reload(ArchivePtr document);

    // --- Elements ---
    Element root();
    Element find(std::string_view key);  // none: not there
    std::vector<Element> elements();     // parents first
    std::vector<Element> select(const std::string& selector);  // throws std::invalid_argument for one that does not parse
    // What made it: of the document, or of the component it is in. Null: it was made at run time.
    const ui::Node* node(const Element& element);
    const Widget* widget(const Element& element) const { return find_widget(element.type()); }
    StyleTrace trace(const Element& element);
    Element hit(float x, float y);  // what takes the pointer there
    // The topmost one that is `eligible`, whether or not it takes the pointer.
    Element hit_design(float x, float y, std::function<bool(const Element&)> eligible);

    // --- Frames: advance, layout, paint ---
    void set_metrics(const ui::Metrics& metrics);
    const ui::Metrics& metrics() const { return metrics_; }
    void update();                            // what changed, without input and scripts
    void layout(const ui::Metrics& metrics);  // with everything that follows it
    void frame(double seconds);               // UI time passes: animations, scripts
    void advance_clock(double seconds);       // only animations
    double clock();
    bool animating();
    bool needs_update();  // something changed that no layout() has seen yet, a pose of an animation too
    ui::Rect take_dirty_region();  // what has to be painted again
    void paint(mp_surface& surface, float tooltip_scale = 1);
    void set_subpixel_animation(bool on);
    void set_preferences(bool reduced_motion, float text_scale);

    // --- Input, in device pixels and GLFW's codes. True: the document took it ---
    void tick(double seconds);  // the clock of input: tooltips, a held button, the caret
    void sync_input();
    bool pointer_move(float x, float y);
    void pointer_leave();
    bool pointer_down(float x, float y, int button = 0, int mods = 0);
    bool pointer_up(float x, float y, int button = 0, int mods = 0);
    bool wheel(float x, float y, float dx, float dy, int mods = 0);
    bool key(int key, int action, int mods);  // as GLFW reports it
    bool key_down(int key, int mods = 0, bool repeat = false);
    bool key_up(int key, int mods = 0);
    bool type(char32_t character);
    bool type(const std::string& text);
    void window_focus_lost();
    Element focused(), active_modal(), captured(), last_click();
    bool dragging();
    bool focus(const Element& element);

    // --- Animation. Owners group what is ended together ---
    std::uint64_t new_owner();
    std::int64_t play(std::uint64_t owner, const ui::Clip& clip, const ui::PlayOptions& options = {});
    bool seek(std::int64_t token, double seconds);
    bool playing(std::int64_t token);
    double elapsed(std::int64_t token);  // NaN: it ended
    bool stop(std::int64_t token, ui::StopMode mode = ui::StopMode::kHold);
    void release_held(std::uint64_t owner, std::int64_t keep = 0);  // back to the cascade
    void clear_animations(std::uint64_t owner);  // without a word; their values stay

    // --- What it reports ---
    std::vector<ui::Diagnostic> diagnostics();
    void report(const ui::Diagnostic& diagnostic);

    // --- Scripts. Without any: empty ---
    bool scripted() const { return scripts_; }  // whether it has a script runtime at all
    struct ScriptState {
        bool scripted = false;  // it has code-behind
        double time = 0;
        std::vector<std::string> modules;  // what runs: "chunk" or "chunk@instance"
        std::int64_t memory = 0, memory_peak = 0, pending = 0, calls = 0, call_ns = 0, last_update_ns = 0;
        int console_revision = 0;
    };
    ScriptState script_state();
    std::vector<ScriptDiagnostic> script_diagnostics();
    std::vector<ui::ConsoleEntry> console();
    void clear_console();
    std::map<std::string, std::string> graph_lua();  // of running graphs by "id" or "id@instance"

    // --- The debugger of graphs; with graph_debug. A node is "graph#node", an output "graph#node.port" ---
    struct GraphDebug {
        struct Paused {
            std::int64_t token = 0;
            std::string graph, node, context;
        };
        std::set<std::string, std::less<>> breakpoints;
        std::map<std::string, ui::GraphDebugger::Hit, std::less<>> hits;
        std::map<std::string, ui::Value, std::less<>> values;  // the last one
        std::vector<std::string> trace;                        // the latest last
        std::vector<Paused> paused;
    };
    bool has_debugger() const { return scripts_ && options_.graph_debug; }
    GraphDebug graph_debug();
    void set_breakpoint(const std::string& node, bool on);
    bool resume(std::int64_t token);
    void resume_all();
    void clear_graph_history();

    // Any operation of the runtime (native/paint/src/ui_abi.cpp).
    ui::Value call(const char* operation, ui::Array arguments = {});

private:
    friend class Element;
    struct Native;
    void open();
    ui::Value answer(std::string_view question, const ui::Value& about);
    ui::Value draw(const ui::Value& what);
    ui::Value graphs(const std::string& document);
    Element element(const ui::Value& handle);
    std::vector<Element> elements(const ui::Value& handles);
    void look_again();  // the runtime asks anew when assets lead elsewhere

    const std::uint64_t serial_;
    ArchivePtr document_;
    ScreenOptions options_;
    std::unique_ptr<AssetsInUse> assets_;
    std::unique_ptr<Native> native_;
    std::map<std::int64_t, std::weak_ptr<const Element::About>> known_;
    std::size_t sweep_at_ = 256;
    std::map<std::string, std::map<std::string, const ui::Node*, std::less<>>, std::less<>> nodes_;  // by component, "": the document
    std::function<bool(const Element&)> eligible_;
    mp_surface* surface_ = nullptr;  // being painted
    ui::Metrics metrics_;
    int assets_seen_ = 0;
    bool scripts_ = false;
};

}  // namespace mason::editor::uidoc
