#include "plugin/assets.hpp"

#include <algorithm>
#include <set>
#include <tuple>

namespace mason::editor {

namespace {

Asset asset_of(const fs::path& below, const FileType& t) {
    Asset a;
    a.name = to_utf8(below.stem());
    a.folder = with_slashes(below.parent_path());
    a.type = t.id;
    a.type_name = t.name;
    a.type_order = t.order;
    return a;
}

}  // namespace

std::vector<Asset> assets_in(const fs::path& project_folder, const Contributions& known) {
    std::vector<Asset> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(project_folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
         it.increment(ec)) {
        std::error_code unreadable;
        const std::string name = to_utf8(it->path().filename());
        if (it->is_directory(unreadable)) {
            if (name.starts_with('.') || (it.depth() == 0 && name == "Backups")) it.disable_recursion_pending();
            continue;
        }
        const FileType* t = known.type_of(it->path());
        if (!t || !t->browse || name.starts_with('.') || !it->is_regular_file(unreadable)) continue;
        out.push_back(asset_of(it->path().lexically_relative(project_folder), *t));
        out.back().path = normalized(it->path());
    }
    return out;
}

std::vector<Asset> assets_of(const GameTarget& target, const GameTargets& targets, const Contributions& known,
                             const std::function<bool(std::string_view)>& opens) {
    std::vector<Asset> out;
    std::set<std::string> seen;  // one folder may lie in another
    const fs::path tree = targets.place(target).tree;
    for (const FileType* t : known.file_types.all()) {
        if (!opens(t->id)) continue;
        for (const std::string& folder : target.folders_of(t->id)) {
            for (const std::string& name : targets.list(target, folder)) {
                const fs::path p = from_utf8(name);
                if (known.type_of(p) != t || !seen.insert(name).second) continue;
                out.push_back(asset_of(p, *t));
                out.back().packed = tree.empty();
                out.back().path = tree.empty() ? p : tree / p;
            }
        }
    }
    return out;
}

std::vector<const Asset*> arranged(const std::vector<Asset>& assets, std::string_view search, AssetOrder order, bool descending) {
    const std::string wanted = lower(search);
    using Key = std::tuple<int, std::string, std::string>;
    std::vector<std::pair<Key, const Asset*>> found;
    for (const Asset& a : assets) {
        std::string name = lower(a.name);
        if (!name.contains(wanted)) continue;
        found.push_back({{order == AssetOrder::type ? a.type_order : 0, std::move(name), a.folder + "/" + a.type}, &a});
    }
    std::ranges::sort(found, {}, &std::pair<Key, const Asset*>::first);
    if (descending) std::ranges::reverse(found);
    std::vector<const Asset*> out;
    for (const auto& [key, a] : found) out.push_back(a);
    return out;
}

}  // namespace mason::editor
