// Archive reopening, canonical bytes and resource bounds: OmuiReopenTest and OmuiHardeningTest translated method by method.
#include "ui_doc_rig.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <regex>

using namespace doc_rig;

static constexpr int MAX_TREE_DEPTH = 48;
static constexpr int MAX_NODES = 20'000;
static constexpr int MAX_GRAPH_NODES = 10'000;
static constexpr int MAX_JSON_DEPTH = 256;
static constexpr int MAX_DEPENDENCIES = 4096;

// A bare screen: root Box, no sheets, scripts or dependencies.
static Doc screen() {
    return doc_rig::screen("test:ui/reopen", box("root").name("root"));
}

static Doc with_root(const Doc& a, const N& root) { return a.with_root(root); }

// {@code a} with the pause menu's dependency table and embedded stone-button component.
static Doc with_button(const Doc& a) {
    const Doc pause = pause_menu();
    Doc out = a;
    out.dependencies = pause.dependencies;
    out.assets = pause.assets;
    return out;
}

static N chain(int depth) {
    N n = box("n" + std::to_string(depth));
    for (int i = depth - 1; i >= 1; --i) {
        std::string id = "n" + std::to_string(i);
        if (i == 1) id = "root";
        n = box(id).kids(n);
        if (i == 1) n.name("root");
    }
    return n;
}

// {@code levels} nested stone-button instances, each the next one's icon slot content.
static N slot_chain(int levels) {
    N n = box("leaf");
    for (int i = levels; i >= 1; --i) n = inst("b" + std::to_string(i), BUTTON_ID, {}, {}, {{"icon", {n}}});
    return n;
}

static Value nested(int depth) {
    Value v = 1;
    for (int i = 0; i < depth; ++i) v = Value(arr(v));
    return v;
}

static std::string arrays(int depth) {
    return std::string(static_cast<std::size_t>(depth), '[') + std::string(static_cast<std::size_t>(depth), ']');
}

static Doc with_root_prop(const Doc& a, const Value& value) { return a.with_root_field("props.deep", value); }
static Doc with_root_props(const Doc& a, const Object& props) { return a.with_root_field("props", props); }

static Doc with_root_style(const Doc& a, const Object& extra) {
    Doc out = a;
    for (const auto& [key, value] : extra) out = out.with_root_field("style." + key, value);
    return out;
}

static bool contains(const Strings& all, const std::string& wanted) {
    for (const std::string& one : all) if (one == wanted) return true;
    return false;
}

static bool contains_all(const Strings& all, const Strings& wanted) {
    for (const std::string& one : wanted) if (!contains(all, one)) return false;
    return true;
}

static bool any(const std::vector<Remark>& all, const std::function<bool(const Remark&)>& is) {
    for (const Remark& one : all) if (is(one)) return true;
    return false;
}

static int count_code(const std::vector<Remark>& all, const std::string& code) {
    int count = 0;
    for (const Remark& one : all) if (one.code == code) ++count;
    return count;
}

static bool has_diagnostic(const Value& parsed, const std::string& code) {
    const Value findings = get(parsed, "diagnostics");
    const Array* rows = findings.array();
    if (rows == nullptr) return false;
    for (const Value& row : *rows) if (text(item(row, 1)) == code) return true;
    return false;
}

static std::uint32_t le16(const std::string& a, std::size_t i) {
    return static_cast<std::uint32_t>(static_cast<unsigned char>(a[i])) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(a[i + 1])) << 8);
}

static std::uint32_t le32(const std::string& a, std::size_t i) {
    return static_cast<std::uint32_t>(static_cast<unsigned char>(a[i])) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(a[i + 1])) << 8) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(a[i + 2])) << 16) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(a[i + 3])) << 24);
}

static void put32(std::string& a, std::size_t i, std::uint32_t v) {
    a[i] = static_cast<char>(v & 0xFF);
    a[i + 1] = static_cast<char>((v >> 8) & 0xFF);
    a[i + 2] = static_cast<char>((v >> 16) & 0xFF);
    a[i + 3] = static_cast<char>((v >> 24) & 0xFF);
}

// --- a document that saves always reopens -----------------------------------------------------------------------

CASE(the_deepest_allowed_child_tree_saves_and_reopens) {
    Doc doc = with_root(screen(), chain(MAX_TREE_DEPTH));
    const std::string bytes = write_omui(doc);
    CHECK(write_omui(doc) == write_omui(read_omui(bytes).doc));
}

CASE(a_tree_one_level_too_deep_is_refused_by_the_writer) {
    Doc doc = with_root(screen(), chain(MAX_TREE_DEPTH + 1));
    const Refused e = refusal([&] { write_omui(doc); });
    CHECK(e.has("LIMIT_EXCEEDED"), e.what());
}

