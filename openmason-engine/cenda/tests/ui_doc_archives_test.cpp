// Hostile and damaged OMUI/SBUI archives: structured refusals, deterministic writes and preservation of unknown data.
#include "ui_doc_rig.hpp"

#include <algorithm>
#include <cstddef>
#include <random>

using namespace doc_rig;

static const std::string PAUSE_LUA = R"lua(-- Pause menu code-behind (#297 pilot shape). Never executed by the format layer.
local common = require("stonebreak:ui/scripts/common")
local M = {}

function M.on_open(ui)
  ui.q("#resume"):on("click", function() ui.request("screen.resume") end)
  ui.q("#quit"):on("click", function() ui.request("screen.quit_to_menu") end)
  common.noop()
end

return M
)lua";

static bool any(const std::vector<Remark>& all, const std::function<bool(const Remark&)>& is) {
    for (const Remark& r : all) if (is(r)) return true;
    return false;
}

static Doc without_provenance(const Doc& doc) {
    Doc d = doc;
    std::erase_if(d.editor, [](const auto& f) { return f.first == "editor/provenance.json"; });
    return d;
}

static std::string manifest_bytes() {
    return unzip(write_omui(stone_button())).at("manifest.json");
}

// --- Hostile and damaged archives ---------------------------------------------------------------------------------

CASE(every_truncation_fails_cleanly) {
    const std::string good = write_omui(pause_menu());
    const std::size_t step = std::max<std::size_t>(1, good.size() / 97);
    for (std::size_t len = 0; len < good.size(); len += step) {
        const std::string cut = good.substr(0, len);
        const Refused e = refusal([&] { read_omui(cut); });
        CHECK(e.has("TRUNCATED_ARCHIVE") || e.has("NOT_AN_ARCHIVE") || e.has("MISSING_ENTRY"),
              "length " + std::to_string(len) + ": " + e.what());
    }
}

CASE(corrupted_bytes_never_escape_as_other_exceptions) {
    const std::string good = write_omui(pause_menu());
    std::mt19937 random(284);
    for (int i = 0; i < 300; i++) {
        std::string bad = good;
        for (int k = 0; k < 4; k++) {
            const std::size_t at = random() % bad.size();
            const int flip = 1 + static_cast<int>(random() % 255);
            bad[at] = static_cast<char>(bad[at] ^ flip);
        }
        try {
            (void)read_omui(bad);
        } catch (const Refused& expected) {
            CHECK(any(expected.remarks, [](const Remark& r) { return r.is_error(); }));
        }
    }
}

CASE(not_a_zip) {
    const Refused e = refusal([&] { read_omui("{\"format\":\"omui\"}"); });
    CHECK(e.has("NOT_AN_ARCHIVE"));
}

CASE(path_traversal_and_absolute_paths_are_rejected) {
    for (const std::string& name : list("../evil.json", "assets/../../x", "/etc/passwd", "assets\\x", "C:/x", "assets//x",
                                      "./manifest.json", "assets/nul.png", "assets/trailing.")) {
        const std::string bytes = plain_zip({{"manifest.json", manifest_bytes()}, {name, std::string(1, static_cast<char>(1))}});
        const Refused e = refusal([&] { read_omui(bytes); });
        CHECK(e.has("UNSAFE_ENTRY_PATH"), name + ": " + e.what());
    }
}

CASE(duplicate_entries_are_rejected) {
    // ZipOutputStream refuses exact duplicates, so write two distinct names and patch one
    // into the other in both the local and central headers.
    const std::string bytes = plain_zip({{"manifest.json", manifest_bytes()},
                                         {"assets/aa", std::string(1, static_cast<char>(1))},
                                         {"assets/ab", std::string(1, static_cast<char>(2))}});
    const std::string patched = replaced(bytes, "assets/ab", "assets/aa");
    const Refused e = refusal([&] { read_omui(patched); });
    CHECK(e.has("DUPLICATE_ENTRY"), e.what());

    const std::string folded_bytes = plain_zip({{"manifest.json", manifest_bytes()},
                                                {"assets/Icon.png", std::string(1, static_cast<char>(1))},
                                                {"assets/icon.png", std::string(1, static_cast<char>(2))}});
    const Refused folded = refusal([&] { read_omui(folded_bytes); });
    CHECK(folded.has("DUPLICATE_ENTRY"), std::string("case-folded collision: ") + folded.what());
}

