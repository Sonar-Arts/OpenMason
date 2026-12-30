// SBUI export, dependency resolution, derived-cache freshness, hostile input and portable import.
#include "ui_doc_rig.hpp"

#include <cstddef>
#include <random>
#include <set>

using namespace doc_rig;

static const std::string LUA = "-- generated from graph:behaviors by omui-graphc 1\nreturn {}\n";
static const std::string THEME_BYTES = "{\"id\":\"stone\"}\n";
static const std::string COMMON_LUA_BYTES =
    "local M = {}\n\n"
    "--- Does nothing; graphs call it to show a Lua call.\n"
    "---@param label string?\n"
    "function M.noop(label) end\n\n"
    "return M\n";
static const std::string PANEL_TEXTURE_BYTES = "fake-sbt-panel-texture";
static const std::string PAUSE_LUA =
    "-- Pause menu code-behind (#297 pilot shape). Never executed by the format layer.\n"
    "local common = require(\"stonebreak:ui/scripts/common\")\n"
    "local M = {}\n\n"
    "function M.on_open(ui)\n"
    "  ui.q(\"#resume\"):on(\"click\", function() ui.request(\"screen.resume\") end)\n"
    "  ui.q(\"#quit\"):on(\"click\", function() ui.request(\"screen.quit_to_menu\") end)\n"
    "  common.noop()\n"
    "end\n\n"
    "return M\n";

static Value graph_lua(const std::string& version) {
    return obj("name", "graphs/behaviors.lua", "kind", "graph-lua", "source", "graph:behaviors", "bytes", LUA,
               "compiler", "omui-graphc", "compilerVersion", version);
}

static std::map<std::string, std::string> collected_shared() {
    std::map<std::string, std::string> collected;
    collected.emplace(THEME_ID, THEME_BYTES);
    collected.emplace(COMMON_LUA_ID, COMMON_LUA_BYTES);
    collected.emplace(PANEL_TEXTURE_ID, PANEL_TEXTURE_BYTES);
    return collected;
}

static std::map<std::string, std::string> entries(const std::string& bytes) { return unzip(bytes); }
static std::string write_archive(const std::map<std::string, std::string>& all) { return zip(all); }

static Array default_limits() {
    return archive_limits(4096, 64 << 20, 256 << 20, 8 << 20, 20000, 48, 10000);
}

static Array limited_to(std::size_t total) {
    return archive_limits(4096, 64 << 20, static_cast<double>(total), 8 << 20, 20000, 48, 10000);
}

static Doc edit_graph(const Doc& doc) {
    const Value graph = get(doc.graphs, "behaviors");
    Array nodes = *get(graph, "nodes").array();
    nodes.push_back(obj("id", "extra", "kind", "ui:debug.log", "x", 700, "y", 80));
    return doc.with_graph(with_field(graph, "nodes", nodes));
}

static Doc with_rows(const Doc& doc, const std::function<void(std::map<std::string, Value>&)>& edit) {
    std::map<std::string, Value> rows;
    const Array all = *get(doc.dependencies, "dependencies").array();
    for (const Value& row : all) rows.emplace(text(get(row, "id")), row);
    edit(rows);
    Array list;
    for (const auto& entry : rows) list.push_back(entry.second);
    Doc out = doc;
    out.dependencies = with_field(doc.dependencies, "dependencies", list);
    return out;
}

static Value copy_row(const Value& row, const std::string& id, const Value& source_hint, const Object& unknown) {
    Value copy = with_field(row, "id", id);
    copy = source_hint.is_null() ? without_field(copy, "sourceHint") : with_field(copy, "sourceHint", source_hint);
    for (const auto& field : unknown) copy = with_field(copy, field.first, field.second);
    return copy;
}

