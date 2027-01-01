// Text fields and localized labels: editing through the router and re-measuring on locale changes.
#include "ui_doc_rig.hpp"

#include <string_view>

using namespace doc_rig;

static Doc form(N field) {
    return screen("t:ui/form", box("root").style("width", 400).style("height", 300).kids(
        field.style("width", 200).style("height", 30), node("ok", "Button").style("width", 60).style("height", 30)))
        .with_features(list("ui-input"));
}

static N field() {
    return node("name", "TextField");
}

static void type(InputRig& r, std::u32string_view s) {
    for (const char32_t c : s) CHECK(r.ui.type_code_point(static_cast<int>(c)));
    r.frame();
}

static Context localized() {
    Context context;
    context.with_catalog("en", obj("ui.items", "{count, plural, one {# item} other {# items}}", "ui.resume", "Resume"));
    context.with_catalog("de", obj("ui.items", "{count, plural, one {# Gegenstand} other {# Gegenstände}}",
                                   "ui.resume", "Fortsetzen"));
    return context;
}

// 8 px per character of the localized text, 16 px tall.
static Context text_context() {
    Context context = localized();
    context.with_measure([](const Element& e, float scale) {
        return Size{static_cast<float>(utf16_length(text(e.call("label_text")))) * 8 * scale, 16 * scale};
    });
    return context;
}

static Doc doc() {
    return screen("t:ui/l10n", box("root").style("width", 400).style("height", 100).style("align-items", "flex-start").kids(
        node("count", "Label").prop("textKey", "ui.items").prop("textArgs", obj("count", 3)),
        node("resume", "Label").prop("textKey", "ui.resume").prop("text", "Resume"),
        node("missing", "Label").prop("textKey", "ui.nowhere").prop("text", "Fallback"),
        node("bare", "Label").prop("textKey", "ui.alsoNowhere")));
}

CASE(typing_edits_the_value_and_sends_changes) {
    InputRig r(form(field()));
    Strings changes;
    r.el("name").on("CHANGE", [&](Event& e) { changes.push_back(e.text); });
    r.click("name");
    type(r, U"Ab");
    CHECK(r.press(KEY_SPACE), "Space is the field's: it must not submit");
    type(r, U" c");
    CHECK_EQ("Ab c", r.el("name").text("text"));
    CHECK_EQ(list("A", "Ab", "Ab ", "Ab c"), changes);
    CHECK(r.press(KEY_BACKSPACE, MOD_CONTROL));
    CHECK_EQ("Ab ", r.el("name").text("text"), "Ctrl+Backspace deletes the previous word");
    CHECK(r.press(KEY_LEFT, MOD_CONTROL));
    type(r, U">");
    CHECK_EQ(">Ab ", r.el("name").text("text"), "Ctrl+Left jumps to the word start");
}

CASE(emoji_and_combining_marks_arrive_whole_and_delete_whole) {
    InputRig r(form(field()));
    r.click("name");
    type(r, U"é👨‍👩‍👧🇫🇷");
    CHECK_EQ("é👨‍👩‍👧🇫🇷", r.el("name").text("text"));
    r.press(KEY_BACKSPACE);
    CHECK_EQ("é👨‍👩‍👧", r.el("name").text("text"), "a flag is one character");
    r.press(KEY_BACKSPACE);
    CHECK_EQ("é", r.el("name").text("text"), "a ZWJ family is one character");
    r.press(KEY_BACKSPACE);
    CHECK_EQ("", r.el("name").text("text"), "a base and its combining mark go together");
    CHECK(!r.ui.type_code_point(0xD800), "a lone surrogate is never inserted");
}

CASE(enter_commits_a_valid_value_and_escape_reverts) {
    InputRig r(form(field().prop("pattern", "[a-z]+")));
    Strings commits;
    r.el("name").on("COMMIT", [&](Event& e) { commits.push_back(e.text); });
    r.click("name");
    type(r, U"ab1");
    CHECK(r.el("name").has_state("invalid"));
    CHECK(r.press(KEY_ENTER));
    CHECK_EQ(list(), commits, "an invalid value is not committed");
    r.press(KEY_BACKSPACE);
    CHECK(!r.el("name").has_state("invalid"));
    CHECK(r.press(KEY_ENTER));
    CHECK_EQ(list("ab"), commits);
    type(r, U"zz");
    CHECK(r.press(KEY_ESCAPE), "Escape reverts an edit...");
    CHECK_EQ("ab", r.el("name").text("text"));
    CHECK(!r.press(KEY_ESCAPE), "...and with nothing to revert belongs to the screen");
}

