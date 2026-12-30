#include "ui_host/imported_document.hpp"

#include "animation_model.hpp"
#include "data.hpp"
#include "entries.hpp"
#include "export_plan.hpp"
#include "graph.hpp"
#include "omui.hpp"
#include "ui_host/log.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <utility>

namespace mason::ui::host {

namespace {

// What a new document's manifest says, for one that a program put together.
constexpr std::string_view kLayoutSemantics = "flex-1";

author::Archive archive_of_parts(const Value& parts) {
    author::Archive a = author::archive_from(parts);
    const Value* manifest = parts.field("manifest");
    if (manifest == nullptr || manifest->field("uiApi") == nullptr) a.manifest.ui_api = 1;
    if (a.manifest.layout_semantics.empty()) a.manifest.layout_semantics = kLayoutSemantics;
    if (a.manifest.display_name.empty()) a.manifest.display_name = a.manifest.document_id;
    for (auto& [id, sheet] : a.styles) if (sheet.id.empty()) sheet.id = id;
    for (auto& [id, graph] : a.graphs) if (graph.id.empty()) graph.id = id;
    for (auto& [id, clip] : a.animations) if (clip.id.empty()) clip.id = id;
    for (auto& [id, machine] : a.state_machines) if (machine.id.empty()) machine.id = id;
    author::infer_features(a);
    return a;
}

bool is_export(const std::string& bytes) {
    Findings d;
    const Value manifest = author::read_json_entry(author::read_zip(bytes, {}, d, "Not a UI archive"), author::kManifest, {}, d, "Not a UI archive");
    const Value* format = manifest.field("format");
    return format != nullptr && format->string() != nullptr && *format->string() == "sbui";
}

}  // namespace

author::Sources ContentLayout::sources(ReadContent read) const {
    author::Sources out;
    out.push_back(author::mounted_source(std::nullopt, folder, {extensions_of(containers)}, std::move(read)));
    return out;
}

// --- Importing -----------------------------------------------------------------------------------------------------

ImportedDocument::ImportedDocument(author::SbuiArchive exported, ContentLayout layout)
    : exported_(std::make_shared<const author::SbuiArchive>(std::move(exported))), document_(exported_, &exported_->source), layout_(std::move(layout)) {}

ImportedDocument::ImportedDocument(author::Archive document, bool exported, ContentLayout layout, const ReadContent& read) : layout_(std::move(layout)) {
    if (!exported) {
        document_ = std::make_shared<const author::Archive>(std::move(document));
        return;
    }
    author::PlannedExport made = author::export_document(document, layout_.sources(read), {}, std::nullopt, texture_sizes(layout_.containers));
    findings_ = std::move(made.findings.list);
    exported_ = std::make_shared<const author::SbuiArchive>(std::move(made.sbui));
    document_ = ArchivePtr(exported_, &exported_->source);
}

ImportedPtr ImportedDocument::screen(const std::string& name, const std::string& path, const std::string& id, ContentLayout layout, const ReadContent& read) {
    const auto bytes = read(path);
    if (!bytes) throw MissingFile("no shipped UI document " + path);
    author::Archive document = author::read_omui(bytes->text()).archive;
    if (document.manifest.document_id != id) {
        Findings d;
        d.error("INCONSISTENT_MANIFEST", author::kManifest, "/documentId", path + " declares " + document.manifest.document_id + ", expected " + id);
        throw FormatError("Screen " + name + " has the wrong id", d);
    }
    return ImportedPtr(new ImportedDocument(std::move(document), true, std::move(layout), read));
}

ImportedPtr ImportedDocument::from_bytes(const std::string& bytes, bool exported, ContentLayout layout, const ReadContent& read) {
    if (!is_export(bytes)) return ImportedPtr(new ImportedDocument(author::read_omui(bytes).archive, exported, std::move(layout), read));
    author::SbuiArchive sbui = author::read_sbui(bytes, author::SbuiOptions()).archive;
    if (exported) return ImportedPtr(new ImportedDocument(std::move(sbui), std::move(layout)));
    return ImportedPtr(new ImportedDocument(std::move(sbui.source), false, std::move(layout), read));
}

ImportedPtr ImportedDocument::from_parts(const Value& parts, bool exported, ContentLayout layout, const ReadContent& read) {
    return ImportedPtr(new ImportedDocument(archive_of_parts(parts), exported, std::move(layout), read));
}

const author::Requirements& ImportedDocument::needs() const {
    return exported_ != nullptr ? static_cast<const author::Requirements&>(exported_->manifest) : document_->manifest;
}

void ImportedDocument::keep(const std::vector<TexturePtr>& textures) const {
    const std::lock_guard lock(lock_);
    kept_.insert(textures.begin(), textures.end());
}

// --- Running --------------------------------------------------------------------------------------------------------

RunningDocument::RunningDocument(ImportedPtr imported, ReadContent read) : imported_(std::move(imported)) {
    const ContentLayout& layout = imported_->layout();
    author::Sources sources = layout.sources(std::move(read));
    assets_ = imported_->exported() != nullptr ? std::make_unique<AssetsInUse>(imported_->exported(), std::move(sources), layout.containers)
                                               : std::make_unique<AssetsInUse>(imported_->document(), std::move(sources), layout.containers);
}

RunningDocument::~RunningDocument() { imported_->keep(assets_->textures()); }

ArchivePtr RunningDocument::by_id(const std::string& id) { return id == imported_->id() ? imported_->document() : assets_->component(id); }

// --- Whether a host can run it ------------------------------------------------------------------------------------

namespace {

// Follows the document into its components.
struct RootCheck {
    RunningDocument& document;
    const Offer& host;
    std::set<std::string, std::less<>> declared;
    Findings& findings;
    std::vector<std::string> stack = {};