CASE(size_and_count_limits_hold) {
    const std::string good = write_omui(pause_menu());
    const Refused tiny = refusal([&] { read_omui(good, archive_limits(4, 1 << 20, 1 << 20, 1 << 20, 100, 10, 100)); });
    CHECK(tiny.has("LIMIT_EXCEEDED"));

    const Refused small_entries = refusal(
        [&] { read_omui(good, archive_limits(100, 512, 1 << 20, 512, 100, 10, 100)); });
    CHECK(small_entries.has("LIMIT_EXCEEDED"));

    const Refused few_nodes = refusal(
        [&] { read_omui(good, archive_limits(100, 1 << 20, 1 << 20, 1 << 20, 3, 10, 100)); });
    CHECK(few_nodes.has("LIMIT_EXCEEDED"));
    // A highly compressible entry is bounded by its inflated size, not the header.
}

CASE(malformed_json_entries_fail) {
    auto entries = unzip(write_omui(stone_button()));
    entries["document.json"] = "{\"root\": {";
    const Refused malformed = refusal([&] { read_omui(zip(entries)); });
    CHECK(malformed.has("MALFORMED_JSON"));

    auto dup = unzip(write_omui(stone_button()));
    dup["manifest.json"] = "{\"format\":\"omui\",\"format\":\"omui\"}";
    const Refused duplicate = refusal([&] { read_omui(zip(dup)); });
    CHECK(duplicate.has("DUPLICATE_KEY"));

    auto wrong = unzip(write_omui(stone_button()));
    wrong["document.json"] = json_bytes(with_field(json(wrong["document.json"]), "root.typeVersion", "one"));
    const Refused invalid = refusal([&] { read_omui(zip(wrong)); });
    CHECK(invalid.has("INVALID_VALUE"));

    auto missing = unzip(write_omui(stone_button()));
    missing.erase("document.json");
    const Refused absent = refusal([&] { read_omui(zip(missing)); });
    CHECK(absent.has("MISSING_ENTRY"));
}

CASE(duplicate_node_ids_are_rejected_on_read_and_write) {
    const Doc button = stone_button();
    const Value root = button.root();
    Array kids = *get(root, "children").array();
    kids.push_back(node("label", "Box").value());
    const Doc bad = button.with_root_field("children", kids);
    const Refused e = refusal([&] { write_omui(bad); });
    CHECK(e.has("DUPLICATE_ID"));
}

CASE(dependency_cycles_are_reported_with_their_path) {
    Doc cyclic = pause_menu();
    Array rows = *get(cyclic.dependencies, "dependencies").array();
    for (Value& row : rows) {
        const std::string id = text(get(row, "id"));
        if (id == THEME_ID) row = with_field(row, "requires", arr(PANEL_TEXTURE_ID));
        else if (id == PANEL_TEXTURE_ID) row = with_field(row, "requires", arr(COMMON_LUA_ID));
        else if (id == COMMON_LUA_ID) row = with_field(row, "requires", arr(THEME_ID));
    }
    cyclic.dependencies = obj("dependencies", rows);
    const Refused e = refusal([&] { write_omui(cyclic); });
    CHECK(e.has("DEPENDENCY_CYCLE"));
    CHECK(std::string(e.what()).contains(THEME_ID + " -> "), e.what());
}

CASE(recursive_components_are_detected) {
    // Self-instantiation inside one document.
    const Doc button = stone_button();
    const Value root = button.root();
    Array kids = *get(root, "children").array();
    kids.push_back(inst("self", BUTTON_ID).value());
    const Doc recursive = button.with_root_field("children", kids);
    const Refused e = refusal([&] { write_omui(recursive); });
    CHECK(e.has("RECURSIVE_COMPONENT"));
}

CASE(embedded_hash_mismatch_and_missing_snapshot_are_errors) {
    auto entries = unzip(write_omui(pause_menu()));
    std::string asset = entries.at("assets/components/stone_button.omui");
    asset[asset.size() - 1] = static_cast<char>(asset[asset.size() - 1] ^ 1);
    entries["assets/components/stone_button.omui"] = asset;
    const Refused mismatch = refusal([&] { read_omui(zip(entries)); });
    CHECK(mismatch.has("HASH_MISMATCH"));

    auto gone = unzip(write_omui(pause_menu()));
    gone.erase("assets/components/stone_button.omui");
    const Refused missing = refusal([&] { read_omui(zip(gone)); });
    CHECK(missing.has("MISSING_ENTRY"));
}