static std::string edit_row(const std::string& manifest, const std::string& id,
                            const std::function<Value(const Value&)>& edit) {
    const Value m = json(manifest);
    Array rows = *get(m, "dependencies").array();
    for (Value& row : rows) {
        if (text(get(row, "id")) == id) row = edit(row);
    }
    return json_bytes(with_field(m, "dependencies", rows));
}

static std::vector<Remark> host_remarks(const Value& rows) {
    std::vector<Remark> out;
    const Array all = *rows.array();
    for (const Value& row : all) {
        out.push_back(Remark{text(item(row, 0)), text(item(row, 1)), text(item(row, 2)), text(item(row, 3)), text(item(row, 4))});
    }
    return out;
}

static bool any(const std::vector<Remark>& all, const std::function<bool(const Remark&)>& is) {
    for (const Remark& remark : all) {
        if (is(remark)) return true;
    }
    return false;
}

static std::string sample_archive() {
    ExportOptions options;
    options.collected = collected_shared();
    options.collect_all = true;
    options.derived = arr(graph_lua("1"));
    return write_sbui(export_sbui(pause_menu(), options));
}

static std::string stale_cache_archive() {
    ExportOptions with_cache;
    with_cache.derived = arr(graph_lua("1"));
    const auto old = entries(write_sbui(export_sbui(pause_menu(), with_cache)));
    const Doc edited = edit_graph(pause_menu());
    auto fresh = entries(write_sbui(export_sbui(edited)));
    // The graph is edited and re-exported without rebuilding; graft the old cache back in.
    const Value old_manifest = json(old.at("manifest.json"));
    const Value new_manifest = json(fresh.at("manifest.json"));
    fresh["manifest.json"] = json_bytes(with_field(new_manifest, "derived", get(old_manifest, "derived")));
    fresh["derived/graphs/behaviors.lua"] = old.at("derived/graphs/behaviors.lua");
    return write_archive(fresh);
}

