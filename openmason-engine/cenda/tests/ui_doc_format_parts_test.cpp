// Sprite sheets, state machines, curves and accessibility metadata as OMUI parts.
#include "ui_doc_rig.hpp"

#include "document.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using namespace doc_rig;

// --- Sprite sheet values and their diagnostics ---------------------------------------------------------------------

static std::string write_sheet(const Value& sheet) { return text(mua("sprites_write", arr(sheet))); }

static Value sheet_result(const std::string& bytes, const std::string& entry) { return mua("sprites_read", arr(bytes, entry)); }

static Value read_sheet(const std::string& bytes, const std::string& entry) { return get(sheet_result(bytes, entry), "value"); }

static Array array_values(const Value& value) {
    Array out;
    for (std::size_t i = 0;; ++i) {
        Value one = item(value, i);
        if (one.is_null()) break;
        out.push_back(std::move(one));
    }
    return out;
}

// A native read materializes the Java record's defaults and sorts its sprites.
static Value rich() { return read_sheet(resource("ui/omui/stone.sprites.json"), "stone.sprites.json"); }

static Value reversed_sprites(const Value& sheet) {
    Array reversed = array_values(get(sheet, "sprites"));
    std::reverse(reversed.begin(), reversed.end());
    return with_field(sheet, "sprites", reversed);
}

static Strings sprite_names(const Value& sheet) {
    Strings out;
    for (const Value& sprite : array_values(get(sheet, "sprites"))) out.push_back(text(get(sprite, "name")));
    return out;
}

static std::vector<Remark> sheet_remarks(const Value& result) {
    std::vector<Remark> out;
    for (const Value& row : array_values(get(result, "diagnostics"))) {
        out.push_back({text(item(row, 0)), text(item(row, 1)), text(item(row, 2)), text(item(row, 3)), text(item(row, 4))});
    }
    return out;
}

static bool any(const std::vector<Remark>& all, const std::function<bool(const Remark&)>& is) {
    for (const Remark& one : all) if (is(one)) return true;
    return false;
}

static bool has_sheet_code(const Value& result, const std::string& code) {
    return any(sheet_remarks(result), [&](const Remark& r) { return r.is_error() && r.code == code; });
}

static bool named(const Value& result, const char* field, const std::string& name) {
    const Strings names = texts(get(result, field));
    return std::find(names.begin(), names.end(), name) != names.end();
}

static bool drawable(const Value& result, const std::string& name) { return !named(result, "regionInvalid", name); }
static bool slice_usable(const Value& result, const std::string& name) { return !named(result, "sliceInvalid", name); }

static bool has_string(const Strings& all, const std::string& value) {
    return std::find(all.begin(), all.end(), value) != all.end();
}

static Doc without_requires(const Doc& doc) { return Doc::from(without_field(doc.archive(), "manifest.requires")); }

static Doc sprite_screen(const std::string& id, const std::string& ref, double w, double h) {
    Doc doc = screen(id, box("root").kids(box("panel").style("background-image", ref).style("width", w).style("height", h)));
    doc = doc.with_dependency(obj("id", "t:ui/sprites/frame", "kind", "sprites", "sha256", sha256("sheet"), "size", 5,
                                  "mode", "shared", "sourceHint", "sprites/frame.sprites.json", "requires", list("t:ui/textures/frame")));
    doc = doc.with_shared("t:ui/textures/frame", "texture", "tex", "textures/frame.omt");
    return doc.with_features(list("ui-sprites"));
}

// --- State machines and clips ---------------------------------------------------------------------------------------

static Track track_ease_out(const std::string& target, const std::string& property,
                            const std::vector<std::pair<double, Value>>& time_values) {
    std::vector<Key> keys;
    for (const auto& [time, value] : time_values) keys.push_back(key(time, value, "ease-out"));
    return track_of(target, property, keys);
}

static Machine look() {
    return machine("look", "interaction", "frame", "normal", {state("hover", "grow"), state("normal")},
                   {change("*", "hover", "grow", 0.05)});
}

static Doc with_machine(const Machine& m, bool declare) {
    Doc doc = screen("t:ui/btn", box("root").kids(node("frame", "Button")));
    if (declare) doc = doc.with_features(list("ui-states"));
    return doc.with_animation(clip("grow", 0.2, "once",
               track_ease_out("frame", "style:scale", {{0, 1}, {0.2, 1.1}})))
        .with_state_machine(m);
}

