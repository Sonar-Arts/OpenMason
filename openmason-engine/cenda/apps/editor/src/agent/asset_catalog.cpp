#include "agent/asset_catalog.hpp"

#include "agent/args.hpp"
#include "asset/container.hpp"

#include <algorithm>
#include <cstdlib>

namespace mason::editor::agent {

namespace {

std::string without_namespace(const std::string& id) { return id.substr(id.contains(':') ? id.find(':') + 1 : 0); }
std::string file_name(const GameAsset& a) { return to_utf8(from_utf8(a.path).filename()); }

// How well it fits, 0 best; -1: not at all.
int rank_of(const GameAsset& a, const std::string& words) {
    if (words.empty()) return 0;
    const std::string id = lower(a.id), local = without_namespace(id), name = lower(a.name), file = lower(file_name(a));
    if (id == words || local == words) return 0;
    if (id.starts_with(words) || local.starts_with(words) || file.starts_with(words)) return 1;
    if (name.starts_with(words)) return 2;
    if (id.contains(words) || file.contains(words)) return 3;
    return name.contains(words) ? 4 : -1;
}

int distance(const std::string& id, const std::string& wanted) {
    const std::string c = lower(id);
    if (c.contains(wanted) || wanted.contains(c)) return std::abs(static_cast<int>(c.size()) - static_cast<int>(wanted.size()));
    return 100 - static_cast<int>(std::ranges::mismatch(c, wanted).in1 - c.begin());
}

template <typename Text>
std::string joined(const std::vector<const AssetContainer*>& containers, const char* between, const Text& text) {
    std::string out;
    for (const AssetContainer* c : containers) out += (out.empty() ? "" : between) + text(*c);
    return out;
}

// A file somebody named by its path. It has to be one of the game's.
GameAsset asset_at(const AssetScope& s, const std::string& name) {
    const auto extensions = [&](const char* between) { return joined(s.containers, between, [&](const AssetContainer& c) { return s.extension(c); }); };
    if (std::ranges::none_of(s.containers, [&](const AssetContainer* c) { return lower(name).ends_with(s.extension(*c)); })) {
        throw Refusal("path must point at a " + extensions(" or ") + " file, got: " + name);
    }
    std::error_code e;
    const fs::path file = fs::canonical(from_utf8(name), e);
    if (e) throw Refusal("path does not exist or is unreadable: " + name);
    const GameTarget* const game = s.desk.targets().active();
    const fs::path tree = game ? s.desk.targets().place(*game).tree : fs::path();
    if (tree.empty() || !is_inside(file, WriteSandbox::canonical(tree))) {
        throw Refusal("path_outside_game_resources: " + name + " is not inside the game target's resource tree — address assets by objectId instead");
    }
    const AssetCatalog all(s.desk, s.containers, true);
    for (const GameAsset& a : all.all()) {
        if (WriteSandbox::canonical(a.file) == file) return a;
    }
    throw Refusal("file exists but is not an indexed asset: " + name + " (is it a valid " + joined(s.containers, "/", [](const AssetContainer& c) { return c.name; }) +
                  " inside the game resources?)");
}

}  // namespace

AssetCatalog::AssetCatalog(AssetDesk& desk, const std::vector<const AssetContainer*>& containers, bool refresh) {
    asset::ObjectIndex& objects = desk.objects();
    if (refresh) objects.refresh();
    const GameTarget* const game = desk.targets().active();
    const fs::path tree = game ? desk.targets().place(*game).tree : fs::path();
    std::vector<std::pair<std::size_t, GameAsset>> found;
    for (const asset::ObjectIndex::Object& o : objects.all()) {
        const auto of = std::ranges::find(containers, o.file_type, [](const AssetContainer* c) { return std::string_view(c->id); });
        if (of == containers.end()) continue;
        found.emplace_back(of - containers.begin(), GameAsset{o.id, o.name, o.type, *of, o.path, tree.empty() ? fs::path() : tree / from_utf8(o.path), o.manifest});
    }
    std::ranges::stable_sort(found, {}, [](const auto& f) { return std::pair(lower(f.second.id), f.first); });
    for (auto& [container, a] : found) all_.push_back(std::move(a));
}

const GameAsset* AssetCatalog::find(std::string_view name) const {
    const std::string wanted = lower(name);
    const auto first = [&](const auto& fits) -> const GameAsset* {
        const auto at = std::ranges::find_if(all_, fits);
        return at == all_.end() ? nullptr : &*at;
    };
    if (const GameAsset* a = first([&](const GameAsset& g) { return g.id == name; })) return a;
    if (const GameAsset* a = first([&](const GameAsset& g) { return lower(g.id) == wanted; })) return a;
    if (const GameAsset* a = first([&](const GameAsset& g) { return lower(without_namespace(g.id)) == wanted; })) return a;
    return first([&](const GameAsset& g) {
        const std::string file = lower(file_name(g));
        return file == wanted || file.substr(0, file.rfind('.')) == wanted;
    });
}

std::vector<const GameAsset*> AssetCatalog::search(std::string_view words, const AssetContainer* only, std::string_view type) const {
    const std::string wanted = lower(asset::trimmed(words)), of_type = lower(asset::trimmed(type));
    std::vector<std::pair<int, const GameAsset*>> found;
    for (const GameAsset& a : all_) {
        if ((only && a.container != only) || (!of_type.empty() && a.type != of_type)) continue;
        if (const int rank = rank_of(a, wanted); rank >= 0) found.emplace_back(rank, &a);
    }
    std::ranges::stable_sort(found, {}, &std::pair<int, const GameAsset*>::first);
    std::vector<const GameAsset*> out;
    for (const auto& [rank, a] : found) out.push_back(a);
    return out;
}

std::vector<std::string> AssetCatalog::near(std::string_view name, std::size_t most) const {
    const std::string wanted = lower(name);
    std::vector<std::string> out;
    for (const GameAsset& a : all_) out.push_back(a.id);
    std::ranges::stable_sort(out, {}, [&](const std::string& id) { return distance(id, wanted); });
    if (out.size() > most) out.resize(most);
    return out;
}

GameAsset asset_named(const AssetScope& s, const std::string& name) {
    const AssetCatalog catalog(s.desk, s.containers);
    if (const GameAsset* const a = catalog.find(name)) return *a;
    const bool path = name.contains('/') || name.contains('\\') ||
                      std::ranges::any_of(s.containers, [&](const AssetContainer* c) { return lower(name).ends_with(s.extension(*c)); });
    if (path) return asset_at(s, name);
    throw unknown_entity("asset", name, catalog.near(name, 6), s.name_of("list"));
}

std::string bytes_of(const AssetScope& s, const GameAsset& a) {
    const GameTarget* const game = s.desk.targets().active();
    auto bytes = a.file.empty() ? (game ? s.desk.targets().read(*game, a.path) : std::nullopt) : read_file(a.file);
    if (!bytes) throw std::runtime_error("asset file unreadable: " + a.shown());
    return *std::move(bytes);
}

}  // namespace mason::editor::agent
