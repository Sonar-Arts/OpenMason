#include "fx/fx_catalog.hpp"

#include "core/log.hpp"
#include "fx/fx_container.hpp"
#include "fx/fx_document.hpp"
#include "fx/presets.hpp"

#include <algorithm>

namespace mason::editor::fx {

namespace {

constexpr int kDeepest = 8;  // folders below the project
constexpr std::size_t kMostFiles = 512;

std::vector<FxCatalog::Param> params_of(const omfx::System& s) {
    std::vector<FxCatalog::Param> out;
    for (const omfx::Parameter& p : s.parameters) {
        const int components = p.type == omfx::ParameterType::scalar ? 1 : p.type == omfx::ParameterType::vector ? 3 : 4;
        out.push_back({p.name, components, p.value});
    }
    return out;
}

// By their paths below the project, sorted. Neither hidden folders nor links are gone into.
std::vector<std::string> fx_files(const fs::path& project) {
    std::vector<std::string> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(project, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end && out.size() < kMostFiles;
         it.increment(ec)) {
        std::error_code unreadable;
        const fs::file_status status = it->symlink_status(unreadable);
        if (fs::is_directory(status)) {
            if (to_utf8(it->path().filename()).starts_with('.') || it.depth() + 1 >= kDeepest) it.disable_recursion_pending();
        } else if (fs::is_regular_file(status) && lower(to_utf8(it->path().extension())) == FxDocument::kExtension) {
            out.push_back(with_slashes(it->path().lexically_relative(project)));
        }
    }
    std::ranges::sort(out);
    return out;
}

}  // namespace

std::string FxCatalog::kind_name(int components) {
    return components == 1 ? "scalar" : components == 3 ? "vector" : components == 4 ? "colour" : std::to_string(components) + " values";
}

const FxCatalog::Param* FxCatalog::Entry::param(std::string_view name) const {
    const auto it = std::ranges::find(params, name, &Param::name);
    return it == params.end() ? nullptr : &*it;
}

void FxCatalog::add(Entry e) {
    if (!exactly(e.id)) entries_.push_back(std::move(e));
}

void FxCatalog::add_project(const fs::path& folder) {
    for (const std::string& origin : fx_files(folder)) {
        try {
            const auto content = read_file(folder / from_utf8(origin));
            if (!content) throw std::runtime_error("cannot be read");
            const std::span bytes = std::as_bytes(std::span(*content));
            if (omfx::is_archive(bytes)) {
                const omfx::Document d = omfx::read(bytes, check_effect);
                add({d.system.name, Source::project, origin, params_of(d.system)});
            } else {  // a library of version 1: each of its effects
                for (const omfx::Effect& e : omfx::read_effects(*content, {}, check_effect)) add({e.name, Source::project, origin, {}});
            }
        } catch (const std::exception& e) {
            problems_.push_back(origin + ": " + e.what());
        }
    }
}

void FxCatalog::add_game(const Contributions& known, const GameTargets& targets) {
    const GameTarget* const game = targets.active();
    if (!game) return;
    const bool packed = targets.place(*game).tree.empty();
    for (const FxContainer* c : known.fx_containers.all()) {
        if (c->folder.empty() || (!c->target.empty() && c->target != game->id)) continue;
        const std::string folder = game->folder(c->folder);
        if (folder.empty()) continue;
        for (const std::string& path : targets.list(*game, folder)) {
            const fs::path file = from_utf8(path);
            if (with_slashes(file.parent_path()) != folder || lower(to_utf8(file.extension())) != c->extension) continue;
            const std::string origin = (packed ? "bundled " : "") + path;
            try {
                const auto content = targets.read(*game, path);
                if (!content) throw std::runtime_error("cannot be read");
                const ShippedFx fx = read_container(*c, std::as_bytes(std::span(*content)));
                add({fx.object_id, Source::plugin, game->name + ": " + origin, params_of(fx.document.system)});
            } catch (const std::exception& e) {
                log_warning("[{}] skipping unreadable FX {}: {}", game->id, origin, e.what());  // one must not hide the others
            }
        }
    }
}

void FxCatalog::add_presets() {
    const Presets& p = Presets::get();
    for (const omfx::Document& d : p.systems) add({d.system.name, Source::preset, "engine preset", params_of(d.system)});
    for (const omfx::Effect& e : p.effects) add({e.name, Source::preset, "engine preset", {}});
}

FxCatalog FxCatalog::of(std::vector<Entry> entries) {
    FxCatalog out;
    for (Entry& e : entries) out.add(std::move(e));
    out.add_presets();
    return out;
}

FxCatalog FxCatalog::scan(const fs::path& project, const Contributions& known, const GameTargets& targets) {
    FxCatalog out;
    std::error_code ec;
    if (!project.empty() && fs::is_directory(project, ec)) out.add_project(project);
    out.add_game(known, targets);
    out.add_presets();
    return out;
}

const FxCatalog::Entry* FxCatalog::exactly(std::string_view id) const {
    const auto it = std::ranges::find(entries_, id, &Entry::id);
    return it == entries_.end() ? nullptr : &*it;
}

const FxCatalog::Entry* FxCatalog::find(std::string_view fx) const {
    const std::string id = trimmed(fx);
    if (id.empty()) return nullptr;
    if (const Entry* e = exactly(id)) return e;
    const std::size_t colon = id.find(':');
    return colon == std::string::npos || colon + 1 == id.size() ? nullptr : exactly(std::string_view(id).substr(colon + 1));
}

}  // namespace mason::editor::fx
