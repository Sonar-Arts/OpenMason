// One running document: its elements, their styles and their layout (docs/ui-program/ui-runtime.md).
// Single-threaded. Definitions (document.hpp) are shared and never written; everything per screen lives here.
#pragma once

#include "geometry.hpp"
#include "style.hpp"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

struct YGNode;
struct YGConfig;

namespace mason::ui {

class Instance;
struct Element;
using ElementPtr = std::shared_ptr<Element>;

// --- Widgets --------------------------------------------------------------------------------------------

struct WidgetProperty {
    ValueType type;
    Value default_value;
    std::vector<std::string> keywords;  // sorted; empty: any
};

struct Widget {
    std::string type;
    int version = 1;
    bool accepts_children = false, measured = false;
    std::map<std::string, WidgetProperty, std::less<>> properties;
    std::string role = "none";  // the accessible role of a game's widget

    // Why `value` cannot be `property`; empty when it can.
    std::string problem(const std::string& property, const Value& value) const;
};

// The host's widget descriptors, built-in and game ones. {widgets: [...], aliases: {bare: namespaced}}
struct WidgetTable {
    std::map<std::string, Widget, std::less<>> widgets;
    std::map<std::string, std::string, std::less<>> aliases;

    static WidgetTable read(const Value& value);
    const Widget* find(std::string_view type) const;
};

// --- What an instance needs from around it ------------------------------------------------------------------

enum class MeasureMode { kUndefined, kExactly, kAtMost };
struct Size { float width = 0, height = 0; };

struct Context {
    WidgetTable widgets;
    std::vector<std::shared_ptr<const Sheet>> theme;
    std::function<std::shared_ptr<const Document>(const std::string&)> component;  // null when unknown
    std::function<std::shared_ptr<const Sheet>(const std::string&)> sheet;          // null when unknown
    std::function<std::optional<std::pair<double, double>>(const std::string&)> sprite_pivot;
    std::function<Size(const Element&, float width, MeasureMode, float height, MeasureMode, float scale)> measure;
    std::function<float(const Element&, float width, float height, float scale)> baseline;  // null: the bottom edge
    float pixel_grid = 1;  // 1: whole device pixels, 0: fractional
};

// Told about changes that other parts of the runtime follow. Unset ones are skipped.
struct Hooks {
    std::function<void(Element&, const ComputedStyle& before, const ComputedStyle& after)> base_changed;  // style transitions
    std::function<void(const std::string& key)> forgotten;  // a key left the tree
    std::function<void(Element&)> inserted, removing, scrolled;
    std::function<void(Element&, const std::string& target, const Value&)> bound_write;  // a local write a binding reads back
    std::function<void(const std::string& key, const std::shared_ptr<const Document>&)> scope_added;
    std::function<void(const std::string& key)> scope_removed;
};

// --- Elements -------------------------------------------------------------------------------------------------

// Who wrote a value; later layers win.
enum class Layer { kAuthored, kOverride, kBinding, kLocal, kAnimation };
inline constexpr std::size_t kLayers = 5;

struct BuildScope;

// What placement, paint order and hits read of a style, for every element at every frame.
struct Visual {
    Length translate_x, translate_y;
    float scale = 1, rotate = 0;
    std::optional<int> layer;  // -sb-layer
    bool collapsed = false, hidden = false, pointer_anchored = false, scrolls = false, clips = false;
};

struct Element : Styled, std::enable_shared_from_this<Element> {
    Element(Instance& instance, std::string element_key, std::shared_ptr<const Node> definition, const Widget& descriptor);
    ~Element();
    Element(const Element&) = delete;
    Element& operator=(const Element&) = delete;

    Instance& owner;
    const std::string key;  // node ids joined through component instances: "resume/label"
    const std::shared_ptr<const Node> node;
    const Widget widget;
    int component_depth = 0;
    std::string component_id;
    std::vector<ElementPtr> children;
    bool removed = false;
    Value component_params;  // an Instance element's merged parameters

    Element* parent_element() const { return static_cast<Element*>(const_cast<Styled*>(parent)); }
    bool is(std::string_view widget_type) const { return node->type == widget_type; }

    // Properties. `prop` goes through every layer down to the widget's default; `base_prop` skips the animation.
    const Value& prop(std::string_view n) const { return prop_below(n, kLayers); }
    const Value& base_prop(std::string_view n) const { return prop_below(n, static_cast<std::size_t>(Layer::kAnimation)); }
    std::string_view text(std::string_view name) const;
    bool flag(std::string_view n) const { return prop(n).is_true(); }
    const Value* layer_prop(Layer layer, std::string_view name) const;
    const Value* layer_style(Layer layer, std::string_view name) const;
    const ValueMap& layer_styles(Layer layer) const { return styles_[static_cast<std::size_t>(layer)]; }

