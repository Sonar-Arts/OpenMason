#include "export_plan.hpp"

#include "graph.hpp"
#include "json.hpp"
#include "omui.hpp"
#include "sprites.hpp"
#include "validate.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <memory>

namespace mason::ui::author {

namespace {

// Findings about the dependency table.
void report(Findings& d, Finding::Severity severity, std::string_view code, std::string message) {
    d.list.push_back({severity, std::string(code), std::string(kDependencies), {}, std::move(message)});
}
void error(Findings& d, std::string_view code, std::string message) { report(d, Finding::Severity::kError, code, std::move(message)); }
void warning(Findings& d, std::string_view code, std::string message) { report(d, Finding::Severity::kWarning, code, std::move(message)); }

std::string joined(const std::vector<std::string>& all) {
    std::string out;
    for (const std::string& s : all) out += (out.empty() ? "" : ", ") + s;
    return out;
}

// --- Components -------------------------------------------------------------------------------------------

// The components an export carries, the ones embedded in others too: at run time all of them take their shared assets
// from the document's one table, so it has to list everything they need.
class Components {
public:
    using Item = std::pair<std::string, std::shared_ptr<const Archive>>;

    Components(const Archive& doc, const Resolution& resolution, Findings& d) : doc_(doc), d_(d) {
        for (const Dependency& row : doc.dependencies.rows) {
            const Asset* asset = resolution.find(row.id);
            if (row.kind != DependencyKind::kComponent || asset == nullptr || asset->id != row.id) continue;
            const auto component = read(asset->bytes, row.id);
            if (!component) continue;
            put(row.id, component, true);
            walk(closure(doc, {row.id}), *component, row.id, 0);
        }
        check_component_cycles(doc, [&](const std::string& id) { return id == doc.manifest.document_id ? &doc : find(id); }, d);
    }

    const std::vector<Item>& all() const { return all_; }  // in the order they were met

private:
    static constexpr int kMaxDepth = 32;

    void walk(const Ids& required, const Archive& component, const std::string& path, int depth) {
        for (const Dependency& r : component.dependencies.rows) {
            if (!r.embedded()) {
                if (doc_.dependencies.find(r.id) == nullptr) {
                    error(d_, "UNRESOLVED_REFERENCE", "Component " + path + " needs shared '" + r.id + "', which the document's dependency table does not list");
                } else if (!required.contains(r.id)) {
                    warning(d_, "UNRESOLVED_REFERENCE", "Component " + path + " needs '" + r.id + "' but its row does not require it; embedding it would leave it behind");
                }
            } else if (r.kind == DependencyKind::kComponent && depth < kMaxDepth) {
                const auto bytes = component.assets.find(r.entry.value_or(""));
                const auto nested = bytes == component.assets.end() ? nullptr : read(bytes->second, r.id);
                if (!nested) continue;
                put(r.id, nested, false);
                walk(required, *nested, path + " > " + r.id, depth + 1);
            }
        }
    }

    std::shared_ptr<const Archive> read(const Bytes& bytes, const std::string& id) {
        try {
            return std::make_shared<const Archive>(read_omui(bytes.text()).archive);
        } catch (const FormatError& e) {
            error(d_, "INVALID_VALUE", "Component '" + id + "' cannot be read");
            d_.add(e.findings);
            return nullptr;
        }
    }

    void put(const std::string& id, std::shared_ptr<const Archive> component, bool replace) {
        const auto it = std::ranges::find(all_, id, &Item::first);
        if (it == all_.end()) all_.emplace_back(id, std::move(component));
        else if (replace) it->second = std::move(component);
    }

    const Archive* find(const std::string& id) const {
        const auto it = std::ranges::find(all_, id, &Item::first);
        return it == all_.end() ? nullptr : it->second.get();
    }

    const Archive& doc_;
    Findings& d_;
    std::vector<Item> all_;
};

// --- Sprites ----------------------------------------------------------------------------------------------

bool is_sheet(const Dependency* row) { return row != nullptr && row->kind == DependencyKind::kSprites; }

// Every sheet has to be readable, have one texture, and fit it as far as the document uses it. A component's reference
// goes to the document's table first, then to a sheet the component embeds itself, as at run time.
class Sprites {
public:
    Sprites(const Archive& doc, const Resolution& resolution, const SizeOf& container, Findings& d) : doc_(doc), resolution_(resolution), container_(container), d_(d) {}

