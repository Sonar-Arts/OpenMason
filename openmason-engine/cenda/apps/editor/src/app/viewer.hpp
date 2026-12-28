// The first workspace: a model viewer. Opens .omo models and the containers plugins describe, in a picture that is the one
// the engine draws in a game's previews.
#pragma once

#include "app/workspaces.hpp"
#include "model/model_file.hpp"
#include "plugin/host.hpp"
#include "view/camera.hpp"

namespace mason::editor {

class Viewport;
class GpuModel;
class ProjectSession;
struct ViewOptions;

class Viewer final : public Workspace {
public:
    static constexpr const char* kId = "viewer";
    static constexpr int kLayoutVersion = 1;

    Viewer(const Contributions& known, const GameTargets& targets, ProjectSession& session, const Preferences& preferences);
    ~Viewer() override;

    // Reads it and shows its default variant. False with the reason in message().
    bool open(const fs::path& file);
    void close();
    bool show_variant(const std::string& variant);
    bool show_state(const std::string& state);
    const std::optional<ModelFile>& file() const { return file_; }
    const std::string& message() const { return message_; }

    Camera& camera() { return camera_; }
    ViewOptions& options() { return *options_; }
    void frame_model();
    void toggle_play() { playing_ = !playing_; }
    void set_time(float seconds) { time_ = seconds; }
    // Forgets the lists of files; the project or the game changed.
    void refresh_files() { files_.reset(); }

    // Draws the model without any window, for main's --render.
    Viewport& render(int width, int height);

    void build_layout(ImGuiID dock_space, ImVec2 size) override;
    std::vector<std::string> panels() const override;
    void draw_toolbar() override;
    void draw_panels(float seconds, bool shown) override;

    // A file somebody clicked; the editor opens it (it may be a project's).
    std::function<void(const fs::path&)> on_open;

private:
    bool load();
    void draw_viewport(float seconds);
    void draw_files();
    void draw_inspector();
    void draw_log();

    struct Listed {
        std::string name, folder;
        fs::path path;       // on disk, or
        std::string packed;  // in the game a plugin carries
    };
    struct Files {
        std::vector<Listed> project, game;
        std::string game_name;
    };
    const Files& files();
    void list(const char* id, const std::vector<Listed>& entries);

    const Contributions& known_;
    const GameTargets& targets_;
    ProjectSession& session_;
    const Preferences& preferences_;

    std::optional<ModelFile> file_;
    std::string variant_, state_, message_, search_;
    std::optional<ModelAsset> asset_;
    std::optional<ModelClip> clip_;
    std::unique_ptr<GpuModel> model_;
    std::unique_ptr<Viewport> viewport_;  // made when first drawn
    std::unique_ptr<ViewOptions> options_;
    std::vector<bool> parts_;
    Camera camera_;
    float time_ = 0;
    bool playing_ = true;
    std::optional<Files> files_;
};

}  // namespace mason::editor