static std::string transition_clip(const Value& machine_value, const std::string& from, const std::string& to) {
    for (const Value& transition : array_values(get(machine_value, "transitions"))) {
        const std::string source = text(get(transition, "from"));
        if (text(get(transition, "to")) == to && (source == from || source == "*" || source.empty())) {
            return text(get(transition, "clip"));
        }
    }
    return {};
}

// --- Accessibility metadata -----------------------------------------------------------------------------------------

static Doc dialog(bool declare) {
    const Sheet s = sheet("s", rule("Button:focus-visible", "border-color", "#FFCC55"),
                          rule("TextField:invalid", "border-color", "#FF0000"));
    Doc doc = screen("t:ui/a11y", box("root").style("width", 400).style("height", 300).kids(
        box("dialog").prop("focusScope", "modal").prop("accessibleName", "Rename world").kids(
            label("title", "Rename"),
            node("name", "TextField").prop("placeholder", "World name").prop("accessibleDescription", "Letters and digits only")
                .prop("pattern", "[A-Za-z0-9]+").prop("status", "warning"),
            node("save", "Button").prop("actionHints", obj("ui.submit", "Save")).kids(label("save_text", "Save world")),
            node("art", "Image").prop("role", "none"),
            node("pw", "TextField").prop("password", true).prop("text", "hunter2"))), s);
    return declare ? doc.with_features(list("ui-input")) : doc;
}

// --- Sprite sheets --------------------------------------------------------------------------------------------------

CASE(round_trip_is_canonical_and_a_fixed_point) {
    const Value sheet = rich();
    const std::string bytes = write_sheet(reversed_sprites(sheet));
    const Value back = read_sheet(bytes, "s");
    CHECK_EQ(sheet, back);
    CHECK_EQ(bytes, write_sheet(back), "re-serialization is a fixed point");
    CHECK_EQ(list("button", "button_hover", "spin"), sprite_names(back), "sprites are written in name order");
    const std::string text = bytes;
    CHECK(text.starts_with("{\n  \"format\": \"omui-sprites\",\n  \"version\": 1,"), text);
    CHECK(text.contains("\"x-custom\": \"kept\""), "unknown fields are preserved");
}

// The conformance fixture a non-Java reader must reproduce: regions, slice, pivot, logical size, fill, sampling,
// tint, opacity, frames, skin, an unknown field. Regenerate with -Dui.fixtures.write=true.
CASE(pinned_fixture_is_reproduced_byte_for_byte) {
    const std::string bytes = write_sheet(rich());
    const std::string pinned = resource("ui/omui/stone.sprites.json");
    CHECK(!pinned.empty());
    CHECK_EQ(pinned, bytes);
    CHECK_EQ(rich(), read_sheet(pinned, "stone.sprites.json"));
}

CASE(defaults_are_omitted) {
    const Value plain = obj("format", "omui-sprites", "version", 1, "texture", "t:tex/ui", "width", 8, "height", 8,
                            "sprites", arr(obj("name", "a", "x", 0, "y", 0, "w", 8, "h", 8)));
    const std::string text = write_sheet(plain);
    for (const std::string& absent : list("pivot", "slice", "edges", "center", "scale", "sampling", "tint", "opacity",
                                          "frames", "loop", "logical", "skins")) {
        CHECK(!text.contains(absent), absent + " is omitted at its default:\n" + text);
    }
}

CASE(structural_problems_are_reported) {
    const std::string json_text = R"json({"format": "omui-sprites", "version": 1, "texture": "t:tex/ui", "width": 8, "height": 8,
                 "sprites": [
                   {"name": "a", "x": 0, "y": 0, "w": 4, "h": 4, "tint": "red", "edges": "hidden"},
                   {"name": "a", "x": 0, "y": 0, "w": 0, "h": 4},
                   {"name": "9bad", "x": 0, "y": 0, "w": 1, "h": 1, "frames": [{"x": 0, "y": 0, "duration": 0}]}],
                 "skins": [{"name": "s", "normal": "nope"}]
                })json";
    const Value bad = sheet_result(json_text, "s");
    CHECK(has_sheet_code(bad, "DUPLICATE_ID"), show(bad));
    CHECK(has_sheet_code(bad, "INVALID_ID"), "names are local ids");
    CHECK(has_sheet_code(bad, "UNRESOLVED_REFERENCE"), "a skin names an existing sprite");
    CHECK(has_sheet_code(bad, "INVALID_VALUE"), "w >= 1, colour syntax, duration > 0, edges cannot be hidden");
    const std::string newer = "{\"format\": \"omui-sprites\", \"version\": 2, \"texture\": \"t:x/y\", \"width\": 1, \"height\": 1}";
    const Value newer_result = sheet_result(newer, "s");
    CHECK(has_sheet_code(newer_result, "UNSUPPORTED_SCHEMA_VERSION"));
}

