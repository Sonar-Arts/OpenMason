// The Animation Graph workspace: makes .omanimgraph files. Clips are blended, put into the states of machines and laid over
// each other on a canvas, and the whole plays on a character meanwhile, with what each node does shown on it.
#pragma once

#include "app/held_view.hpp"
#include "app/node_canvas.hpp"
#include "app/save_flow.hpp"
#include "app/viewport_panel.hpp"
#include "app/workspaces.hpp"
#include "model/graph_preview.hpp"

namespace mason::editor {

// An open graph, what is chosen in it, and how it plays.
struct OpenGraph final : GraphDocument {
    OpenGraph(const fs::path& file, const fs::path& project, const Contributions& known);

    void choose_node(const std::string& id);   // "" = nothing
    void show_machine(const std::string& id);  // its states, when it is one; none of them is chosen

    NodeCanvas canvas, states;  // the nodes; the states of `machine`
    std::string machine;        // "" = there is none
    GraphPreview preview;
    GraphDebug debug;  // of the last step
    bool playing = true, first_person = false;
    float speed = 1;
    std::string error;  // of the last thing that was done
    CanvasPoint menu_at;

    int sample = -1;                // of a blend space, while it is dragged
    std::array<double, 4> range{};  // what its picture shows then: low x, low y, high x, high y

    Camera camera;
    EyesView eyes;
    std::shared_ptr<const CharacterDocument> shown;  // whose model that is:
    std::unique_ptr<GpuModel> gpu;
};

class GraphWorkspace final : public Workspace {
public:
    static constexpr const char* kId = "graph";
    static constexpr int kLayoutVersion = 2;

    GraphWorkspace(const Contributions& known, const GameTargets& targets, const ProjectSession& session, const Preferences& preferences, SaveFlow& saving)
        : known_(known), session_(session), preferences_(preferences), saving_(saving), held_(known, targets) {}

    void create();
    OpenGraph* active() const { return static_cast<OpenGraph*>(documents_.active()); }
    void frame();  // everything on the canvases into view
    void arrange();
    void toggle_play();
    HeldView& held() { return held_; }

    // Somebody wants to pick a file with a character or a model, or a clip.
    using Chosen = std::function<void(const fs::path&)>;
    std::function<void(Chosen)> pick_character, pick_clip;

    void build_layout(ImGuiID dock_space, ImVec2 size) override;
    std::vector<std::string> panels() const override;
    std::vector<JavaPanel> java_panels() const override;
    void draw_toolbar() override;
    void draw_panels(float seconds, bool shown) override;
    bool open_file(const fs::path& file, std::string* error) override;
    DocumentSet* documents() override { return &documents_; }

private:
    using State = std::shared_ptr<const GraphState>;
    // Does it; what the engine refuses becomes the graph's message.
    static bool attempt(OpenGraph& g, const std::function<void()>& what);
    static bool edit(OpenGraph& g, const std::string& label, const std::string& merge_key, Array operations);
    // For a dialog that answers when the graph may be closed.
    Chosen later(const OpenGraph& g, std::function<void(OpenGraph&, const std::string& path)> what) const;

    // graph_workspace.cpp
    void draw_graph(OpenGraph& g);
    void draw_graph_menu(OpenGraph& g, const GraphState& s);
    void draw_machine(OpenGraph& g);
    void draw_machine_menu(OpenGraph& g, const GraphState::Machine& m);
    void draw_blend(OpenGraph& g);
    void draw_preview(OpenGraph& g);
    // graph_panels.cpp
    void draw_parameters(OpenGraph& g);
    void draw_slots(OpenGraph& g, const GraphState& s);
    void draw_masks(OpenGraph& g, const GraphState& s);
    void draw_inspector(OpenGraph& g);
    void draw_node(OpenGraph& g, const GraphState& s, const Value& node);
    void draw_layers(OpenGraph& g, const GraphState& s, const Value& node);
    void draw_state(OpenGraph& g, const GraphState& s, const std::string& name);
    void draw_transition(OpenGraph& g, const GraphState& s, int index);
    void draw_debugger(OpenGraph& g);
    void draw_problems(OpenGraph& g);

    const Contributions& known_;
    const ProjectSession& session_;
    const Preferences& preferences_;
    SaveFlow& saving_;
    DocumentSet documents_;
    ViewportPanel panel_;
    HeldView held_;
    bool grid_ = true;
    std::string new_parameter_, new_slot_, new_mask_;
    int new_type_ = 0;
};

}  // namespace mason::editor
