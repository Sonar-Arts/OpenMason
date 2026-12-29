// The UI files of the project, and the dependency table of the document: where each asset comes from, and embedding, extracting, relinking and
// refreshing it as steps that undo with the files they wrote. Java: AssetsPanel.
#pragma once

#include "app/uidoc/shared.hpp"

namespace mason::editor::uiwork {

class AssetsPanel {
public:
    static constexpr const char* kTitle = "UI Assets###uiAssets";
    // What only the workspace can do.
    struct Ask {
        std::function<void()> create = [] {}, import_sbui = [] {};  // dialogs: for a new document, for an export to take into the project
        std::function<void(const Documents::Opened&)> opened = [](const Documents::Opened&) {};  // a document came of it, or not
    };
    AssetsPanel(Shared& shared, Ask ask) : s_(shared), ask_(std::move(ask)) {}
    void draw();

private:
    using Entry = ProjectContext::Entry;
    void project_files();
    void entry_row(const Entry& e);
    void open(const Entry& e);

    void dependencies();
    void dependency_row(const author::Dependency& d);
    void actions(const author::Dependency& d);
    void relink_row();
    void edit(const std::function<author::AssetEdit(const author::Archive&)>& plan);
    const author::Asset* resolved(const std::string& id) const { return resolution_.find(id); }  // null: missing

    Shared& s_;
    Ask ask_;
    std::string search_, relink_id_, relink_path_;  // relink_id_ "": nothing is relinked
    ArchivePtr resolved_for_;
    std::uint64_t resolved_epoch_ = 0;
    author::Resolution resolution_;
};

}  // namespace mason::editor::uiwork