CASE(resized_texture_revalidates_regions_instead_of_sampling_out_of_bounds) {
    const Value sheet = rich();
    const Value ok = mua("sprites_check", arr(sheet, 32, 16, "s"));
    CHECK(!any(sheet_remarks(ok), [](const Remark& r) { return r.is_error(); }), show(sheet_remarks(ok)));
    CHECK(sheet_remarks(ok).empty());

    // The texture was cropped to 20x16 in the Texture Editor.
    const Value cropped = mua("sprites_check", arr(sheet, 20, 16, "s"));
    CHECK(!drawable(cropped, "spin"), "a frame at x=24 now lies outside");
    CHECK(drawable(cropped, "button"), "untouched regions keep drawing");
    CHECK(any(sheet_remarks(cropped), [](const Remark& d) {
        return d.code == "TEXTURE_SIZE_CHANGED" && !d.is_error() && d.message.contains("20x16") && d.message.contains("32x16");
    }), show(sheet_remarks(cropped)));
    CHECK(any(sheet_remarks(cropped), [](const Remark& d) {
        return d.code == "SPRITE_REGION_INVALID" && d.pointer == "/sprites/2/frames/1";
    }), "the finding points at the offending frame");

    const Value too_thick = obj("name", "thin", "x", 0, "y", 0, "w", 4, "h", 4,
                                "slice", obj("left", 3, "top", 0, "right", 3, "bottom", 0));
    const Value with_thin = with_field(sheet, "sprites", arr(too_thick));
    const Value slice = mua("sprites_check", arr(with_thin, 32, 16, "s"));
    CHECK(drawable(slice, "thin"));
    CHECK(!slice_usable(slice, "thin"), "insets wider than the region");
    CHECK(text(item(item(get(slice, "diagnostics"), 0), 4)).contains("left + right insets (3 + 3) exceed the width 4"));
}

CASE(documents_declare_sprites_and_reference_real_sheets) {
    const Doc doc = sprite_screen("t:ui/s", "t:ui/sprites/frame#panel", 40, 20);
    CHECK_EQ(list("ui-sprites"), used_features(doc));
    const Doc reread = read_omui(write_omui(doc)).doc;
    CHECK(write_omui(doc) == write_omui(reread), "sprite references survive an OMUI round trip");

    const Doc undeclared = without_requires(doc);
    // Undeclared is invalid as a document, but the writer infers the feature instead of refusing.
    CHECK(any(remarks(undeclared), [](const Remark& x) { return x.code == "UNDECLARED_FEATURE"; }));
    const Doc inferred = read_omui(write_omui(undeclared)).doc;
    CHECK_EQ(list("ui-sprites"), texts(get(inferred.manifest, "requires")));

    const Doc wrong_kind = sprite_screen("t:ui/s", "t:ui/textures/frame#panel", 40, 20);
    const Refused wrong = refusal([&] { write_omui(wrong_kind); });
    CHECK(wrong.has("UNRESOLVED_REFERENCE"), std::string(wrong.what()) + "\na texture row cannot be addressed as a sheet");
    const Doc without_name = sprite_screen("t:ui/s", "t:ui/sprites/frame", 40, 20);
    const Refused no_name = refusal([&] { write_omui(without_name); });
    CHECK(any(no_name.remarks, [](const Remark& d) { return d.message.contains("#<name>"); }), no_name.what());
}

CASE(sprite_references_in_defaults_also_need_the_feature) {
    const Doc doc = sprite_screen("t:ui/s", "none", 40, 20);
    const Value graph = GraphBuilder("g").var("icon", "asset", "t:ui/sprites/frame#panel").build();
    const Doc with_graph = doc.with_graph(graph);
    const Strings features = used_features(with_graph);
    CHECK(has_string(features, "ui-sprites"), "graph variable defaults count");
}

// --- State machine format -------------------------------------------------------------------------------------------

