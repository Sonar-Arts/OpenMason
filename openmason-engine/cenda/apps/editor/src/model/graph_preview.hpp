// A graph at work: on a character, with clips in its slots and values for its parameters, evaluated by the engine as in a game
// (cenda/anim_graph.h). It follows the document: after an edit it goes on with the same values, in the same states.
#pragma once

#include "model/character_document.hpp"
#include "model/graph_document.hpp"

#include <deque>

namespace mason::editor {

// What the engine did in the last step.
struct GraphDebug {
    struct Node {
        std::string id;
        bool active = false;
        bool clip = false, bound = false;             // a clip node; its slot has a clip
        float influence = 0, time = 0, progress = 0;  // time: of a clip
        std::vector<float> weights;                   // of its inputs
        std::string state, previous;                  // of a state machine
        float blend = 1;                              // from the previous one
    };
    float time = 0;
    std::vector<Node> nodes;
    std::vector<std::string> notifies;
    std::vector<std::pair<std::string, float>> curves;

    const Node* node(std::string_view id) const;
};

class GraphPreview {
public:
    using Number = std::array<float, 2>;  // of a vec2 both, else the first; a bool is 0 or 1

    GraphPreview(const GraphDocument& graph, const Contributions& known) : graph_(graph), known_(known) {}

    // Takes over what changed in the document, or that it belongs to another project. The others do not look for changes themselves.
    void follow();
    // Back to the entry states, and looks at the files again.
    void restart();
    bool running() const { return instance_ != nullptr; }
    const std::string& problem() const { return problem_; }  // why it does not run
    // False when it does not run.
    bool step(float seconds);
    // What it would do from its beginning with the same clips and values: the triggers are fired, then come so many steps.
    // Nothing when it does not run. It stays where it is.
    std::optional<GraphDebug> rehearse(const std::vector<std::string>& triggers, int steps, float seconds);

    std::shared_ptr<const CharacterDocument> character() const { return character_; }  // or null
    std::vector<std::string> model_clips() const;                             // those in the character's model
    // What came of the clip chosen for a slot: "" when all of it plays.
    std::string trouble(const std::string& slot) const;
    int dropped(const std::string& slot) const;  // how many of its tracks the character has nothing for

    // Values stay until they are set again; until then the graph's own are used.
    void set(const std::string& parameter, const Number& value);
    Number value(const std::string& parameter) const;
    Number given(const std::string& parameter) const;  // as it was set, or nothing: what the Java editor shows, also where the graph has a value of its own
    void fire(const std::string& trigger);
    bool travel(const std::string& machine, const std::string& state);  // false: no transitions lead there

    // A matrix a joint, or null before the first step.
    const float* skin() const { return skin_.empty() ? nullptr : skin_.data(); }
    const float* world() const { return world_.empty() ? nullptr : world_.data(); }
    GraphDebug debug() const;
    // The last notifies that came, with their times; the newest first.
    const std::deque<std::pair<float, std::string>>& heard() const { return heard_; }

    // The layers only the character itself sees are on: whatever parameter weighs them is full.
    void set_first_person(bool on);
    bool first_person() const { return first_person_; }
    // The pose of the last step with those layers, moved by the matrix `base`. False when there is none.
    bool pose_first_person(const float* base, std::vector<float>& skin, std::vector<float>& world) const;

private:
    using Clip = Handle<cm_clip, cm_clip_destroy>;
    struct FileClip {
        Clip clip;
        fs::file_time_type written;
        std::string problem;
    };

    void load_character();
    void build();
    void start();  // a new instance of what was compiled, with its clips and values
    const cm_clip* clip_for(const std::string& source, std::string& problem);
    void apply(const std::string& parameter);
    void remember_states();
    void return_to_states();
    bool evaluate(float seconds);

    const GraphDocument& graph_;
    const Contributions& known_;
    fs::path project_;  // the document's, when it was last looked at
    std::shared_ptr<const GraphState> seen_;
    std::string problem_, character_problem_;
    std::shared_ptr<CharacterDocument> character_;
    std::map<std::string, Clip> model_clips_;
    std::map<std::string, FileClip> file_clips_;
    std::map<std::string, std::string> trouble_;
    std::map<std::string, int> dropped_;
    std::map<std::string, Number> values_;
    std::map<std::string, std::string> states_;  // where each state machine was
    Handle<cg_graph, cg_graph_destroy> compiled_;
    Handle<cg_instance, cg_instance_destroy> instance_;  // lives shorter than the graph and the character
    std::vector<float> skin_, world_;
    std::deque<std::pair<float, std::string>> heard_;
    float time_ = 0;
    bool first_person_ = false, stepped_ = false;
};

}  // namespace mason::editor
