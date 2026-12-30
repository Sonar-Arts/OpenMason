// The first workspace: a model viewer. Opens .omo models and the containers plugins describe, in a picture that is the one
// the engine draws in a game's previews.
#pragma once

#include "app/project_browser.hpp"
#include "app/viewport_panel.hpp"
#include "app/workspaces.hpp"
#include "model/model_file.hpp"
#include "plugin/host.hpp"
#include "view/camera.hpp"

namespace mason::editor {

class Viewer final : public Workspace {
public:
    static constexpr const char* kId = "viewer";
    static constexpr int kLayoutVersion = 2;

    Viewer(const Contributions& known, const GameTargets& targets, ProjectSession& session, const Preferences& preferences, ProjectBrowser& browser);
    ~Viewer() override;

    // Reads it and shows its default variant. False with the reason in message().
    bool open(const fs::path& file);
    void close();
    bool show_variant(const std::string& variant);
    bool show_state(const std::string& state);
    const std::optional<ModelFile>& file() const { return file_; }
    const std::string& message() const { return message_; }

    Camera& camera() { return camera_; }
    ViewOptions& options() { return options_; }
    void frame_model();
    void toggle_play() { playing_ = !playing_; }
    void set_time(float seconds) { time_ = seconds; }
    // The part somebody clicked, by its index in the model; -1 = none.
    int selected_part() const { return selected_; }

    // Draws the model without any window, for main's --render.
    Viewport& render(int width, int height);

    void build_layout(ImGuiID dock_space, ImVec2 size) override;
    std::vector<std::string> panels() const override;
    void draw_toolbar() override;
    bool keeps(const KeyChord& key) const override;
    void draw_panels(float seconds, bool shown) override;
    bool open_file(const fs::path& file, std::string* error) override;
    void save_session(ProjectSession& project) override;
    void restore_session(const ProjectSession& project) override;

    // A file that was dropped on the view; the editor opens it.
    std::function<void(const fs::path&)> on_drop;
    std::function<bool(std::string_view type)> takes;  // whether it would

private:
    bool load();
    Scene scene() const;
    void draw_viewport();
    void draw_inspector();
    void draw_log();

    const Contributions& known_;
    const GameTargets& targets_;
    ProjectSession& session_;
    const Preferences& preferences_;
    ProjectBrowser& browser_;

    std::optional<ModelFile> file_;
    std::string variant_, state_, message_;
    std::string left_out_;  // what the clip does without
    std::optional<ModelAsset> asset_;
    std::optional<ModelClip> clip_;
    std::unique_ptr<GpuModel> model_;
    std::unique_ptr<GpuPickTable> table_;
    ViewportPanel panel_;
    ViewOptions options_;
    ViewportState stored_;  // as the project has them
    std::vector<bool> parts_;
    Camera camera_;
    float time_ = 0;
    bool playing_ = true;
    int selected_ = -1;
};

}  // namespace mason::editor
