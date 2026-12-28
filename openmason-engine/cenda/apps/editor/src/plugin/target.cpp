#include "plugin/target.hpp"

#include <algorithm>
#include <cstdlib>

namespace mason::editor {

namespace {
bool is_folder(const fs::path& p) {
    std::error_code ec;
    return !p.empty() && fs::is_directory(p, ec);
}
}  // namespace

std::optional<fs::path> ResourceRoot::tree_in(const fs::path& picked) const {
    if (picked.empty()) return std::nullopt;
    static const std::vector<std::string> itself{""};
    for (const std::string& inside : within.empty() ? itself : within) {
        const fs::path tree = normalized(inside.empty() ? picked : picked / from_utf8(inside));
        if (is_folder(tree) && (marker.empty() || is_folder(tree / from_utf8(marker)))) return tree;
    }
    return std::nullopt;
}

ResourceRoot::Place ResourceRoot::locate(const fs::path& working_folder) const {
    if (const char* named = environment.empty() ? nullptr : std::getenv(environment.c_str())) {
        if (const auto tree = tree_in(from_utf8(named))) return {Origin::environment, *tree};
    }
    if (!settings_key.empty() && setting) {
        if (const auto tree = tree_in(from_utf8(setting(settings_page, settings_key)))) return {Origin::setting, *tree};
    }
    for (fs::path folder = normalized(working_folder);; folder = folder.parent_path()) {
        for (const std::string& path : search) {
            const fs::path tree = folder / from_utf8(path);
            if (is_folder(tree) && (marker.empty() || is_folder(tree / from_utf8(marker)))) return {Origin::search, tree};
        }
        if (folder == folder.parent_path()) break;
    }
    return {packaged ? Origin::packaged : Origin::none, {}};
}

std::optional<std::string> ResourceRoot::read(std::string_view path, const fs::path& working_folder) const {
    const Place place = locate(working_folder);
    if (!place.tree.empty()) {
        if (auto content = open_folder(place.tree)->read(path)) return content;
    }
    return packaged ? packaged->read(path) : std::nullopt;
}

std::vector<std::string> ResourceRoot::list(std::string_view folder, const fs::path& working_folder) const {
    const Place place = locate(working_folder);
    if (!place.tree.empty()) return open_folder(place.tree)->list(folder);
    return packaged ? packaged->list(folder) : std::vector<std::string>{};
}

std::string GameTarget::folder(std::string_view type, std::string_view subtype) const {
    if (!subtype.empty()) {
        const auto it = folders.find(lower(type) + "." + lower(subtype));
        if (it != folders.end()) return it->second;
    }
    const auto it = folders.find(lower(type));
    return it == folders.end() ? std::string() : it->second;
}

std::vector<std::string> GameTarget::folders_of(std::string_view type) const {
    std::vector<std::string> out;
    const std::string base = lower(type);
    for (const auto& [key, folder] : folders) {
        if ((key == base || key.starts_with(base + ".")) && std::ranges::find(out, folder) == out.end()) out.push_back(folder);
    }
    return out;
}

std::string GameTargets::legacy_id() const {
    for (const GameTarget* t : std::as_const(registry_).all()) {
        if (t->legacy_default) return t->id;
    }
    return {};
}

void GameTargets::project_opened(std::string_view target) {
    project_open_ = true;
    project_target_ = target;
    if (on_change) on_change();
}

void GameTargets::project_closed() {
    project_open_ = false;
    project_target_.clear();
    if (on_change) on_change();
}

const GameTarget* GameTargets::active() const {
    if (project_open_) return registry_.find(project_target_);
    const auto all = std::as_const(registry_).all();
    return all.empty() ? nullptr : all.front();
}

}  // namespace mason::editor
