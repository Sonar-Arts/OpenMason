#include "uidoc/project.hpp"

#include "core/log.hpp"
#include "omui.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

constexpr int kDepth = 8, kMaxNesting = 32;

void collect(const fs::path& folder, std::vector<fs::path>& out, int depth) {
    std::error_code ec;
    if (depth < 0 || !fs::is_directory(folder, ec)) return;
    std::vector<fs::path> all;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) all.push_back(it->path());
    if (ec) log_warning("Cannot list {}: {}", to_utf8(folder), ec.message());
    std::ranges::sort(all);
    for (const fs::path& p : all) {
        if (!fs::is_directory(p, ec)) out.push_back(p);
        else if (!to_utf8(p.filename()).starts_with('.')) collect(p, out, depth - 1);
    }
}

}  // namespace

std::string ProjectContext::Entry::label() const {
    return display_name.find_first_not_of(" \t\r\n") != std::string::npos ? display_name : to_utf8(path.filename());
}

fs::path ProjectContext::root() const {
    const fs::path r = root_ ? root_() : fs::path{};
    std::error_code ec;
    return !r.empty() && fs::is_directory(r, ec) ? r : fs::path{};
}

const Game& ProjectContext::game() const {
    static const Game kNone;
    const Game* g = game_ ? game_() : nullptr;
    return g != nullptr ? *g : kNone;
}

std::optional<author::ProjectFolder> ProjectContext::folder() const {
    const fs::path r = root();
    return r.empty() ? std::nullopt : std::optional(author::ProjectFolder(r));
}

std::optional<author::Project> ProjectContext::project() const {
    auto f = folder();
    if (!f) return std::nullopt;
    return author::Project{std::move(*f), std::string(kUiFolder) + "/", {extensions_of(game().textures)}};
}

author::Sources ProjectContext::sources() const {
    author::Sources out;
    if (auto p = project()) {
        const auto shared = std::make_shared<const author::Project>(std::move(*p));
        author::AssetSource s = shared->source();
        s.find = [shared](const std::string& id, ui::DependencyKind kind, const std::string& hint) { return shared->find(id, kind, hint); };
        out.push_back(std::move(s));
    }
    const author::Sources& packaged = game().packaged;
    out.insert(out.end(), packaged.begin(), packaged.end());
    return out;
}

fs::path ProjectContext::ui_folder() const {
    const fs::path r = root();
    return r.empty() ? r : r / kUiFolder;
}

fs::path ProjectContext::convention_path(const std::string& document_id) const {
    const auto p = project();
    return p ? root() / from_utf8(p->convention_path(document_id, ui::DependencyKind::kComponent, "")) : fs::path{};
}

std::string ProjectContext::relative(const fs::path& file) const {
    const fs::path r = root();
    if (r.empty() || file.empty() || !is_inside(file, r)) return {};
    return with_slashes(normalized(file).lexically_relative(normalized(r)));
}

// --- Its files ---------------------------------------------------------------------------------------------

const std::vector<ProjectContext::Entry>& ProjectContext::entries(bool force) {
    const fs::path r = root();
    const auto now = std::chrono::steady_clock::now();
    if (!force && !r.empty() && r == scanned_ && now - scanned_at_ < std::chrono::seconds(3)) return entries_;
    scanned_ = r;
    scanned_at_ = now;
    entries_ = r.empty() ? std::vector<Entry>{} : scan(r);
    return entries_;
}

std::vector<ProjectContext::Entry> ProjectContext::components() {
    std::vector<Entry> out;
    std::ranges::copy_if(entries(), std::back_inserter(out), [](const Entry& e) { return e.kind == Entry::Kind::component; });
    return out;
}

std::vector<ProjectContext::Entry> ProjectContext::scan(const fs::path& root) {
    std::vector<fs::path> files, beside;
    collect(root / kUiFolder, files, kDepth);
    // Directly in the project, too: documents and exports.
    collect(root, beside, 0);
    std::ranges::copy_if(beside, std::back_inserter(files), [](const fs::path& p) {
        const std::string name = lower(to_utf8(p.filename()));
        return name.ends_with(".omui") || name.ends_with(".sbui");
    });

    const author::AssetNames names{extensions_of(game().textures)};
    std::vector<Entry> out;
    for (const fs::path& f : files) {
        const std::string name = lower(to_utf8(f.filename()));
        Entry e{f, relative(f)};
        if (name.ends_with(".omui")) {
            if (const ArchivePtr a = read_cached(f)) {
                e.kind = a->manifest.is_component ? Entry::Kind::component : Entry::Kind::screen;
                e.document_id = a->manifest.document_id;
                e.display_name = a->manifest.display_name;
            }
        } else if (name.ends_with(".sbui")) {
            e.kind = Entry::Kind::exported;
        } else if (name.ends_with(".uss.json") || name.ends_with(".lua")) {
            e.kind = name.ends_with(".lua") ? Entry::Kind::script : Entry::Kind::stylesheet;
            e.document_id = convention_id(root / kUiFolder, f, names);
        } else {
            continue;
        }
        out.push_back(std::move(e));
    }
    std::ranges::stable_sort(out, {}, [](const Entry& e) { return std::pair(e.kind, lower(e.label())); });
    return out;
}