// CHECK_THROWS has no message argument; this keeps Java's assertion message as well.
static bool refused(const std::function<void()>& run) {
    try {
        run();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (const std::exception&) {
        return false;
    }
    return false;
}

// --- Export and dependency resolution -------------------------------------------------------------------------------

CASE(shared_export_declares_what_must_ship_and_where_everything_resolves) {
    const Value sbui = export_sbui(pause_menu());
    const Value m = get(sbui, "manifest");
    CHECK_EQ(PAUSE_ID, get(m, "assetId"));
    CHECK_EQ(PAUSE_ID, get(m, "entry"));
    CHECK_EQ("source/pause_menu.omui", get(get(m, "source"), "entry"));
    const Value button = dependency(m, BUTTON_ID);
    CHECK_EQ("embedded", get(button, "mode"));
    CHECK_EQ("source", get(button, "location"));
    CHECK_EQ("assets/components/stone_button.omui", get(button, "entry"));
    for (const std::string& shared : list(THEME_ID, COMMON_LUA_ID, PANEL_TEXTURE_ID)) {
        const Value row = dependency(m, shared);
        CHECK_EQ("shared", get(row, "mode"), shared);
        CHECK_NULL(get(row, "location"));
        CHECK_NULL(get(row, "entry"));
    }
    const Array hosts = *get(m, "hostApis").array();
    std::set<std::string> host_ids;
    for (const Value& host : hosts) host_ids.insert(text(get(host, "id")));
    const Strings sorted_host_ids(host_ids.begin(), host_ids.end());
    CHECK_EQ(list("stonebreak:network.resync", "stonebreak:screen.pause", "stonebreak:session"), sorted_host_ids);
    bool resync_optional = false;
    for (const Value& host : hosts) {
        if (text(get(host, "id")) == "stonebreak:network.resync") resync_optional = get(host, "optional").is_true();
    }
    CHECK(resync_optional);
    CHECK(get(sbui, "assets").object()->empty());
}

CASE(collect_all_embeds_the_closure_and_imports_portably) {
    ExportOptions options;
    options.asset_id = "stonebreak:ui/pause";
    options.collected = collected_shared();
    options.collect_all = true;
    const Value sbui = export_sbui(pause_menu(), options);
    const Value m = get(sbui, "manifest");
    CHECK_EQ("stonebreak:ui/pause", get(m, "assetId"));
    const Value texture = dependency(m, PANEL_TEXTURE_ID);
    CHECK_EQ("sbui", get(texture, "location"));
    const std::string texture_entry = text(get(texture, "entry"));
    CHECK_EQ("assets/stonebreak/ui/textures/panel.sbt", texture_entry);
    CHECK_EQ(PANEL_TEXTURE_BYTES, text(get(get(sbui, "assets"), texture_entry)));
    const Value read = read_sbui(write_sbui(sbui)).archive;
    const Imported portable = import_portable(read);
    CHECK_EQ(3, portable.collected.size());
    const Doc doc = read_omui(write_omui(portable.doc)).doc;
    const Array doc_rows = *get(doc.dependencies, "dependencies").array();
    for (const Value& d : doc_rows) {
        CHECK_EQ("embedded", get(d, "mode"), text(get(d, "id")) + " is self-contained after a portable import");
    }
    const Value theme = dependency(doc.dependencies, THEME_ID);
    const std::string theme_entry = text(get(theme, "entry"));
    CHECK_EQ(THEME_BYTES, text(get(doc.assets, theme_entry)));
}

CASE(collect_all_with_a_missing_required_dependency_is_blocked) {
    auto partial = collected_shared();
    partial.erase(THEME_ID);
    ExportOptions options;
    options.collected = partial;
    options.collect_all = true;
    const Refused e = refusal([&] { (void)export_sbui(pause_menu(), options); });
    CHECK(e.has("MISSING_ENTRY"), e.what());
    CHECK(std::string(e.what()).contains(THEME_ID));
}

// --- Derived cache freshness ----------------------------------------------------------------------------------------

CASE(fresh_derived_cache_loads) {
    ExportOptions options;
    options.derived = arr(graph_lua("1"));
    const std::string bytes = write_sbui(export_sbui(pause_menu(), options));
    SbuiOptions read_options;
    read_options.reject_stale = true;
    read_options.compiler_versions = obj("graph-lua", "1");
    read_options.limits = default_limits();
    const OpenedSbui read = read_sbui(bytes, read_options);
    CHECK(read.stale.empty());
    const Array derived = *get(get(read.archive, "manifest"), "derived").array();
    const Value row = derived.at(0);
    CHECK_EQ("derived/graphs/behaviors.lua", get(row, "entry"));
    const auto pause_entries = unzip(write_omui(pause_menu()));
    CHECK_EQ(sha256(pause_entries.at("graphs/behaviors.graph.json")), get(row, "sourceSha256"));
}

CASE(cache_from_an_older_graph_is_stale) {
    const std::string stale = stale_cache_archive();
    const Refused e = refusal([&] { (void)read_sbui(stale); });
    CHECK(e.has("STALE_DERIVED"), e.what());
    SbuiOptions editor;
    editor.reject_stale = false;
    const OpenedSbui report = read_sbui(stale, editor);
    CHECK_EQ(1, report.stale.size());
    CHECK(any(report.remarks, [](const Remark& d) { return d.code == "STALE_DERIVED" && d.severity == "WARNING"; }));
    // The writer never ships a stale cache.
    CHECK_THROWS(std::invalid_argument, write_sbui(report.archive));
}

CASE(cache_from_another_compiler_version_is_stale) {
    ExportOptions options;
    options.derived = arr(graph_lua("1"));
    const std::string bytes = write_sbui(export_sbui(pause_menu(), options));
    SbuiOptions newer;
    newer.reject_stale = false;
    newer.compiler_versions = obj("graph-lua", "2");
    newer.limits = default_limits();
    const OpenedSbui read = read_sbui(bytes, newer);
    CHECK_EQ(1, read.stale.size());
}

CASE(tampered_source_or_assets_are_rejected) {
    ExportOptions options;
    options.collected = collected_shared();
    options.collect_all = true;
    auto good = entries(write_sbui(export_sbui(pause_menu(), options)));
    auto source = good;
    const Doc edited = pause_menu().with_script("pause", PAUSE_LUA + "-- sneaky\n");
    source["source/pause_menu.omui"] = write_omui(edited);
    const Refused source_error = refusal([&] { (void)read_sbui(write_archive(source)); });
    CHECK(source_error.has("HASH_MISMATCH"), source_error.what());
    auto asset = good;
    asset["assets/stonebreak/ui/textures/panel.sbt"] = "swapped";
    const Refused asset_error = refusal([&] { (void)read_sbui(write_archive(asset)); });
    CHECK(asset_error.has("HASH_MISMATCH"), asset_error.what());
    auto no_source = good;
    no_source.erase("source/pause_menu.omui");
    const Refused missing_error = refusal([&] { (void)read_sbui(write_archive(no_source)); });
    CHECK(missing_error.has("MISSING_ENTRY"), missing_error.what());
}

CASE(manifest_must_cover_the_embedded_requirements) {
    auto good = entries(write_sbui(export_sbui(pause_menu())));
    const Value m = json(good.at("manifest.json"));
    good["manifest.json"] = json_bytes(without_field(m, "hostApis"));
    const Refused e = refusal([&] { (void)read_sbui(write_archive(good)); });
    CHECK(e.has("INCONSISTENT_MANIFEST"), e.what());
}

CASE(unknown_sbui_data_survives) {
    auto good = entries(write_sbui(export_sbui(pause_menu())));
    const Value m = json(good.at("manifest.json"));
    good["manifest.json"] = json_bytes(with_field(m, "x-future", 7));
    good["signatures/export.sig"] = "sig";
    const Value read = read_sbui(write_archive(good)).archive;
    const auto again = entries(write_sbui(read));
    CHECK(again.at("manifest.json").contains("x-future"));
    CHECK_EQ("sig", again.at("signatures/export.sig"));
}

CASE(newer_major_sbui_is_refused) {
    auto good = entries(write_sbui(export_sbui(stone_button())));
    good["manifest.json"] = replaced(good.at("manifest.json"), "\"schemaVersion\": \"1.0\",\n  \"assetId\"",
                                      "\"schemaVersion\": \"2.0\",\n  \"assetId\"");
    const Refused e = refusal([&] { (void)read_sbui(write_archive(good)); });
    CHECK(e.has("UNSUPPORTED_SCHEMA_VERSION"), e.what());
}

CASE(host_refuses_unsupported_contracts_but_degrades_optional_ones) {
    const Value sbui = export_sbui(pause_menu());
    const Value manifest = get(sbui, "manifest");
    const Value ok_value = mua("host_check", arr(manifest, obj("uiApi", 1, "layoutSemantics", list("flex-1"),
        "hostApis", obj("stonebreak:screen.pause", 1, "stonebreak:session", 1), "providers", obj())));
    const std::vector<Remark> ok = host_remarks(ok_value);
    CHECK(!any(ok, [](const Remark& d) { return d.is_error(); }), show(ok));
    CHECK(any(ok, [](const Remark& d) { return d.code == "UNSUPPORTED_HOST_API"; }), "optional resync degrades");
    const Value bad_value = mua("host_check", arr(manifest, obj("uiApi", 0, "layoutSemantics", list("flex-0"),
        "hostApis", obj("stonebreak:session", 1), "providers", obj())));
    const std::vector<Remark> bad = host_remarks(bad_value);
    CHECK(any(bad, [](const Remark& d) { return d.is_error() && d.code == "UNSUPPORTED_UI_API"; }));
    CHECK(any(bad, [](const Remark& d) { return d.is_error() && d.code == "UNSUPPORTED_LAYOUT_SEMANTICS"; }));
    CHECK(any(bad, [](const Remark& d) { return d.is_error() && d.message.contains("stonebreak:screen.pause"); }));
}

// --- Hostile SBUI input ---------------------------------------------------------------------------------------------

CASE(truncation_and_corruption_fail_cleanly) {
    const std::string good = sample_archive();
    const std::size_t step = good.size() / 97 == 0 ? 1 : good.size() / 97;
    for (std::size_t len = 0; len < good.size(); len += step) {
        const std::string cut = good.substr(0, len);
        CHECK(refused([&] { (void)read_sbui(cut); }), "len " + std::to_string(len));
    }
    std::mt19937 random(2840);
    SbuiOptions editor;
    editor.reject_stale = false;
    for (int i = 0; i < 300; ++i) {
        std::string bad = good;
        for (int k = 0; k < 4; ++k) {
            const std::size_t at = random() % bad.size();
            const unsigned char delta = static_cast<unsigned char>(1 + random() % 255);
            bad[at] = static_cast<char>(static_cast<unsigned char>(bad[at]) ^ delta);
        }
        try {
            (void)read_sbui(bad, editor);
        } catch (const Refused& expected) {
            CHECK(any(expected.remarks, [](const Remark& d) { return d.is_error(); }));
        }
    }
}

CASE(component_row_without_entry_is_a_diagnostic_not_a_crash) {
    auto e = entries(sample_archive());
    e["manifest.json"] = edit_row(e.at("manifest.json"), BUTTON_ID, [](const Value& row) { return without_field(row, "entry"); });
    const Refused ex = refusal([&] { (void)read_sbui(write_archive(e)); });
    CHECK(ex.has("INCONSISTENT_MANIFEST"), ex.what());
}

CASE(duplicate_and_disagreeing_rows_are_rejected) {
    auto dup = entries(sample_archive());
    const Value m = json(dup.at("manifest.json"));
    Array rows = *get(m, "dependencies").array();
    const Value first = rows.front();
    rows.push_back(first);
    dup["manifest.json"] = json_bytes(with_field(m, "dependencies", rows));
    const Refused dup_error = refusal([&] { (void)read_sbui(write_archive(dup)); });
    CHECK(dup_error.has("DUPLICATE_ID"), dup_error.what());
    auto optional = entries(sample_archive());
    optional["manifest.json"] = edit_row(optional.at("manifest.json"), THEME_ID,
                                         [](const Value& row) { return with_field(row, "optional", true); });
    const Refused optional_error = refusal([&] { (void)read_sbui(write_archive(optional)); });
    CHECK(optional_error.has("INCONSISTENT_MANIFEST"), optional_error.what());
}

// --- Review fixes ---------------------------------------------------------------------------------------------------

CASE(dependency_rows_carry_the_source_rows_unknown_fields) {
    const Doc pause = with_rows(pause_menu(), [](std::map<std::string, Value>& rows) {
        const Value t = rows.at(PANEL_TEXTURE_ID);
        const std::string id = text(get(t, "id"));
        const Value copied = copy_row(t, id, get(t, "sourceHint"), obj("futureHint", "keep", "location", "sbui"));
        rows[id] = copied;
    });
    const Value sbui = export_sbui(pause);
    const Value row = dependency(get(sbui, "manifest"), PANEL_TEXTURE_ID);
    CHECK_EQ("keep", get(row, "futureHint"));
    CHECK(get(row, "location").is_null(), "an unknown field never shadows a known SBUI one");
    CHECK_NULL(get(row, "location"));
    const Value read = read_sbui(write_sbui(sbui)).archive;
    const Value read_row = dependency(get(read, "manifest"), PANEL_TEXTURE_ID);
    CHECK_EQ("keep", get(read_row, "futureHint"));
}

CASE(two_dependencies_collecting_to_one_entry_block_the_export) {
    const std::string bytes = PANEL_TEXTURE_BYTES;
    const Doc pause = with_rows(pause_menu(), [](std::map<std::string, Value>& rows) {
        const Value t = rows.at(PANEL_TEXTURE_ID);
        rows["stonebreak:ui/textures/a.sbt"] = copy_row(t, "stonebreak:ui/textures/a.sbt", Value{}, obj());
        rows["stonebreak:ui/textures/a"] = copy_row(t, "stonebreak:ui/textures/a", "UI/textures/a.sbt", obj());
    });
    auto collected = collected_shared();
    collected["stonebreak:ui/textures/a.sbt"] = bytes;
    collected["stonebreak:ui/textures/a"] = bytes;
    ExportOptions options;
    options.collected = collected;
    options.collect_all = true;
    const Refused e = refusal([&] { (void)export_sbui(pause, options); });
    CHECK(e.has("DUPLICATE_ENTRY"), e.what());
}

CASE(portable_import_never_overwrites_an_embedded_asset) {
    // The source embeds its own bytes at the very entry the collected panel texture maps to.
    ExportOptions options;
    options.collected = collected_shared();
    options.collect_all = true;
    const Value initial = export_sbui(pause_menu(), options);
    const std::string clash = text(get(dependency(get(initial, "manifest"), PANEL_TEXTURE_ID), "entry"));
    const std::string mine = "embedded-by-the-source";
    const Doc pause = with_rows(pause_menu(), [&](std::map<std::string, Value>& rows) {
        const Value t = rows.at(PANEL_TEXTURE_ID);
        Value own = copy_row(t, "stonebreak:ui/textures/own", Value{}, obj());
        own = with_field(own, "sha256", sha256(mine));
        own = with_field(own, "size", to_value(mine.size()));
        own = with_field(own, "mode", "embedded");
        own = with_field(own, "entry", clash);
        own = without_field(own, "sourceHint");
        own = with_field(own, "optional", false);
        own = without_field(own, "fallback");
        rows["stonebreak:ui/textures/own"] = own;
    });
    Doc with_asset = pause;
    with_asset.assets.emplace_back(clash, to_value(mine));
    const Value sbui = export_sbui(with_asset, options);
    const Value read = read_sbui(write_sbui(sbui)).archive;
    const Imported portable = import_portable(read);
    CHECK_EQ(mine, text(get(portable.doc.assets, clash)), "embedded bytes survive");
    const Value panel = dependency(portable.doc.dependencies, PANEL_TEXTURE_ID);
    const std::string panel_entry = text(get(panel, "entry"));
    CHECK(clash != panel_entry);
    CHECK_EQ(PANEL_TEXTURE_BYTES, text(get(portable.doc.assets, panel_entry)));
    const std::string portable_bytes = write_omui(portable.doc);
    CHECK(portable_bytes == write_omui(read_omui(portable_bytes).doc));
}

CASE(nested_archives_share_the_containers_memory_budget) {
    const std::string bytes = write_sbui(export_sbui(pause_menu()));
    const auto all = entries(bytes);
    std::size_t outer = 0;
    for (const auto& entry : all) outer += entry.second.size();
    // Enough for the outer entries, not for inflating the embedded OMUI on top of them.
    SbuiOptions tight_options;
    tight_options.reject_stale = true;
    tight_options.limits = limited_to(outer + 64);
    const Refused e = refusal([&] { (void)read_sbui(bytes, tight_options); });
    CHECK(e.has("LIMIT_EXCEEDED"), e.what());
    (void)read_sbui(bytes);
}

CASE(an_sbui_that_unpacks_always_packs) {
    const std::string stale = stale_cache_archive();
    // Refused both ways (it used to unpack, then refuse to pack). The folder UiPacker round trip is outside this rig.
    const Refused e = refusal([&] { (void)read_sbui(stale); });
    CHECK(e.has("STALE_DERIVED"), e.what());
}
