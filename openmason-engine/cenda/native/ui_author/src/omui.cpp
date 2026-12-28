#include "omui.hpp"

#include "json.hpp"
#include "validate.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <iterator>

namespace mason::ui::author {

namespace {

constexpr Version kSchema{1, 0}, kDraft{0, 1};

// A JSON entry, or none: missing (reported when it has to be there), too large or malformed.
std::optional<Value> json_entry(const Entries& entries, std::string_view name, bool required, const Limits& limits, Findings& d) {
    const Bytes* bytes = entries.find(name);
    if (bytes == nullptr) {
        if (required) d.error("MISSING_ENTRY", name, "", "Required entry is missing");
        return std::nullopt;
    }
    if (static_cast<int64_t>(bytes->size()) > limits.json_bytes) {
        d.error("LIMIT_EXCEEDED", name, "", "JSON entry exceeds " + std::to_string(limits.json_bytes) + " bytes");
        return std::nullopt;
    }
    return parse_json(bytes->text(), name, d);
}

void negotiate(const Version& v, Findings& d) {
    if (v.major > kSchema.major) {
        d.error("UNSUPPORTED_SCHEMA_VERSION", kManifest, "/schemaVersion", "Schema " + v.text() + " is newer than supported " + kSchema.text() + "; update Open Mason");
    } else if (v.major < kSchema.major) {
        d.error("NEEDS_UPGRADE", kManifest, "/schemaVersion", "Schema " + v.text() + " must be upgraded to " + kSchema.text() + " (OmuiUpgrader) before use");
    } else if (v.minor > kSchema.minor) {
        d.warning("NEWER_MINOR_VERSION", kManifest, "/schemaVersion", "Schema " + v.text() + " is newer than " + kSchema.text() + "; unknown optional data is preserved");
    }
}

std::optional<std::string> script(const std::string& name, const std::string& source, Findings& d) {
    if (source.starts_with("\x1BLua")) return d.error("BINARY_SCRIPT", name, "", "Precompiled Lua bytecode is not allowed; scripts are source only"), std::nullopt;
    if (!is_utf8(source)) return d.error("INVALID_TEXT", name, "", "Lua source is not valid UTF-8"), std::nullopt;
    return source;
}

// The entries this format owns, and what reads each kind of part. fn(folder, suffix, map, read).
template <typename A, typename Fn>
void each_part_kind(A& a, const Limits& limits, Fn&& fn) {
    fn("styles/", ".uss.json", a.styles, [](RecordReader& r, const std::string& id) { return read_sheet(r, &id); });
    fn("graphs/", ".graph.json", a.graphs, [&limits](RecordReader& r, const std::string& id) { return read_graph(r, limits, &id); });
    fn("animations/", ".anim.json", a.animations, [](RecordReader& r, const std::string& id) { return read_clip(r, &id); });
    fn("animations/", ".states.json", a.state_machines, [](RecordReader& r, const std::string& id) { return read_state_machine(r, &id); });
}

ReadArchive read_entries(const Entries& entries, const Limits& limits, Findings d) {
    const Value manifest = read_json_entry(entries, kManifest, limits, d, "Cannot read OMUI manifest");
    negotiate(manifest_version(manifest, "omui", d, "Cannot read OMUI manifest"), d);
    d.throw_if_errors("Unsupported OMUI schema");
    Archive a;
    RecordReader manifest_reader(&manifest, kManifest, &d);
    a.manifest = read_manifest(manifest_reader);
    check_features(a.manifest.features, d);
    d.throw_if_errors("Unsupported OMUI document");

    if (const auto v = json_entry(entries, kDocument, true, limits, d)) {
        RecordReader r(&*v, kDocument, &d);
        a.document = read_content(r, {limits.nodes, limits.tree_depth});
    }
    if (const auto v = json_entry(entries, kDependencies, false, limits, d)) {
        RecordReader r(&*v, kDependencies, &d);
        a.dependencies = read_dependencies(r);
    }
    for (const auto& [name, bytes] : entries) {
        if (name == kManifest || name == kDocument || name == kDependencies) continue;
        bool known = false;
        each_part_kind(a, limits, [&, &entry = name](std::string_view folder, std::string_view suffix, auto& into, auto&& read) {
            const auto id = known ? std::nullopt : part_in(entry, folder, suffix);
            if (!id) return;
            known = true;
            if (const auto v = json_entry(entries, entry, true, limits, d)) {
                RecordReader r(&*v, entry, &d);
                into.emplace(*id, read(r, *id));
            }
        });
        if (known) continue;
        if (const auto id = part_in(name, "scripts/", ".lua")) {
            if (auto source = script(name, bytes.text(), d)) a.scripts.emplace(*id, std::move(*source));
        } else {
            (name.starts_with(kAssets) ? a.assets : name.starts_with(kEditor) ? a.editor : a.extra).emplace(name, bytes);
        }
    }
    d.throw_if_errors("Malformed OMUI document");
    imply_retro_gated(a, d);
    validate(a, d);
    d.throw_if_errors("Invalid OMUI document");
    return {std::move(a), std::move(d)};
}

// --- Schema 0.1, the draft, to 1.0 ------------------------------------------------------------------------

class DraftUpgrade {
public:
    explicit DraftUpgrade(Findings& d) : d_(d) {}