CASE(round_trips_under_its_feature) {
    const Doc doc = with_machine(look(), true);
    const Strings features = used_features(doc);
    CHECK(has_string(features, "ui-states"));
    const std::string bytes = write_omui(doc);
    const Doc back = read_omui(bytes).doc;
    CHECK(write_omui(doc) == write_omui(back));
    CHECK(unzip(bytes).contains("animations/look.states.json"));
    CHECK_EQ("grow", transition_clip(get(back.state_machines, "look"), "normal", "hover"), "* → to matches any source state");
}

CASE(an_undeclared_feature_is_invalid_and_the_writer_declares_it) {
    const Doc undeclared = with_machine(look(), false);
    CHECK(any(remarks(undeclared), [](const Remark& d) { return d.code == "UNDECLARED_FEATURE"; }));
    const Doc inferred = read_omui(write_omui(undeclared)).doc;
    CHECK(has_string(texts(get(inferred.manifest, "requires")), "ui-states"));
}

CASE(broken_machines_are_reported_where_they_are_written) {
    const Machine broken = machine("bad", "interaction", "ghost", "idle",
        {state("normal", "missing"), state("wobble")},
        {change("normal", "gone", "", 0, "nope"), change("normal", "gone")});
    const std::vector<Remark> d = remarks(with_machine(broken, true));
    CHECK(any(d, [](const Remark& x) { return x.code == "UNRESOLVED_REFERENCE" && x.pointer == "/element"; }), show(d));
    CHECK(any(d, [](const Remark& x) { return x.code == "UNRESOLVED_REFERENCE" && x.pointer == "/initial"; }), show(d));
    CHECK(any(d, [](const Remark& x) { return x.code == "UNRESOLVED_REFERENCE" && x.pointer == "/states/0/clip"; }), show(d));
    CHECK(any(d, [](const Remark& x) { return x.code == "INVALID_VALUE" && x.pointer == "/states/1/name"; }), show(d));
    CHECK(any(d, [](const Remark& x) { return x.code == "UNRESOLVED_REFERENCE" && x.pointer == "/transitions/0/to"; }), show(d));
    CHECK(any(d, [](const Remark& x) { return x.code == "UNRESOLVED_REFERENCE" && x.pointer == "/transitions/0/reduced"; }), show(d));
    CHECK(any(d, [](const Remark& x) { return x.code == "DUPLICATE_ID" && x.pointer == "/transitions/1"; }), show(d));
}

CASE(clip_keys_must_fit_their_style_property) {
    const Doc doc = with_machine(look(), true).with_animation(clip("bad", 1, "once",
        track_ease_out("frame", "style:opacity", {{0, 2}}),
        track_ease_out("frame", "style:-sb-wobble", {{0, 1}}),
        track_ease_out("frame", "style:color", {{0, Value("var(--accent)")}})));
    const std::vector<Remark> d = remarks(doc);
    // Tracks are sorted by (target, property): -sb-wobble, color, opacity.
    CHECK(any(d, [](const Remark& x) { return x.severity == "ERROR" && x.pointer == "/tracks/2/keys/0/value"; }), show(d));
    CHECK(any(d, [](const Remark& x) { return x.severity == "WARNING" && x.code == "UNKNOWN_FIELD_PRESERVED"; }), show(d));
    CHECK(!any(d, [](const Remark& x) { return x.pointer.starts_with("/tracks/1"); }), "var() is resolved at play time");
}

// --- Bezier curves --------------------------------------------------------------------------------------------------

CASE(keys_and_transitions_round_trip_their_curve_and_keep_a_named_fallback) {
    const Value b = arr(0.34, 1.56, 0.64, 1);
    const Sheet s = sheet("s", rule(".a", {tr("opacity", 0.3, "ease-out", 0, b)}, "opacity", 1));
    const Clip pop = clip("pop", 1, "once",
        track("root", "style:scale", key(0, 0.5, "ease-out", b), key(1, 1)));
    const Doc doc = screen("t:ui/b", box("root"), s).with_animation(pop);
    const std::string bytes = write_omui(doc);
    const Doc back = read_omui(bytes).doc;
    // The writer declares the curve's feature, so a reader that predates bezier refuses cleanly.
    const Doc inferred = doc.with_features(used_features(doc));
    CHECK(write_omui(inferred) == write_omui(back));
    CHECK_EQ(list("ui-motion"), texts(get(back.manifest, "requires")));
    const std::string json = unzip(bytes).at("animations/pop.anim.json");
    const std::string compact = replaced(json, " ", "");
    CHECK(compact.contains("\"bezier\"") && compact.contains("\"easing\":\"ease-out\""),
          "the named easing stays as the fallback older readers use: " + json);
}

