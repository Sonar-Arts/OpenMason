// The interaction model of a document (docs/ui-program/ui-input.md): raw pointer, wheel, key, text and controller
// input in viewport device pixels goes in, events go to handlers, default actions run, and every call answers whether
// the UI took the input (then it must not reach the game or the editor too).
// Handlers may do anything, also remove elements or call back into the input; so whatever is kept across a dispatch is
// an ElementPtr. An element that left the tree receives nothing any more.
#pragma once

#include "instance.hpp"
#include "text_edit.hpp"

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace mason::ui {

// --- Vocabulary -----------------------------------------------------------------------------------------------------

enum class EventType {
    kPointerDown, kPointerUp, kPointerMove, kPointerEnter, kPointerLeave, kPointerCancel, kClick, kWheel, kKeyDown, kKeyUp,
    kTextInput, kComposition, kNavigate, kSubmit, kCancel, kFocusIn, kFocusOut, kFocus, kBlur, kChange, kCommit,
    kDragStart, kDragEnter, kDragLeave, kDragOver, kDragDrop, kDragEnd, kDismiss,
};
inline constexpr int kEventTypes = static_cast<int>(EventType::kDismiss) + 1;
enum class Phase { kNone, kTrickleDown, kAtTarget, kBubbleUp };
enum class Device { kMouse, kKeyboard, kGamepad, kProgram };
enum class Action { kUp, kDown, kLeft, kRight, kNext, kPrevious, kSubmit, kCancel, kPageUp, kPageDown };
inline constexpr std::size_t kActions = 10;
enum class CompositionPhase { kStart, kUpdate, kCommit, kCancel };
enum class CancelReason { kEscape, kSourceRemoved, kTargetRemoved, kRejected, kDisconnect, kWindowFocusLost, kScreenClosed, kProgram };
enum class DismissReason { kOutsidePointer, kCancel, kFocusLeft, kHidden, kInteractionCancelled, kProgram };

// As documents and scripts write them: "pointer-down", "at_target", "gamepad", "ui.navigate.up", "screen_closed".
std::string_view name(EventType t);
std::string_view name(Phase p);
std::string_view name(Device d);
std::string_view name(Action a);
std::string_view name(CancelReason r);
std::string_view name(DismissReason r);
std::optional<Action> action_named(std::string_view id);

// GLFW's modifier bits and mouse buttons.
enum Modifier { kShift = 1, kControl = 2, kAlt = 4, kSuper = 8 };
inline constexpr int kPrimaryButton = 0;

// --- Events ----------------------------------------------------------------------------------------------------------

// One drag, from pick-up to drop or cancel. The source owns the payload until the outcome is kDropped.
struct DragSession {
    enum class Outcome { kInProgress, kDropped, kCancelled };

    const int id;
    ElementPtr source;
    const Value payload;
    const int button;
    const Device device;  // the mouse: follows the pointer; any other: moved by focus navigation
    ElementPtr acceptor = {}, drop_target = {};
    Outcome outcome = Outcome::kInProgress;
    std::optional<CancelReason> cancel_reason = {};
    bool superseded = false;

    bool live() const { return outcome == Outcome::kInProgress; }
    // Whether a late reply to this drag's drop still applies.
    bool current() const { return outcome != Outcome::kCancelled && !superseded; }
    bool focus_driven() const { return device != Device::kMouse; }
};

// One event on its way through the tree. Fields that mean nothing for its type keep their defaults.
struct Event {
    explicit Event(EventType event_type) : type(event_type) {}

    const EventType type;
    double time = 0;  // of the input clock, set when dispatched
    ElementPtr target;
    Element* current = nullptr;  // whose handlers run now
    Phase phase = Phase::kNone;

    float x = NAN, y = NAN;           // device pixels in the viewport; NaN for a keyboard or controller click
    int button = -1, buttons = 0;     // the one that changed; those held, bit 1 << button
    int mods = 0, clicks = 0;
    float dx = 0, dy = 0;             // wheel notches
    Device device = Device::kMouse;   // pointer, navigation, focus
    int key = 0;
    bool repeat = false;
    std::optional<Action> action;
    std::string text, previous;       // typed text, preedit, value; the value before
    CompositionPhase composition = CompositionPhase::kStart;
    int cursor = 0;                   // in the preedit, UTF-16
    ElementPtr related;               // the other side of a focus move
    DismissReason reason = DismissReason::kProgram;
    std::shared_ptr<DragSession> drag;  // null in kDragStart
    Value payload;                    // the drag's; what a kDragStart handler gave

    void stop() { stopped = true; }                    // later elements on the path are skipped
    void stop_now() { stopped = stopped_now = true; }  // this element's other handlers too
    void prevent() { prevented = true; }               // the default action does not run
    void start_drag(Value with);  // kDragStart only
    void accept_drop();           // kDragOver only: the current element takes the drop
    bool handled() const { return stopped || prevented; }
    // Relative to the current element's top left corner, through its transforms; NaN where one squashed it.
    std::pair<float, float> local() const;

    bool stopped = false, stopped_now = false, prevented = false;
    bool failed = false;  // a handler threw
};
using Handler = std::function<void(Event&)>;

// Handlers by element key, so they survive a reload, and the one way events reach them. A handler that throws is
// reported and the dispatch goes on.
class Events {
public:
    explicit Events(Instance& instance) : ui_(instance) {}

    double now = 0;
    // Hears every event at its target and on the way up, before the handlers there (the binder does).
    std::function<void(Event&, Element& at)> first;

    // Handlers run in the order they were added. A change during a dispatch does not affect the element whose handlers
    // are running. on() returns what off() takes; 0 for a removed element.
    int on(const Element& e, EventType type, Handler handler, bool trickle_down = false);
    void off(const std::string& key, int id);
    // The same under a number of the caller's own (negative): adding what is there already does nothing.
    void on_as(int id, const Element& e, EventType type, Handler handler, bool trickle_down);
    void off_as(int id, const std::string& key, EventType type, bool trickle_down);
    void forget(const std::string& key) { handlers_.erase(key); }

    // Root to target, the target, and back for types that bubble. The path is fixed at the start.
    void dispatch(Event& e, const ElementPtr& target);

private:
    struct Entry {
        int id;
        EventType type;
        bool trickle_down;
        Handler handler;
    };
    using Entries = std::vector<Entry>;
    void add(const Element& e, Entry entry);
    void drop(const std::string& key, const std::function<bool(const Entry&)>& which);
    void invoke(Event& e, Element& at, Phase phase, bool trickle_down);

    Instance& ui_;
    int next_id_ = 1;
    std::unordered_map<std::string, std::shared_ptr<const Entries>> handlers_;  // copied on write
};

// --- What an element allows ---------------------------------------------------------------------------------------------

enum class ScopeKind { kNone, kGroup, kModal, kPopup };
ScopeKind scope_kind(const Element& e);
bool declares_focusable(const Element& e);
// Live, enabled, visible: null-safe, as elements come and go.
bool can_receive_pointer(const Element* e);
bool can_focus(const Element* e);
bool is_inside(const Element* e, const Element* ancestor);  // or the same

// Track and thumb of a scroll container's bar: what is painted is what the pointer grabs.
struct Scrollbar {
    Rect track, thumb;
    static std::optional<Scrollbar> of(const Element& e, bool vertical, float scale);  // none when the content fits
    float offset_for(float thumb_start, bool vertical, float max_scroll) const;
};

// --- Focus ----------------------------------------------------------------------------------------------------------------

// An open modal or popup: the topmost one confines focus.
struct FocusScope {
    ElementPtr element;
    ScopeKind kind;
    bool declared;      // by focusScope on a visible element, not opened from code
    ElementPtr anchor;  // what opened a popup: a press on it closes the popup and does not open it again
    std::function<void(DismissReason)> on_dismiss;
    ElementPtr restore;  // had the focus before
    bool restore_visible;
};

class Focus {
public:
    Focus(Instance& instance, Events& events) : ui_(instance), events_(events) {}

    std::function<void(Element* before, Element* now, Device)> changed;

    Element* focused() const { return focused_.get(); }
    bool visible() const { return focused_ != nullptr && visible_; }  // :focus-visible
    const std::vector<std::shared_ptr<FocusScope>>& scopes() const { return scopes_; }
    std::shared_ptr<FocusScope> scope_of(const Element& e) const;  // null when it has none open
    Element& scope_root() const { return scopes_.empty() ? ui_.root() : *scopes_.back()->element; }
    Element* active_modal() const;
    bool blocks(const Element& target) const;  // an open modal hides it from the pointer
    std::vector<Element*> navigation_order() const;  // everything in the active scope that can take focus, tree order
    std::vector<Element*> tab_order() const;

    bool focus(Element& e, Device device);  // false when it cannot take focus now
    void blur(Device device) { set(nullptr, device); }
    bool navigate(Action action, Device device);

    void open(Element& e, ScopeKind kind, Element* anchor = nullptr, std::function<void(DismissReason)> on_dismiss = {});
    void close(const Element& e);
    // Follows the tree after a layout: scopes that appeared or went, a focused element that left.
    void sync();
    // One refresh of a virtualized list: rows that were reused, each with the row that shows its item now (or null).
    // Focus follows the item. All pairs at once: a replacement may itself be a reused row.
    void recycled(std::span<const std::pair<Element*, Element*>> rows);

private:
    void set(Element* e, Device device);
    bool in_scope(const Element* e) const { return is_inside(e, &scope_root()); }
    bool usable(const Element* e) const { return can_focus(e) && in_scope(e); }
    bool focus_first(Device device);
    Element* step(bool forward) const;
    Element* toward(Action direction) const;
    void enter(FocusScope scope);
    void close_at(std::size_t index);
    void validate();
    void lose();
    void remember();
    ElementPtr live(const ElementPtr& e) const;

    Instance& ui_;
    Events& events_;
    std::vector<std::shared_ptr<FocusScope>> scopes_;
    ElementPtr focused_;
    bool visible_ = false;
    std::vector<ElementPtr> last_order_;  // when focus was last confirmed: where it goes when its element leaves
    std::size_t last_index_ = 0;
};

// --- Drag and drop ----------------------------------------------------------------------------------------------------------

class Drag {
public:
    Drag(Instance& instance, Events& events) : ui_(instance), events_(events) {}

    const std::shared_ptr<DragSession>& session() const { return session_; }
    bool active() const { return session_ != nullptr; }

    // Asks `pressed` (bubbling) for a payload; false when nobody has one.
    bool try_start(const ElementPtr& pressed, float x, float y, int button);
    // From code: focus-driven. Ends a live drag first.
    std::shared_ptr<DragSession> start(const ElementPtr& source, Value payload, Device device);
    void over(const ElementPtr& under, float x, float y);  // null: nothing, or blocked
    void hover(const ElementPtr& under);                   // at its centre
    void drop();                                           // on the acceptor; cancels without one
    void cancel(CancelReason reason) { if (session_) end(reason, nullptr); }
    void abandon(CancelReason reason);  // and no late reply applies
    // Follows elements rebuilt under the same key; cancels when the source or the acceptor is gone.
    void sync();

private:
    std::shared_ptr<DragSession> begin(ElementPtr source, Value payload, float x, float y, int button, Device device);
    void end(CancelReason reason, const ElementPtr& dropped_on);
    void send(EventType type, const std::shared_ptr<DragSession>& s, const ElementPtr& target) const;
    ElementPtr twin(const ElementPtr& e) const;

    Instance& ui_;
    Events& events_;
    int next_id_ = 1;
    std::shared_ptr<DragSession> session_, latest_;
    std::vector<ElementPtr> chain_;  // entered elements, innermost first
    float x_ = 0, y_ = 0;
};

// --- Settings and tooltips ---------------------------------------------------------------------------------------------------------------

struct InputSettings {  // seconds and logical pixels
    double double_click_time = 0.4;
    float double_click_distance = 4, drag_threshold = 4, wheel_step = 40;
    double tooltip_delay = 0.5, repeat_delay = 0.4, repeat_interval = 0.08;
    double caret_blink = 0.6;
};

struct Tooltip {
    ElementPtr target;
    std::string text;
    Rect anchor;     // the target's rect
    float x, y;      // the pointer, or below the focused element
    bool from_focus;
};

// The hovered element's after a delay, the focused element's at once.
class Tooltips {
public:
    Tooltips(const Instance& instance, const InputSettings& settings, std::function<std::string(const Element&)> text)
        : ui_(instance), settings_(settings), text_(std::move(text)) {}

    const std::optional<Tooltip>& current() const { return current_; }

    void pointer(Element* under, float x, float y);
    void focus(Element* focused, bool visible);
    void tick(double dt);
    void hide();  // the hover one, until the pointer reaches another element
    void clear();
    void sync();

private:
    ElementPtr owner(Element* e) const;
    void refresh();

    const Instance& ui_;
    const InputSettings& settings_;
    const std::function<std::string(const Element&)> text_;  // empty: the element has none
    ElementPtr hovered_, focused_;
    float x_ = 0, y_ = 0;
    double hovered_for_ = 0;
    bool suppressed_ = false;
    std::optional<Tooltip> current_;
};

// --- Bindings -----------------------------------------------------------------------------------------------------

struct KeyChord {
    int key;
    int mods = -1;  // -1: whatever is held

    bool matches(int k, int held) const { return key == k && (mods == -1 || mods == (held & 15)); }
};

// The player's bindings of keys (GLFW codes) and controller buttons (GLFW's layout).
struct ActionMap {
    struct Bindings {
        std::vector<KeyChord> keys;
        std::vector<int> buttons;
    };
    std::array<Bindings, kActions> bindings;  // by Action

    static ActionMap defaults();
    // {"ui.submit": ["key:257", "key:32+exact", "key:90+ctrl", "pad:0"]}: actions left out or unreadable keep their
    // default.
    static ActionMap read(const Value& wire);
    std::optional<Action> for_key(int key, int mods) const;  // exact chords before loose ones
    std::optional<Action> for_button(int button) const;
    // The first binding for the device: "Enter", "Shift+Tab", "A"; empty when unbound.
    std::string glyph(Action action, Device device) const;
};

struct ActionHint {
    Action action;
    std::string glyph, label;
};
// What the element's actionHints say, with the player's keys.
std::vector<ActionHint> action_hints(const Element& e, const ActionMap& map, Device device);

// --- Text fields -----------------------------------------------------------------------------------------------------------------

// Where a field's text sits in its rect, for the painter and the pointer.
struct TextFieldGeometry {
    float left, top, width, height, line_height, ascent;

    static TextFieldGeometry of(const Element& e, const TextLine& line, float scale);
    std::size_t line_at(float y, std::size_t lines) const;
    float baseline(int line) const { return top + static_cast<float>(line) * line_height + ascent; }
};

class Input;

// Edits a TextField's `text` property: every change writes it and sends kChange; Enter or losing focus commits.
class TextField {
public:
    TextField(Input& input, ElementPtr element);

    const ElementPtr element;
    TextEdit edit;

    bool focused() const { return focused_; }
    bool multiline() const { return element->flag("multiline"); }
    // What is drawn, the preedit included and a password masked, and positions in it.
    std::u16string shown() const;
    std::size_t shown_caret() const { return shown_index(edit.shown_caret()); }
    std::size_t shown_text_index(std::size_t text_index) const;
    bool caret_visible(double interval, bool reduced_motion) const;
    float scroll_x(const TextFieldGeometry& g, const TextLine& line);  // follows the caret

private:
    friend class Input;
    void sync();  // rules and value changed from outside
    void focus_in(Device device);
    void focus_out();
    bool key(int key, int mods);  // false: not the field's
    bool shortcut(int key, bool shift);
    void type(std::string_view text);
    void compose(const Event& e);
    void press(float x, float y, int clicks, bool extend);
    void drag(float x, float y);
    void commit();
    bool valid() const;
    void changed(const std::u16string& before);
    void blink();
    std::size_t index_at(float x, float y);
    std::size_t shown_index(std::size_t i) const;

    Input& input_;
    std::array<Value, 5> rules_from_;
    std::string pattern_;
    std::optional<std::string> last_text_;  // the property as last seen or written, not normalized
    std::u16string at_focus_, committed_;
    bool focused_ = false;
    double blink_start_ = 0;
    float scroll_x_ = 0;
};

// --- The router -------------------------------------------------------------------------------------------------------------------

struct InputHost {
    std::function<TextLine(const Element&)> text_line;     // at the document's current scale
    std::function<std::string(const Element&)> tooltip;    // localized; unset: the `tooltip` property
    // Whether `text` matches all of the regular expression; throws std::invalid_argument for one that is not valid.
    std::function<bool(const std::string& pattern, const std::string& text)> matches;
    std::function<std::string()> read_clipboard;
    std::function<void(const std::string&)> write_clipboard;
};

class Input {
public:
    Input(Instance& ui, InputHost host);
    Input(const Input&) = delete;
    Input& operator=(const Input&) = delete;

    Events events;
    Focus focus;
    Drag drag;
    InputSettings settings;
    Tooltips tooltips;
    ActionMap actions = ActionMap::defaults();

    // A frame: tick with the frame time; after every layout, sync. The instance's hooks: `forgotten` and `removing`;
    // before a reload, removing(root).
    void tick(double dt);
    void sync();
    void forgotten(const std::string& key) { events.forget(key); }
    void removing(Element& e) { removed_.push_back(e.shared_from_this()); }

    bool pointer_move(float x, float y);
    void pointer_leave();
    bool pointer_down(float x, float y, int button, int mods);
    bool pointer_up(float x, float y, int button, int mods);
    bool wheel(float x, float y, float dx, float dy, int mods);
    bool key_down(int key, int mods, bool repeat);
    bool key_up(int key, int mods);
    bool text(char32_t code_point);
    bool text(const std::string& s);
    bool composition(CompositionPhase phase, const std::string& text, int cursor);
    bool gamepad(int button, bool down);
    // As if a bound key or button did it.
    bool perform(Action action, Device device, bool repeat);

    // All pointer input goes to `e` until the primary button is released.
    bool capture_pointer(Element& e);
    void release_pointer();
    std::shared_ptr<DragSession> start_drag(Element& source, Value payload, Device device);
    void show_popup(Element& popup);  // a declared one that was dismissed or is hidden by its style
    bool dismiss_popup(Element& popup, DismissReason reason);  // false when it stays open
    void cancel_interactions(CancelReason reason);

    // The editor of a TextField, made on first use; null for other elements.
    std::shared_ptr<TextField> text_field(Element* e);
    std::shared_ptr<TextField> existing_text_field(const Element* e) const;

    Element* captured() const { return captured_.get(); }
    Element* last_click() const { return last_click_.get(); }  // by the last pointer_up or submit
    Device last_device() const { return last_device_; }
    float pointer_x() const { return x_; }  // NaN: not over the document
    float pointer_y() const { return y_; }
    int held_buttons() const { return held_; }
    int modifiers() const { return mods_; }

private:
    friend class TextField;
    struct Hit {
        ElementPtr target;
        bool blocked = false;  // by a modal
    };
    struct ThumbGrab {
        ElementPtr container;
        bool vertical;
        float at;  // from the thumb's start
    };
    using Chain = std::vector<ElementPtr>;  // an element and its ancestors

    float scale() const { return ui_.metrics().scale(); }
    bool on_canvas(float x, float y) const;
    Hit pick(float x, float y);
    Event pointer(EventType type, float x, float y, int button = -1, int mods = 0, int clicks = 0) const;
    bool press(float x, float y, int button, int mods);
    bool release_press(int button);
    void count_click(const ElementPtr& target, int button, float x, float y);
    bool start_pointer_drag(const ElementPtr& under, float x, float y);
    void move_captured(float x, float y);
    bool grab_scrollbar(Element& target, float x, float y);
    void scroll_from(Element* e, float dx, float dy);
    void cancel_pointer(const ElementPtr& e);
    void set_hover(Element* target);
    void set_active(Element* target);
    void forget_reloaded(Chain& chain, const std::string& state);
    ElementPtr key_target() const;
    std::shared_ptr<TextField> focused_text_field();
    void focus_changed(Element* before, Element* now, Device device);
    bool submit(Device device);
    bool cancel_action();
    bool page(bool down);
    bool dismiss_popups_outside(const ElementPtr& target);

    Instance& ui_;
    const InputHost host_;
    std::vector<std::shared_ptr<TextField>> text_fields_;
    std::vector<ElementPtr> removed_;  // kept until the next sync is over: what is still held here walks its ancestors
    Device last_device_ = Device::kMouse;

    float x_ = NAN, y_ = NAN;
    Chain hover_, active_;
    ElementPtr pressed_, captured_, last_click_;
    int press_button_ = -1;
    float press_x_ = 0, press_y_ = 0;
    bool drag_checked_ = false;
    std::optional<ThumbGrab> thumb_;
    struct {
        ElementPtr target;
        int button = -1, count = 0;
        double time = 0;
        float x = 0, y = 0;
    } last_press_;
    int held_ = 0, mods_ = 0;
    std::set<int> buttons_taken_, keys_down_, keys_taken_;  // taken: the release belongs to whoever took the press
    std::set<int> pad_down_, pad_taken_;
    struct Repeat {
        int button;
        Action action;
        double in;
    };
    std::optional<Repeat> repeat_;
};

}  // namespace mason::ui
