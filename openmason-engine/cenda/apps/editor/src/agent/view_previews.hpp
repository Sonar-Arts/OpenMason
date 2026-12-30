// What the open animation and the open graph look like, for tools: without their windows and without changing how somebody looks at them there.
#pragma once

#include "agent/animation_desk.hpp"
#include "agent/graph_desk.hpp"
#include "agent/view_desk.hpp"
#include "view/eyes.hpp"
#include "view/preview_camera.hpp"

#include "mason/debug_draw.h"

namespace mason::editor::agent {

// A picture for ViewDesk to draw.
struct PreviewPicture {
    int width = 0, height = 0;
    Lens lens;
    float ground = 0;                         // where the floor lies
    std::shared_ptr<const void> of;           // keeps the model
    const CharacterDocument* model = nullptr;  // null: the floor alone
    std::vector<float> skin, shapes;          // its pose, a matrix a joint, and the weights of its shape keys; without a pose it does not show
    std::vector<bool> parts;                  // which show; empty: as the model says
    std::vector<std::string> hidden_groups;
    std::shared_ptr<const HeldItem> held;     // or null
    Mat4 held_at{};
    std::function<void(mdd_buffer*)> lines;   // over it, or null
};

// Every function that gives a value answers as the tool. On the editor's thread.
class PreviewView {
public:
    enum class Of { animation, graph };
    PreviewView(Of of, const Services& s) : of_(of), animations_(s.animations), graphs_(s.graphs), view_(s.view) {}
    PreviewView(const PreviewView&) = delete;
    PreviewView& operator=(const PreviewView&) = delete;

    // As it is now, or at another time of its clip; 0: as large as the last one. Throws Refusal when nothing is open.
    ViewDesk::Image picture(int width, int height, std::optional<float> at = {});
    float frames_per_second() const;  // of its clip. Throws Refusal when there is none.

    Value look(const Value& args);   // viewport_preview
    Value eyes(const Value& args);   // viewport_eyes
    Value held(const Value& args);   // viewport_held

private:
    const char* name() const { return of_ == Of::animation ? "animation" : "animgraph"; }
    std::shared_ptr<AnimationDocument> animation() const { return of_ == Of::animation && animations_ ? animations_->animation() : nullptr; }
    std::shared_ptr<GraphDocument> graph() const { return of_ == Of::graph && graphs_ ? graphs_->graph() : nullptr; }
    // Looks at all of it when it is another one than the last time, or when it is asked to.
    void frame(bool again);
    std::shared_ptr<const CharacterDocument> character() const;

    // Poses it; false when nothing is open.
    bool compose(PreviewPicture& p, int width, int height, std::optional<float> at);
    void compose_animation(PreviewPicture& p, const std::shared_ptr<AnimationDocument>& a, std::optional<float> at);
    void compose_graph(PreviewPicture& p, GraphDocument& g);
    bool see(PreviewPicture& p, const float* world, const EyesView::Pose& pose);  // from its eyes. False when it cannot
    void hold(PreviewPicture& p);
    void look_again();  // for what goes wrong
    std::string item_named(const std::string& given) const;

    const Of of_;
    AnimationDesk* const animations_;
    GraphDesk* const graphs_;
    ViewDesk* const view_;

    PreviewCamera camera_;
    std::weak_ptr<const void> framed_;
    int width_ = 0, height_ = 0;
    bool first_person_ = false;
    EyesView eyes_;
    std::string eyes_problem_;
    bool mesh_ = true, skeleton_ = true;
    std::vector<std::string> hidden_parts_, hidden_groups_;
    std::string item_, held_problem_;  // of HeldItems::list; "" = nothing

    // Its own, so that the playhead somebody else moves stays where it is.
    std::weak_ptr<AnimationDocument> played_;
    std::unique_ptr<AnimationPlayer> player_;
};

}  // namespace mason::editor::agent