    std::optional<Entries> apply(const Entries& entries) {
        const auto manifest = json_entry(entries, kManifest, true, {}, d_), document = json_entry(entries, kDocument, true, {}, d_);
        if (!manifest || !document || manifest->object() == nullptr || document->object() == nullptr) {
            if (!d_.has_errors()) d_.error("WRONG_TYPE", kDocument, "", "Draft manifest and document must be objects");
            return std::nullopt;
        }
        Entries out = entries;
        out.put(std::string(kManifest), Bytes(write_json(upgraded_manifest(*manifest))));
        const auto doc = upgraded_document(*document);
        if (!doc) return std::nullopt;
        out.put(std::string(kDocument), Bytes(write_json(*doc)));
        return out;
    }

private:
    static ValueMap fields(const Value& v) { return {v.object()->begin(), v.object()->end()}; }
    static Value sorted(const ValueMap& m) { return value_of(m); }

    static Value upgraded_manifest(const Value& manifest) {
        ValueMap f = fields(manifest);
        f["schemaVersion"] = kSchema.text();
        for (const auto& [from, to] : {std::pair{"id", "documentId"}, std::pair{"name", "displayName"}}) {
            if (auto node = f.extract(std::string(from))) f.insert_or_assign(to, std::move(node.mapped()));
        }
        f.try_emplace("uiApi", 1);
        f.try_emplace("layoutSemantics", "flex-1");
        return sorted(f);
    }

    std::optional<Value> upgraded_document(const Value& document) {
        ValueMap f = fields(document);
        // Only text is the draft's code-behind path; anything else is an unknown field like any other.
        if (const auto s = f.find("script"); s != f.end() && s->second.string() != nullptr) {
            const auto id = part_in(*s->second.string(), "scripts/", ".lua");
            if (!id) return fail("/script", "Draft script path must be scripts/<id>.lua");
            f.erase(s);
            f["codeBehind"] = *id;
        }
        if (const auto root = f.find("root"); root != f.end() && root->second.object() != nullptr) {
            const auto node = upgraded_node(root->second, "/root");
            if (!node) return std::nullopt;
            root->second = *node;
        }
        return sorted(f);
    }

    std::optional<Value> upgraded_node(const Value& node, const std::string& p) {
        ValueMap f = fields(node);
        const auto layout = f.extract("layout");
        if (layout && layout.mapped().object() != nullptr) {
            ValueMap style;
            if (!upgraded_layout(*layout.mapped().object(), style, p + "/layout")) return std::nullopt;
            if (const auto own = f.find("style"); own != f.end() && own->second.object() != nullptr) {
                for (const auto& [key, value] : *own->second.object()) {
                    if (!style.try_emplace(key, value).second) return fail(p + "/style/" + key, "Set by both the draft layout and style; refusing to pick one");
                }
            }
            f.insert_or_assign("style", canonical(value_of(style)));
        }
        if (const auto children = f.find("children"); children != f.end() && children->second.array() != nullptr) {
            Array upgraded;
            for (const Value& c : *children->second.array()) {
                const std::string cp = p + "/children/" + std::to_string(upgraded.size());
                if (c.object() == nullptr) return d_.error("WRONG_TYPE", kDocument, cp, "Expected an object"), std::nullopt;
                const auto child = upgraded_node(c, cp);
                if (!child) return std::nullopt;
                upgraded.push_back(*child);
            }
            children->second = std::move(upgraded);
        }
        return sorted(f);
    }