    void walk(const author::Archive& a, const std::string& entry) {
        const std::string& id = a.manifest.document_id;
        if (std::ranges::find(stack, id) != stack.end()) return;  // recursion is reported when the tree is built
        stack.push_back(id);
        if (a.document.root != nullptr) node(*a.document.root, "/root", entry);
        stack.pop_back();
    }

    void node(const Node& n, const std::string& at, const std::string& entry) {
        if (!n.data_source.empty()) path(n.data_source, at + "/dataSource", entry);
        for (std::size_t i = 0; i < n.bindings.size(); i++) path(n.bindings[i].path, at + "/bindings/" + std::to_string(i) + "/path", entry);
        for (std::size_t i = 0; i < n.children.size(); i++) node(*n.children[i], at + "/children/" + std::to_string(i), entry);
        if (!n.instance) return;
        for (const auto& [slot, nodes] : n.instance->slots) {
            for (std::size_t i = 0; i < nodes.size(); i++) node(*nodes[i], at + "/instance/slots/" + slot + "/" + std::to_string(i), entry);
        }
        if (const ArchivePtr component = document.assets().component(n.instance->component)) {
            walk(*component, "component " + n.instance->component + " " + std::string(author::kDocument));
        }
    }

    void path(const std::string& raw, const std::string& at, const std::string& entry) {
        if (!author::is_data_path(raw)) return;  // reported by the format
        const DataPath p = DataPath::parse(raw);
        if (p.relative) return;
        const std::string* contract = host.contract_of(p.root());
        if (contract == nullptr) {
            findings.error("UNKNOWN_DATA_SOURCE", entry, at, "data root '" + p.root() + "' (" + raw + ") is not provided by this host");
        } else if (!declared.contains(*contract)) {
            findings.error("UNDECLARED_HOST_API", entry, at, "'" + p.root() + "' belongs to host contract " + *contract
                + ", which the manifest does not list in hostApis; the document may not observe it");
        }
    }
};

// Every row of the export found now, without the fallbacks of the runtime's own lookup.
std::vector<Finding> check_shipped(const RunningDocument& document, const author::Sources& sources) {
    const auto& exported = document.imported().exported();
    return exported == nullptr ? std::vector<Finding>() : author::Resolver(*exported, sources).resolve_all().findings.list;
}

bool any_error(const std::vector<Finding>& all) { return std::ranges::any_of(all, &Finding::is_error); }

void append(std::vector<Finding>& to, std::vector<Finding> more) { to.insert(to.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end())); }

}  // namespace

Findings check_activation(RunningDocument& document, const Offer& host) {
    const author::Requirements& needs = document.imported().needs();
    Findings out = author::check_host(needs, host.profile);
    RootCheck roots{document, host, {}, out};
    for (const author::HostRequirement& h : needs.host_apis) roots.declared.insert(h.id);
    roots.walk(*document.imported().document(), std::string(author::kDocument));
    return out;
}

std::optional<Refusal> refuse(RunningDocument& document, const Offer& host) {
    const ImportedDocument& imported = document.imported();
    const auto& exported = imported.exported();
    std::vector<Finding> found = check_activation(document, host).list;
    if (any_error(found)) return Refusal{exported != nullptr ? exported->manifest.asset_id : imported.id(), std::move(found)};

    found = author::check_host(imported.needs(), host.profile).list;
    append(found, check_shipped(document, document.assets().sources()));
    if (any_error(found)) return Refusal{imported.id(), std::move(found)};

    found = document.assets().check();
    std::erase_if(found, [](const Finding& f) { return !f.is_error(); });
    if (!found.empty()) return Refusal{imported.id(), std::move(found)};
    return std::nullopt;
}

std::vector<Finding> check_all(RunningDocument& document, const Offer& host) {
    std::vector<Finding> out = check_activation(document, host).list;
    append(out, check_shipped(document, document.assets().sources()));
    return out;
}

// --- As the runtime takes it ---------------------------------------------------------------------------------------

