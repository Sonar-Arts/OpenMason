#include "uidoc/deploy.hpp"

#include "omui.hpp"
#include "vocabulary.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

using Severity = ui::Finding::Severity;

class Activation {
public:
    Activation(const author::Requirements& needed, const author::DocumentSource& components, const author::Host& host, ui::Findings& findings)
        : components_(components), host_(host), findings_(findings) {
        for (const author::HostRequirement& h : needed.host_apis) declared_.insert(h.id);
    }

    void walk(const author::Archive& doc, const std::string& entry) {
        const std::string& id = doc.manifest.document_id;
        if (!open_.insert(id).second) return;  // the format's check reports one that contains itself
        node(*doc.document.root, "/root", entry);
        open_.erase(id);
    }

private:
    void node(const ui::Node& n, const std::string& at, const std::string& entry) {
        if (!n.data_source.empty()) path(n.data_source, at + "/dataSource", entry);
        for (std::size_t i = 0; i < n.bindings.size(); i++) path(n.bindings[i].path, at + "/bindings/" + std::to_string(i) + "/path", entry);
        for (std::size_t i = 0; i < n.children.size(); i++) node(*n.children[i], at + "/children/" + std::to_string(i), entry);
        if (!n.instance) return;
        for (const auto& [slot, list] : n.instance->slots) {
            for (std::size_t i = 0; i < list.size(); i++) node(*list[i], at + "/instance/slots/" + slot + "/" + std::to_string(i), entry);
        }
        const auto component = components_.find_component(n.instance->component);
        if (component) walk(*component, "component " + n.instance->component + " " + std::string(author::kDocument));
    }

    void path(const std::string& text, const std::string& at, const std::string& entry) {
        std::string root;
        try {
            const ui::DataPath p = ui::DataPath::parse(text);
            if (p.relative) return;
            root = p.root();
        } catch (const std::invalid_argument&) {  // the format's check reports it
            return;
        }
        const auto known = host_.roots.find(root);
        if (known == host_.roots.end()) {
            findings_.error("UNKNOWN_DATA_SOURCE", entry, at, "data root '" + root + "' (" + text + ") is not provided by this host");
        } else if (!declared_.contains(known->second.contract)) {
            findings_.error("UNDECLARED_HOST_API", entry, at,
                            "'" + root + "' belongs to host contract " + known->second.contract + ", which the manifest does not list in hostApis; the document may not observe it");
        }
    }

    const author::DocumentSource& components_;
    const author::Host& host_;
    ui::Findings& findings_;
    Names declared_, open_;
};

// Components through the table of the export, then those of the components read so far.
class Components {
public:
    Components(const author::SbuiArchive& sbui, const author::Sources& sources) : sources_(sources) { tables_.emplace_back(sbui, sources); }

    std::shared_ptr<const author::Archive> find(const std::string& id) {
        if (const auto known = read_.find(id); known != read_.end()) return known->second;
        std::shared_ptr<const author::Archive> found;
        for (const author::Resolver& table : tables_) {
            ui::Findings ignored;
            const auto asset = table.resolve(id, ignored);
            if (!asset) continue;
            try {
                found = std::make_shared<const author::Archive>(author::read_omui(asset->bytes.text()).archive);
            } catch (const ui::FormatError&) {  // it counts as missing
            }
            break;
        }
        read_.emplace(id, found);
        if (found) tables_.emplace_back(*found, sources_);
        return found;
    }

private:
    const author::Sources& sources_;
    std::vector<author::Resolver> tables_;
    std::map<std::string, std::shared_ptr<const author::Archive>> read_;
};

bool none_blocks(const std::vector<ui::Finding>& list) { return std::ranges::none_of(list, &ui::Finding::is_error); }

std::vector<ui::Finding> each_once(const std::vector<ui::Finding>& list) {
    std::vector<ui::Finding> out;
    for (const ui::Finding& f : list) {
        if (std::ranges::find(out, f) == out.end()) out.push_back(f);
    }
    return out;
}

std::string without_slashes(std::string folder) {
    std::ranges::replace(folder, '\\', '/');
    const std::size_t first = folder.find_first_not_of('/');
    return first == std::string::npos ? "" : folder.substr(first, folder.find_last_not_of('/') - first + 1);
}

bool same_file(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return fs::equivalent(a, b, ec) && !ec;
}

bool holds(const fs::path& file, const author::Bytes& bytes) { return read_file(file) == bytes.text(); }

Deploy::File planned(fs::path target, author::Bytes bytes) {
    std::error_code ec;
    const bool conflict = fs::is_regular_file(target, ec) && !holds(target, bytes);
    return {std::move(target), std::move(bytes), conflict};
}

}  // namespace