CASE(the_deepest_allowed_slot_chain_saves_and_reopens) {
    // Slot content costs four JSON levels per tree level; at 64 this used to save and never reopen.
    Doc pause = with_button(screen());
    // root (1) -> b1 (2) -> ... -> b46 (47) -> leaf (48)
    N deep = slot_chain(MAX_TREE_DEPTH - 2);
    Doc doc = with_root(pause, box("root").name("root").kids(deep));
    const std::string bytes = write_omui(doc);
    CHECK(write_omui(doc) == write_omui(read_omui(bytes).doc));

    Doc too_deep = with_root(pause, box("root").name("root").kids(slot_chain(MAX_TREE_DEPTH - 1)));
    const Refused e = refusal([&] { write_omui(too_deep); });
    CHECK(e.has("LIMIT_EXCEEDED"));
}

CASE(too_many_nodes_are_refused_by_the_writer) {
    const int n = MAX_NODES;
    std::vector<N> kids;
    kids.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) kids.push_back(box("n" + std::to_string(i)));
    Doc doc = with_root(screen(), box("root").name("root").kids(kids));
    const Refused e = refusal([&] { write_omui(doc); });
    CHECK(e.has("LIMIT_EXCEEDED"), e.what());
}

CASE(free_form_values_deeper_than_the_json_bound_are_refused_by_the_writer) {
    Doc ok = with_root_prop(screen(), nested(MAX_JSON_DEPTH - 8));
    CHECK(write_omui(ok) == write_omui(read_omui(write_omui(ok)).doc));

    Doc deep = with_root_prop(screen(), nested(MAX_JSON_DEPTH));
    const Refused e = refusal([&] { write_omui(deep); });
    CHECK(e.has("LIMIT_EXCEEDED"));
}

CASE(json_nesting_bound_is_exact) {
    const Value parsed = mua("json_parse", arr(arrays(MAX_JSON_DEPTH), "x"));
    CHECK(parsed.field("value") != nullptr, show(get(parsed, "diagnostics")));

    const Value over = mua("json_parse", arr(arrays(MAX_JSON_DEPTH + 1), "x"));
    CHECK(over.field("value") == nullptr);
    CHECK(has_diagnostic(over, "LIMIT_EXCEEDED"));
}

CASE(oversized_graph_is_refused_by_the_writer) {
    Doc pause = pause_menu();
    Value g = pause.graphs.front().second;
    const Value graph_nodes = get(g, "nodes");
    Array nodes = *graph_nodes.array();
    for (std::size_t i = nodes.size(); i <= static_cast<std::size_t>(MAX_GRAPH_NODES); ++i) {
        nodes.push_back(obj("id", "pad" + std::to_string(i), "kind", "ui:comment", "kindVersion", 1,
                            "x", 0, "y", 0, "inputs", obj(), "props", obj()));
    }
    Doc big = pause.with_graph(with_field(g, "nodes", nodes));
    const Refused e = refusal([&] { write_omui(big); });
    CHECK(e.has("LIMIT_EXCEEDED"), e.what());
}

// --- features: inferred on write, retro-gated ones implied on read ----------------------------------------------

CASE(writer_declares_every_feature_the_document_uses) {
    Doc layered = with_root_style(screen(), obj("-sb-layer", 2, "transform-origin-x", 4));
    CHECK(any(remarks(layered), [](const Remark& x) { return x.code == "UNDECLARED_FEATURE"; }));

    Doc read = read_omui(write_omui(layered)).doc;
    const Strings needs = texts(get(read.manifest, "requires"));
    CHECK(contains_all(needs, list("ui-layers", "ui-motion")), show(needs));
}

CASE(bezier_curves_need_the_motion_feature) {
    Doc pause = pause_menu();
    Value clip = pause.animations.front().second;
    Value t = item(get(clip, "tracks"), 0);
    const Value old_keys = get(t, "keys");
    Array keys;
    for (std::size_t i = 0; i < old_keys.array()->size(); ++i) {
        keys.push_back(with_field(item(old_keys, i), "bezier", arr(0.2, 0, 0.2, 1)));
    }
    Value curved_track = with_field(t, "keys", keys);
    Value curved_clip = with_field(clip, "tracks", arr(curved_track));
    Doc curved = pause.with_animation(Clip{text(get(clip, "id")), curved_clip});
    CHECK(contains(used_features(curved), "ui-motion"));

    Doc reopened = read_omui(write_omui(curved)).doc;
    CHECK(contains(texts(get(reopened.manifest, "requires")), "ui-motion"));
}

