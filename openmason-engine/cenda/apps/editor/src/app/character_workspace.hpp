// The Character workspace: makes .omchar files. A model's joints are given the roles of a profile, on the picture of a body
// or by themselves; then come its reference pose, chains and goals, sockets and measures, checked as they change.
#pragma once

#include "app/save_flow.hpp"
#include "app/viewport_panel.hpp"
#include "app/workspaces.hpp"
#include "model/character_document.hpp"
#include "view/camera.hpp"
#include "view/character_shapes.hpp"

namespace mason::editor {

// An open character, and what is chosen in it.
struct OpenCharacter final : CharacterDocument {
    OpenCharacter(const fs::path& file, const fs::path& project, const Contributions& known);

    int role = -1, joint = -1, socket = -1, chain = -1, goal = -1;  // by their place in the lists; -1: none
    bool assigning = false;  // the next joint that is clicked gets the role
    std::string note, error;  // of the last thing that was done
    Camera camera;
    std::unique_ptr<GpuModel> gpu;
};

class CharacterWorkspace final : public Workspace {
public:
    static constexpr const char* kId = "character";
    static constexpr int kLayoutVersion = 2;

    CharacterWorkspace(const Contributions& known, const ProjectSession& session, const Preferences& preferences, SaveFlow& saving)
        : known_(known), session_(session), preferences_(preferences), saving_(saving) {}

    // A new character for a model. False with the reason.
    bool create(const fs::path& model, std::string* error);
    OpenCharacter* active() const { return static_cast<OpenCharacter*>(documents_.active()); }
    void frame();  // looks at the whole model
    std::function<void()> on_new;  // somebody asks for a new character: which model?

    // Where a point of the model is on screen, after a frame.
    ImVec2 on_screen(const Vec3& p) const;

    void build_layout(ImGuiID dock_space, ImVec2 size) override;
    std::vector<std::string> panels() const override;
    std::vector<JavaPanel> java_panels() const override;
    void draw_toolbar() override;
    void draw_panels(float seconds, bool shown) override;
    bool open_file(const fs::path& file, std::string* error) override;
    DocumentSet* documents() override { return &documents_; }

private:
    using State = std::shared_ptr<const CharacterState>;
    // Does it; what the engine refuses becomes the character's message.
    static bool attempt(OpenCharacter& c, const std::function<void()>& what);
    static bool edit(OpenCharacter& c, const std::string& label, const std::string& merge_key, const std::function<int(cc_char*)>& change);
    static void mirror(OpenCharacter& c, int from_side, std::uint32_t what);
    static void click_joint(OpenCharacter& c, int joint);  // gives it the role that waits for one, or chooses it
    static void choose_subject(OpenCharacter& c, const std::string& subject);

    void draw_mapping(OpenCharacter& c);
    void draw_body(OpenCharacter& c, const CharacterState& s);
    void draw_hierarchy(OpenCharacter& c);
    void draw_view(OpenCharacter& c);
    void draw_pose(OpenCharacter& c);
    void draw_chains(OpenCharacter& c);
    void draw_goals(OpenCharacter& c, const CharacterState& s, const std::string& joint);
    void draw_sockets(OpenCharacter& c);
    void draw_metrics(OpenCharacter& c);
    void draw_checks(OpenCharacter& c);

    const Contributions& known_;
    const ProjectSession& session_;
    const Preferences& preferences_;
    SaveFlow& saving_;
    DocumentSet documents_;
    ViewportPanel panel_;
    ViewportPanel::Result view_;
    CharacterShapes shapes_;
    bool mesh_ = true, grid_ = true, bones_only_ = true;
    std::string filter_, new_chain_, new_goal_, new_socket_;
};

}  // namespace mason::editor