    void check(const std::vector<Components::Item>& components) {
        SpriteRefs used = sprite_refs(doc_);
        std::vector<std::pair<const Archive*, SpriteRefs>> own;
        for (const auto& [id, c] : components) {
            SpriteRefs inside;
            for (const auto& [sheet, names] : sprite_refs(*c)) {
                if (is_sheet(doc_.dependencies.find(sheet))) {
                    used[sheet].insert(names.begin(), names.end());
                } else if (c->dependencies.find(sheet)->embedded()) {
                    inside.emplace(sheet, names);
                } else {
                    for (const std::string& name : names) {
                        error(d_, "UNRESOLVED_REFERENCE", "'" + sheet + "#" + name + "' (component " + c->manifest.document_id
                              + ") names a sprite sheet neither the document's nor the component's dependency table lists");
                    }
                }
            }
            if (!inside.empty()) own.emplace_back(c.get(), std::move(inside));
        }
        const FindRow row = [&](const std::string& id) { return doc_.dependencies.find(id); };
        const Find bytes = [&](const std::string& id) { return resolved(id); };
        for (const Dependency& r : doc_.dependencies.rows) {
            if (const Bytes* b = is_sheet(&r) ? resolved(r.id) : nullptr) sheet(r.id, *b, used[r.id], row, bytes);  // none: reported
        }
        for (const auto& [c, refs] : own) component(*c, refs);
    }

private:
    using Find = std::function<const Bytes*(const std::string& id)>;

    const Bytes* resolved(const std::string& id) const {
        const Asset* a = resolution_.find(id);
        return a == nullptr ? nullptr : &a->bytes;
    }

    // The sheets a component embeds for itself, with the textures it can reach.
    void component(const Archive& c, const SpriteRefs& used) {
        const FindRow row = [&](const std::string& id) {
            const Dependency* r = doc_.dependencies.find(id);
            return r != nullptr ? r : c.dependencies.find(id);
        };
        const Find bytes = [&](const std::string& id) -> const Bytes* {
            const Dependency* r = doc_.dependencies.find(id) != nullptr ? nullptr : c.dependencies.find(id);
            if (r == nullptr || !r->embedded() || !r->entry) return resolved(id);
            const auto it = c.assets.find(*r->entry);
            return it != c.assets.end() && it->second.sha256() == r->sha256 ? &it->second : nullptr;
        };
        for (const auto& [id, names] : used) {
            if (const Bytes* b = bytes(id)) sheet(id, *b, names, row, bytes);
            else error(d_, "MISSING_ENTRY", "Sprite sheet '" + id + "' embedded in component " + c.manifest.document_id + " is missing or does not match its recorded hash");
        }
    }

    void sheet(const std::string& id, const Bytes& bytes, const Ids& used, const FindRow& row, const Find& texture_bytes) {
        Findings read;
        const auto s = read_sprites(bytes.text(), id, read);
        if (!s || read.has_errors()) {
            error(d_, "INVALID_VALUE", "Sprite sheet '" + id + "' cannot be read");
            std::ranges::copy_if(read.list, std::back_inserter(d_.list), &Finding::is_error);
            return;
        }
        const SpriteBinding binding = sprite_binding(id, &s->texture, row);
        if (!binding.problem.empty()) report(d_, binding.texture.empty() ? Finding::Severity::kError : Finding::Severity::kWarning, "UNRESOLVED_REFERENCE", binding.problem);
        const Bytes* texture = binding.texture.empty() ? nullptr : texture_bytes(binding.texture);
        if (texture == nullptr) return;  // reported where the texture was looked for
        const auto size = texture_size(texture->text(), container_);
        if (!size) return error(d_, "INVALID_VALUE", "Texture '" + binding.texture + "' of sprite sheet '" + id + "' is not a readable texture");
        Ids needed;
        for (const std::string& name : used) {
            if (s->sprite(name) != nullptr) {
                needed.insert(name);
            } else if (const SheetSkin* skin = s->skin(name)) {
                for (const std::string& region : skin->regions()) needed.insert(region);
            } else {
                error(d_, "UNKNOWN_SPRITE", "'" + id + "#" + name + "': sprite sheet '" + id + "' has no sprite or skin '" + name + "'");
            }
        }
        for (Finding f : check_sprites(*s, size->width, size->height, id).findings.list) {
            const std::string* sprite = sprite_at(*s, f.pointer);
            if (f.is_error() && (sprite == nullptr || !needed.contains(*sprite))) {
                f.severity = Finding::Severity::kWarning;
                f.message += " (not referenced by this document)";
            }
            d_.list.push_back(std::move(f));
        }
    }