    // Writes to the binding and animation layers; a null pointer clears. Changing nothing costs nothing.
    void set_prop(Layer layer, const std::string& name, const Value* value);
    void set_style(Layer layer, const std::string& name, const Value* value);
    void set_class(Layer layer, const std::string& name, std::optional<bool> on);
    // Writes from scripts, input and editors: checked, refused on a target a one-way binding owns, passed to a
    // two-way binding. False when refused.
    bool write_prop(const std::string& name, const Value& value);
    bool write_style(const std::string& name, const Value& value);
    bool write_class(const std::string& name, bool on);
    // "prop:x", "style:x", "class:x" for everything the local layer sets.
    std::vector<std::string> local_targets() const;
    std::optional<bool> local_class(std::string_view name) const;  // what the local layer does to it; none: nothing
    std::optional<BindingMode> binding_mode(std::string_view target) const;

    void set_state(const std::string& state, bool on);
    void set_enabled(bool on);

    const ComputedStyle& style() const { return computed; }
    bool collapsed() const;  // display: none, here or above
    bool visible() const { return !visual.hidden && !collapsed(); }
    bool scroll_container() const { return visual.scrolls; }
    bool scroll_widget() const { return is("ScrollView") || is("ListView"); }
    bool clips_children() const { return visual.clips; }
    bool pointer_anchored() const { return visual.pointer_anchored; }
    std::optional<int> explicit_layer() const { return visual.layer; }
    bool can_scroll_x() const;
    bool can_scroll_y() const;
    void scroll_to(float x, float y);
    void scroll_into_view();
    // The ancestors' scale and rotation, composed; none when no ancestor has any.
    std::optional<Transform> ancestor_transform() const;

    // Results of the last update, in device pixels.
    Rect layout_rect;  // Yoga's
    Rect rect;         // where it paints and is hit: scrolled and translated
    Rect bounds;       // the area it paints after every transform
    std::optional<Transform> transform;  // its own scale and rotation
    float scroll_x = 0, scroll_y = 0, max_scroll_x = 0, max_scroll_y = 0;
    bool lifted = false;  // painted by its own layer entry, not by its parent
    ComputedStyle base;      // the cascade, before transitions and animations
    ComputedStyle computed;  // what it shows
    Visual visual;           // read from `computed`
    std::set<std::string, std::less<>> host_classes;  // the runtime's own ("sb-reduced-motion")

private:
    friend class Instance;
    friend class TreeBuilder;
    const Value& prop_below(std::string_view name, std::size_t layers) const;
    void prop_changed(std::string_view name);
    void refresh_classes(bool notify);
    bool refused(const std::string& target);
    void written(const std::string& target, const Value& value);
    void show(ComputedStyle style);
    void adopt_state(const Element& old);

    std::array<ValueMap, kLayers> props_, styles_;  // styles_[kAuthored] stays empty: that is node->style
    std::set<std::string, std::less<>> base_classes_;
    std::map<std::string, bool, std::less<>> binding_classes_, local_classes_;
    std::shared_ptr<const BuildScope> scope_;  // so children inserted later build like authored ones
    ComputedStyle own_;  // base before inherited fallbacks
    YGNode* yoga_ = nullptr;
    Rect yoga_rect_;  // relative to the parent; empty until Yoga visits the node
    bool base_resolved_ = false;
    bool style_dirty_ = true, overlay_dirty_ = false, inherit_dirty_ = false, record_dirty_ = true, measure_dirty_ = false;
};

// --- The instance ----------------------------------------------------------------------------------------------

struct Metrics {
    float width = 0, height = 0, ui_scale = 1, pixel_ratio = 1;
    float scale() const { return ui_scale * pixel_ratio; }
    friend bool operator==(const Metrics&, const Metrics&) = default;
};

struct UpdateStats {
    int styles = 0, records = 0, remeasured = 0, rects = 0;
    bool laid_out = false;
};

struct PaintEntry {
    Element* root;
    int layer;
    bool cursor() const;
};
inline constexpr int kCursorLayer = std::numeric_limits<int>::max();
inline bool PaintEntry::cursor() const { return layer == kCursorLayer; }

struct AuthoringScope {
    std::string key;  // empty: the screen; else a component instance's
    std::shared_ptr<const Document> document;
};

struct ReloadReport {
    std::vector<std::string> kept, dropped, added;
};

class Instance {
public:
    Instance(std::shared_ptr<const Document> document, Context context);
    ~Instance();
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;

    Hooks hooks;

