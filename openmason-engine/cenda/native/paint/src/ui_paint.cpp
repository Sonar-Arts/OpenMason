#include "ui_paint.hpp"

#include "ui_looks.hpp"

#include "include/effects/SkImageFilters.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace mason::ui {

using namespace palette;

namespace {

std::optional<uint32_t> color(const Element& e, std::string_view property) {
    const Value* v = e.computed.get(property);
    return v == nullptr ? std::nullopt : std::optional(parse_color(v, 0));
}
uint32_t tint(const Element& e) { return e.computed.color("-sb-tint", 0xFFFFFFFF); }
uint32_t text_color(const Element& e) { return e.computed.color("color", kTextPrimary); }
float opacity(const Element& e) { return static_cast<float>(e.computed.number("opacity", 1)); }
bool has(const Element& e, std::string_view property) { return e.computed.get(property) != nullptr; }

// An asset reference, null for none.
const std::string* asset(const Value* v) {
    const std::string* s = v == nullptr ? nullptr : v->string();
    return s == nullptr || *s == "none" ? nullptr : s;
}
// The theme's name in `property`; null for a keyword.
const std::string* theme_name(const Element& e, std::string_view property) {
    const std::string* s = asset(e.computed.get(property));
    return s == nullptr || *s == "auto" ? nullptr : s;
}

// An Image that is exactly one sprite draw. Its opacity and tint then ride on that draw's paint: a layer rounds twice.
bool is_lone_image(const Element& e) {
    return e.is("Image") && e.children.empty() && !e.scroll_container() && !has(e, "background-color") && !has(e, "background-image")
        && !has(e, "border-color") && !has(e, "-sb-shadow-color") && theme_name(e, "-sb-symbol") == nullptr && theme_name(e, "-sb-surface") == nullptr
        && !e.states.contains("focus-visible");
}

float ancestor_opacity(const Element& e) {
    float a = 1;
    for (const Element* p = e.parent_element(); p != nullptr && a > 0; p = p->parent_element()) a *= opacity(*p);
    return a;
}

void fade_layer(SkCanvas& c, float alpha) {
    SkPaint p;
    p.setAlphaf(alpha);
    c.saveLayer(nullptr, &p);
}

void concat(SkCanvas& c, const Transform& t) { c.concat(SkMatrix::MakeAll(t.a, t.c, t.tx, t.b, t.d, t.ty, 0, 0, 1)); }

}  // namespace

// --- Frame --------------------------------------------------------------------------------------------------

void Painter::prepare() {
    if (!host_.prepare) return;
    scale_ = ui_.metrics().scale();
    const Rect viewport{0, 0, ui_.metrics().width, ui_.metrics().height};
    for (const PaintEntry& p : ui_.paint_order()) {
        if (p.cursor() ? ui_.pointer_inside() : ancestor_opacity(*p.root) > 0) prepare(*p.root, viewport);
    }
}

void Painter::prepare(const Element& e, const Rect& clip) {
    if (e.computed.collapsed() || e.computed.number("opacity", 1) <= 0) return;
    const Rect shown = clip.clipped(e.bounds);
    const std::string* id = e.computed.hidden() || shown.empty() || e.bounds.empty() || e.rect.empty() ? nullptr : provider_of(e);
    if (id != nullptr) {
        std::string problem;
        if (host_.prepare({HostDraw::Kind::kProvider, *id, e, e.rect, scale_}, problem) == HostAnswer::kFailed) {
            report(Diagnostic::Severity::kError, "DRAW_PROVIDER_FAILED", e, *id, "draw provider '" + *id + "' failed to prepare: " + problem);
        }
    }
    const Rect& inner = e.clips_children() ? shown : clip;
    if (inner.empty()) return;
    for (const ElementPtr& c : e.children) if (!c->lifted) prepare(*c, inner);
}

NextChange Painter::paint(mp_surface& surface, const Frame& frame) {
    surface_ = &surface;
    canvas_ = surface.canvas();
    frame_ = frame;
    next_ = {};
    scale_ = ui_.metrics().scale();
    const std::vector<PaintEntry>& order = ui_.paint_order();
    for (const PaintEntry& p : order) if (!p.cursor()) entry(p);
    if (frame.tooltip != nullptr) tooltip(*frame.tooltip);
    if (ui_.pointer_inside()) for (const PaintEntry& p : order) if (p.cursor()) entry(p);
    return next_;
}