CASE(files_that_predate_a_retro_gated_feature_still_open) {
    Doc layered = with_root_style(screen(), obj("-sb-layer", 2));
    std::map<std::string, std::string> raw = unzip(write_omui(layered));
    raw["manifest.json"] = json_bytes(without_field(json(raw.at("manifest.json")), "requires"));

    Opened read = read_omui(zip(raw));
    CHECK(contains(texts(get(read.doc.manifest, "requires")), "ui-layers"));
    CHECK(any(read.remarks, [](const Remark& x) { return x.code == "UNDECLARED_FEATURE" && !x.is_error(); }));
}

CASE(an_undeclared_non_retro_feature_still_fails_the_read) {
    Doc scroll = with_root_style(screen(), obj("overflow", "scroll"));
    std::map<std::string, std::string> raw = unzip(write_omui(scroll));
    raw["manifest.json"] = json_bytes(without_field(json(raw.at("manifest.json")), "requires"));
    const Refused e = refusal([&] { read_omui(zip(raw)); });
    CHECK(e.has("UNDECLARED_FEATURE"));
}

// --- container --------------------------------------------------------------------------------------------------

CASE(central_directory_offsets_must_tile_the_archive) {
    const std::string good = write_omui(stone_button());
    const Opened opened = read_omui(good);
    CHECK_NOT_NULL(opened.doc.archive());

    std::string bad = good;
    const std::size_t eocd = bad.rfind(std::string("PK\x05\x06", 4));
    const std::size_t cd = le32(bad, eocd + 16);
    const std::size_t second = cd + 46 + le16(bad, cd + 28) + le16(bad, cd + 30) + le16(bad, cd + 32);
    put32(bad, second + 42, le32(bad, second + 42) + 1); // second record points one byte late
    const Refused e = refusal([&] { read_omui(bad); });
    CHECK(e.has("TRUNCATED_ARCHIVE"), e.what());
}

CASE(entry_timestamp_is_the_documented_fixed_time) {
    const std::string bytes = zip({{"manifest.json", "{}\n"}});
    // DOS time 00:00:02 = seconds/2 = 1; date 1980-01-01 = (0 << 9) | (1 << 5) | 1 = 0x21. No extra field.
    CHECK_EQ(1, le16(bytes, 10));
    CHECK_EQ(0x21, le16(bytes, 12));
    CHECK_EQ(0, le16(bytes, 28));
    CHECK_EQ(0x0800, le16(bytes, 6), "only the UTF-8 name flag (no data descriptor)");
    CHECK_EQ(0, le16(bytes, 8), "STORED");
}

// --- draft upgrade ----------------------------------------------------------------------------------------------

CASE(draft_upgrade_carries_a_non_string_script_field) {
    std::map<std::string, std::string> entries = unzip(resource("ui/omui/pause_draft_v0_1.omui"));
    const std::string original = entries.at("document.json");
    const std::string changed = replaced(original, R"("script": "scripts/pause.lua")", R"("script": 42)");
    CHECK(changed != original);
    entries["document.json"] = changed;
    entries.erase("scripts/pause.lua");

    const Value u = mua("omui_upgrade", arr(zip(entries)));
    const Doc up = Doc::from(get(u, "archive"));
    CHECK_EQ(42, get(up.content, "script"));
    CHECK_NULL(get(up.content, "codeBehind"));
}

CASE(writer_output_is_unchanged_by_the_reopen_check) {
    // The reopen check reads; it never alters bytes (goldens stay byte-identical).
    Doc pause = pause_menu();
    CHECK(write_omui(pause) == write_omui(read_omui(write_omui(pause)).doc));
    CHECK(!unzip(write_omui(pause)).empty());
}

// --- canonical edge cases and writer/reader symmetry ------------------------------------------------------------

CASE(nested_free_form_objects_encode_canonically) {
    Value inner = obj("z", 1, "b", 2);
    Doc button = with_root_props(stone_button(), obj("nested", inner));
    const std::string first = write_omui(button);
    CHECK(first == write_omui(read_omui(first).doc));

    const std::string document = unzip(first).at("document.json");
    CHECK(std::regex_search(document, std::regex(R"("b": 2,\s+"z": 1)")));
}

CASE(negative_zero_and_nan_cannot_split_equality_from_bytes) {
    CHECK(json_bytes(obj("x", 0.0)) == json_bytes(obj("x", -0.0)));

    Doc pause = pause_menu();
    Value clip = get(pause.animations, "open");
    Value t = item(get(clip, "tracks"), 0);
    const Key nan_key = key(std::numeric_limits<double>::quiet_NaN(), 0, "linear");
    Value nan_track = with_field(t, "keys", arr(nan_key.value));
    Value nan_clip = with_field(clip, "tracks", arr(nan_track));
    nan_clip = with_field(nan_clip, "events", arr());
    Doc nan_doc = pause.with_animation(Clip{text(get(clip, "id")), nan_clip});
    const Refused e = refusal([&] { write_omui(nan_doc); });
    CHECK(e.has("INVALID_VALUE"));
}

