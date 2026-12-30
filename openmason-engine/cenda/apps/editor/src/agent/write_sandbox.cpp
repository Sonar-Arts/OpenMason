#include "agent/write_sandbox.hpp"

#include <algorithm>
#include <cctype>

namespace mason::editor::agent {

namespace {

std::string trimmed(std::string_view s) {
    const auto from = s.find_first_not_of(" \t\r\n"), to = s.find_last_not_of(" \t\r\n");
    return from == std::string_view::npos ? std::string() : std::string(s.substr(from, to - from + 1));
}

// "project:a/b" -> the root and "a/b".
std::optional<std::pair<WriteRoot, std::string>> with_root(std::string_view spelled) {
    const auto colon = spelled.find(':');
    if (colon == std::string_view::npos || colon == 0) return std::nullopt;
    const auto root = write_root(spelled.substr(0, colon));
    if (!root) return std::nullopt;
    std::string_view rest = spelled.substr(colon + 1);
    while (!rest.empty() && (rest.front() == '/' || rest.front() == '\\')) rest.remove_prefix(1);
    return std::pair(*root, std::string(rest));
}

bool below(const fs::path& p, const fs::path& folder) {
    auto [f, at] = std::ranges::mismatch(folder, p);
    return f == folder.end();
}

std::string described(const std::vector<std::pair<WriteRoot, fs::path>>& roots) {
    if (roots.empty()) return "no roots available";
    std::string out;
    for (const auto& [root, path] : roots) out += (out.empty() ? "" : ", ") + std::string(name_of(root)) + ": " + to_utf8(path);
    return out;
}

}  // namespace

std::string_view name_of(WriteRoot root) {
    switch (root) {
        case WriteRoot::target: return "target";
        case WriteRoot::exports: return "exports";
        case WriteRoot::project: break;
    }
    return "project";
}

std::optional<WriteRoot> write_root(std::string_view name) {
    const std::string n = lower(trimmed(name));
    if (n == "game" || n == "game_resources") return WriteRoot::target;
    for (const WriteRoot r : kWriteRoots) {
        if (name_of(r) == n) return r;
    }
    return std::nullopt;
}

const std::vector<WriteKind>& core_write_kinds() {
    using enum WriteRoot;
    static const std::vector<WriteKind> kinds{
        {"omo", ".omo", project, "", "model"},
        {"omsc", ".omsc", project, "Scenes", "scene"},
        {"png", ".png", exports, "", "texture"},
        {"omui", ".omui", project, "UI", "screen"},
        {"sbui", ".sbui", project, "Exports/UI", "screen"},
        {"omt", ".omt", project, "", "texture"},
        {"omanim", ".omanim", project, "", "animation"},
        {"omfx", ".omfx", project, "Particles", "particles"},
        {"omchar", ".omchar", project, "Characters", "character"},
        {"omanimgraph", ".omanimgraph", project, "AnimGraphs", "graph"},
    };
    return kinds;
}

const WriteKind& core_write_kind(std::string_view id) {
    const auto at = std::ranges::find(core_write_kinds(), id, &WriteKind::id);
    if (at == core_write_kinds().end()) throw std::logic_error("no kind of file " + std::string(id));
    return *at;
}

WriteTarget WriteSandbox::resolve(const WriteKind& kind, std::string_view raw) const {
    const std::string spelled = trimmed(raw);
    if (spelled.empty()) throw Refusal("path is empty");
    const fs::path given = from_utf8(spelled);
    if (given.is_absolute()) return check(kind, given);
    if (const auto rooted = with_root(spelled)) {
        if (rooted->second.empty()) throw Refusal("path after '" + std::string(name_of(rooted->first)) + ":' is empty — give a file name");
        return check(kind, need(rooted->first) / from_utf8(rooted->second));
    }
    const auto colon = spelled.find(':');
    if (colon != std::string::npos && colon > 0 && colon < spelled.size() - 1 && !std::isalpha(static_cast<unsigned char>(spelled[0]))) {
        throw Refusal("unknown root prefix in '" + spelled + "' — use project:, target: or exports:");
    }
    fs::path base = need(root_of(kind));
    if (!given.has_parent_path()) base /= from_utf8(folder_of(kind));
    return check(kind, base / given);
}

WriteTarget WriteSandbox::check(const WriteKind& kind, const fs::path& absolute) const {
    const fs::path file = canonical(absolute.parent_path() / from_utf8(with_extension(kind, to_utf8(absolute.filename()))));
    const auto roots = present();
    for (const auto& [root, path] : roots) {
        if (!below(file, canonical(path))) continue;
        std::error_code e;
        bool asks = false;
        if (root == WriteRoot::target) {
            const auto g = game();
            asks = !g || g->confirm;
        }
        return {kind, file, root, fs::exists(file, e), asks};
    }
    throw Refusal("path_outside_sandbox: " + to_utf8(absolute) + " is not inside any writable root (" + agent::described(roots) +
                  ") — use a project:/target:/exports: path, or pass prompt:true to let the user pick");
}

fs::path WriteSandbox::existing(std::string_view raw) const {
    const std::string spelled = trimmed(raw);
    if (spelled.empty()) throw Refusal("path is empty");
    fs::path file = from_utf8(spelled);
    if (!file.is_absolute()) {
        const auto rooted = with_root(spelled);
        file = rooted ? need(rooted->first) / from_utf8(rooted->second) : need(WriteRoot::project) / file;
    }
    file = canonical(file);
    std::error_code e;
    if (!fs::is_regular_file(file, e)) throw Refusal("no_such_file: " + std::string(raw));
    for (const auto& [root, path] : present()) {
        if (below(file, canonical(path))) return file;
    }
    throw Refusal("path_outside_sandbox: " + std::string(raw) + " is not inside any root (" + described() + ")");
}

std::optional<fs::path> WriteSandbox::path(WriteRoot root) const {
    fs::path p;
    switch (root) {
        case WriteRoot::project: p = places_.project ? places_.project() : fs::path(); break;
        case WriteRoot::exports: p = places_.exports ? places_.exports() : fs::path(); break;
        case WriteRoot::target:
            if (const auto g = game()) p = g->tree;
            break;
    }
    return p.empty() ? std::nullopt : std::optional(normalized(p));
}

std::vector<std::pair<WriteRoot, fs::path>> WriteSandbox::present() const {
    std::vector<std::pair<WriteRoot, fs::path>> out;
    for (const WriteRoot r : kWriteRoots) {
        if (const auto p = path(r)) out.emplace_back(r, *p);
    }
    return out;
}

std::string WriteSandbox::described() const { return agent::described(present()); }

WriteRoot WriteSandbox::root_of(const WriteKind& kind) const {
    return kind.root == WriteRoot::target && !path(WriteRoot::target) ? WriteRoot::project : kind.root;
}

std::string WriteSandbox::folder_of(const WriteKind& kind) const {
    if (kind.root != WriteRoot::target) return kind.folder;
    if (root_of(kind) != kind.root) return "";
    if (kind.folder.empty() || kind.folder.contains('/')) return kind.folder;
    const auto g = game();
    if (!g) return "";
    const auto at = std::ranges::find(g->folders, kind.folder, &std::pair<std::string, std::string>::first);
    return at == g->folders.end() ? "" : at->second;
}

fs::path WriteSandbox::need(WriteRoot root) const {
    if (auto p = path(root)) return *std::move(p);
    throw Refusal("root_unavailable: the " + std::string(name_of(root)) + " root does not exist in this session (" + described() + ")");
}

fs::path WriteSandbox::canonical(const fs::path& p) {
    std::error_code e;
    const fs::path whole = normalized(p);
    fs::path real = fs::weakly_canonical(whole, e);
    return e ? whole : real;
}

std::string with_extension(const WriteKind& kind, std::string_view given) {
    std::string name = trimmed(given);
    if (name.empty()) throw Refusal("file name is empty");
    if (lower(name).ends_with(kind.extension)) return name;
    const auto slash = name.find_last_of("/\\"), dot = name.rfind('.');
    if (dot != std::string::npos && dot > (slash == std::string::npos ? 0 : slash + 1)) {
        throw Refusal("wrong_extension: " + name + " must end in " + kind.extension + " for a " + kind.id + " write");
    }
    return name + kind.extension;
}

std::string plain_file_name(std::string_view given) {
    std::string name = trimmed(given);
    if (name.empty()) throw Refusal("file name is empty");
    const bool odd = std::ranges::any_of(name, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == ':' || c == '/' || c == '\\'; });
    if (odd || name.contains("..") || name.starts_with('.')) throw Refusal("file name must be a plain name (no folders): " + std::string(given));
    return name;
}

std::string clean_file_name(std::string_view given, std::string_view fallback) {
    std::string name = trimmed(given);
    std::ranges::replace_if(name, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == ':' || c == '/' || c == '\\'; }, '_');
    name.erase(0, std::min(name.find_first_not_of('.'), name.size()));
    return trimmed(name).empty() ? std::string(fallback) : name;
}

}  // namespace mason::editor::agent