    bool upgraded_layout(const Object& layout, ValueMap& style, const std::string& pointer) {
        static constexpr std::string_view kSides[] = {"left", "top", "right", "bottom"};
        static const std::map<std::string_view, std::string_view> kKeys{
            {"direction", "flex-direction"}, {"justify", "justify-content"}, {"alignItems", "align-items"}, {"alignSelf", "align-self"},
            {"alignContent", "align-content"}, {"grow", "flex-grow"}, {"shrink", "flex-shrink"}, {"basis", "flex-basis"}, {"width", "width"},
            {"height", "height"}, {"minWidth", "min-width"}, {"minHeight", "min-height"}, {"maxWidth", "max-width"}, {"maxHeight", "max-height"},
            {"aspectRatio", "aspect-ratio"}, {"position", "position"}, {"display", "display"}};
        static const std::map<std::string_view, std::string_view> kWords{
            {"start", "flex-start"}, {"end", "flex-end"}, {"center", "center"}, {"stretch", "stretch"}, {"auto", "auto"},
            {"between", "space-between"}, {"around", "space-around"}, {"evenly", "space-evenly"}};
        const auto set = [&](std::string_view key, const Value& v) { style.insert_or_assign(std::string(key), v); };
        for (const auto& [key, v] : layout) {
            const std::string p = pointer + "/" + key;
            if (key == "wrap") {
                if (v.boolean() == nullptr) return fail(p, "wrap must be a boolean"), false;
                set("flex-wrap", *v.boolean() ? "wrap" : "nowrap");
            } else if (key == "gap") {
                set("row-gap", v), set("column-gap", v);
            } else if (key == "margin" || key == "padding" || key == "border") {
                const Array* sides = v.array();
                if (sides == nullptr || sides->size() != 4) return fail(p, key + " must be [left, top, right, bottom]"), false;
                for (std::size_t i = 0; i < 4; i++) if (!(*sides)[i].is_null()) set(key + "-" + std::string(kSides[i]) + (key == "border" ? "-width" : ""), (*sides)[i]);
            } else if (key == "insets") {
                if (v.object() == nullptr) return fail(p, "insets must be an object"), false;
                for (const auto& [side, inset] : *v.object()) {
                    if (std::ranges::find(kSides, side) == std::end(kSides)) return fail(p + "/" + side, "Unknown inset side"), false;
                    set(side, inset);
                }
            } else {
                const auto target = kKeys.find(key);
                if (target == kKeys.end()) return fail(p, "Unknown draft layout key '" + key + "'"), false;
                if (!key.starts_with("align") && key != "justify") {
                    set(target->second, v);
                    continue;
                }
                const auto w = v.string() == nullptr ? kWords.end() : kWords.find(*v.string());
                if (w == kWords.end()) return fail(p, "Unknown draft alignment " + write_json(v)), false;
                set(target->second, w->second);
            }
        }
        return true;
    }

    std::nullopt_t fail(const std::string& pointer, std::string message) {
        while (message.ends_with('\n')) message.pop_back();
        d_.error("INVALID_VALUE", kDocument, pointer, std::move(message));
        return std::nullopt;
    }