std::shared_ptr<const Document> runtime_document(const author::Archive& a) {
    auto d = std::make_shared<Document>();
    static_cast<Content&>(*d) = a.document;
    d->id = a.manifest.document_id;
    d->is_component = a.manifest.is_component;
    for (const auto& [id, sheet] : a.styles) d->styles.emplace(id, std::make_shared<const Sheet>(sheet));
    auto motion = std::make_shared<Animations>();
    for (const auto& [id, clip] : a.animations) motion->clips.emplace(id, std::make_shared<const Clip>(clip));
    for (const auto& [id, machine] : a.state_machines) motion->machines.emplace(id, std::make_shared<const StateMachine>(machine));
    d->animations = std::move(motion);
    for (const auto& [id, source] : a.scripts) d->scripts.emplace(id, source);
    for (const author::Dependency& row : a.dependencies.rows) if (row.kind == DependencyKind::kScript) d->script_dependencies.push_back(row.id);
    d->has_graphs = !a.graphs.empty();
    d->ui_api = a.manifest.ui_api;
    return d;
}

Value document_value(const author::Archive& a) {
    const auto parts = [](const auto& all, auto&& write) {
        Object out;
        for (const auto& [id, part] : all) out.emplace_back(id, write(part, Form::kFull));
        return out;
    };
    Object scripts;
    for (const auto& [id, source] : a.scripts) scripts.emplace_back(id, source);
    Array shared, graphs;
    for (const author::Dependency& d : a.dependencies.rows) if (d.kind == DependencyKind::kScript) shared.emplace_back(d.id);
    for (const auto& [id, graph] : a.graphs) graphs.emplace_back(id);
    return Object{{"id", a.manifest.document_id}, {"kind", a.manifest.is_component ? "component" : "screen"}, {"document", write_content(a.document, Form::kFull)},
                  {"styles", parts(a.styles, [](const Sheet& s, Form f) { return write_sheet(s, f); })},
                  {"animations", parts(a.animations, [](const Clip& c, Form f) { return write_clip(c, f); })},
                  {"stateMachines", parts(a.state_machines, [](const StateMachine& m, Form f) { return write_state_machine(m, f); })},
                  {"scripts", std::move(scripts)}, {"scriptDependencies", std::move(shared)}, {"graphs", std::move(graphs)}, {"uiApi", a.manifest.ui_api}};
}

namespace {

// The Lua that an export brought along for a graph, while it was made by this compiler of this graph and what it uses. Else none, and why.
std::optional<std::string> derived_code(const author::SbuiArchive& sbui, const author::Graph& graph, const author::GraphEnvironment& env, std::string& stale) {
    constexpr std::string_view kSource = "graph:";
    for (const author::DerivedEntry& row : sbui.manifest.derived) {
        const auto bytes = sbui.derived.find(row.entry);
        if (row.kind != DerivedKind::kGraphLua || bytes == sbui.derived.end() || !row.source.starts_with(kSource) || row.source.substr(kSource.size()) != graph.id) continue;
        const std::string& lua = bytes->second.text();
        const bool same_source = row.compiler == author::kGraphCompiler && row.compiler_version == author::kGraphCompilerVersion && row.source_sha256 == author::graph_source_sha256(graph);
        if (same_source && author::graph_inputs_sha256(graph, env) == author::recorded_inputs(lua)) return lua;
        stale = "derived Lua of graph " + graph.id + " was built by " + row.compiler + " " + row.compiler_version
            + (same_source ? " against other Lua signatures or signal contracts" : " for another source") + "; compiled it again";
    }
    return std::nullopt;
}

Value problem(const char* severity, std::string node, std::string message) {
    return Object{{"severity", severity}, {"node", std::move(node)}, {"message", std::move(message)}};
}

}  // namespace

Value graph_code(const author::Archive& document, const author::DocumentSource& source, const GraphCode& options) {
    const author::GraphEnvironment env = author::graph_environment(document, source);
    Array out;
    for (const auto& [id, graph] : document.graphs) {
        Array problems;
        std::string stale;
        std::optional<std::string> lua;
        if (options.derived != nullptr && !options.debug && options.derived->manifest.entry == document.manifest.document_id) lua = derived_code(*options.derived, graph, env, stale);
        if (!lua) {
            if (!stale.empty()) problems.push_back(problem("info", "", stale));
            author::CompiledGraph c = author::compile_graph(graph, env, options.debug);
            for (const author::GraphDiagnostic& d : c.diagnostics) {
                if (d.severity != Finding::Severity::kInfo) problems.push_back(problem(d.is_error() ? "error" : "warning", author::location(id, d), std::string(d.code) + ": " + d.message));
            }
            lua = std::move(c.lua);
        }
        Object made{{"id", id}, {"problems", std::move(problems)}};
        if (lua) made.emplace_back("lua", std::move(*lua));
        out.push_back(std::move(made));
    }
    return out;
}

}  // namespace mason::ui::host