// A lifted overlay still turns, scales and fades with its ancestors; the cursor layer only follows the pointer.
void Painter::entry(const PaintEntry& p) {
    const float alpha = p.cursor() ? 1 : ancestor_opacity(*p.root);
    if (alpha <= 0) return;
    const SkAutoCanvasRestore restore(canvas_, false);
    if (alpha < 1) fade_layer(*canvas_, alpha);
    if (const auto outer = p.cursor() ? std::nullopt : p.root->ancestor_transform()) {
        canvas_->save();
        concat(*canvas_, *outer);
    }
    subtree(*p.root);
}

void Painter::subtree(const Element& e) {
    const float alpha = opacity(e);
    if (e.computed.collapsed() || alpha <= 0) return;
    const SkAutoCanvasRestore restore(canvas_, false);
    const bool lone = is_lone_image(e), hidden = e.computed.hidden();
    if (alpha < 1 && !lone) fade_layer(*canvas_, alpha);
    if (e.transform) {
        canvas_->save();
        concat(*canvas_, *e.transform);
    }
    if (!hidden && !e.rect.empty()) own(e, lone);
    if (!e.children.empty()) {
        const SkAutoCanvasRestore clip(canvas_, e.clips_children());
        if (e.clips_children()) canvas_->clipRect(sk(e.rect), e.computed.is("-sb-clip", "antialias"));
        for (const ElementPtr& c : e.children) if (!c->lifted) subtree(*c);
        if (!e.clips_children()) canvas_->save();  // what the guard pops
    }
    if (e.scroll_container() && !hidden) scrollbars(e);
}

// The element without its children, bottom to top.
void Painter::own(const Element& e, bool lone) {
    const SkAutoCanvasRestore restore(canvas_, false);
    lone_ = lone ? SpritePaint{tint(e), opacity(e)} : SpritePaint{};
    if (!lone && tint(e) != 0xFFFFFFFF) {
        SkPaint p;
        p.setColorFilter(SkColorFilters::Blend(tint(e), SkBlendMode::kModulate));
        canvas_->saveLayer(nullptr, &p);
    }
    // An Image's shadow rides on the image's own paint: a filtered layer samples differently.
    const auto shadow = color(e, "-sb-shadow-color");
    const sk_sp<SkImageFilter> filter = !shadow ? nullptr : SkImageFilters::DropShadow(px(e, "-sb-shadow-offset-x"), px(e, "-sb-shadow-offset-y"),
        px(e, "-sb-shadow-blur"), px(e, "-sb-shadow-blur"), *shadow, nullptr);
    const std::string* background_image = asset(e.computed.get("background-image"));
    const bool image_shadow = e.is("Image") && !has(e, "background-color") && !has(e, "background-image");
    const int unshadowed = canvas_->getSaveCount();
    if (shadow && !image_shadow) {
        SkPaint p;
        p.setImageFilter(filter);
        canvas_->saveLayer(nullptr, &p);
    }
    const float radius = px(e, "border-radius");
    if (const auto fill = color(e, "background-color")) fill_rounded(*canvas_, e.rect, radius, *fill);
    image(e, background_image);
    if (const std::string* name = theme_name(e, "-sb-surface")) surface(e, *name);
    if (const std::string* name = theme_name(e, "-sb-symbol")) symbol(e, *name);
    if (e.is("Image")) image(e, asset(&e.prop("source")), image_shadow ? filter : nullptr);
    else content(e, has(e, "background-color") || background_image != nullptr, e.computed.keyword("-sb-surface", "auto") == "auto");
    border(e, radius);
    if (e.states.contains("focus-visible") && !e.is("Button") && !e.is("TextField")) {
        const float gap = 2 * scale_;
        stroke_rounded(*canvas_, {e.rect.x - gap, e.rect.y - gap, e.rect.width + 2 * gap, e.rect.height + 2 * gap}, radius + gap, kTextAccent, gap);
    }
    canvas_->restoreToCount(unshadowed);
    status(e);
}

