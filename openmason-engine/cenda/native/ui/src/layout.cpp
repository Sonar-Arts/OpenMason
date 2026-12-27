// Layout (Yoga), placement (scroll, translation, transforms), paint order and hits of an instance.
#include "instance.hpp"

#include <yoga/Yoga.h>

#include <algorithm>
#include <stdexcept>

namespace mason::ui {

namespace {

constexpr float kUnset = YGUndefined;

float px(const ComputedStyle& s, std::string_view property, float scale) { return s.length(property).px(scale, 0); }

template <typename E>
E word(const ComputedStyle& s, std::string_view property, std::initializer_list<std::pair<std::string_view, E>> words, E fallback) {
    const std::string_view w = s.keyword(property, {});
    for (const auto& [name, value] : words) if (name == w) return value;
    return fallback;
}

YGAlign align(const ComputedStyle& s, std::string_view property, YGAlign fallback) {
    return word<YGAlign>(s, property, {{"auto", YGAlignAuto}, {"flex-start", YGAlignFlexStart}, {"center", YGAlignCenter},
        {"flex-end", YGAlignFlexEnd}, {"stretch", YGAlignStretch}, {"baseline", YGAlignBaseline},
        {"space-between", YGAlignSpaceBetween}, {"space-around", YGAlignSpaceAround}, {"space-evenly", YGAlignSpaceEvenly}}, fallback);
}

// One length through Yoga's setters. `automatic` is null where auto means unset.
void set_length(YGNodeRef n, const Length& l, float scale, void (*points)(YGNodeRef, float), void (*percent)(YGNodeRef, float),
                void (*automatic)(YGNodeRef), bool unset_is_auto = false) {
    if (l.kind == Length::Kind::kPercent) percent(n, l.value);
    else if (automatic != nullptr && (l.kind == Length::Kind::kAuto || (unset_is_auto && l.kind == Length::Kind::kUnset))) automatic(n);
    else points(n, l.px(scale, kUnset));
}

// Every property is set, to its flex-1 default when undeclared: one function serves new nodes and restyles. Yoga
// compares before it dirties, so setting an equal value is free.
void apply_style(YGNodeRef n, const Element& e, float scale) {
    const ComputedStyle& s = e.computed;
    YGNodeStyleSetDisplay(n, s.collapsed() ? YGDisplayNone : YGDisplayFlex);
    YGNodeStyleSetPositionType(n, s.is("position", "absolute") ? YGPositionTypeAbsolute : YGPositionTypeRelative);
    YGNodeStyleSetFlexDirection(n, word<YGFlexDirection>(s, "flex-direction", {{"column-reverse", YGFlexDirectionColumnReverse},
        {"row", YGFlexDirectionRow}, {"row-reverse", YGFlexDirectionRowReverse}}, YGFlexDirectionColumn));
    YGNodeStyleSetFlexWrap(n, word<YGWrap>(s, "flex-wrap", {{"wrap", YGWrapWrap}, {"wrap-reverse", YGWrapWrapReverse}}, YGWrapNoWrap));
    YGNodeStyleSetJustifyContent(n, word<YGJustify>(s, "justify-content", {{"center", YGJustifyCenter}, {"flex-end", YGJustifyFlexEnd},
        {"space-between", YGJustifySpaceBetween}, {"space-around", YGJustifySpaceAround}, {"space-evenly", YGJustifySpaceEvenly}}, YGJustifyFlexStart));
    YGNodeStyleSetAlignItems(n, align(s, "align-items", YGAlignStretch));
    YGNodeStyleSetAlignSelf(n, align(s, "align-self", YGAlignAuto));
    YGNodeStyleSetAlignContent(n, align(s, "align-content", YGAlignFlexStart));
    YGNodeStyleSetOverflow(n, e.scroll_widget() ? YGOverflowScroll
        : word<YGOverflow>(s, "overflow", {{"hidden", YGOverflowHidden}, {"scroll", YGOverflowScroll}}, YGOverflowVisible));
    YGNodeStyleSetFlexGrow(n, static_cast<float>(s.number("flex-grow", 0)));
    YGNodeStyleSetFlexShrink(n, static_cast<float>(s.number("flex-shrink", 0)));
    YGNodeStyleSetAspectRatio(n, static_cast<float>(s.number("aspect-ratio", static_cast<double>(kUnset))));

    set_length(n, s.length("flex-basis"), scale, YGNodeStyleSetFlexBasis, YGNodeStyleSetFlexBasisPercent, YGNodeStyleSetFlexBasisAuto, true);
    set_length(n, s.length("width"), scale, YGNodeStyleSetWidth, YGNodeStyleSetWidthPercent, YGNodeStyleSetWidthAuto, true);
    set_length(n, s.length("height"), scale, YGNodeStyleSetHeight, YGNodeStyleSetHeightPercent, YGNodeStyleSetHeightAuto, true);
    set_length(n, s.length("min-width"), scale, YGNodeStyleSetMinWidth, YGNodeStyleSetMinWidthPercent, nullptr);
    set_length(n, s.length("min-height"), scale, YGNodeStyleSetMinHeight, YGNodeStyleSetMinHeightPercent, nullptr);
    set_length(n, s.length("max-width"), scale, YGNodeStyleSetMaxWidth, YGNodeStyleSetMaxWidthPercent, nullptr);
    set_length(n, s.length("max-height"), scale, YGNodeStyleSetMaxHeight, YGNodeStyleSetMaxHeightPercent, nullptr);

    struct Edge { YGEdge yoga; std::string_view inset, margin, padding, border; };
    static constexpr Edge kEdges[] = {
        {YGEdgeLeft, "left", "margin-left", "padding-left", "border-left-width"}, {YGEdgeTop, "top", "margin-top", "padding-top", "border-top-width"},
        {YGEdgeRight, "right", "margin-right", "padding-right", "border-right-width"}, {YGEdgeBottom, "bottom", "margin-bottom", "padding-bottom", "border-bottom-width"}};
    for (const Edge& edge : kEdges) {
        const Length inset = s.length(edge.inset), margin = s.length(edge.margin), padding = s.length(edge.padding);
        if (margin.kind == Length::Kind::kAuto) YGNodeStyleSetMarginAuto(n, edge.yoga);
        else if (margin.kind == Length::Kind::kPercent) YGNodeStyleSetMarginPercent(n, edge.yoga, margin.value);
        else YGNodeStyleSetMargin(n, edge.yoga, margin.px(scale, kUnset));
        if (padding.kind == Length::Kind::kPercent) YGNodeStyleSetPaddingPercent(n, edge.yoga, padding.value);
        else YGNodeStyleSetPadding(n, edge.yoga, padding.px(scale, kUnset));
        if (inset.kind == Length::Kind::kAuto) YGNodeStyleSetPositionAuto(n, edge.yoga);
        else if (inset.kind == Length::Kind::kPercent) YGNodeStyleSetPositionPercent(n, edge.yoga, inset.value);
        else YGNodeStyleSetPosition(n, edge.yoga, inset.px(scale, kUnset));
        YGNodeStyleSetBorder(n, edge.yoga, s.length(edge.border).px(scale, kUnset));  // Yoga borders have no percent
    }
    for (const auto& [gutter, property] : {std::pair{YGGutterRow, "row-gap"}, std::pair{YGGutterColumn, "column-gap"}}) {
        const Length gap = s.length(property);
        if (gap.kind == Length::Kind::kPercent) YGNodeStyleSetGapPercent(n, gutter, gap.value);
        else YGNodeStyleSetGap(n, gutter, gap.px(scale, kUnset));
    }
}

const Element& element_of(YGNodeConstRef n) { return *static_cast<const Element*>(YGNodeGetContext(n)); }

MeasureMode mode_of(YGMeasureMode m) {
    return m == YGMeasureModeExactly ? MeasureMode::kExactly : m == YGMeasureModeAtMost ? MeasureMode::kAtMost : MeasureMode::kUndefined;
}

YGSize measure(YGNodeConstRef n, float width, YGMeasureMode width_mode, float height, YGMeasureMode height_mode) {
    const Element& e = element_of(n);
    const Context& c = e.owner.context();
    const Size s = c.measure ? c.measure(e, width, mode_of(width_mode), height, mode_of(height_mode), e.owner.metrics().scale()) : Size{};
    return {s.width, s.height};
}

float baseline(YGNodeConstRef n, float width, float height) {
    const Element& e = element_of(n);
    const Context& c = e.owner.context();
    return c.baseline ? c.baseline(e, width, height, e.owner.metrics().scale()) : height;
}

// Whether new content can move the element's box. A box fixed on both axes is never measured, so unless it is
// baseline-aligned new text only repaints: the F3 overlay republishes dozens of such labels 20 times a second.
bool content_moves_box(const Element& e) {
    if (!e.computed.length("width").is_fixed() || !e.computed.length("height").is_fixed()) return true;
    const std::string_view self = e.computed.keyword("align-self", "auto");
    const Element* p = e.parent_element();
    return self == "baseline" || (self == "auto" && p != nullptr && p->computed.is("align-items", "baseline"));
}

// Whether the element's size along an axis is known without its content.
bool definite(const Element& e, bool horizontal) {
    const ComputedStyle& s = e.computed;
    const Length size = s.length(horizontal ? "width" : "height");
    const Element* p = e.parent_element();
    if (size.is_fixed() || p == nullptr) return true;  // the root fills the viewport
    if (size.kind == Length::Kind::kPercent) return definite(*p, horizontal);
    if (s.is("position", "absolute")) {
        return s.length(horizontal ? "left" : "top").is_length() && s.length(horizontal ? "right" : "bottom").is_length() && definite(*p, horizontal);
    }
    const bool main_axis = p->computed.keyword("flex-direction", "column").starts_with("row") == horizontal;
    if (main_axis) return s.number("flex-grow", 0) > 0 && definite(*p, horizontal);
    std::string_view align_self = s.keyword("align-self", "auto");
    if (align_self == "auto") align_self = p->computed.keyword("align-items", "stretch");
    const bool auto_margin = s.length(horizontal ? "margin-left" : "margin-top").kind == Length::Kind::kAuto
        || s.length(horizontal ? "margin-right" : "margin-bottom").kind == Length::Kind::kAuto;
    return align_self == "stretch" && !auto_margin && definite(*p, horizontal);
}

}  // namespace

// --- Yoga ---------------------------------------------------------------------------------------------------------

Instance::~Instance() { free_yoga_tree(); }

void Instance::free_yoga_tree() {
    if (yoga_ == nullptr) return;
    const auto free_all = [](auto&& self, Element& e) -> void {
        for (const ElementPtr& c : e.children) self(self, *c);
        if (e.yoga_ != nullptr) YGNodeRemoveAllChildren(e.yoga_);
    };
    free_all(free_all, *root_);
    const auto release = [this](auto&& self, Element& e) -> void {
        for (const ElementPtr& c : e.children) self(self, *c);
        free_yoga(e);
    };
    release(release, *root_);
    YGConfigFree(std::exchange(yoga_, nullptr));
}

void Instance::free_yoga(Element& e) {
    if (e.yoga_ == nullptr) return;
    if (const YGNodeRef parent = YGNodeGetParent(e.yoga_)) YGNodeRemoveChild(parent, e.yoga_);
    YGNodeRemoveAllChildren(e.yoga_);
    YGNodeFree(std::exchange(e.yoga_, nullptr));
}

// Nodes for a subtree, hung into the parent's at the element's place.
void Instance::create_yoga(Element& e) {
    e.yoga_ = YGNodeNewWithConfig(yoga_);
    e.yoga_rect_ = {};
    YGNodeSetContext(e.yoga_, &e);
    if (e.widget.measured) {
        YGNodeSetMeasureFunc(e.yoga_, measure);
        YGNodeSetBaselineFunc(e.yoga_, baseline);
        e.measure_dirty_ = false;  // a new leaf is measured by its first layout anyway
    }
    e.record_dirty_ = true;
    if (const Element* p = e.parent_element(); p != nullptr && p->yoga_ != nullptr) {
        const auto at = std::ranges::find(p->children, &e, &ElementPtr::get) - p->children.begin();
        YGNodeInsertChild(p->yoga_, e.yoga_, std::min(static_cast<std::size_t>(at), YGNodeGetChildCount(p->yoga_)));
    }
    for (const ElementPtr& c : e.children) create_yoga(*c);
}

void Instance::move(Element& e, int index) {
    Element* p = e.parent_element();
    if (p == nullptr || e.removed) throw std::invalid_argument("the root element cannot be moved");
    const auto from = std::ranges::find(p->children, &e, &ElementPtr::get);
    const auto to = p->children.begin() + std::clamp<std::ptrdiff_t>(index, 0, std::ssize(p->children) - 1);
    if (from == to) return;
    if (from < to) std::rotate(from, from + 1, to + 1);
    else std::rotate(to, from, from + 1);
    if (e.yoga_ != nullptr) {
        YGNodeRemoveChild(p->yoga_, e.yoga_);
        YGNodeInsertChild(p->yoga_, e.yoga_, static_cast<std::size_t>(to - p->children.begin()));
    }
    order_dirty_ = visual_dirty_ = layout_forced_ = structure_changed_ = paint_order_dirty_ = true;
}

// The root's -sb-pixel-grid wins over the host's grid.
float Instance::pixel_grid() const {
    const std::string_view declared = root_->computed.keyword("-sb-pixel-grid", {});
    return declared == "none" ? 0.0f : declared == "device" ? 1.0f : context_.pixel_grid;
}

void Instance::set_metrics(const Metrics& m) {
    if (m == metrics_) return;
    if (m.scale() != metrics_.scale()) {
        for (Element* e : elements()) {
            e->record_dirty_ = true;
            e->measure_dirty_ |= e->widget.measured;
        }
        visual_dirty_ = true;  // translations are logical pixels
    }
    metrics_ = m;
    layout_forced_ = true;
}

void Instance::remeasure_all() {
    for (Element* e : elements()) e->measure_dirty_ |= e->widget.measured;
    layout_forced_ = true;
    dirty_ = {0, 0, metrics_.width, metrics_.height};
}

void Instance::set_pointer(float x, float y) {
    const auto same = [](float a, float b) { return a == b || (std::isnan(a) && std::isnan(b)); };
    if (same(x, pointer_x_) && same(y, pointer_y_)) return;
    pointer_x_ = x;
    pointer_y_ = y;
    if (anchors_ > 0) visual_dirty_ = true;
}

void Instance::set_subpixel_animation(bool on) {
    if (std::exchange(subpixel_animation_, on) != on) visual_dirty_ = true;
}

UpdateStats Instance::update() {
    UpdateStats stats;
    stats.styles = resolve_styles();
    stats.laid_out = layout(stats);
    place();
    return stats;
}

bool Instance::needs_update() {
    return styles_dirty_ || visual_dirty_ || layout_forced_ || structure_changed_ || yoga_ == nullptr
        || std::ranges::any_of(elements(), [](const Element* e) { return e->style_dirty_ || e->overlay_dirty_ || e->record_dirty_ || e->measure_dirty_; });
}

// Pushes changed styles and runs Yoga when anything changed; true when it ran.
bool Instance::layout(UpdateStats& stats) {
    // Yoga's grid is fixed per tree, and a new font grid measures every label anew: both need a fresh one.
    if (yoga_ != nullptr && (pixel_grid() != yoga_grid_ || exact_fonts() != yoga_exact_fonts_)) free_yoga_tree();
    const bool created = yoga_ == nullptr;
    if (created) {
        yoga_ = YGConfigNew();
        yoga_grid_ = pixel_grid();
        yoga_exact_fonts_ = exact_fonts();
        YGConfigSetPointScaleFactor(yoga_, yoga_grid_);
        create_yoga(*root_);
    }
    std::vector<Element*> pushed;
    for (Element* e : elements()) {
        if (!std::exchange(e->record_dirty_, false)) continue;
        apply_style(e->yoga_, *e, metrics_.scale());
        pushed.push_back(e);
    }
    stats.records = static_cast<int>(pushed.size());
    // Findings follow an element's own style and its ancestors': only the subtrees of what changed can differ.
    std::set<const Element*> checked;
    const auto check = [&](auto&& self, Element& e) -> void {
        if (!checked.insert(&e).second) return;
        check_layout(e);
        for (const ElementPtr& c : e.children) self(self, *c);
    };
    for (Element* e : pushed) check(check, *e);
    for (Element* e : elements()) {
        if (!std::exchange(e->measure_dirty_, false) || !content_moves_box(*e)) continue;
        YGNodeMarkDirty(e->yoga_);
        stats.remeasured++;
    }
    if (stats.records == 0 && stats.remeasured == 0 && !layout_forced_ && !created) return false;
    layout_forced_ = false;
    YGNodeCalculateLayout(root_->yoga_, metrics_.width, metrics_.height, YGDirectionLTR);
    bool moved = false;
    for (Element* e : elements()) {
        if (!YGNodeGetHasNewLayout(e->yoga_)) continue;
        YGNodeSetHasNewLayout(e->yoga_, false);
        // A new node says it has a layout before Yoga ever visited it (inside a collapsed parent): that is no size.
        const auto known = [](float v) { return YGFloatIsUndefined(v) ? 0.0f : v; };
        const Rect now{known(YGNodeLayoutGetLeft(e->yoga_)), known(YGNodeLayoutGetTop(e->yoga_)),
                       known(YGNodeLayoutGetWidth(e->yoga_)), known(YGNodeLayoutGetHeight(e->yoga_))};
        moved |= !(std::exchange(e->yoga_rect_, now) == now);
    }
    // A structural edit can change a scroll extent without moving any surviving rect.
    if (moved || created || structure_changed_) stats.rects = read_rects();
    structure_changed_ = false;
    return true;
}

int Instance::read_rects() {
    int moved = 0;
    for (Element* e : elements()) {
        // Summed from the element up, one float at a time: fractional layouts must round as they always have.
        Rect r{0, 0, e->yoga_rect_.width, e->yoga_rect_.height};
        for (const Element* p = e; p != root_.get(); p = p->parent_element()) {
            r.x += p->yoga_rect_.x;
            r.y += p->yoga_rect_.y;
        }
        moved += std::exchange(e->layout_rect, r) == r ? 0 : 1;
    }
    for (Element* e : elements()) if (e->scroll_container()) read_scroll_extent(*e);
    visual_dirty_ = true;
    return moved;
}

void Instance::read_scroll_extent(Element& s) const {
    const float scale = metrics_.scale();
    const Rect& box = s.layout_rect;
    float right = 0, bottom = 0;
    for (const ElementPtr& c : s.children) {
        if (c->computed.collapsed()) continue;
        right = std::max(right, c->layout_rect.right() + std::max(0.0f, px(c->computed, "margin-right", scale)) - box.x);
        bottom = std::max(bottom, c->layout_rect.bottom() + std::max(0.0f, px(c->computed, "margin-bottom", scale)) - box.y);
    }
    right += px(s.computed, "padding-right", scale) + px(s.computed, "border-right-width", scale);
    bottom += px(s.computed, "padding-bottom", scale) + px(s.computed, "border-bottom-width", scale);
    s.max_scroll_x = s.can_scroll_x() ? std::max(0.0f, right - box.width) : 0.0f;
    s.max_scroll_y = s.can_scroll_y() ? std::max(0.0f, bottom - box.height) : 0.0f;
    s.scroll_x = std::clamp(s.scroll_x, 0.0f, s.max_scroll_x);
    s.scroll_y = std::clamp(s.scroll_y, 0.0f, s.max_scroll_y);
}

// --- Findings about the layout ---------------------------------------------------------------------------------------

void Instance::drop_findings(const std::string& key) {
    const auto it = layout_findings_.find(key);
    if (it == layout_findings_.end()) return;
    for (const Diagnostic& d : it->second) std::erase(diagnostics_, d);
    layout_findings_.erase(it);
}

// Replaces the element's findings, so that a fixed conflict stops being reported.
void Instance::check_layout(Element& e) {
    drop_findings(e.key);
    const ComputedStyle& s = e.computed;
    if (s.collapsed()) return;
    std::vector<Diagnostic> found;
    const auto add = [&](const char* code, std::string message) { found.push_back({Diagnostic::Severity::kWarning, code, e.key, std::move(message)}); };
    for (const bool horizontal : {true, false}) {
        const std::string dim = horizontal ? "width" : "height";
        const Length size = s.length(dim);
        if (e.parent != nullptr && size.kind == Length::Kind::kPercent && !definite(*e.parent_element(), horizontal)) {
            add("CYCLIC_PERCENTAGE", dim + ": " + java_text(size.value) + "% of a parent whose " + dim + " depends on its content; resolves as auto");
        }
    }
    for (const std::string dim : {"width", "height"}) {
        const Length min = s.length("min-" + dim), max = s.length("max-" + dim);
        if (min.kind == max.kind && min.is_length() && min.value > max.value) {
            add("CONFLICTING_CONSTRAINTS", "min-" + dim + " " + java_text(min.value) + " exceeds max-" + dim + " " + java_text(max.value) + "; min wins");
        }
    }
    if (s.is("position", "absolute")) {
        for (const auto& [near, far, dim] : {std::array{"left", "right", "width"}, std::array{"top", "bottom", "height"}}) {
            if (s.length(near).is_length() && s.length(far).is_length() && s.length(dim).is_length()) {
                add("CONFLICTING_CONSTRAINTS", std::string(near) + ", " + far + " and " + dim + " are all set; " + far + " is ignored");
            }
        }
    }
    if (found.empty()) return;
    for (const Diagnostic& d : found) report(d);
    layout_findings_[e.key] = std::move(found);
}

// --- Placement --------------------------------------------------------------------------------------------------------

float Instance::snap(float v) const {
    const float grid = yoga_ != nullptr ? yoga_grid_ : pixel_grid();
    return placing_free_ || !(grid > 0) ? v : round_half_up(v * grid) / grid;
}

void Instance::place() {
    if (!visual_dirty_) return;
    visual_dirty_ = false;
    anchors_ = shown_anchors_ = 0;
    place(*root_, 0, 0, std::nullopt, std::nullopt);
    paint_order_dirty_ = true;
}

namespace {

// The layer an element would paint in without its own -sb-layer.
int inherited_layer(const Element& e) {
    for (const Element* p = e.parent_element(); p != nullptr; p = p->parent_element()) {
        if (p->pointer_anchored()) return kCursorLayer;
        if (const auto l = p->explicit_layer()) return *l;
    }
    return 0;
}

}  // namespace

// `clip`: the ancestors' clip; changes outside it cannot change pixels. `outer`: the ancestors' composed transform.
void Instance::place(Element& e, float dx, float dy, std::optional<Rect> clip, const std::optional<Transform>& ancestors) {
    const auto layer = e.explicit_layer();
    if (layer && *layer != inherited_layer(e)) clip.reset();  // overlays escape their ancestors' clips
    const float scale = metrics_.scale();
    const Rect& l = e.layout_rect;
    std::optional<Transform> outer = ancestors;
    if (e.pointer_anchored()) {
        // At the pointer plus left/top, free of ancestor scroll, translation, transforms and clips.
        anchors_++;
        if (!e.computed.collapsed() && !e.computed.hidden()) shown_anchors_++;
        clip.reset();
        outer.reset();
        dx = (pointer_inside() ? pointer_x_ : l.x) + px(e.computed, "left", scale) - l.x;
        dy = (pointer_inside() ? pointer_y_ : l.y) + px(e.computed, "top", scale) - l.y;
    }
    // Offsets snap to the grid Yoga rounds to, so edges stay on whole pixels. With sub-pixel animation on, a subtree
    // whose translation animates glides instead.
    const bool was_free = placing_free_;
    placing_free_ |= subpixel_animation_ && (e.layer_style(Layer::kAnimation, "translate-x") != nullptr || e.layer_style(Layer::kAnimation, "translate-y") != nullptr);
    const float tx = snap(dx + px(e.computed, "translate-x", scale)), ty = snap(dy + px(e.computed, "translate-y", scale));
    e.rect = tx == 0 && ty == 0 ? l : Rect{l.x + tx, l.y + ty, l.width, l.height};
    e.transform = own_transform(e, e.rect);
    const std::optional<Transform> total = !outer ? e.transform : !e.transform ? outer : std::optional(outer->then(*e.transform));
    const Rect bounds = total ? total->bounds(e.rect) : e.rect;
    if (!(bounds == e.bounds)) {
        repaint(e.bounds.clipped(clip));
        repaint(bounds.clipped(clip));
        e.bounds = bounds;
    }
    const std::optional<Rect> child_clip = e.clips_children() ? std::optional(bounds.clipped(clip)) : clip;
    const bool scrolls = e.scroll_container();
    const float cx = scrolls ? snap(tx - e.scroll_x) : tx, cy = scrolls ? snap(ty - e.scroll_y) : ty;
    for (const ElementPtr& c : e.children) place(*c, cx, cy, child_clip, total);
    placing_free_ = was_free;
}

// scale and rotate about transform-origin, else the pivot of the sprite the element shows, else its centre.
std::optional<Transform> Instance::own_transform(const Element& e, const Rect& r) const {
    const auto scale = static_cast<float>(e.computed.number("scale", 1)), degrees = static_cast<float>(e.computed.number("rotate", 0));
    if (scale == 1 && degrees == 0) return std::nullopt;
    const Value* sprite = e.is("Image") ? &e.prop("source") : nullptr;
    if (sprite == nullptr || sprite->string() == nullptr) sprite = e.computed.get("background-image");
    std::optional<std::pair<double, double>> pivot;
    if (sprite != nullptr && sprite->string() != nullptr && context_.sprite_pivot) pivot = context_.sprite_pivot(*sprite->string());
    const auto origin = [&](std::string_view property, float size, double fallback) {
        const Length o = e.computed.length(property);
        return o.kind == Length::Kind::kPoints ? o.value * metrics_.scale()
            : o.kind == Length::Kind::kPercent ? size * o.value / 100.0f : static_cast<float>(static_cast<double>(size) * fallback);
    };
    const float cx = r.x + origin("transform-origin-x", r.width, pivot ? pivot->first : 0.5);
    const float cy = r.y + origin("transform-origin-y", r.height, pivot ? pivot->second : 0.5);
    return Transform::translate(cx, cy).then(Transform::rotate(degrees)).then(Transform::scale(scale)).then(Transform::translate(-cx, -cy));
}

// --- Paint order and hits -----------------------------------------------------------------------------------------------

void Instance::collect_order(Element& e, int layer) {
    for (const ElementPtr& c : e.children) {
        c->lifted = false;
        if (c->computed.collapsed()) continue;
        const std::optional<int> own = c->pointer_anchored() ? std::optional(kCursorLayer) : c->explicit_layer();
        c->lifted = own && *own != layer;
        if (c->lifted) paint_order_.push_back({c.get(), *own});
        collect_order(*c, own.value_or(layer));
    }
}

// Subtrees bottom to top; equal layers keep tree order. Painting and hits share it.
const std::vector<PaintEntry>& Instance::paint_order() {
    resolve_styles();
    place();
    if (std::exchange(paint_order_dirty_, false)) {
        paint_order_.clear();
        if (!root_->computed.collapsed()) {
            const int layer = root_->pointer_anchored() ? kCursorLayer : root_->explicit_layer().value_or(0);
            paint_order_.push_back({root_.get(), layer});
            collect_order(*root_, layer);
            std::ranges::stable_sort(paint_order_, {}, &PaintEntry::layer);
        }
    }
    return paint_order_;
}

namespace {

// Like Rect::clipped, but an empty overlap contains nothing, not even its corner: edges count as inside.
Rect hit_clip(const std::optional<Rect>& clip, const Rect& r) {
    if (!clip) return r;
    const float x = std::max(clip->x, r.x), y = std::max(clip->y, r.y);
    return {x, y, std::max(std::min(clip->right(), r.right()) - x, -1.0f), std::max(std::min(clip->bottom(), r.bottom()) - y, -1.0f)};
}

template <typename Accept>
Element* pick(Element& e, float x, float y, std::optional<Rect> clip, const Accept& accept) {
    if (e.computed.collapsed() || (clip && !clip->contains(x, y))) return nullptr;
    if (e.transform) {  // into the element's own space; the clips so far were checked outside it
        const auto inverse = e.transform->inverse();
        if (!inverse) return nullptr;
        const float lx = inverse->map_x(x, y);
        y = inverse->map_y(x, y);
        x = lx;
        clip.reset();
    }
    const std::optional<Rect> child_clip = e.clips_children() ? std::optional(hit_clip(clip, e.rect)) : clip;
    for (auto c = e.children.rbegin(); c != e.children.rend(); ++c) {
        if ((*c)->lifted) continue;
        if (Element* hit = pick(**c, x, y, child_clip, accept)) return hit;
    }
    return !e.computed.hidden() && e.rect.contains(x, y) && accept(e) ? &e : nullptr;
}

template <typename Accept>
Element* pick(const std::vector<PaintEntry>& order, float x, float y, bool cursor_layer, const Accept& accept) {
    for (auto entry = order.rbegin(); entry != order.rend(); ++entry) {
        if (entry->cursor() && !cursor_layer) continue;
        float lx = x, ly = y;
        if (const auto outer = entry->root->ancestor_transform()) {
            const auto inverse = outer->inverse();
            if (!inverse) continue;
            lx = inverse->map_x(x, y);
            ly = inverse->map_y(x, y);
        }
        if (Element* hit = pick(*entry->root, lx, ly, std::nullopt, accept)) return hit;
    }
    return nullptr;
}

}  // namespace

Element* Instance::hit(float x, float y) {
    return pick(paint_order(), x, y, false, [](const Element& e) {
        return !e.computed.is("picking-mode", "ignore") && !e.computed.is("pointer-events", "none");
    });
}

Element* Instance::hit_if(float x, float y, const std::function<bool(const Element&)>& eligible) {
    return pick(paint_order(), x, y, true, eligible);
}

}  // namespace mason::ui