CASE(invalid_curves_are_reported_where_they_are_written) {
    const Value b = arr(-0.5, 0, 1, 1);
    const Clip bad = clip("bad", 1, "once", track("root", "style:scale", key(0, 1, "linear", b)));
    const Doc doc = screen("t:ui/b", box("root")).with_animation(bad);
    CHECK(any(remarks(doc), [](const Remark& d) { return d.pointer == "/tracks/0/keys/0/bezier"; }));
}

// --- Accessibility metadata -----------------------------------------------------------------------------------------

CASE(input_metadata_needs_the_feature_declared) {
    const Doc undeclared = dialog(false);
    const std::vector<Remark> problems = remarks(undeclared);
    Strings pointers;
    for (const Remark& d : problems) if (d.code == "UNDECLARED_FEATURE") pointers.push_back(d.pointer);
    CHECK(has_string(pointers, "/root/children/0/props/focusScope"), show(pointers));
    CHECK(has_string(pointers, "/root/children/0/children/1/type"), "TextField is a ui-input widget");
    CHECK(has_string(pointers, "/rules/0/selector"), ":focus-visible needs the feature");
    // The writer infers the feature (#282 hardening) rather than refusing: the saved bytes declare it.
    const Doc inferred = read_omui(write_omui(undeclared)).doc;
    CHECK(has_string(texts(get(inferred.manifest, "requires")), "ui-input"), "the writer declares what the document uses");
    const Doc declared = dialog(true);
    CHECK(!any(remarks(declared), [](const Remark& d) { return d.is_error(); }));
}

CASE(localization_keys_need_their_own_feature) {
    const Doc doc = screen("t:ui/l10n", box("root").kids(node("t", "Label").prop("textKey", "ui.hello")));
    CHECK(any(remarks(doc), [](const Remark& d) { return d.code == "UNDECLARED_FEATURE"; }));
    const Doc declared = doc.with_features(list("ui-l10n"));
    CHECK(!any(remarks(declared), [](const Remark& d) { return d.is_error(); }));
}

CASE(metadata_survives_omui_and_sbui_round_trips) {
    const Doc doc = dialog(true);
    const std::string bytes = write_omui(doc);
    const Doc back = read_omui(bytes).doc;
    const std::string back_bytes = write_omui(back);
    // Doc parts read from an archive carry format defaults; compare the archives by their canonical bytes.
    CHECK(bytes == back_bytes, "OMUI keeps every input/a11y property");
    CHECK(bytes == back_bytes, "and the input pseudo-states");

    const Value sbui = export_sbui(doc);
    const OpenedSbui opened = read_sbui(write_sbui(sbui));
    const Value read = opened.archive;
    const Doc source = Doc::from(get(read, "source"));
    const Value dialog_node = item(get(source.root(), "children"), 0);
    CHECK_EQ(Value("Rename world"), get(get(dialog_node, "props"), "accessibleName"));
    CHECK_EQ(Value("modal"), get(get(dialog_node, "props"), "focusScope"));
    // Both sides have passed through a reader, so their record defaults match.
    CHECK_EQ(back.root(), source.root(), "the game reads what the editor wrote");
}

CASE(curves_match_css_reference_values) {
    const auto at = [](const std::array<double, 4>& curve, double u) { return static_cast<double>(mason::ui::Easing{.bezier = curve}.apply(static_cast<float>(u))); };
    const std::array ease{0.25, 0.1, 0.25, 1.0}, linear{0.0, 0.0, 1.0, 1.0}, back{0.34, 1.56, 0.64, 1.0};
    CHECK_EQ(0, at(ease, 0));
    CHECK_EQ(1, at(ease, 1));
    CHECK_NEAR(0.8024033877, at(ease, 0.5), 1e-6, "CSS 'ease' at 50%");
    for (int i = 0; i <= 8; i++) CHECK_NEAR(i * 0.125, at(linear, i * 0.125), 1e-7);
    double most = 0;
    for (int i = 0; i <= 100; i++) most = std::max(most, at(back, i * 0.01));
    CHECK(most > 1.05, "overshoot curves overshoot: " + show(most));

    const Doc doc = screen("t:ui/b", box("root")).with_animation(clip("bad", 1, "once", track("root", "style:scale", key(0, 1, "linear", arr(1.2, 0, 1, 1)))));
    CHECK(any(remarks(doc), [](const Remark& r) { return r.is_error() && r.pointer == "/tracks/0/keys/0/bezier"; }), "x must stay in [0, 1]");
}