void Painter::content(const Element& e, bool styled_background, bool auto_surface) {
    if (e.is("Button")) {
        if (styled_background || !auto_surface) return;
        const bool lit = e.states.contains("hover") || e.states.contains("active") || e.states.contains("focus-visible");
        stone_button(*canvas_, e.rect, ButtonLook::kRadius * scale_, !e.enabled_in_hierarchy() ? ButtonLook::kDisabled : lit ? ButtonLook::kHighlight : ButtonLook::kNormal);
    } else if (e.is("Label")) {
        label(e);
    } else if (e.is("DrawProvider")) {
        draw_provider(e, e.rect);
    } else if (e.is("TextField")) {
        text_field(e, styled_background);
    } else if (e.is("Canvas")) {
        script_canvas(e);
    } else if (e.widget.type.find(':') != std::string::npos) {
        ask({HostDraw::Kind::kWidget, e.widget.type, e, e.rect, scale_});
    }
}

// --- The host's things --------------------------------------------------------------------------------------------

const std::string* Painter::provider_of(const Element& e) const {
    if (!e.is("DrawProvider") && !host_.provider_widgets.contains(e.widget.type)) return nullptr;
    const std::string* id = e.prop("provider").string();
    return id == nullptr || id->empty() ? nullptr : id;
}

HostAnswer Painter::ask(const HostDraw& what) {
    if (!host_.draw) return HostAnswer::kUnknown;
    const SkAutoCanvasRestore restore(canvas_, true);
    std::string problem;
    const HostAnswer answer = host_.draw(*surface_, what, problem);
    if (answer == HostAnswer::kFailed) {
        static constexpr const char* kKinds[] = {"draw provider", "surface", "symbol", "widget"};
        report(Diagnostic::Severity::kError, "DRAW_PROVIDER_FAILED", what.element, what.name,
               std::string(kKinds[static_cast<int>(what.kind)]) + " '" + what.name + "' failed: " + problem);
    }
    return answer;
}

void Painter::draw_provider(const Element& e, const Rect& rect) {
    const std::string* id = provider_of(e);
    // Clipped away: prepare skipped it too, and its texture may be an old one.
    if (id == nullptr || canvas_->quickReject(sk(rect))) return;
    const HostAnswer answer = ask({HostDraw::Kind::kProvider, *id, e, rect, scale_});
    if (answer == HostAnswer::kUnknown) {
        report(Diagnostic::Severity::kError, "MISSING_DRAW_PROVIDER", e, *id, "no draw provider '" + *id + "' is registered with this host");
    }
    if (answer != HostAnswer::kDone) placeholder(rect);
}

// Loud, so that a missing provider is never just an empty element.
void Painter::placeholder(const Rect& r) {
    constexpr uint32_t kFill = 0x66FF00FF, kEdge = 0xFFFF00FF;
    const float side = std::min(r.width, r.height), inset = std::min(2 * scale_, side / 4), size = side * 0.5f;
    const Rect inner{r.x + inset, r.y + inset, r.width - 2 * inset, r.height - 2 * inset};
    fill_rect(*canvas_, inner, kFill);
    stroke_rect(*canvas_, inner, kEdge, std::max(1.0f, scale_));
    if (size > 4) draw_symbol(*canvas_, Symbol::kWarning, {r.x + (r.width - size) / 2, r.y + (r.height - size) / 2, size, size}, kEdge);
}

void Painter::surface(const Element& e, const std::string& name) {
    if (!draw_surface(*canvas_, name, e.rect) && ask({HostDraw::Kind::kSurface, name, e, e.rect, scale_}) == HostAnswer::kUnknown) {
        report(Diagnostic::Severity::kWarning, "UNKNOWN_SURFACE", e, name, "no surface '" + name + "' in this host's theme");
    }
}