CASE(writer_refuses_what_the_reader_would_reject) {
    Doc button = stone_button();
    Doc bad_version = button.with_root_field("typeVersion", 0);
    CHECK(!refusal([&] { write_omui(bad_version); }).remarks.empty());

    Doc bad_host = Doc::from(with_field(button.archive(), "manifest.hostApis",
                                      arr(obj("id", "stonebreak:x", "version", 0))));
    CHECK(!refusal([&] { write_omui(bad_host); }).remarks.empty());

    Value sheet_value = get(button.styles, "stone_button");
    const Value sheet_rules = get(sheet_value, "rules");
    Array rules = *sheet_rules.array();
    rules.push_back(rule_of(".x", {tr("opacity", -1)}, obj()).value);
    Doc bad_style = button.with_style(Sheet{"stone_button", with_field(sheet_value, "rules", rules)});
    CHECK(!refusal([&] { write_omui(bad_style); }).remarks.empty());
}

CASE(subnormals_and_surrogates_follow_the_contract) {
    CHECK_EQ("5e-324", text(mua("number_text", arr(std::numeric_limits<double>::denorm_min()))));
    CHECK_EQ("2.2250738585072014e-308", text(mua("number_text", arr(std::numeric_limits<double>::min()))));
    CHECK_EQ("1.7976931348623157e+308", text(mua("number_text", arr(std::numeric_limits<double>::max()))));

    const Value parsed = mua("json_parse", arr(R"(["\ud800"])", "t"));
    const Value diagnostics = get(parsed, "diagnostics");
    CHECK_EQ("INVALID_TEXT", text(item(item(diagnostics, 0), 1)));
}

CASE(long_requires_chains_and_too_many_rows_are_bounded) {
    Doc pause = pause_menu();
    const Value dependency_rows = get(pause.dependencies, "dependencies");
    Array rows = *dependency_rows.array();
    const std::string sha = sha256("");
    const int chain_length = MAX_DEPENDENCIES - static_cast<int>(rows.size());
    for (int i = 0; i < chain_length; ++i) {
        const Strings needs = i + 1 < chain_length ? list("chain:n" + std::to_string(i + 1)) : list("chain:n0");
        rows.push_back(obj("id", "chain:n" + std::to_string(i), "kind", "image", "sha256", sha, "size", 0,
                           "mode", "shared", "requires", needs));
    }
    // A single cycle through ~4,000 rows: reported once, compactly, without recursion.
    Doc cyclic = pause;
    cyclic.dependencies = obj("dependencies", rows);
    const Refused e = refusal([&] { write_omui(cyclic); });
    CHECK_EQ(1, count_code(e.remarks, "DEPENDENCY_CYCLE"));
    CHECK(std::string(e.what()).size() < 2000u, "cycle message is bounded");

    rows.push_back(obj("id", "chain:extra", "kind", "image", "sha256", sha, "size", 0, "mode", "shared", "requires", list()));
    cyclic.dependencies = obj("dependencies", rows);
    const Refused too_many = refusal([&] { write_omui(cyclic); });
    CHECK(too_many.has("LIMIT_EXCEEDED"));
}

CASE(hidden_and_file_directory_overlapping_entries_are_rejected) {
    // Built with a plain ZipOutputStream: our own writer refuses these names outright.
    std::map<std::string, std::string> hidden = unzip(write_omui(stone_button()));
    hidden["assets/.icon.png"] = std::string(1, static_cast<char>(1));
    const Refused hidden_refusal = refusal([&] { read_omui(plain_zip(hidden)); });
    CHECK(hidden_refusal.has("UNSAFE_ENTRY_PATH"));
    CHECK_THROWS(std::invalid_argument, zip(hidden));

    std::map<std::string, std::string> overlap = unzip(write_omui(stone_button()));
    overlap["assets/a"] = std::string(1, static_cast<char>(1));
    overlap["assets/a/b"] = std::string(1, static_cast<char>(2));
    const Refused overlap_refusal = refusal([&] { read_omui(plain_zip(overlap)); });
    CHECK(overlap_refusal.has("DUPLICATE_ENTRY"));
}

CASE(draft_layout_and_style_may_not_disagree) {
    std::map<std::string, std::string> entries = unzip(resource("ui/omui/pause_draft_v0_1.omui"));
    const std::string original = entries.at("document.json");
    const std::string changed = replaced(original, R"("layout": {"width": 520,)",
                                         R"("style": {"width": 999}, "layout": {"width": 520,)");
    CHECK(changed != original);
    entries["document.json"] = changed;

    const Refused e = refusal([&] { mua("omui_upgrade", arr(zip(entries))); });
    CHECK(std::string(e.what()).contains("width"), e.what());
}
