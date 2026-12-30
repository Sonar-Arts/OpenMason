// What a document needs of its host's input, by language: a need the host lacks keeps the screen closed.
#include "input_gate.hpp"
#include "instance.hpp"

#include <cstdio>

using namespace mason::ui;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

const Capabilities kGame{"POINTER", "WHEEL", "KEYBOARD", "TEXT_INPUT", "TEXT_INPUT_SUPPLEMENTARY", "CLIPBOARD", "GAMEPAD"};  // the game window's
Capabilities with_fallback() {
    Capabilities c = kGame;
    c.insert("FONT_FALLBACK");
    return c;
}

Value node(const char* id, const char* type, Object props = {}, Array children = {}) {
    return Object{{"id", id}, {"type", type}, {"props", std::move(props)}, {"children", std::move(children)}};
}
Value property(const char* name, const char* type) { return Object{{"name", name}, {"type", type}}; }

struct Screen {
    explicit Screen(Array children) : ui(read_document(Object{{"id", "d"}, {"document", Object{{"root", node("root", "Box", {}, std::move(children))}}}}), context()) {}
    Instance ui;

    static Context context() {
        Context c;
        c.widgets = WidgetTable::read(Object{{"widgets", Array{
            Object{{"type", "Box"}, {"acceptsChildren", true}, {"properties", Array{property("draggable", "bool")}}},
            Object{{"type", "Button"}, {"acceptsChildren", true}},
            Object{{"type", "Label"}, {"properties", Array{property("text", "string")}}},
            Object{{"type", "TextField"}, {"properties", Array{property("inputFilter", "string")}}}}}});
        return c;
    }
    // "CAPABILITY:element ..."
    std::string unmet(const char* tag, const Capabilities& host) {
        std::string out;
        for (const Block& b : unmet_input(ui, tag, host)) out += (out.empty() ? "" : " ") + b.capability + ":" + b.element;
        return out;
    }
};

Array menu() {
    Array label;
    label.push_back(node("l", "Label", {{"text", "Resume"}}));
    Array out;
    out.push_back(node("b", "Button", {}, std::move(label)));
    return out;
}
Array chat(Object field = {}) { return Array{node("title", "Label", {{"text", "Chat"}}), node("line", "TextField", std::move(field))}; }

void by_language() {
    Screen s(menu());
    CHECK(s.unmet("en", kGame).empty() && s.unmet("de-AT", kGame).empty() && s.unmet("und", kGame).empty());
    CHECK(s.unmet("ja", kGame) == "FONT_FALLBACK:l");  // no CJK glyphs: boxes
    CHECK(s.unmet("ja", with_fallback()).empty());
    Screen c(chat());
    CHECK(c.unmet("ja", with_fallback()) == "IME_COMPOSITION:line");
    CHECK(c.unmet("ar", with_fallback()) == "RTL_TEXT:title COMPLEX_SHAPING:title");
}

void fields() {
    Screen any(chat()), ascii(chat({{"inputFilter", "ascii"}}));
    CHECK(any.unmet("en", kGame) == "FONT_FALLBACK:line");  // an emoji can be typed or pasted
    CHECK(ascii.unmet("en", kGame).empty());
    Capabilities bmp = kGame;
    bmp.erase("TEXT_INPUT_SUPPLEMENTARY");
    CHECK(ascii.unmet("en", bmp).empty() && any.unmet("en", bmp) == "TEXT_INPUT_SUPPLEMENTARY:line FONT_FALLBACK:line");
    CHECK(any.unmet("en", {}) == "KEYBOARD:line TEXT_INPUT:line CLIPBOARD:line TEXT_INPUT_SUPPLEMENTARY:line FONT_FALLBACK:line");
    CHECK(unmet_input(any.ui, "ja-JP", with_fallback()).at(0).reason == "IME_COMPOSITION is needed by line in ja-JP and this host does not provide it");
    Array drag;
    drag.push_back(node("item", "Box", {{"draggable", true}}));
    CHECK(Screen(std::move(drag)).unmet("en", {}) == "POINTER:item");
}

void looks_again_when_something_changed() {
    Screen s(menu());
    InputGate gate;
    CHECK(gate.poll(s.ui, "en", kGame).empty());
    CHECK(gate.poll(s.ui, "ru", kGame).size() == 1);
    CHECK(gate.poll(s.ui, "ru", with_fallback()).empty());
    CHECK(gate.poll(s.ui, "en", kGame).empty());
    s.ui.insert(s.ui.root(), -1, read_node(node("name", "TextField")));
    CHECK(gate.poll(s.ui, "en", kGame).at(0).element == "name");
}
}  // namespace

int main() {
    by_language();
    fields();
    looks_again_when_something_changed();
    if (failures == 0) std::puts("ui_input_gate: ok");
    return failures == 0 ? 0 : 1;
}