ArchivePtr ProjectContext::read_cached(const fs::path& file) {
    std::error_code ec;
    const auto written = fs::last_write_time(file, ec);
    if (const auto it = read_.find(file); !ec && it != read_.end() && it->second.written == written) return it->second.archive;
    try {
        const auto content = read_file(file);
        if (!content) return nullptr;
        auto archive = std::make_shared<const author::Archive>(author::read_omui(*content).archive);
        read_[file] = {written, archive};
        return archive;
    } catch (const std::exception&) {  // it is listed as another file
        return nullptr;
    }
}

std::string convention_id(const fs::path& ui_folder, const fs::path& file, const author::AssetNames& names) {
    if (!is_inside(file, ui_folder)) return {};
    std::string path = with_slashes(normalized(file).lexically_relative(normalized(ui_folder)));
    const std::size_t slash = path.find('/');
    if (slash == std::string::npos || slash == 0) return {};
    path[slash] = ':';
    for (std::size_t kind = 0; kind < std::size(ui::Words<ui::DependencyKind>::names); kind++) {
        for (const std::string& extension : names.extensions(static_cast<ui::DependencyKind>(kind))) {
            if (std::string_view(path).substr(slash + 1).ends_with(extension)) return path.substr(0, path.size() - extension.size());
        }
    }
    return {};
}

// --- Rows of a table ---------------------------------------------------------------------------------------

author::Dependency ProjectContext::shared_row(const std::string& id, ui::DependencyKind kind, const fs::path& file) const {
    auto content = read_file(file);
    if (!content) throw std::runtime_error(to_utf8(file) + " cannot be read");
    const author::Bytes bytes(std::move(*content));
    author::Dependency row;
    row.id = id;
    row.kind = kind;
    row.sha256 = bytes.sha256();
    row.size = static_cast<std::int64_t>(bytes.size());
    if (std::string hint = relative(file); !hint.empty()) row.source_hint = std::move(hint);
    return row;
}

std::optional<author::Dependency> ProjectContext::component_row(const std::string& document_id) {
    for (const Entry& e : components()) {
        if (e.document_id != document_id) continue;
        if (!read(e)) throw std::runtime_error(e.relative + " is not a readable component");
        return shared_row(document_id, ui::DependencyKind::kComponent, e.path);
    }
    return std::nullopt;
}

ArchivePtr ProjectContext::component_archive(const std::string& document_id) {
    for (const Entry& e : components()) {
        if (e.document_id == document_id) return read(e);
    }
    return nullptr;
}

std::vector<author::Dependency> ProjectContext::component_rows(const std::string& document_id) {
    return uidoc::component_rows(document_id, [this](const std::string& id) { return component_row(id); }, [this](const std::string& id) { return component_archive(id); });
}

namespace {

author::Dependency with_requires(author::Dependency row, const std::set<std::string>& more) {
    std::set<std::string> all(row.requires_ids.begin(), row.requires_ids.end());
    all.insert(more.begin(), more.end());
    row.requires_ids.assign(all.begin(), all.end());
    return row;
}

class Closure {
public:
    Closure(const RowOf& row_of, const ArchiveOf& archive_of) : row_of_(row_of), archive_of_(archive_of) {}

    std::set<std::string> visited;
    std::vector<author::Dependency> rows;

    // The ids a component needs in the table of what uses it.
    std::set<std::string> of(const author::Archive* component, int depth) {
        std::set<std::string> needs;
        if (component == nullptr || depth > kMaxNesting) return needs;
        for (const author::Dependency& r : component->dependencies.rows) {
            if (!r.embedded()) {
                needs.insert(r.id);
                if (r.kind == ui::DependencyKind::kComponent && visited.insert(r.id).second) {
                    const std::set<std::string> nested = of(archive_of_(r.id).get(), depth + 1);
                    add(with_requires(row_of_(r.id).value_or(r), nested));
                    needs.insert(nested.begin(), nested.end());
                } else {
                    add(r);
                }
            } else if (r.kind == ui::DependencyKind::kComponent && r.entry) {
                const auto copy = component->assets.find(*r.entry);
                if (copy == component->assets.end()) continue;
                try {
                    const author::Archive embedded = author::read_omui(copy->second.text()).archive;
                    needs.merge(of(&embedded, depth + 1));
                } catch (const ui::FormatError&) {  // the export reports it
                }
            }
        }
        return needs;
    }

private:
    void add(author::Dependency row) {
        if (std::ranges::find(rows, row.id, &author::Dependency::id) == rows.end()) rows.push_back(std::move(row));
    }

    const RowOf& row_of_;
    const ArchiveOf& archive_of_;
};

}  // namespace

std::vector<author::Dependency> component_rows(const std::string& component, const RowOf& row_of, const ArchiveOf& archive_of) {
    const auto row = row_of(component);
    if (!row) return {};
    Closure c(row_of, archive_of);
    c.visited.insert(component);
    const std::set<std::string> needs = c.of(archive_of(component).get(), 0);
    c.rows.insert(c.rows.begin(), with_requires(*row, needs));
    return std::move(c.rows);
}

}  // namespace mason::editor::uidoc