void Painter::symbol(const Element& e, const std::string& name) {
    const uint32_t shadow = e.computed.is("-sb-text-effect", "none") ? 0 : kTextShadow;
    if (const auto own = find_symbol(name)) {
        const Rect& r = e.rect;
        if (shadow != 0) draw_symbol(*canvas_, *own, {r.x + 1, r.y + 1, r.width, r.height}, shadow);
        draw_symbol(*canvas_, *own, r, text_color(e));
    } else if (ask({HostDraw::Kind::kSymbol, name, e, e.rect, scale_, text_color(e), shadow}) == HostAnswer::kUnknown) {
        report(Diagnostic::Severity::kWarning, "UNKNOWN_SYMBOL", e, name, "no symbol '" + name + "' in this host's theme");
    }
}

// Once per element and name: a broken one would report every frame.
void Painter::report(Diagnostic::Severity severity, const char* code, const Element& e, const std::string& name, std::string message) {
    if (reported_.insert(std::string(code) + "|" + e.key + "|" + name).second) ui_.report({severity, code, e.key, std::move(message)});
}

// --- Images -------------------------------------------------------------------------------------------------------

void Painter::note(double at, const Rect& area) {
    if (std::isinf(at)) return;
    next_.at = std::min(next_.at, at);
    next_.area = next_.area.united(area);
}

void Painter::image(const Element& e, const std::string* reference, sk_sp<SkImageFilter> filter) {
    const Picture* picture = reference == nullptr ? nullptr : assets_.picture(e.component_id, *reference);
    if (picture == nullptr) return;
    const Sprite& s = picture->region(e);
    double start = 0;  // looping sprites follow the document's clock, so all copies move in step
    if (s.loop == Loop::kOnce && s.frames.size() > 1 && !frame_.reduced_motion) {
        Start& own = starts_[e];
        if (own.sprite != s || frame_.clock < own.at) own = {s, frame_.clock};
        start = own.at;
    }
    SpritePaint how = lone_;
    how.filter = std::move(filter);
    const auto time = frame_.reduced_motion ? std::nullopt : std::optional(frame_.clock - start);
    note(start + draw_sprite(*canvas_, *picture, s, e.rect, e.computed, scale_, time, how), e.bounds);
}

// --- Text ---------------------------------------------------------------------------------------------------------

void Painter::label(const Element& e) {
    const auto font = texts_.font(e, scale_);
    const std::string text = texts_.shown(e, "text");
    if (!font || text.empty()) return;
    const Rect& r = e.rect;
    const uint32_t ink = text_color(e);
    const float baseline = r.y + texts_.baseline(e, r.width, r.height, scale_);
    const std::string_view effect = e.computed.keyword("-sb-text-effect", "shadow"), side = e.computed.keyword("text-align", "left");
    const Align align = side == "center" ? Align::kCenter : side == "right" ? Align::kRight : Align::kLeft;
    const auto shadow = color(e, "-sb-text-shadow-color");
    const float anchor = align == Align::kCenter ? r.x + r.width / 2 : align == Align::kRight ? r.right() : r.x;
    if (!Texts::breaks_lines(e)) return draw_text(*canvas_, text, anchor, baseline, *font, ink, align, effect, shadow);

    const Lines& broken = texts_.lines(e, r.width, scale_);
    const float pitch = Texts::line_pitch(e, *font, scale_);
    for (std::size_t i = 0; i < broken.lines.size(); i++) {
        const Line& line = broken.lines[i];
        const float y = baseline + static_cast<float>(i) * pitch;
        const float x = align == Align::kCenter ? r.x + (r.width - line.width) / 2 : align == Align::kRight ? r.right() - line.width : r.x;
        for (const Run& run : line.runs) {
            // A markup colour keeps the element's alpha, so fading the label fades every run.
            const uint32_t c = !run.style.color ? ink : ((*run.style.color >> 24) * (ink >> 24) / 255) << 24 | (*run.style.color & 0xFFFFFFu);
            const SkFont styled = Texts::styled(*font, run.style);
            draw_text(*canvas_, run.text, x + run.x, y, styled, c, Align::kLeft, effect, shadow);
            if (run.style.underline && !is_blank(run.text)) {
                const float size = styled.getSize();
                fill_rect(*canvas_, {x + run.x, y + std::max(1.0f, size * 0.1f), run.width, std::max(1.0f, size * 0.07f)}, c);
            }
        }
    }
}

