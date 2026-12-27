// The editor behind a TextField element: keys and pointer onto TextEdit, the value back onto the element.
#include "input.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace mason::ui {

namespace {

enum Key {
    kSpace = 32, kA = 65, kC = 67, kV = 86, kX = 88, kY = 89, kZ = 90, kGrave = 96, kWorld1 = 161, kWorld2 = 162, kEscape = 256, kEnter,
    kTab, kBackspace, kDelete = 261, kRight, kLeft, kDown, kUp, kHome = 268, kEnd, kKeypad0 = 320, kKeypadEnter = 335, kKeypadEqual,
    kLeftShift = 340, kRightSuper = 347,
};

// Its character arrives as text input.
bool printable(int key) {
    return (key >= kSpace && key <= kGrave) || key == kWorld1 || key == kWorld2 || (key >= kKeypad0 && key <= kKeypadEqual && key != kKeypadEnter);
}

}  // namespace

TextFieldGeometry TextFieldGeometry::of(const Element& e, const TextLine& line, float scale) {
    const Rect& r = e.rect;
    const ComputedStyle& s = e.computed;
    const auto pad = [&](std::string_view property, float fallback) { return s.length(property).px(scale, fallback * scale); };
    const float left = pad("padding-left", 10), right = pad("padding-right", 10), above = pad("padding-top", 6), below = pad("padding-bottom", 6);
    const float width = std::max(0.0f, r.width - left - right);
    if (e.flag("multiline")) {
        return {r.x + left, r.y + above, width, std::max(0.0f, r.height - above - below), line.line_height, line.ascent};
    }
    // A single line is centred, or has its baseline where -sb-baseline says.
    const Length baseline = s.length("-sb-baseline");
    const float top = baseline.is_fixed() ? r.y + baseline.px(scale, 0) - line.ascent
        : baseline.kind == Length::Kind::kPercent ? r.y + r.height * baseline.value / 100.0f - line.ascent
        : r.y + (r.height - line.line_height) / 2.0f;
    return {r.x + left, top, width, line.line_height, line.line_height, line.ascent};
}

std::size_t TextFieldGeometry::line_at(float y, std::size_t lines) const {
    const float i = std::floor((y - top) / line_height);
    return i >= 1 && lines > 0 ? static_cast<std::size_t>(std::min(i, static_cast<float>(lines - 1))) : 0;
}

TextField::TextField(Input& input, ElementPtr e) : element(std::move(e)), input_(input) {
    sync();
    committed_ = edit.text();
}

// --- What is shown -------------------------------------------------------------------------------------------------------

std::u16string TextField::shown() const {
    std::u16string s = edit.shown();
    return element->flag("password") ? std::u16string(count_clusters(s), u'*') : s;
}

std::size_t TextField::shown_index(std::size_t i) const {
    return element->flag("password") ? count_clusters(edit.shown().substr(0, i)) : i;
}

std::size_t TextField::shown_text_index(std::size_t i) const {
    i = std::min(i, edit.text().size());
    return shown_index(i > edit.caret() ? i + edit.preedit_length() : i);
}

bool TextField::caret_visible(double interval, bool reduced_motion) const {
    if (!focused_ || reduced_motion || interval <= 0) return focused_;
    return std::fmod(input_.events.now - blink_start_, 2 * interval) < interval;
}

float TextField::scroll_x(const TextFieldGeometry& g, const TextLine& line) {
    if (multiline()) return 0;
    const std::u16string s = shown();
    const float caret = line.caret_x(s, shown_caret()), full = line.caret_x(s, s.size());
    if (caret - scroll_x_ > g.width) scroll_x_ = caret - g.width;
    if (caret - scroll_x_ < 0) scroll_x_ = caret;
    scroll_x_ = std::clamp(scroll_x_, 0.0f, std::max(0.0f, full - g.width));
    return scroll_x_;
}

std::size_t TextField::index_at(float x, float y) {
    const TextLine line = input_.host_.text_line(*element);
    const TextFieldGeometry g = TextFieldGeometry::of(*element, line, input_.scale());
    const std::u16string s = shown();
    std::size_t i = 0;
    if (!multiline()) {
        const float scroll = scroll_x(g, line);
        i = line.index_at(s, x - g.left + scroll);
    } else {
        std::size_t start = 0;
        for (std::size_t n = g.line_at(y, static_cast<std::size_t>(std::ranges::count(s, u'\n')) + 1); n > 0; n--) start = line_end(s, start) + 1;
        i = start + line.index_at(std::u16string_view(s).substr(start, line_end(s, start) - start), x - g.left);
    }
    return element->flag("password") ? cluster_offset(edit.text(), i) : i;
}

// --- Element and model ------------------------------------------------------------------------------------------------------

void TextField::sync() {
    const auto mode = element->binding_mode("prop:text");
    const bool read_only = element->flag("readOnly") || mode == BindingMode::kToTarget || mode == BindingMode::kOnce;
    std::array<Value, 5> from{element->prop("multiline"), element->prop("maxLength"), read_only, element->prop("inputFilter"), element->prop("pattern")};
    if (from != rules_from_) {
        const double* max = from[1].number();
        edit.rules = {max == nullptr ? -1 : static_cast<int>(std::clamp(*max, -1.0, 2147483647.0)), input_filter(element->text("inputFilter")), multiline(), read_only};
        pattern_ = element->text("pattern");
        try {
            if (!pattern_.empty() && input_.host_.matches) input_.host_.matches(pattern_, "");
        } catch (const std::invalid_argument& problem) {
            pattern_.clear();
            element->owner.report({Diagnostic::Severity::kError, "PROPERTY_TYPE", element->key, std::string("pattern is not a valid regular expression: ") + problem.what()});
        }
        rules_from_ = std::move(from);
    }
    if (const std::string_view value = element->text("text"); last_text_ != value) {
        last_text_ = value;
        edit.set_text(utf16(value));
        if (!focused_) committed_ = edit.text();
    }
}