    // The sprite a finding at "/sprites/3/slice" is about.
    static const std::string* sprite_at(const SpriteSheet& s, std::string_view pointer) {
        constexpr std::string_view kSprites = "/sprites/";
        std::size_t i = s.sprites.size();
        if (pointer.starts_with(kSprites)) std::from_chars(pointer.data() + kSprites.size(), pointer.data() + pointer.size(), i);
        return i < s.sprites.size() ? &s.sprites[i].name : nullptr;
    }

    const Archive& doc_;
    const Resolution& resolution_;
    const SizeOf& container_;
    Findings& d_;
};

// --- Plan -------------------------------------------------------------------------------------------------

std::vector<std::string> shadowed(const Resolver& resolver, const std::string& id, Findings& d) {
    std::vector<std::string> out;
    const std::vector<Asset> all = resolver.candidates(id);
    for (const Asset& other : all) if (other.sha256 != all.front().sha256) out.push_back(other.text());
    if (!out.empty()) warning(d, "ASSET_SHADOWED", "'" + id + "' resolves to " + all.front().text() + ", shadowing different content at " + joined(out));
    return out;
}

PlanItem plan_item(const Dependency& row, const Asset* a, const Resolver& resolver, const ExportRequest& request, Findings& d) {
    PlanItem item;
    item.id = row.id;
    item.kind = row.kind;
    item.optional = row.optional;
    item.recorded_sha256 = row.sha256;
    item.size = row.size;
    item.license = row.license;
    if (a == nullptr) {
        item.action = row.optional ? PlanAction::kOmitted : PlanAction::kMissing;
        return item;
    }
    item.origin = a->origin;
    item.location = a->text();
    item.sha256 = a->sha256;
    item.size = static_cast<int64_t>(a->bytes.size());
    item.shadowed = shadowed(resolver, row.id, d);
    const std::string what = std::string(word(row.kind)) + " '" + row.id + "'";
    const bool redistributable = row.license || (row.kind != DependencyKind::kFont && row.kind != DependencyKind::kSound);
    if (a->id != row.id) {
        item.action = PlanAction::kFallback;
        item.fallback = a->id;
    } else if (row.embedded()) {
        item.action = PlanAction::kSourceEmbedded;
        if (!redistributable) error(d, "MISSING_FIELD", "Embedded " + what + " would be redistributed without licence provenance");
    } else if (request.collect_all && redistributable) {
        item.action = PlanAction::kCollected;
    } else {
        item.action = PlanAction::kShipsShared;
        if (const auto pack = request.packs.find(row.id); pack != request.packs.end()) item.pack = pack->second;
        if (redistributable) return item;
        const std::string cannot = "Cannot collect " + what + " without licence provenance";
        if (!request.collect_all) warning(d, "MISSING_FIELD", "Shared " + what + " has no licence provenance");
        else if (row.optional) warning(d, "MISSING_FIELD", cannot + "; it stays shared");
        else error(d, "MISSING_FIELD", cannot);
    }
    return item;
}

void check_collected(const Archive& doc, const ByteMap& collected, Findings& d) {
    std::vector<std::string> names;
    for (const auto& [id, bytes] : collected) {
        names.push_back(collected_entry(*doc.dependencies.find(id)));
        if (const std::string problem = path_problem(names.back()); !problem.empty()) d.error("UNSAFE_ENTRY_PATH", names.back(), "", "Cannot collect '" + id + "': " + problem);
    }
    check_paths(names, d);
}

}  // namespace

ExportPlan plan_export(const Archive& doc, const Sources& sources, const ExportRequest& request, const SizeOf& container) {
    ExportPlan plan;
    plan.document_id = doc.manifest.document_id;
    plan.collect_all = request.collect_all;
    Findings& d = plan.findings;
    try {
        omui_entries(doc);
    } catch (const FormatError& e) {
        d.add(e.findings);
    }
    const Resolver resolver(doc, sources);
    const Resolution resolution = resolver.resolve_all();
    d.add(resolution.findings);
    const Components components(doc, resolution, d);
    Sprites(doc, resolution, container, d).check(components.all());
    const Ids used = closure(doc, referenced(doc), true);
    for (const Dependency& row : doc.dependencies.rows) {
        if (!used.contains(row.id)) report(d, Finding::Severity::kInfo, "UNUSED_DEPENDENCY", "'" + row.id + "' is listed but nothing references it; it still ships");
    }
    for (const Dependency& row : doc.dependencies.rows) {
        const Asset* a = resolution.find(row.id);
        plan.items.push_back(plan_item(row, a, resolver, request, d));
        if (plan.items.back().action == PlanAction::kCollected) plan.collected.insert_or_assign(row.id, a->bytes);
    }
    check_collected(doc, plan.collected, d);
    std::vector<HostRequirement> apis = doc.manifest.host_apis, providers = doc.manifest.providers;
    for (const auto& [id, c] : components.all()) {
        apis.insert(apis.end(), c->manifest.host_apis.begin(), c->manifest.host_apis.end());
        providers.insert(providers.end(), c->manifest.providers.begin(), c->manifest.providers.end());
    }
    plan.host_apis = merged_hosts(apis);
    plan.providers = merged_hosts(providers);
    for (const auto& [id, pack] : request.packs) {
        if (doc.dependencies.find(id) == nullptr) error(d, "UNRESOLVED_REFERENCE", "Pack assignment for '" + id + "', which is not a dependency");
        else if (!plan.collected.contains(id)) plan.packs.emplace(id, pack);
    }
    return plan;
}

Findings check_sprite_use(const Archive& doc, const Resolution& resolution, const SizeOf& container) {
    Findings d;
    Sprites(doc, resolution, container, d).check({});
    return d;
}

// --- Report -----------------------------------------------------------------------------------------------

Value write_plan_item(const PlanItem& i, Form form) {
    RecordWriter w(form);
    w.put("id", i.id).put("kind", word(i.kind)).put("action", word(i.action)).put_unless("optional", i.optional, false).text("source", i.location);
    if (form == Form::kFull && i.origin) w.put("origin", word(*i.origin));
    return w.put("recordedSha256", i.recorded_sha256).text("sha256", i.sha256).put("size", static_cast<double>(i.size)).text("pack", i.pack)
        .text("license", i.license).text("fallback", i.fallback).texts("shadowed", i.shadowed).build();
}

std::string export_report(const ExportPlan& plan) {
    const auto host = [](const HostRequirement& h) { return write_host(h); };
    return write_json(RecordWriter().put("format", "omui-export-report").put("version", 1).put("document", plan.document_id)
        .put("mode", plan.collect_all ? "collect-all" : "shared").put("blocked", plan.findings.has_errors())
        .list("dependencies", plan.items, [](const PlanItem& i) { return write_plan_item(i); }).list("hostApis", plan.host_apis, host)
        .list("providers", plan.providers, host).list("diagnostics", plan.findings.list, [](const Finding& f) {
            static constexpr const char* kSeverities[] = {"error", "warning", "info"};
            return RecordWriter().put("severity", kSeverities[static_cast<int>(f.severity)]).put("code", f.code).text("entry", f.entry)
                .text("pointer", f.pointer).put("message", f.message).build();
        }).build());
}

// --- Export -----------------------------------------------------------------------------------------------

namespace {

// The components and scripts the graphs of a document may ask for.
DocumentSource graph_source(const Resolver& resolver) {
    const auto asset = [&resolver](const std::string& id) {
        Findings ignored;
        return resolver.resolve_one(id, ignored);
    };
    DocumentSource out;
    out.component = [asset](const std::string& id) -> std::shared_ptr<const Archive> {
        const auto a = asset(id);
        try {
            return a ? std::make_shared<const Archive>(read_omui(a->bytes.text()).archive) : nullptr;
        } catch (const FormatError&) {
            return nullptr;
        }
    };
    out.script = [asset](const std::string& id) {
        const auto a = asset(id);
        return a ? std::optional(a->bytes.text()) : std::nullopt;
    };
    return out;
}

}  // namespace

PlannedExport export_document(const Archive& doc, const Sources& sources, const ExportRequest& request, const std::optional<std::string>& asset_id,
                              const SizeOf& container, const std::vector<DerivedInput>* derived) {
    ExportOptions options;
    options.asset_id = asset_id;
    options.collect_all = request.collect_all;
    options.derived = derived != nullptr ? *derived : derived_graphs(doc, graph_source(Resolver(doc, sources)));
    PlannedExport out;
    out.plan = plan_export(doc, sources, request, container);
    out.plan.findings.throw_if_errors("Export blocked");
    options.collected = out.plan.collected;
    options.packs = out.plan.packs;
    Exported e = export_sbui(doc, options);
    out.sbui = std::move(e.archive);
    out.findings = out.plan.findings;
    out.findings.add(e.findings);
    return out;
}

void save_export(const PlannedExport& e, const std::filesystem::path& file) {
    std::filesystem::path report = file;
    if (file.extension() == ".sbui") report.replace_extension();
    report += ".report.json";
    write_file(report, export_report(e.plan));
    write_file(file, write_sbui(e.sbui));
}

}  // namespace mason::ui::author