void Painter::text_field(const Element& e, bool styled_background) {
    const Rect& r = e.rect;
    const bool focused = e.states.contains("focus");
    if (!styled_background) {
        fill_rounded(*canvas_, r, 3 * scale_, focused ? 0xFF2A2A2A : 0xFF1F1F1F);
        stroke_rect(*canvas_, {r.x + 0.5f, r.y + 0.5f, r.width - 1, r.height - 1}, focused ? kSliderFill : 0xFF0F0F0F, (focused ? 1.5f : 1.0f) * scale_);
    }
    const auto font = texts_.font(e, scale_);
    if (!font) return;
    const TextLine line = texts_.text_line(e, scale_);
    const TextFieldGeometry g = TextFieldGeometry::of(e, line, scale_);
    std::optional<FieldState> state = host_.field ? host_.field(e, g, line) : std::nullopt;
    if (!state) {
        state.emplace().shown = utf16(e.text("text"));
        if (e.flag("password")) state->shown.assign(count_clusters(state->shown), u'*');
    }
    const uint32_t ink = !e.enabled_in_hierarchy() ? kTextDisabled : text_color(e);
    const SkAutoCanvasRestore restore(canvas_, true);
    canvas_->clipRect(SkRect::MakeLTRB(g.left, r.y, g.left + g.width, r.bottom()), false);
    if (state->shown.empty() && !state->composing) {
        draw_text(*canvas_, texts_.shown(e, "placeholder"), g.left, g.baseline(0), *font, kTextDisabled);
        // falls through: an empty field still shows its caret, on its one empty line
    }
    const float x0 = g.left - state->scroll_x;
    const std::u16string_view shown = state->shown;
    bool caret_due = state->caret.has_value();
    for (std::size_t start = 0, i = 0; start <= shown.size(); i++) {
        const std::size_t end = line_end(shown, start);
        const std::u16string_view text = shown.substr(start, end - start);
        const float top = g.top + static_cast<float>(i) * g.line_height, baseline = g.baseline(static_cast<int>(i));
        // The part of [from, to) on this line, in its indices.
        const auto part = [&](std::size_t from, std::size_t to) { return std::pair(std::max(from, start) - start, std::max(std::min(to, end), start) - start); };
        if (const auto [a, b] = part(state->selection_start, state->selection_end); a < b) {
            const float from = x0 + line.caret_x(text, a), to = x0 + line.caret_x(text, b);
            fill_rect(*canvas_, {from, top, to - from, g.line_height}, 0x606A82C8);
        }
        draw_text(*canvas_, utf8(text), x0, baseline, *font, ink);
        if (state->composing) {
            if (const auto [a, b] = part(state->preedit_start, state->preedit_end); a < b) {
                const float from = x0 + line.caret_x(text, a);
                fill_rect(*canvas_, {from, baseline + 2 * scale_, line.caret_x(text, b) - (from - x0), std::max(1.0f, scale_)}, ink);
            }
        }
        if (caret_due && *state->caret <= end) {
            caret_due = false;
            const float x = x0 + line.caret_x(text, *state->caret - start);
            if (e.computed.is("-sb-caret", "underscore")) draw_text(*canvas_, "_", x, baseline, *font, ink);
            else fill_rect(*canvas_, {round_half_up(x), top + scale_, std::max(1.0f, 1.5f * scale_), g.line_height - 2 * scale_}, kTextPrimary);
        }
        start = end + 1;
    }
}

void Painter::tooltip(const Tooltip& t) {
    const auto font = texts_.house_font(kTooltipFontSize);
    if (!font) return;
    float dx = 0, dy = 4 * scale_;
    if (!t.from_focus) {
        const Length own = ui_.root().computed.length("-sb-tooltip-offset");
        dx = dy = round_half_up(own.kind == Length::Kind::kUnset ? 15 * scale_ : own.px(scale_, 0));
    }
    draw_tooltip(*canvas_, *font, t.text, t.x + dx, t.y + dy, static_cast<int>(ui_.metrics().width), static_cast<int>(ui_.metrics().height), frame_.tooltip_scale);
}