ui::Findings check_activation(const author::Archive& doc, const author::Requirements& needed, const author::DocumentSource& components, const author::Host& host) {
    ui::Findings out = author::check_host(needed, host);
    Activation(needed, components, host, out).walk(doc, std::string(author::kDocument));
    return out;
}

bool HostCheck::runnable() const { return none_blocks(host) && none_blocks(assets); }

std::vector<std::string> HostCheck::lines() const {
    std::vector<std::string> out;
    for (const auto* list : {&host, &assets}) {
        for (const ui::Finding& f : *list) {
            if (f.severity != Severity::kInfo) out.push_back((f.is_error() ? "error: " : "warning: ") + f.message);
        }
    }
    return out;
}

HostCheck check_export(const author::SbuiArchive& sbui, const author::Sources& pending, const Game& game) {
    ui::Findings findings;
    if (!game.host) {
        findings.error("MISSING_ENTRY", "", "", "The project has no game target with a UI host");
        return {findings.list, {}};
    }
    author::Sources sources = game.packaged;
    sources.insert(sources.end(), pending.begin(), pending.end());
    Components components(sbui, sources);
    findings = check_activation(sbui.source, sbui.manifest, {[&](const std::string& id) { return components.find(id); }}, *game.host);
    findings.add(author::check_host(sbui.manifest, *game.host));
    return {each_once(findings.list), author::Resolver(sbui, sources).resolve_all().findings.list};
}

std::string screen_id(const author::Archive& doc) {
    const std::string& id = doc.manifest.document_id;
    const std::size_t slash = id.rfind('/'), colon = id.find(':');
    // npos + 1 is 0
    return id.substr(std::max(slash + 1, colon + 1));
}

std::vector<Deploy::File> Deploy::conflicts() const {
    std::vector<File> out;
    std::ranges::copy_if(files, std::back_inserter(out), &File::conflict);
    return out;
}

Deploy plan_deploy(const author::Archive& doc, const fs::path& file, const author::Sources& sources, bool collect_all, const Game& game, const fs::path& resources) {
    if (game.content.empty()) throw std::runtime_error("The project has no game target that ships UI documents");
    const author::AssetNames names{extensions_of(game.textures)};
    const fs::path content = resources / from_utf8(without_slashes(game.content));
    author::ExportRequest request;
    request.collect_all = collect_all;
    const author::PlannedExport e = author::export_document(doc, sources, request, std::nullopt, texture_sizes(game.textures));

    Deploy out;
    out.screen = screen_id(doc);
    const fs::path screen = normalized(content / from_utf8(names.file(doc.manifest.document_id, ui::DependencyKind::kComponent, "")));
    if (!file.empty() && same_file(file, screen)) {
        out.notes.push_back("in place: the game reads this document's own file (save it to update the game)");
    } else {
        out.files.push_back(planned(screen, author::Bytes(author::write_omui(doc))));
    }
    const author::Resolver resolver(doc, sources);
    for (const author::PlanItem& item : e.plan.items) {
        if (item.action != ui::PlanAction::kShipsShared) continue;
        if (item.pack) {
            out.notes.push_back(item.id + " ships in resource pack " + *item.pack + " (not deployed here)");
            continue;
        }
        if (item.origin != ui::AssetOrigin::kProject) continue;  // the game has it
        ui::Findings ignored;
        const auto asset = resolver.resolve_one(item.id, ignored);
        if (!asset) {
            out.notes.push_back(item.id + " did not resolve and was not deployed");
            continue;
        }
        out.files.push_back(planned(normalized(content / from_utf8(names.file(item.id, item.kind, item.location.value_or("")))), asset->bytes));
    }
    out.check = check_export(e.sbui, sources, game);
    return out;
}

std::vector<fs::path> write_deploy(const Deploy& plan, bool overwrite) {
    if (!plan.check.runnable()) {
        std::string why;
        for (const std::string& line : plan.check.lines()) why += (why.empty() ? "" : "; ") + line;
        throw std::runtime_error("Not deployed: the game would refuse this screen: " + why);
    }
    if (const auto conflicts = plan.conflicts(); !overwrite && !conflicts.empty()) {
        std::vector<std::string> names;
        for (const Deploy::File& f : conflicts) names.push_back(to_utf8(f.target.filename()));
        throw std::runtime_error("Not deployed: these game files exist with different content: " + ui::bracketed(names) + " (confirm to replace them)");
    }
    std::vector<fs::path> written;
    for (const Deploy::File& f : plan.files) {
        if (holds(f.target, f.bytes)) continue;
        std::string error;
        if (!write_file(f.target, f.bytes.text(), &error)) throw std::runtime_error(error);
        written.push_back(f.target);
    }
    return written;
}

}  // namespace mason::editor::uidoc
