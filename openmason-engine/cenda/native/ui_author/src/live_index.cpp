#include "live_index.hpp"

namespace mason::ui::author {

void LiveIndex::track(const Archive& doc, const Project* project) {
    Tracked t;
    for (const Dependency& row : doc.dependencies.rows) {
        t.assets.insert(row.id);
        if (row.embedded() || project == nullptr) continue;
        if (row.source_hint && path_problem(*row.source_hint).empty()) t.files[*row.source_hint].insert(row.id);
        for (const std::string& path : project->candidates(row.id, row.kind)) t.files[path].insert(row.id);
    }
    documents_.insert_or_assign(doc.manifest.document_id, std::move(t));
}

Ids LiveIndex::file_changed(const std::string& project_path) const {
    Ids assets;
    for (const auto& [id, t] : documents_) if (const auto at = t.files.find(project_path); at != t.files.end()) assets.insert(at->second.begin(), at->second.end());
    return dependents(assets);
}

Ids LiveIndex::dependents(const Ids& assets) const {
    Ids out;
    std::vector<std::string> todo(assets.begin(), assets.end());
    while (!todo.empty()) {
        const std::string asset = std::move(todo.back());
        todo.pop_back();
        for (const auto& [id, t] : documents_) if (t.assets.contains(asset) && out.insert(id).second) todo.push_back(id);
    }
    return out;
}

}  // namespace mason::ui::author