// --- Edges, bars and marks -------------------------------------------------------------------------------------------

void Painter::border(const Element& e, float radius) {
    const auto c = color(e, "border-color");
    if (!c) return;
    const Rect& r = e.rect;
    const float left = px(e, "border-left-width"), top = px(e, "border-top-width"), right = px(e, "border-right-width"), bottom = px(e, "border-bottom-width");
    if (left <= 0 && top <= 0 && right <= 0 && bottom <= 0) return;
    if (left == top && top == right && right == bottom) {
        const bool centred = e.computed.is("-sb-border-align", "center");
        stroke_rounded(*canvas_, centred ? Rect{r.x - left / 2, r.y - left / 2, r.width + left, r.height + left} : r, radius, *c, left);
        return;
    }
    fill_rect(*canvas_, {r.x, r.y, r.width, top}, *c);
    fill_rect(*canvas_, {r.x, r.bottom() - bottom, r.width, bottom}, *c);
    fill_rect(*canvas_, {r.x, r.y, left, r.height}, *c);
    fill_rect(*canvas_, {r.right() - right, r.y, right, r.height}, *c);
}

void Painter::scrollbars(const Element& e) {
    for (const bool vertical : {true, false}) {
        if (const auto bar = Scrollbar::of(e, vertical, scale_)) {
            fill_rect(*canvas_, bar->track, kScrollbarTrack);
            fill_rect(*canvas_, bar->thumb, kScrollbarThumb);
        }
    }
}

// A state is a symbol, never a colour alone.
void Painter::status(const Element& e) {
    struct Mark {
        std::string_view name;
        Symbol symbol;
        uint32_t color;
    };
    static constexpr Mark kMarks[] = {{"success", Symbol::kCheck, 0xFF32C832}, {"error", Symbol::kCross, 0xFFC83232}, {"warning", Symbol::kWarning, 0xFFE0A030},
        {"info", Symbol::kInfo, 0xFF6A82C8}, {"busy", Symbol::kGear, kTextPrimary}};
    const auto mark = std::ranges::find(kMarks, e.states.contains("invalid") ? "error" : e.text("status"), &Mark::name);
    const float size = std::min(16 * scale_, e.rect.height - 4 * scale_);
    if (mark == std::end(kMarks) || size <= 2) return;
    draw_symbol(*canvas_, mark->symbol, {e.rect.right() - size - 6 * scale_, e.rect.y + (e.rect.height - size) / 2, size, size}, mark->color);
}

// --- Script canvases ------------------------------------------------------------------------------------------------------

namespace {

// Java's (int) of a float: truncates, saturates, 0 for NaN.
int to_int(float v) {
    if (std::isnan(v)) return 0;
    if (v >= 2147483648.0f) return std::numeric_limits<int>::max();
    return v <= -2147483648.0f ? std::numeric_limits<int>::min() : static_cast<int>(v);
}

float clamped(float v, float high) { return std::clamp(v, 0.0f, high); }

uint32_t argb(float rgb, float alpha) {
    return static_cast<uint32_t>(to_int(round_half_up(clamped(alpha, 1) * 255))) << 24 | (static_cast<uint32_t>(to_int(rgb)) & 0xFFFFFFu);
}

// Halves round away from zero. A float times 10^6 is exact in a double.
std::string decimal(float value, int decimals) {
    const double v = static_cast<double>(value);
    if (!std::isfinite(v)) return java_text(value);
    char out[64];
    if (decimals <= 0) {
        std::snprintf(out, sizeof out, "%.0f", std::floor(v + 0.5) + 0.0);
        return out;
    }
    const int places = std::min(decimals, 6);
    const double power = std::pow(10.0, places);
    std::snprintf(out, sizeof out, "%.*f", places, std::round(v * power) / power);
    return out;
}

}  // namespace

