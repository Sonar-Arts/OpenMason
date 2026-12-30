// The Animation Graph workspace: makes .omanimgraph files. Clips are blended, put into the states of machines and laid over
// each other on a canvas, and the whole plays on a character meanwhile, with what each node does shown on it. Its panels are the
// Java editor's (animgraph/AnimGraphWorkspace, AnimGraphCanvas, AnimGraphPanels), function by function.
#pragma once

#include "app/document_header.hpp"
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
    OpenGraph(const New& start, const fs::path& project, const Contributions& known);

    void choose_node(const std::string& id);   // "" = nothing
    void show_machine(const std::string& id);  // its states, when it is one

    NodeCanvas canvas, states;  // the nodes; the states of `machine`
    std::string machine;        // "" = there is none
    GraphPreview preview;
    GraphDebug debug;  // of the last step
    bool playing = true, first_person = false;
    float speed = 1;
    std::string error;  // what the engine refused; it stays until somebody has read it
    CanvasPoint menu_at;

    int sample = -1;                // of a blend space, while it is dragged
    std::array<double, 4> range{};  // what its picture shows then: low x, low y, high x, high y

    Camera camera;
    EyesView eyes;
    std::shared_ptr<const CharacterDocument> shown;  // whose model that is:
    std::unique_ptr<GpuModel> gpu;

private:
    void begin();
};

class GraphWorkspace final : public Workspace {
public:
    static constexpr const char* kId = "graph";
    static constexpr int kLayoutVersion = 2;

    GraphWorkspace(const Contributions& known, const GameTargets& targets, const ProjectSession& session, const Preferences&, SaveFlow& saving)
        : known_(known), session_(session), saving_(saving), held_(known, targets) {}

    void create();
    void add(std::shared_ptr<OpenGraph> g);  // in front, seen as the one before it
    OpenGraph* active() const { return static_cast<OpenGraph*>(documents_.active()); }
    void frame();  // everything on the canvases into view
    void arrange();
    void toggle_play();
    HeldView& held() { return held_; }

    // Somebody wants to pick a file with a character or a model, or a clip.
    using Chosen = std::function<void(const fs::path&)>;
    std::function<void(Chosen)> pick_character, pick_clip;

    HeaderActions header_actions;  // of the row above its panels

    void build_layout(ImGuiID dock_space, ImVec2 size) override;
    std::vector<std::string> panels() const override;
    std::vector<JavaPanel> java_panels() const override;
    void draw_toolbar() override;
    void draw_panels(float seconds, bool shown) override;
    bool open_file(const fs::path& file, std::string* error) override;
    DocumentSet* documents() override { return &documents_; }

private:
    using State = std::shared_ptr<const GraphState>;
    fs::path project() const { return session_.is_open() ? session_.root() : fs::path(); }
    // Does it; what the engine refuses becomes the graph's message.
    static bool attempt(OpenGraph& g, const std::function<void()>& what);
    static bool edit(OpenGraph& g, const std::string& label, const std::string& merge_key, Array operations);
    // For a dialog that answers when the graph may be closed.
    Chosen later(const OpenGraph& g, std::function<void(OpenGraph&, const fs::path& file)> what) const;

    // graph_workspace.cpp
    void draw_graph(OpenGraph& g);
    void draw_graph_menu(OpenGraph& g);
    void draw_machine(OpenGraph& g);
    void draw_machine_menu(OpenGraph& g, const GraphState::Machine& m);
    void draw_blend(OpenGraph& g);
    void draw_preview(OpenGraph& g);
    void draw_character(OpenGraph& g);
    // graph_panels.cpp
    void draw_message(OpenGraph& g);
    void draw_parameters(OpenGraph& g);
    void draw_slots(OpenGraph& g, const GraphState& s);
    void draw_masks(OpenGraph& g, const GraphState& s);
    static bool draw_mask_entries(Array& entries);
    void draw_settings(OpenGraph& g, const GraphState& s);
    // Another name for a parameter, a slot or a node, in a row of its own, while it is asked for.
    void draw_rename(OpenGraph& g, const char* what, const std::string& name);
    void ask_rename(const char* what, const std::string& name) { renaming_ = std::string(what) + ":" + name, new_name_ = name; }
    bool renames(const char* what, const std::string& name) const { return renaming_ == std::string(what) + ":" + name; }
    void draw_setup(OpenGraph& g);
    void draw_inspector(OpenGraph& g);
    void draw_node(OpenGraph& g, const GraphState& s, const Value& node);
    void draw_layers(OpenGraph& g, const GraphState& s, const Value& node, const std::function<void(Object)>& set);
    void draw_state(OpenGraph& g, const GraphState& s, const std::string& name);
    void draw_transition(OpenGraph& g, const GraphState& s, int index);
    static bool draw_conditions(const GraphState& s, Array& conditions);
    void draw_debugger(OpenGraph& g);
    void draw_problems(OpenGraph& g);

    const Contributions& known_;
    const ProjectSession& session_;
    SaveFlow& saving_;
    DocumentSet documents_;
    ViewportPanel panel_;
    HeldView held_;
    std::string new_parameter_, new_slot_, new_mask_, character_;
    std::string renaming_, new_name_;  // "param:speed"; "" = nothing
    int shown_in_ = -2;  // the last frame it was shown in
};

}  // namespace mason::editor
