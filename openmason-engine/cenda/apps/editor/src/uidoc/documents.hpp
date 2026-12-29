// The UI documents that are open, and their files: new ones, opening, importing, saving, exporting, recovery. It asks nothing;
// what has to be decided is the caller's.
#pragma once

#include "uidoc/deploy.hpp"
#include "uidoc/project.hpp"
#include "uidoc/recovery.hpp"
#include "uidoc/templates.hpp"

namespace mason::editor::uidoc {

using UiDocumentPtr = std::shared_ptr<UiDocument>;

class Documents {
public:
    struct Opened {
        UiDocumentPtr document;                 // null: `error` says why
        std::optional<Recovery::Slot> recovery;  // what a crash left of it, to offer
        std::string error;
    };
    struct Exported {
        fs::path target;
        std::vector<ui::Finding> findings;
        std::string error;                // "": it was written
        std::optional<HostCheck> check;   // what the game says; none without one that runs documents
    };

    Documents(ProjectContext& project, fs::path recovery_folder) : project_(project), recovery_(std::move(recovery_folder)) {}
    Documents(const Documents&) = delete;
    Documents& operator=(const Documents&) = delete;

    ProjectContext& project() { return project_; }
    Recovery& recovery() { return recovery_; }

    // What every document takes along when it is saved (UiDocument::stamps).
    std::function<UiDocument::Stamps(const UiDocument&)> stamps;

    // --- Open ones ---
    DocumentSet& set() { return set_; }  // for tabs and what asks about unsaved ones; close() here, not there
    std::vector<UiDocumentPtr> all() const;
    UiDocumentPtr active() const;
    void activate(const UiDocument* d) { set_.activate(d); }
    std::vector<UiDocumentPtr> unsaved() const;
    UiDocumentPtr adopt(UiDocumentPtr d);  // adds it and brings it to the front
    void close(const UiDocument* d);       // without asking; its recovery copy goes, too
    bool close_keeping_recovery(const UiDocumentPtr& d);  // whether a copy of what was unsaved is kept
    void close_all();
    void tick(double seconds) { recovery_.tick(seconds, all()); }  // once a frame

    // --- New and opened ---
    UiDocumentPtr create(Template t, const std::string& document_id, const std::string& display_name);
    Opened open(const fs::path& file);  // an .omui, or an .sbui as a copy; brings one that is open to the front
    bool restore(UiDocument& d, const Recovery::Slot& slot);  // as one step; false: its message says why not
    Opened open_recovered(const Recovery::Slot& slot);
    // An .sbui as a document of the project, with the assets that travelled along. `target`: where it is saved; empty: import_target().
    Opened import_into_project(const fs::path& sbui, fs::path target = {});
    fs::path import_target(const fs::path& sbui);  // a file that is not there yet; empty without a project. Throws std::runtime_error

    // --- Saved and exported ---
    // Where it is saved without asking: its file, else where its id belongs in the project. Empty: nowhere.
    fs::path default_target(const UiDocument& d) const;
    std::string save(UiDocument& d);  // "" when it is saved, else why not
    std::string save_as(UiDocument& d, const fs::path& target);  // over what is there
    // The view of it (zoom, selection, ...) is not what its file has: a save of the project writes it though nothing was edited.
    bool stamps_changed(const UiDocument& d) const;
    std::vector<std::string> save_all();  // with the project; a line for each that could not be saved

    fs::path default_export_target(const UiDocument& d) const;
    Exported export_to(const UiDocument& d, const fs::path& target, bool collect_all);
    std::optional<HostCheck> host_check(const author::SbuiArchive& sbui) const;
    bool can_deploy() const { return !project_.game().content.empty(); }
    Deploy plan_deploy(const UiDocument& d, bool collect_all, const fs::path& resources) const;  // throws as plan_deploy

private:
    ProjectContext& project_;
    Recovery recovery_;
    DocumentSet set_;
};

}  // namespace mason::editor::uidoc