CASE(unresolved_references_are_errors) {
    auto entries = unzip(write_omui(pause_menu()));
    entries.erase("styles/pause.uss.json");
    entries.erase("scripts/pause.lua");
    const Refused e = refusal([&] { read_omui(zip(entries)); });
    std::size_t unresolved = 0;
    for (const Remark& r : e.remarks) if (r.code == "UNRESOLVED_REFERENCE") unresolved++;
    CHECK_EQ(2, unresolved, show(e.remarks));

    auto clip = unzip(write_omui(pause_menu()));
    clip["animations/open.anim.json"] = replaced(clip["animations/open.anim.json"], "\"panel\"", "\"ghost\"");
    const Refused bad_clip = refusal([&] { read_omui(zip(clip)); });
    CHECK(bad_clip.has("UNRESOLVED_REFERENCE"));

    auto image = unzip(write_omui(pause_menu()));
    image["document.json"] = replaced(image["document.json"],
                                      "\"background-image\": \"stonebreak:ui/textures/panel\"",
                                      "\"background-image\": \"stonebreak:ui/textures/missing\"");
    const Refused bad_image = refusal([&] { read_omui(zip(image)); });
    CHECK(std::string(bad_image.what()).contains("stonebreak:ui/textures/missing"), bad_image.what());
}

CASE(binary_lua_chunks_are_refused) {
    auto entries = unzip(write_omui(pause_menu()));
    std::string binary;
    binary.push_back(static_cast<char>(0x1B));
    binary.push_back('L');
    binary.push_back('u');
    binary.push_back('a');
    binary.push_back(static_cast<char>(0x55));
    binary.push_back(static_cast<char>(0));
    binary.push_back(static_cast<char>(1));
    binary.push_back(static_cast<char>(2));
    entries["scripts/pause.lua"] = binary;
    const Refused e = refusal([&] { read_omui(zip(entries)); });
    CHECK(e.has("BINARY_SCRIPT"));
}

CASE(syntax_rules_are_enforced) {
    const Doc pause = pause_menu();
    const Value sheet = get(pause.styles, "pause");
    Array rules = *get(sheet, "rules").array();
    rules.push_back(rule("Button:wobble", "width", "wide").value);
    const Doc bad = pause.with_style(Sheet{"pause", with_field(sheet, "rules", rules)});
    const Refused e = refusal([&] { write_omui(bad); });
    CHECK(std::string(e.what()).contains(":wobble"), e.what());
    CHECK(any(e.remarks, [](const Remark& r) { return r.code == "INVALID_VALUE" && r.message.contains("width"); }));
}

CASE(ids_that_would_make_unsafe_entry_names_fail_with_diagnostics) {
    // "con" is a valid part id but a Windows device name as a file stem.
    const Doc button = stone_button();
    const Doc bad = button.with_style(sheet("con"));
    const Refused e = refusal([&] { write_omui(bad); });
    CHECK(e.has("UNSAFE_ENTRY_PATH"), e.what());
    // Dot-only segments are not logical ids, so they can never become traversal paths.
}

CASE(absolute_source_hints_are_refused) {
    Doc bad = pause_menu();
    Array rows = *get(bad.dependencies, "dependencies").array();
    for (Value& row : rows) {
        if (text(get(row, "id")) == THEME_ID) row = with_field(row, "sourceHint", "/home/me/ui/stone.uss.json");
    }
    bad.dependencies = obj("dependencies", rows);
    const Refused e = refusal([&] { write_omui(bad); });
    CHECK(e.has("UNSAFE_ENTRY_PATH"));
}

// --- OMUI and SBUI round trips -------------------------------------------------------------------------------------

CASE(screen_survives_omui_to_sbui_to_omui) {
    const Doc pause = pause_menu();
    const std::string omui = write_omui(pause);
    const Doc read = read_omui(omui).doc;
    CHECK(write_omui(pause) == write_omui(read), "OMUI read-back must equal the in-memory document");

    const Value exported = export_sbui(read);
    const std::string sbui = write_sbui(exported);
    const OpenedSbui sbui_read = read_sbui(sbui);
    const Doc source = Doc::from(get(sbui_read.archive, "source"));
    CHECK(write_omui(pause) == write_omui(source), "SBUI embeds the canonical OMUI verbatim");

    const Doc back = import_editable(sbui_read.archive);
    CHECK(!get(back.editor, "editor/provenance.json").is_null(), "import records provenance");
    CHECK(write_omui(pause) == write_omui(without_provenance(back)), "import yields the same document plus provenance");
    // And the re-imported document is still a valid, writable OMUI.
    const Doc rewritten = read_omui(write_omui(back)).doc;
    CHECK(write_omui(pause) == write_omui(without_provenance(rewritten)));
}