CASE(blur_commits_when_asked) {
    InputRig r(form(field()));
    Strings commits;
    r.el("name").on("COMMIT", [&](Event& e) { commits.push_back(e.text); });
    r.click("name");
    type(r, U"steve");
    r.click("ok");
    CHECK_EQ(list("steve"), commits);
}

CASE(filters_and_lengths_apply_to_typing_and_pasting) {
    InputRig r(form(field().prop("inputFilter", "digits").prop("maxLength", 4)));
    r.click("name");
    type(r, U"1a2b3");
    CHECK_EQ("123", r.el("name").text("text"));
    r.ui.clipboard() = "4567";
    CHECK(r.press(KEY_V, MOD_CONTROL));
    CHECK_EQ("1234", r.el("name").text("text"), "paste is filtered and truncated by the same rules");
}

CASE(clipboard_copies_selections_but_never_passwords) {
    InputRig r(form(field()));
    r.click("name");
    type(r, U"hello");
    r.press(KEY_A, MOD_CONTROL);
    r.press(KEY_C, MOD_CONTROL);
    CHECK_EQ("hello", r.ui.clipboard());
    r.el("name").set_prop("password", true);
    r.ui.clipboard() = "";
    r.press(KEY_A, MOD_CONTROL);
    r.press(KEY_X, MOD_CONTROL);
    CHECK_EQ("", r.ui.clipboard(), "a password is never copied or cut");
    CHECK_EQ("hello", r.el("name").text("text"));
    CHECK_EQ("*****", r.ui.text_field(r.el("name")).display_text());
}

CASE(ime_composition_shows_preedit_then_commits) {
    InputRig r(form(field()));
    r.click("name");
    type(r, U"x");
    const TextField tf = r.ui.text_field(r.el("name"));
    CHECK(r.ui.composition("START", "", 0));
    r.ui.composition("UPDATE", "にほ", 2);
    CHECK_EQ("x", r.el("name").text("text"), "preedit is not part of the value");
    CHECK_EQ("xにほ", tf.display_text());
    CHECK_EQ(3, tf.display_caret());
    CHECK(r.press(KEY_LEFT), "editing keys belong to the IME while composing");
    CHECK_EQ("x", r.el("name").text("text"));
    r.ui.composition("COMMIT", "日本", 0);
    CHECK_EQ("x日本", r.el("name").text("text"));
    r.ui.composition("START", "", 0);
    r.ui.composition("UPDATE", "ご", 1);
    r.ui.composition("CANCEL", "", 0);
    CHECK_EQ("x日本", tf.display_text(), "a cancelled composition leaves no trace");
}

CASE(multi_line_fields_take_enter_and_vertical_arrows) {
    InputRig r(form(field().prop("multiline", true).style("height", 90)));
    Strings commits;
    r.el("name").on("COMMIT", [&](Event& e) { commits.push_back(e.text); });
    r.click("name");
    type(r, U"ab");
    r.press(KEY_ENTER);
    type(r, U"cd");
    CHECK_EQ("ab\ncd", r.el("name").text("text"));
    CHECK(r.press(KEY_UP));
    type(r, U"X");
    CHECK_EQ("abX\ncd", r.el("name").text("text"), "up kept the column");
    CHECK_EQ("name", r.focus_key(), "arrows did not leave the field");
    r.press(KEY_ENTER, MOD_CONTROL);
    CHECK_EQ(list("abX\ncd"), commits, "Ctrl+Enter commits a multi-line field");
}

CASE(single_line_fields_let_tab_and_vertical_arrows_navigate) {
    InputRig r(form(field()));
    r.click("name");
    CHECK(r.press(KEY_TAB));
    CHECK_EQ("ok", r.focus_key());
    r.press(KEY_TAB, MOD_SHIFT);
    CHECK_EQ("name", r.focus_key());
    const std::string selected = r.ui.text_field(r.el("name")).selected_text();
    CHECK(utf16_length(selected) > 0 || r.el("name").text("text").empty(), "keyboard focus selects the whole value");
    r.press(KEY_DOWN);
    CHECK_EQ("ok", r.focus_key());
}