    Findings& d_;
};

// What the reader's bounds have to say about entries about to be written.
void check_limits(const Entries& entries, const Limits& limits, Findings& d) {
    const auto over = [&](const std::string& name, const std::string& message) { d.error("LIMIT_EXCEEDED", name, "", message); };
    if (static_cast<int64_t>(entries.size()) > limits.entries) over("", std::to_string(entries.size()) + " entries (limit " + std::to_string(limits.entries) + ")");
    for (const auto& [name, bytes] : entries) {
        const auto size = static_cast<int64_t>(bytes.size());
        if (size > limits.entry_bytes) over(name, "Entry is " + std::to_string(size) + " bytes (limit " + std::to_string(limits.entry_bytes) + ")");
        const auto graph = part_in(name, "graphs/", ".graph.json");
        const bool json = name == kManifest || name == kDocument || name == kDependencies || graph || part_in(name, "styles/", ".uss.json")
                       || part_in(name, "animations/", ".anim.json") || part_in(name, "animations/", ".states.json");
        if (!json) continue;
        if (size > limits.json_bytes) {
            over(name, "JSON entry is " + std::to_string(size) + " bytes (limit " + std::to_string(limits.json_bytes) + ")");
            continue;
        }
        Findings read;
        if (const auto v = parse_json(bytes.text(), name, read)) {
            RecordReader r(&*v, name, &read);
            if (name == kDocument) read_content(r, {limits.nodes, limits.tree_depth});
            else if (graph) read_graph(r, limits, &*graph);
        }
        // Only the bounds matter: the validator has reported the rest.
        std::ranges::copy_if(read.list, std::back_inserter(d.list), [](const Finding& f) { return f.is_error() && f.code == "LIMIT_EXCEEDED"; });
    }
    if (entries.total_size() > limits.total_bytes) over("", "Entries total " + std::to_string(entries.total_size()) + " bytes (limit " + std::to_string(limits.total_bytes) + ")");
}

}  // namespace

Value read_json_entry(const Entries& entries, std::string_view name, const Limits& limits, Findings& d, std::string_view what) {
    const auto v = json_entry(entries, name, true, limits, d);
    d.throw_if_errors(what);
    return v.value_or(Value());
}

Version manifest_version(const Value& manifest, std::string_view format, Findings& d, std::string_view what) {
    std::optional<Version> v;
    if (manifest.object() == nullptr) {
        d.error("WRONG_TYPE", kManifest, "", "Manifest must be an object");
    } else if (const Value* f = manifest.field("format"); f == nullptr || f->string() == nullptr || *f->string() != format) {
        d.error("NOT_AN_ARCHIVE", kManifest, "/format", "Not an ." + std::string(format) + " manifest");
    } else {
        const Value* s = manifest.field("schemaVersion");
        if (s != nullptr && s->string() != nullptr) v = parse_version(*s->string());
        if (!v) d.error("INVALID_VALUE", kManifest, "/schemaVersion", "Expected \"MAJOR.MINOR\"");
    }
    d.throw_if_errors(what);
    return v.value_or(Version());
}

ReadArchive read_omui(std::string_view bytes, const Limits& limits) {
    Findings d;
    const Entries entries = read_zip(bytes, limits, d, "Cannot open OMUI archive");
    return read_entries(entries, limits, std::move(d));
}

ReadArchive read_omui(const Entries& entries, const Limits& limits) { return read_entries(entries, limits, {}); }

Upgraded upgrade_omui(std::string_view bytes) {
    Findings d;
    Entries entries = read_zip(bytes, {}, d, "Cannot open OMUI archive");
    const Value manifest = read_json_entry(entries, kManifest, {}, d, "Cannot read OMUI manifest");
    Upgraded out;
    out.from = manifest_version(manifest, "omui", d, "Cannot read OMUI manifest");
    Version version = out.from;
    while (version.major < kSchema.major) {
        if (version != kDraft) {
            d.error("UNSUPPORTED_SCHEMA_VERSION", kManifest, "/schemaVersion", "No upgrade path from schema " + version.text());
            d.throw_if_errors("Cannot upgrade OMUI document");
        }
        const std::string stage = kDraft.text() + "->" + kSchema.text();
        if (auto next = DraftUpgrade(d).apply(entries)) entries = std::move(*next);
        d.throw_if_errors("Upgrade " + stage + " failed");
        out.stages.push_back(stage);
        version = kSchema;
    }
    ReadArchive read = read_omui(entries);
    out.archive = std::move(read.archive);
    out.findings = std::move(d);
    out.findings.add(read.findings);
    return out;
}

Entries omui_entries(const Archive& source, const Limits& limits) {
    Archive a = source;
    infer_features(a);
    Findings d;
    validate(a, d);
    d.throw_if_errors("Refusing to write an invalid OMUI document");
    Entries out;
    const auto json = [&](std::string name, const Value& v) { out.put(std::move(name), Bytes(write_json(v))); };
    const auto parts = [&](const auto& map, auto&& entry, auto&& write) { for (const auto& [id, part] : map) json(entry(id), write(part, Form::kCanonical)); };
    json(std::string(kManifest), write_manifest(a.manifest));
    json(std::string(kDocument), write_content(a.document));
    if (!a.dependencies.rows.empty() || !a.dependencies.unknown.empty()) json(std::string(kDependencies), write_dependencies(a.dependencies));
    parts(a.styles, style_entry, write_sheet);
    parts(a.graphs, graph_entry, write_graph);
    parts(a.animations, animation_entry, write_clip);
    parts(a.state_machines, state_machine_entry, write_state_machine);
    for (const auto& [id, text] : a.scripts) out.put(script_entry(id), Bytes(text));
    for (const ByteMap* m : {&a.assets, &a.editor}) for (const auto& [name, bytes] : *m) out.put(name, bytes);
    for (const auto& [name, bytes] : a.extra) out.put_absent(name, bytes);
    check_limits(out, limits, d);
    d.throw_if_errors("Refusing to write an OMUI document the reader could not reopen");
    return out;
}

std::string checked_size(std::string bytes, std::string_view what) {
    const Limits limits;
    if (static_cast<int64_t>(bytes.size()) > limits.total_bytes) {
        Findings d;
        d.error("LIMIT_EXCEEDED", "", "", "Archive would be " + std::to_string(bytes.size()) + " bytes (limit " + std::to_string(limits.total_bytes) + ")");
        d.throw_if_errors("Refusing to write an " + std::string(what) + " archive the reader could not reopen");
    }
    return bytes;
}

std::string write_omui(const Archive& a) { return checked_size(write_zip(omui_entries(a)), "OMUI"); }

}  // namespace mason::ui::author