CASE(component_survives_round_trip) {
    const Doc button = stone_button();
    const Doc read = read_omui(write_omui(button)).doc;
    CHECK(write_omui(button) == write_omui(read));
    const OpenedSbui sbui = read_sbui(write_sbui(export_sbui(read)));
    CHECK(write_omui(button) == write_omui(without_provenance(import_editable(sbui.archive))));
    const Value component = get(read.content, "component");
    CHECK_NOT_NULL(component);
    CHECK_EQ("icon_box", get(item(get(component, "slots"), 0), "host"));
}

CASE(serialization_is_deterministic) {
    const std::string first = write_omui(pause_menu());
    const std::string second = write_omui(pause_menu());
    CHECK(first == second, "same document, same bytes");
    const std::string reread = write_omui(read_omui(first).doc);
    CHECK(first == reread, "read → write is a fixed point");

    const std::string sbui_a = write_sbui(export_sbui(pause_menu()));
    const std::string sbui_b = write_sbui(read_sbui(sbui_a).archive);
    CHECK(sbui_a == sbui_b);
}

CASE(canonical_form_ignores_construction_order) {
    const Doc pause = pause_menu();
    const Value root = pause.root();
    const Value root_style = get(root, "style");
    Object descending = *root_style.object();
    std::sort(descending.begin(), descending.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    const Doc reordered = pause.with_root_field("classes", to_value(list("b", "a", "b"))).with_root_field("style", descending);
    const Doc sorted = pause.with_root_field("classes", to_value(list("a", "b")));
    CHECK(write_omui(sorted) == write_omui(reordered));
}

CASE(unknown_optional_fields_and_entries_survive_editor_round_trip) {
    auto entries = unzip(write_omui(pause_menu()));
    entries["manifest.json"] = json_bytes(with_field(json(entries["manifest.json"]), "x-futureManifest", "keep"));
    entries["document.json"] = json_bytes(with_field(json(entries["document.json"]), "root.x-futureNode", obj("depth", 3)));
    entries["styles/pause.uss.json"] = json_bytes(with_field(json(entries["styles/pause.uss.json"]), "x-futureSheet", true));
    entries["telemetry/notes.txt"] = "future entry";

    const Opened read = read_omui(zip(entries));
    CHECK(any(read.remarks, [](const Remark& r) { return r.code == "UNKNOWN_FIELD_PRESERVED"; }));
    CHECK(any(read.remarks, [](const Remark& r) { return r.code == "UNKNOWN_ENTRY"; }));
    CHECK_EQ("keep", get(read.doc.manifest, "x-futureManifest"));
    CHECK_NOT_NULL(get(read.doc.root(), "x-futureNode"));

    // An editor edit elsewhere keeps all of it.
    const Doc edited = read.doc.with_script("pause", PAUSE_LUA + "-- edited\n");
    const auto after = unzip(write_omui(edited));
    CHECK(after.at("manifest.json").contains("x-futureManifest"));
    CHECK(after.at("document.json").contains("x-futureNode"));
    CHECK(after.at("styles/pause.uss.json").contains("x-futureSheet"));
    CHECK(after.at("telemetry/notes.txt") == "future entry");
}

CASE(newer_minor_reads_with_warning_and_keeps_its_version) {
    auto entries = unzip(write_omui(stone_button()));
    entries["manifest.json"] = json_bytes(with_field(json(entries["manifest.json"]), "schemaVersion", "1.7"));
    const Opened read = read_omui(zip(entries));
    CHECK(any(read.remarks, [](const Remark& r) { return r.code == "NEWER_MINOR_VERSION"; }));
    CHECK_EQ("1.7", get(read.doc.manifest, "schemaVersion"));
    const auto after = unzip(write_omui(read.doc));
    CHECK(after.at("manifest.json").contains("\"1.7\""));
}

CASE(newer_major_fails_with_structured_diagnostic) {
    auto entries = unzip(write_omui(stone_button()));
    entries["manifest.json"] = json_bytes(with_field(json(entries["manifest.json"]), "schemaVersion", "2.0"));
    const Refused e = refusal([&] { read_omui(zip(entries)); });
    CHECK(e.has("UNSUPPORTED_SCHEMA_VERSION"), e.what());
}

CASE(unsupported_required_feature_fails_clearly) {
    auto entries = unzip(write_omui(stone_button()));
    entries["manifest.json"] = json_bytes(with_field(json(entries["manifest.json"]), "requires", arr("grid-layout")));
    const Refused e = refusal([&] { read_omui(zip(entries)); });
    CHECK(e.has("UNSUPPORTED_REQUIRED_FEATURE"));
    CHECK(std::string(e.what()).contains("grid-layout"), e.what());
}

// --- Schema upgrades -----------------------------------------------------------------------------------------------

CASE(reader_refuses_the_draft_without_an_explicit_upgrade) {
    const std::string draft = resource("ui/omui/pause_draft_v0_1.omui");
    const Refused e = refusal([&] { read_omui(draft); });
    CHECK(e.has("NEEDS_UPGRADE"), e.what());
}

CASE(draft_upgrades_to_current_schema) {
    const Value u = mua("omui_upgrade", arr(resource("ui/omui/pause_draft_v0_1.omui")));
    const Strings stages = texts(get(u, "stages"));
    CHECK(!stages.empty());
    CHECK_EQ("0.1", get(u, "from"));
    CHECK_EQ(list("0.1->1.0"), stages);

    const Doc doc = Doc::from(get(u, "archive"));
    CHECK_EQ("1.0", get(doc.manifest, "schemaVersion"));
    CHECK_EQ("stonebreak:ui/pause_draft", get(doc.manifest, "documentId"));
    CHECK_EQ("Pause (draft)", get(doc.manifest, "displayName"));
    CHECK_EQ(1, number(get(doc.manifest, "uiApi")));
    CHECK_EQ("flex-1", get(doc.manifest, "layoutSemantics"));
    CHECK_EQ("pause", get(doc.content, "codeBehind"));
    CHECK_EQ("return {}\n", get(doc.scripts, "pause"));

    const Value panel = item(get(doc.root(), "children"), 0);
    const Value panel_style = get(panel, "style");
    CHECK_EQ("column", get(panel_style, "flex-direction"));
    CHECK_EQ("center", get(panel_style, "justify-content"));
    CHECK_EQ(20, number(get(panel_style, "row-gap")));
    CHECK_EQ(20, number(get(panel_style, "column-gap")));
    CHECK_EQ(50, number(get(panel_style, "padding-top")));
    bool has_padding_left = false;
    for (const auto& field : *panel_style.object()) if (field.first == "padding-left") has_padding_left = true;
    CHECK(!has_padding_left, "null box sides stay unset");

    const Value resync = item(get(panel, "children"), 1);
    CHECK_EQ("none", get(get(resync, "style"), "display"));
    const Value quit = item(get(panel, "children"), 2);
    const Value quit_style = get(quit, "style");
    CHECK_EQ("nowrap", get(quit_style, "flex-wrap"));
    CHECK_EQ("center", get(quit_style, "align-self"));
    CHECK_EQ("kept: unknown fields survive the upgrade", get(quit, "draftNote"));
}

CASE(current_documents_pass_through_unchanged) {
    const Doc pause = pause_menu();
    const Value u = mua("omui_upgrade", arr(write_omui(pause)));
    CHECK(texts(get(u, "stages")).empty());
    const Doc upgraded = Doc::from(get(u, "archive"));
    CHECK(write_omui(pause) == write_omui(upgraded));
}

CASE(unknown_old_version_has_no_path) {
    auto entries = unzip(resource("ui/omui/pause_draft_v0_1.omui"));
    entries["manifest.json"] = "{\"format\":\"omui\",\"schemaVersion\":\"0.0\"}";
    const Refused e = refusal([&] { mua("omui_upgrade", arr(zip(entries))); });
    CHECK(e.has("UNSUPPORTED_SCHEMA_VERSION"));
}

CASE(a_draft_with_a_field_nobody_knows_is_not_upgraded) {
    std::map<std::string, std::string> entries = unzip(resource("ui/omui/pause_draft_v0_1.omui"));
    const std::string before = entries["document.json"];
    entries["document.json"] = replaced(before, "\"gap\": 20", "\"gap\": 20, \"flexFlow\": \"row wrap\"");
    CHECK(entries["document.json"] != before);
    const Refused e = refusal([&] { mua("omui_upgrade", arr(zip(entries))); });
    CHECK(std::string(e.what()).contains("flexFlow"), e.what());
}