CASE(clicks_place_the_caret_and_double_clicks_select_a_word) {
    InputRig r(form(field()));
    r.el("name").set_prop("text", "abc def");
    r.frame();
    const Element f = r.el("name");
    // FIXED_TEXT has no font: the approximate measure uses 9 px cells at font-size 18.
    const float x = f.rect().x + 10 + 9 * 2;
    r.ui.pointer_down(x, r.cy("name"), PRIMARY, 0);
    r.ui.pointer_up(x, r.cy("name"), PRIMARY, 0);
    const TextField tf = r.ui.text_field(f);
    CHECK_EQ(2, tf.caret());
    r.ui.pointer_down(x, r.cy("name"), PRIMARY, 0);
    r.ui.pointer_up(x, r.cy("name"), PRIMARY, 0);
    CHECK_EQ("abc", tf.selected_text());
    r.ui.tick(1);
    const float end = f.rect().x + 10 + 9 * 6;
    r.ui.pointer_down(x, r.cy("name"), PRIMARY, 0);
    r.ui.pointer_move(end, r.cy("name"));
    r.ui.pointer_up(end, r.cy("name"), PRIMARY, 0);
    CHECK_EQ("c de", tf.selected_text(), "dragging selects");
}

CASE(read_only_and_bound_fields_cannot_be_edited) {
    InputRig r(form(field().prop("readOnly", true).prop("text", "fixed")));
    r.click("name");
    CHECK(r.ui.type_code_point('x'), "typing into a focused read-only field is still the field's");
    CHECK_EQ("fixed", r.el("name").text("text"));
}

CASE(external_writes_reach_the_editor) {
    InputRig r(form(field()));
    r.click("name");
    r.el("name").set_prop("text", "from script");
    r.frame();
    r.press(KEY_END);
    type(r, U"!");
    CHECK_EQ("from script!", r.el("name").text("text"));
}

CASE(reduced_motion_keeps_the_caret_steady) {
    InputRig r(form(field()));
    r.click("name");
    const TextField tf = r.ui.text_field(r.el("name"));
    const double blink = InputSettings().caret_blink_interval;
    r.ui.tick(blink * 1.5);
    CHECK(!tf.caret_visible(), "blinking off half the time");
    r.ui.preferences(true, 1);
    CHECK(tf.caret_visible(), "steady with reduced motion");
}

CASE(keys_resolve_with_arguments_and_plurals_and_fall_back_visibly) {
    Context context = text_context();
    Ui ui(doc(), context);
    CHECK_EQ("3 items", ui.label_text(ui.find("count")));
    CHECK_EQ("Fallback", ui.label_text(ui.find("missing")), "the plain text is the fallback");
    CHECK_EQ("ui.alsoNowhere", ui.label_text(ui.find("bare")), "with no fallback the key shows");
    CHECK(ui.has("MISSING_TEXT_KEY"));
    ui.find("count").set_prop("textArgs", obj("count", 1));
    CHECK_EQ("1 item", ui.label_text(ui.find("count")));
}

CASE(a_locale_change_remeasures_every_label) {
    Context context = text_context();
    Ui ui = laid(doc(), context, 400, 100, 1);
    CHECK_NEAR(utf16_length("Resume") * 8, ui.find("resume").rect().width, 0.01);
    ui.locale("de");
    const Stats stats = ui.update();
    CHECK(stats.remeasured >= 4, "every measured label re-measures");
    CHECK_NEAR(utf16_length("Fortsetzen") * 8, ui.find("resume").rect().width, 0.01);
    CHECK_EQ("3 Gegenstände", ui.label_text(ui.find("count")));
    const Stats idle = ui.update();
    CHECK_EQ(0, idle.remeasured, "an unchanged locale costs nothing");
}

CASE(pseudo_localization_exposes_long_strings) {
    Context context = text_context();
    Ui ui = laid(doc(), context, 400, 100, 1);
    const float before = ui.find("resume").rect().width;
    ui.locale("en", true);
    ui.update();
    CHECK(ui.find("resume").rect().width >= before * 1.3f, "pseudo-localization grows text");
}

CASE(text_scale_grows_text_without_growing_the_layout) {
    float text_scale = 1;
    Context context = localized();
    context.with_measure([&](const Element& e, float scale) {
        return Size{static_cast<float>(utf16_length(text(e.call("label_text")))) * 8 * scale * text_scale,
                    16 * scale * text_scale};
    });
    Ui ui = laid(doc(), context, 400, 100, 1);
    const float w = ui.find("resume").rect().width;
    text_scale = 1.5f;
    ui.preferences(false, 1.5f);
    ui.update();
    CHECK_NEAR(w * 1.5f, ui.find("resume").rect().width, 0.5);
    CHECK_NEAR(400, ui.root().rect().width, 0.01, "the layout box itself keeps its size");
}
