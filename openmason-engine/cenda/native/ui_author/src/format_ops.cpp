// Archives, their parts and the format's rules, as operations.
#include "json.hpp"
#include "omui.hpp"
#include "ops.hpp"
#include "sbui.hpp"
#include "sprites.hpp"
#include "style.hpp"
#include "validate.hpp"
#include "vocabulary.hpp"

#include <algorithm>

namespace mason::ui::author {

namespace {

// [entries, entry bytes, total bytes, JSON bytes, nodes, tree depth, graph nodes]; nil: the defaults.
Limits limits_from(const Value& v) {
    Limits l;
    const Array* a = v.array();
    if (a == nullptr || a->size() != 7) return l;
    const auto n = [&](std::size_t i) { return (*a)[i].number() == nullptr ? 0.0 : *(*a)[i].number(); };
    return {static_cast<int>(n(0)), static_cast<int64_t>(n(1)), static_cast<int64_t>(n(2)), static_cast<int64_t>(n(3)), static_cast<int>(n(4)), static_cast<int>(n(5)), static_cast<int>(n(6))};
}

Entries entries_from(const Value& v) {
    Entries out;
    if (const Object* o = v.object()) for (const auto& [name, bytes] : *o) if (bytes.string() != nullptr) out.put(name, Bytes(*bytes.string()));
    return out;
}

Value value_of_entries(const Entries& entries) {
    Object out;
    for (const auto& [name, bytes] : entries) out.emplace_back(name, bytes.text());
    return out;
}

// {rejectStale, compilerVersions: {kind: version}, limits}
SbuiOptions sbui_options(const Value& v) {
    SbuiOptions o;
    const Value* reject = v.field("rejectStale");
    o.reject_stale = reject == nullptr || reject->is_true();
    if (const Value* c = v.field("compilerVersions"); c != nullptr && c->object() != nullptr) {
        for (const auto& [kind, version] : *c->object()) if (const auto k = from_word<DerivedKind>(kind); k && version.string() != nullptr) o.compiler_versions.emplace(*k, *version.string());
    }
    if (const Value* l = v.field("limits")) o.limits = limits_from(*l);
    return o;
}

// {assetId, collected: {id: bytes}, collectAll, packs: {id: pack}, derived: [{name, kind, source, bytes, compiler, compilerVersion}]}
ExportOptions export_options(const Value& v) {
    RecordReader r(&v, {}, nullptr);
    ExportOptions o;
    o.asset_id = r.optional_text("assetId");
    o.collected = bytes_from(v.field("collected"));
    o.collect_all = r.flag("collectAll", false);
    for (const auto& [id, pack] : r.free_map("packs")) if (pack.string() != nullptr) o.packs.emplace(id, *pack.string());
    o.derived = r.list("derived", [](RecordReader& d) {
        return DerivedInput{d.text("name"), d.required_enum("kind", DerivedKind::kGraphLua), d.text("source"), Bytes(d.text("bytes")), d.text("compiler"), d.text("compilerVersion")};
    });
    return o;
}

Value value_of(const Imported& i) { return Object{{"document", value_of(i.document)}, {"collected", author::value_of(i.collected)}}; }

Value value_of(const ReadSbui& r) {
    Array stale;
    for (const DerivedEntry& e : r.stale) stale.push_back(author::value_of(e));
    return Object{{"archive", author::value_of(r.archive)}, {"staleDerived", std::move(stale)}, {"diagnostics", author::value_of(r.findings)}};
}

Value read_result(const ReadArchive& r) { return Object{{"archive", author::value_of(r.archive)}, {"diagnostics", author::value_of(r.findings)}}; }

SpriteSheet sheet_from(const Value& v) {
    RecordReader r(&v, {}, nullptr);
    return read_sprites(r);
}

}  // namespace

void add_format_ops(Ops& ops) {
    // --- JSON and containers ---
    ops["json_parse"] = [](const Args& a) -> Value {  // bytes, entry -> {value} | {}, diagnostics
        Findings d;
        const auto v = parse_json(a.text(0), a.text(1), d);
        Object out{{"diagnostics", value_of(d)}};
        if (v) out.emplace_back("value", *v);
        return out;
    };
    ops["json_write"] = [](const Args& a) -> Value { return write_json(a.at(0)); };
    ops["number_text"] = [](const Args& a) -> Value { return number_text(a.number(0)); };
    ops["zip_read"] = [](const Args& a) -> Value {  // bytes, limits, what -> {entry: bytes}
        Findings d;
        return value_of_entries(read_zip(a.text(0), limits_from(a.at(1)), d, a.text(2)));
    };
    ops["zip_write"] = [](const Args& a) -> Value { return write_zip(entries_from(a.at(0))); };
    ops["digest"] = [](const Args& a) -> Value { return digest(entries_from(a.at(0))); };
    ops["archive_kind"] = [](const Args& a) -> Value {  // {entry: bytes} -> "OMUI" or "SBUI"
        Findings d;
        const Value manifest = read_json_entry(entries_from(a.at(0)), kManifest, {}, d, "Not a UI archive");
        const Value* format = manifest.field("format");
        if (format != nullptr && format->string() != nullptr && *format->string() == "omui") return "OMUI";
        if (format != nullptr && format->string() != nullptr && *format->string() == "sbui") return "SBUI";
        d.error("NOT_AN_ARCHIVE", kManifest, "/format", "Expected format \"omui\" or \"sbui\"");
        throw FormatError("Not a UI archive", d);
    };
    ops["collisions"] = [](const Args& a) -> Value {  // names -> [[name, one that is the same where case does not count]]
        std::map<std::string, std::string> folded;
        Array out;
        if (const Array* names = a.at(0).array()) {
            for (const Value& n : *names) {
                const auto [it, added] = folded.try_emplace(collision_key(*n.string()), *n.string());
                if (!added) out.push_back(Array{it->second, n});
            }
        }
        return out;
    };
    ops["path_problem"] = [](const Args& a) -> Value { return optional_text(path_problem(a.text(0))); };

    // --- OMUI ---
    ops["omui_read"] = [](const Args& a) -> Value { return read_result(read_omui(a.text(0), limits_from(a.at(1)))); };          // bytes, limits
    ops["omui_read_entries"] = [](const Args& a) -> Value { return read_result(read_omui(entries_from(a.at(0)), limits_from(a.at(1)))); };
    ops["omui_entries"] = [](const Args& a) -> Value { return value_of_entries(omui_entries(archive_from(a.at(0)), limits_from(a.at(1)))); };
    ops["omui_write"] = [](const Args& a) -> Value { return write_omui(archive_from(a.at(0))); };
    ops["omui_upgrade"] = [](const Args& a) -> Value {
        const Upgraded u = upgrade_omui(a.text(0));
        return Object{{"archive", value_of(u.archive)}, {"from", u.from.text()}, {"stages", text_list(u.stages)}, {"diagnostics", value_of(u.findings)}};
    };
    ops["omui_validate"] = [](const Args& a) -> Value {
        Findings d;
        validate(archive_from(a.at(0)), d);
        return value_of(d);
    };
    ops["used_features"] = [](const Args& a) -> Value { return text_list(used_features(archive_from(a.at(0)))); };
    ops["check_features"] = [](const Args& a) -> Value {
        Findings d;
        std::vector<std::string> features;
        if (const Array* all = a.at(0).array()) for (const Value& f : *all) if (f.string() != nullptr) features.push_back(*f.string());
        check_features(features, d);
        return value_of(d);
    };
    ops["graph_json"] = [](const Args& a) -> Value {  // graph -> its file
        RecordReader r(&a.at(0), {}, nullptr);
        return write_json(write_graph(read_graph(r, {})));
    };

    // --- SBUI ---
    ops["sbui_read"] = [](const Args& a) -> Value { return value_of(read_sbui(a.text(0), sbui_options(a.at(1)))); };  // bytes, options
    ops["sbui_read_entries"] = [](const Args& a) -> Value { return value_of(read_sbui(entries_from(a.at(0)), sbui_options(a.at(1)))); };
    ops["sbui_entries"] = [](const Args& a) -> Value { return value_of_entries(sbui_entries(sbui_from(a.at(0)))); };
    ops["sbui_write"] = [](const Args& a) -> Value { return write_sbui(sbui_from(a.at(0))); };
    ops["sbui_export"] = [](const Args& a) -> Value {  // archive, options
        const Exported e = export_sbui(archive_from(a.at(0)), export_options(a.at(1)));
        return Object{{"archive", value_of(e.archive)}, {"diagnostics", value_of(e.findings)}};
    };
    ops["sbui_import"] = [](const Args& a) -> Value {  // archive, portable?
        const SbuiArchive sbui = sbui_from(a.at(0));
        return value_of(a.flag(1) ? import_portable(sbui) : import_editable(sbui));
    };

    // --- Single parts ---
    ops["part_read"] = [](const Args& a) -> Value {  // entry, value -> {value} | {}, diagnostics
        const std::string& entry = a.text(0);
        Findings d;
        RecordReader r(&a.at(1), entry, &d);
        Object out;
        const auto put = [&](const Value& v) { out.emplace_back("value", v); };
        if (const auto sheet = part_in(entry, "styles/", ".uss.json")) put(write_sheet(read_sheet(r, &*sheet), Form::kFull));
        else if (const auto graph = part_in(entry, "graphs/", ".graph.json")) put(write_graph(read_graph(r, {}, &*graph), Form::kFull));
        else if (const auto clip = part_in(entry, "animations/", ".anim.json")) put(write_clip(read_clip(r, &*clip), Form::kFull));
        else if (const auto machine = part_in(entry, "animations/", ".states.json")) put(write_state_machine(read_state_machine(r, &*machine), Form::kFull));
        else throw std::invalid_argument("'" + entry + "' is no part of a document");
        out.emplace_back("diagnostics", value_of(d));
        return out;
    };

    // --- Sheets a document shares ---
    ops["stylesheet_read"] = [](const Args& a) -> Value {  // JSON, entry -> {value} | {}, diagnostics
        Findings d;
        Object out;
        if (const auto v = parse_json(a.text(0), a.text(1), d)) {
            RecordReader r(&*v, a.text(1), &d);
            const Sheet sheet = read_sheet(r);
            if (!sheet.id.empty()) out.emplace_back("value", write_sheet(sheet, Form::kFull));
        }
        out.emplace_back("diagnostics", value_of(d));
        return out;
    };
    ops["sprites_read"] = [](const Args& a) -> Value {  // JSON, entry -> {value} | {}, diagnostics
        Findings d;
        const auto s = read_sprites(a.text(0), a.text(1), d);
        Object out{{"diagnostics", value_of(d)}};
        if (s) out.emplace_back("value", write_sprites(*s, Form::kFull));
        return out;
    };
    ops["sprites_encode"] = [](const Args& a) -> Value { return write_sprites(sheet_from(a.at(0))); };
    ops["sprites_write"] = [](const Args& a) -> Value { return write_json(write_sprites(sheet_from(a.at(0)))); };
    ops["sprites_check"] = [](const Args& a) -> Value {  // sheet, width, height, entry
        const SheetCheck c = check_sprites(sheet_from(a.at(0)), static_cast<int>(a.number(1)), static_cast<int>(a.number(2)), a.text(3));
        return Object{{"textureWidth", a.number(1)}, {"textureHeight", a.number(2)}, {"regionInvalid", text_list(c.regions)}, {"sliceInvalid", text_list(c.slices)}, {"diagnostics", value_of(c.findings)}};
    };

    ops["slice_problem"] = [](const Args& a) -> Value {  // sprite
        Array sprites;
        sprites.push_back(a.at(0));
        return optional_text(slice_problem(sheet_from(Object{{"sprites", std::move(sprites)}}).sprites.at(0)));
    };

    // --- Rules an editor asks about ---
    ops["vocabulary"] = [](const Args&) -> Value {  // {style: {property: {kind, keywords}}, propFeatures: {prop: feature}, widgets: {type: {version, feature}}}
        static constexpr const char* kKinds[] = {"LENGTH", "LENGTH_NO_AUTO", "NUMBER", "UNIT_INTERVAL", "COLOR", "ASSET", "KEYWORD", "NAME"};
        Object style, props, widgets;
        for (const std::string_view p : property_names()) {
            style.emplace_back(std::string(p), Object{{"kind", kKinds[static_cast<int>(*property_kind(p))]}, {"keywords", text_list(property_words(p))}});
        }
        for (const auto& [prop, feature] : prop_features()) props.emplace_back(std::string(prop), feature);
        for (const std::string_view w : built_in_widgets()) {
            widgets.emplace_back(std::string(w), Object{{"version", supported_widget_version(w)}, {"feature", optional_text(std::string(widget_feature(w)))}});
        }
        return Object{{"style", std::move(style)}, {"propFeatures", std::move(props)}, {"widgets", std::move(widgets)}};
    };
    ops["style_feature"] = [](const Args& a) -> Value { return optional_text(std::string(style_feature(a.text(0), a.at(1)))); };
    ops["is_identifier"] = [](const Args& a) -> Value { return is_identifier(a.text(0)); };
    ops["is_theme_name"] = [](const Args& a) -> Value { return is_theme_name(a.text(0)); };
    ops["style_problem"] = [](const Args& a) -> Value { return optional_text(style_problem(a.text(0), a.at(1))); };
    ops["selector_problem"] = [](const Args& a) -> Value {  // selector list, custom states
        States states;
        if (const Array* all = a.at(1).array()) for (const Value& s : *all) if (s.string() != nullptr) states.insert(*s.string());
        return optional_text(selector_problem(a.text(0), states));
    };
    ops["selectors"] = [](const Args& a) -> Value {  // selector list, custom states -> [{compounds: [{type, names, classes, states, child}], specificity}]
        States states;
        if (const Array* all = a.at(1).array()) for (const Value& s : *all) if (s.string() != nullptr) states.insert(*s.string());
        Array out;
        for (const Selector& s : parse_selectors(a.text(0), states)) {
            Array compounds;
            for (const Selector::Compound& c : s.compounds) {
                compounds.push_back(Object{{"type", optional_text(c.type)}, {"names", text_list(c.names)}, {"classes", text_list(c.classes)}, {"states", text_list(c.states)}, {"child", c.child}});
            }
            out.push_back(Object{{"compounds", std::move(compounds)}, {"specificity", s.specificity}});
        }
        return out;
    };
    ops["is_data_path"] = [](const Args& a) -> Value { return is_data_path(a.text(0)); };
    ops["widget_version"] = [](const Args& a) -> Value { return supported_widget_version(a.text(0)); };  // 0: not built in
    ops["widget_aliases"] = [](const Args& a) -> Value {  // {legacy: type}: replaces them
        std::map<std::string, std::string, std::less<>> aliases;
        if (const Object* o = a.at(0).object()) for (const auto& [legacy, type] : *o) if (type.string() != nullptr) aliases.emplace(legacy, *type.string());
        set_widget_aliases(std::move(aliases));
        return {};
    };
}

}  // namespace mason::ui::author
