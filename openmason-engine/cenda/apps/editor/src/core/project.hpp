// Projects: the .omp file, the project that is open, and the list the hub shows.
#pragma once

#include "core/disk_file.hpp"
#include "core/value.hpp"

#include <functional>
#include <map>

namespace mason::editor {

inline constexpr std::string_view kProjectExtension = ".omp";

struct CameraState {
    std::string mode = "ARCBALL";
    float distance = 5, pitch = 30, yaw = 45, fov = 60;
    friend bool operator==(const CameraState&, const CameraState&) = default;
};

struct ViewportState {
    bool grid = true, axes = true, unrendered = false;
    bool gizmo = true, snap = false;
    float snap_increment = 0.5f;
    friend bool operator==(const ViewportState&, const ViewportState&) = default;
};

// Which panels of the model editor show.
struct PanelState {
    bool browser = true, properties = true, toolbar = true;
    friend bool operator==(const PanelState&, const PanelState&) = default;
};

// The scene that is open, and which of the Java editor's centre tabs is in front.
struct SceneState {
    std::string file;  // as the project stores files; "" for none
    std::string center_tab = "MODEL_EDITOR";
    friend bool operator==(const SceneState&, const SceneState&) = default;
};

// The workspaces, and the UI documents that are open.
struct SessionState {
    std::string workspace = "MODELING";  // in front, by its name in projects (WorkspaceInfo::session)
    std::vector<std::string> documents;  // as the project stores files
    std::string active_document;
    std::vector<std::string> detached;   // workspaces in windows of their own
    std::map<std::string, std::string> settings;
    friend bool operator==(const SessionState&, const SessionState&) = default;
};

// An .omp document. It keeps the JSON it was read from: sections this editor does not know, or does not edit yet (scene, UI
// editor session, parts), are written back as they were.
class ProjectFile {
public:
    static constexpr std::string_view kVersion = "1.5";

    static std::optional<ProjectFile> parse(std::string_view text, std::string* error = nullptr);
    static ProjectFile create(std::string_view name, std::string_view target, std::string_view now);
    std::string text() const;

    std::string version() const { return json_["version"].as_string(kVersion); }
    std::string name() const { return json_["projectName"].as_string("Untitled Project"); }
    void set_name(std::string_view name) { json_.set("projectName", name); }

    // The game target, "" for none. A file from before 1.5 named none and belongs to `legacy`.
    std::string target(std::string_view legacy) const;
    void set_target(std::string_view id);

    CameraState camera() const;
    void set_camera(const CameraState& c);
    ViewportState viewport() const;
    void set_viewport(const ViewportState& v);
    PanelState panels() const;
    void set_panels(const PanelState& p);

    // Nothing in a project from before they were recorded.
    std::optional<SceneState> scene() const;
    void set_scene(const SceneState& s);
    std::optional<SessionState> session() const;
    void set_session(const SessionState& s);

    // The open model's file: relative to the project, or absolute when it lies elsewhere. "" for none.
    std::string model() const;
    void set_model(std::string_view stored_path, std::string_view model_name);

    // Every file it names, as `moved` gives it: the project went to another folder.
    void move_files(const std::function<std::string(const std::string&)>& moved);

    void stamp(std::string_view now) { json_.set("version", kVersion), json_.set("lastSavedAt", now); }
    const Value& json() const { return json_; }

private:
    Value json_;
};

// "2026-12-27T18:38:15.123456789", local time.
std::string timestamp_now();

// How long before `now` it was, both as timestamp_now. brief: "now", "5m", "3h", "2d", "3w", from four weeks on "Nov 3".
// words: "Just now", "5 min ago", "3h ago", "2d ago", "3w ago", "Nov 3, 2026". "" when it is no time.
enum class AgeStyle { brief, words };
std::string age_text(std::string_view then, std::string_view now, AgeStyle style);

// The project that is open.
class ProjectSession {
public:
    bool open(const fs::path& file, std::string_view legacy_target, std::string* error);
    // As DiskFile::write.
    SaveResult save(bool over, std::string* error);
    bool save_as(const fs::path& file, std::string_view name, std::string* error);
    void close() { *this = {}; }

    bool is_open() const { return !path().empty(); }
    const fs::path& path() const { return disk_.path(); }
    fs::path root() const { return path().parent_path(); }
    ProjectFile& file() { return file_; }
    const ProjectFile& file() const { return file_; }
    const std::string& target() const { return target_; }
    void set_target(std::string_view id);

    bool dirty() const { return dirty_; }
    void mark_dirty() { dirty_ = is_open(); }

    // A file as the project stores it, and back.
    std::string relative(const fs::path& file) const;
    fs::path resolve(std::string_view stored) const;

private:
    std::string text();  // stamped, to write

    DiskFile disk_;
    ProjectFile file_;
    std::string target_;
    bool dirty_ = false;
};

struct ProjectEntry {
    std::string name;
    fs::path path;
    std::string last_opened;  // as timestamp_now
    std::string description;
    bool external = false;  // outside the projects folder
    bool missing = false;
    bool recent = false;    // in the list of those opened
};

// Every project under the projects folder (it and its subfolders' files) and those opened recently
// (~/.openmason/recent-projects.json, shared with the Java editor).
class ProjectList {
public:
    ProjectList(fs::path recents_file, fs::path base) : recents_file_(std::move(recents_file)), base_(std::move(base)) {}

    const std::vector<ProjectEntry>& entries();  // latest first
    std::vector<ProjectEntry> search(std::string_view text);
    void refresh() { cached_.reset(); }
    const fs::path& base() const { return base_; }
    void set_base(fs::path base) { base_ = std::move(base), refresh(); }

    void opened(const fs::path& project, std::string_view name);
    void forget(const fs::path& project);
    // Renames the file too, unless that name is taken. Returns where it is now, or nothing with the reason.
    std::optional<fs::path> rename(const fs::path& project, std::string_view name, std::string* error);
    // Deletes the .omp alone: the models beside it stay.
    bool remove(const fs::path& project, std::string* error);

private:
    Array recents() const;
    void save_recents(Array list);

    fs::path recents_file_, base_;
    std::optional<std::vector<ProjectEntry>> cached_;
};

std::string safe_file_name(std::string_view name);

}  // namespace mason::editor