    const Context& context() const { return context_; }
    const std::shared_ptr<const Document>& document() const { return document_; }
    Element& root() const { return *root_; }
    const std::vector<Element*>& elements();  // pre-order
    const std::vector<Element*>& focus_scopes();  // those with a focusScope
    Element* find(std::string_view key) const;
    std::vector<Element*> select(std::string_view selector);  // throws std::invalid_argument
    const std::vector<AuthoringScope>& scopes() const { return scopes_; }
    const std::vector<SheetBinding>& sheets() const { return sheets_; }
    bool known_state(std::string_view s) const { return is_built_in_state(s) || custom_states_.contains(s); }

    void report(Diagnostic d);  // deduplicated
    const std::vector<Diagnostic>& diagnostics() const { return diagnostics_; }

    // Tree edits. insert throws std::invalid_argument for a taken key or a leaf parent; `row_key` makes a list row,
    // whose descendants are keyed below it.
    Element& insert(Element& parent, int index, const std::shared_ptr<const Node>& definition, const std::string& row_key = {});
    void remove(Element& element);
    void move(Element& element, int index);
    // Rebuilds against a new revision; elements whose key survives keep their state.
    ReloadReport reload(std::shared_ptr<const Document> document);

    const Metrics& metrics() const { return metrics_; }
    void set_metrics(const Metrics& m);
    void set_reduced_motion(bool on);
    bool reduced_motion() const { return reduced_motion_; }
    void remeasure_all();  // text scale, language or fonts changed
    void set_pointer(float x, float y);  // NaN: outside
    bool pointer_inside() const { return !std::isnan(pointer_x_) && !std::isnan(pointer_y_); }
    bool pointer_ghost_shown() const { return shown_anchors_ > 0 && pointer_inside(); }
    void set_subpixel_animation(bool on);

    UpdateStats update();
    bool needs_update();
    int resolve_styles();
    // The next resolve of `e` is a first one: nothing eases from what it showed (a recycled list row).
    void settle(Element& e) { e.base_resolved_ = false; restyle(e); }
    void place();
    const std::vector<PaintEntry>& paint_order();
    Element* hit(float x, float y);
    // The topmost element `eligible` accepts, whatever its picking mode (the designer's selection).
    Element* hit_if(float x, float y, const std::function<bool(const Element&)>& eligible);
    Rect take_dirty_region() { return std::exchange(dirty_, {}); }
    void repaint(const Rect& area) { dirty_ = dirty_.united(area); }
    float pixel_grid() const;  // the root's -sb-pixel-grid, else the host's
    bool exact_fonts() const { return root_ != nullptr && root_->computed.is("-sb-font-grid", "none"); }

private:
    friend struct Element;
    friend class TreeBuilder;

    void install(std::shared_ptr<const Document> document);
    void invalidate(Element& e, SelectorUse::Reach reach);
    void restyle(Element& e) { e.style_dirty_ = styles_dirty_ = true; }
    const SelectorUse& selector_use();
    void forget(Element& e);

    bool layout(UpdateStats& stats);
    void create_yoga(Element& e);
    void free_yoga(Element& e);
    void free_yoga_tree();
    int read_rects();
    void read_scroll_extent(Element& e) const;
    void check_layout(Element& e);
    void drop_findings(const std::string& key);
    void place(Element& e, float dx, float dy, std::optional<Rect> clip, const std::optional<Transform>& outer);
    std::optional<Transform> own_transform(const Element& e, const Rect& r) const;
    float snap(float v) const;
    void collect_order(Element& e, int layer);

    Context context_;
    std::shared_ptr<const Document> document_;
    ElementPtr root_;
    std::unordered_map<std::string, Element*> by_key_;
    std::vector<Element*> order_, focus_scopes_;
    std::vector<SheetBinding> sheets_;
    std::vector<AuthoringScope> scopes_;
    States custom_states_;
    std::optional<SelectorUse> selector_use_;
    std::vector<Diagnostic> diagnostics_;
    std::map<std::string, std::vector<Diagnostic>> layout_findings_;
    std::vector<PaintEntry> paint_order_;

    Metrics metrics_;
    bool reduced_motion_ = false, subpixel_animation_ = false;
    float pointer_x_ = NAN, pointer_y_ = NAN;
    int anchors_ = 0, shown_anchors_ = 0;
    YGConfig* yoga_ = nullptr;
    float yoga_grid_ = 0;
    bool yoga_exact_fonts_ = false;
    Rect dirty_;
    bool order_dirty_ = true, focus_scopes_dirty_ = true, styles_dirty_ = true, visual_dirty_ = true, layout_forced_ = true, structure_changed_ = false;
    bool paint_order_dirty_ = true, placing_free_ = false;
};

}  // namespace mason::ui