bool TextField::valid() const { return pattern_.empty() || !input_.host_.matches || input_.host_.matches(pattern_, utf8(edit.text())); }

void TextField::changed(const std::u16string& before) {
    if (edit.text() == before) return;
    Event e(EventType::kChange);
    e.previous = utf8(before);
    e.text = utf8(edit.text());
    element->write_prop("text", e.text);
    last_text_ = element->text("text");
    element->set_state("invalid", !valid());
    input_.events.dispatch(e, element);
}

void TextField::commit() {
    const bool good = valid();
    element->set_state("invalid", !good);
    if (!good) return;
    Event e(EventType::kCommit);
    e.previous = utf8(committed_);
    e.text = utf8(edit.text());
    committed_ = at_focus_ = edit.text();
    input_.events.dispatch(e, element);
}

void TextField::blink() { blink_start_ = input_.events.now; }

void TextField::focus_in(Device device) {
    sync();
    focused_ = true;
    at_focus_ = edit.text();
    if (device == Device::kKeyboard || device == Device::kGamepad) edit.select_all();
    blink();
}

void TextField::focus_out() {
    edit.cancel_composition();
    focused_ = false;
    const bool* on_blur = element->prop("commitOnBlur").boolean();
    if ((on_blur == nullptr || *on_blur) && edit.text() != committed_) commit();
}

// --- Input --------------------------------------------------------------------------------------------------------------------

bool TextField::key(int key, int mods) {
    const bool alt_gr = (mods & kControl) != 0 && (mods & kAlt) != 0;  // how Windows sends it: typing, never a shortcut
    const bool ctrl = (mods & kSuper) != 0 || ((mods & kControl) != 0 && !alt_gr), shift = (mods & kShift) != 0;
    if (edit.composing()) return key != kTab;  // the editing keys are the IME's
    if (key >= kLeftShift && key <= kRightSuper) return true;  // a Shift held to type must not also make a player sneak
    const std::u16string before = edit.text();
    const std::size_t caret = edit.caret();
    bool taken = true;
    switch (key) {
        case kLeft: case kRight: {
            const std::size_t start = line_start(before, caret);
            const bool rtl = right_to_left(std::u16string_view(before).substr(start, line_end(before, caret) - start));
            edit.move((key == kRight) != rtl, shift, ctrl);
            break;
        }
        case kHome: edit.place(ctrl ? 0 : line_start(before, caret), shift); break;
        case kEnd: edit.place(ctrl ? before.size() : line_end(before, caret), shift); break;
        case kUp: case kDown:
            if (!multiline()) return false;  // moves the focus
            edit.move_line(key == kDown, shift, input_.host_.text_line(*element));
            break;
        case kBackspace: edit.erase(false, ctrl); break;
        case kDelete: edit.erase(true, ctrl); break;
        case kEnter: case kKeypadEnter:
            if (multiline() && !ctrl) edit.insert(u"\n", false);
            else commit();
            break;
        case kEscape:
            if (before == at_focus_) return false;  // nothing to revert: the screen's
            edit.set_text(at_focus_);
            break;
        case kTab: taken = false; break;
        default: taken = ctrl ? shortcut(key, shift) : printable(key) && ((mods & kAlt) == 0 || alt_gr);
    }
    changed(before);
    blink();
    return taken;
}

bool TextField::shortcut(int key, bool shift) {
    const InputHost& host = input_.host_;
    const auto copy = [&] {
        const bool copies = edit.has_selection() && !element->flag("password");
        if (copies && host.write_clipboard) host.write_clipboard(utf8(edit.selected()));
        return copies;
    };
    switch (key) {
        case kA: edit.select_all(); break;
        case kC: copy(); break;
        case kX: if (!edit.rules.read_only && copy()) edit.erase(false, false); break;
        case kV: if (host.read_clipboard) edit.insert(utf16(host.read_clipboard()), false); break;
        case kZ: if (shift) edit.redo(); else edit.undo(); break;
        case kY: edit.redo(); break;
        default: return false;
    }
    return true;
}

void TextField::type(std::string_view text) {
    const std::u16string before = edit.text();
    edit.insert(utf16(text), true);
    changed(before);
    blink();
}

void TextField::compose(const Event& e) {
    const std::u16string before = edit.text();
    switch (e.composition) {
        case CompositionPhase::kStart: edit.begin_composition(); break;
        case CompositionPhase::kUpdate: edit.update_composition(utf16(e.text), e.cursor); break;
        case CompositionPhase::kCommit: edit.commit_composition(utf16(e.text)); break;
        case CompositionPhase::kCancel: edit.cancel_composition(); break;
    }
    changed(before);
    blink();
}

void TextField::press(float x, float y, int clicks, bool extend) {
    edit.cancel_composition();
    const std::size_t i = index_at(x, y);
    if (clicks >= 3) edit.select_all();
    else if (clicks == 2) edit.select_word(i);
    else edit.place(i, extend);
    blink();
}

void TextField::drag(float x, float y) { edit.place(index_at(x, y), true); }

}  // namespace mason::ui