// Commands are floats, an opcode first. Coordinates are logical, from the element's corner; a colour is 0xRRGGBB and an
// alpha. A command that is unknown or cut short ends the frame's drawing.
void Painter::script_canvas(const Element& e) {
    const auto commands = host_.canvas ? host_.canvas(e) : std::nullopt;
    if (!commands) return;
    const SkAutoCanvasRestore restore(canvas_, true);
    canvas_->clipRect(sk(e.rect), false);
    const int base = canvas_->getSaveCount();
    float tx = 0, ty = 0;
    NextChange sprites;
    const auto named = [](std::span<const std::string> names, float index) {
        const int i = to_int(index);
        return i < 0 || static_cast<std::size_t>(i) >= names.size() ? nullptr : &names[static_cast<std::size_t>(i)];
    };
    for (std::span<const float> rest = commands->floats; !rest.empty();) {
        // Arguments of rect 2, circle 3, line 4, sprite 5, text 6, number 7, clip 8, unclip 9, translate 10, reset 11.
        static constexpr std::size_t kArguments[] = {6, 5, 7, 10, 6, 7, 4, 0, 2, 0};
        const int op = to_int(rest[0]);
        if (op < 2 || op > 11 || rest.size() <= kArguments[op - 2]) break;
        const float* a = rest.data() + 1;
        rest = rest.subspan(1 + kArguments[op - 2]);
        const auto x = [&](float v) { return e.rect.x + (v + tx) * scale_; };
        const auto y = [&](float v) { return e.rect.y + (v + ty) * scale_; };
        const auto box = [&](const float* v) { return sk(Rect{x(v[0]), y(v[1]), v[2] * scale_, v[3] * scale_}); };
        switch (op) {
            case 2: canvas_->drawRect(box(a), paint_of(argb(a[4], a[5]))); break;
            case 3: canvas_->drawCircle(x(a[0]), y(a[1]), a[2] * scale_, paint_of(argb(a[3], a[4]))); break;
            case 4: canvas_->drawLine(x(a[0]), y(a[1]), x(a[2]), y(a[3]), paint_of(argb(a[5], a[6]), a[4] * scale_)); break;
            case 5: {
                const std::string* reference = named(commands->textures, a[0]);
                const Picture* picture = reference == nullptr ? nullptr : assets_.picture({}, *reference);
                if (picture == nullptr) break;
                const Sprite& s = picture->still();
                int sx = s.x, sy = s.y;
                if (s.frames.size() > 1 && !frame_.reduced_motion) {
                    const FrameTime f = frame_at(s.frames, s.loop, frame_.clock);
                    sx = s.frames[f.index].x;
                    sy = s.frames[f.index].y;
                    note(f.next, e.rect);
                }
                const auto left = static_cast<float>(sx), top = static_cast<float>(sy), w = static_cast<float>(s.w), h = static_cast<float>(s.h);
                // A part (u, v in the region's pixels) never reaches the sheet's neighbours; a negative end is the whole region.
                const bool whole = a[7] < 0 || a[8] < 0;
                const SkRect from = whole ? SkRect::MakeLTRB(left, top, left + w, top + h)
                    : SkRect::MakeLTRB(left + clamped(a[5], w), top + clamped(a[6], h), left + clamped(a[7], w), top + clamped(a[8], h));
                SkPaint paint = paint_of(0xFF000000);
                paint.setAlphaf(clamped(a[9], 1));
                canvas_->drawImageRect(picture->texture().get(), from, box(a + 1), SkSamplingOptions(SkFilterMode::kNearest), &paint, SkCanvas::kStrict_SrcRectConstraint);
                break;
            }
            case 6:
            case 7: {
                const std::string* string = op == 6 ? named(commands->strings, a[0]) : nullptr;
                const auto font = texts_.house_font(a[3] * scale_);
                if (!font || (op == 6 && string == nullptr)) break;
                const std::string text = op == 6 ? *string : decimal(a[0], to_int(a[6]));
                canvas_->drawSimpleText(text.data(), text.size(), SkTextEncoding::kUTF8, x(a[1]), y(a[2]), *font, paint_of(argb(a[4], a[5])));
                break;
            }
            case 8:
                canvas_->save();
                canvas_->clipRect(box(a), false);
                break;
            case 9:
                if (canvas_->getSaveCount() > base) canvas_->restore();
                break;
            case 10:
                tx += a[0];
                ty += a[1];
                break;
            default: tx = ty = 0; break;
        }
    }
}

}  // namespace mason::ui
