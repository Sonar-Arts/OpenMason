// The Particles workspace: makes .omfx files, FX systems of emitters whose particles go through stacks of modules, and plays them while
// they are edited. Its panels are the Java editor's (particles/ParticleEditorWorkspace, FxEditorPanels, FxEffectInspector, FxGraphPanel),
// function by function.
#pragma once

#include "app/document_header.hpp"
#include "app/fx_export_window.hpp"
#include "app/node_canvas.hpp"
#include "app/save_flow.hpp"
#include "app/workspaces.hpp"
#include "fx/fx_document.hpp"
#include "fx/player.hpp"
#include "view/fx_view.hpp"

namespace mason::editor {

// An open FX system, what is chosen in it, and how it plays.
struct OpenFx final : fx::FxDocument {
    explicit OpenFx(const fs::path& file) : FxDocument(file) { check_choice(); }
    explicit OpenFx(fx::omfx::Document content) : FxDocument(std::move(content)) { check_choice(); }

    // Does it; what is refused becomes the message, and false.
    bool attempt(const std::function<void()>& what);
    void check_choice();  // after an edit: there is always an emitter chosen, and nobody mutes one that is gone
    const fx::omfx::Emitter* chosen_emitter() const { return emitter(chosen); }
    bool silent(const std::string& emitter) const;  // in the preview

    bool preset = false;
    // A preset nobody has edited or saved: the next one takes its place.
    bool untouched() const { return preset && path().empty() && !history().can_undo() && !history().can_redo(); }
    std::string chosen;
    std::set<std::string> muted, soloed;
    std::string error, note;  // they stay until somebody has read them

    // Its preview. The picture is made when it is first shown.
    fx::Player player{FxView::runs_gpu_effects()};
    std::unique_ptr<FxView> picture;
    std::string no_picture;   // why there is none
    float frame_in = -1;   // seconds until it is brought into view by itself
    bool reload = false;   // its picture files

    NodeCanvas canvas;
    std::string graph_node;       // the one the menu is for
    CanvasPoint menu_at;
    std::optional<fx::ModuleRef> graph_shown;
};

class FxWorkspace final : public Workspace {
public:
    static constexpr const char* kId = "particles";
    static constexpr int kLayoutVersion = 1;
    static constexpr const char *kSystem = "FX System###particles.system", *kPreview = "FX Preview###particles.preview", *kStack = "Emitter Stack###particles.stack",
                                *kGraph = "FX Graph###particles.graph", *kParameters = "FX Parameters###particles.parameters", *kSprites = "FX Sprites###particles.sprites";
    static constexpr const char* kFirstPreset = "campfire";

    FxWorkspace(const Contributions& known, const GameTargets& targets, SaveFlow& saving, FileDialog& dialog, std::function<fs::path()> folder);
    ~FxWorkspace() override;

    OpenFx* active() const { return static_cast<OpenFx*>(documents_.active()); }
    void ensure();  // the first preset when nothing is open
    void create(const std::string& preset);
    void drop(const std::vector<fs::path>& files);  // pictures go into what is open
    void export_active();
    FxExportWindow& export_window() { return export_; }

    HeaderActions header_actions;                        // of the row above its panels
    std::function<bool(const fs::path&)> open_path;  // as the editor opens files

    void build_layout(ImGuiID dock_space, ImVec2 size) override;
    std::vector<std::string> panels() const override { return {kPreview, kSystem, kStack, kGraph, kParameters, kSprites}; }
    std::vector<JavaPanel> java_panels() const override;
    void draw_toolbar() override;
    void draw_panels(float seconds, bool shown) override;
    bool open_file(const fs::path& file, std::string* error) override;
    DocumentSet* documents() override { return &documents_; }

private:
    void add(std::shared_ptr<OpenFx> d);
    std::shared_ptr<OpenFx> shared(const OpenFx& d) const;
    static bool embed(OpenFx& d, const fs::path& file, std::string* name = nullptr);
    void pick_picture(OpenFx& d, std::function<void(OpenFx&, const fs::path&)> chosen);

    // fx_workspace.cpp
    static void draw_messages(OpenFx& d);
    static void draw_preview(OpenFx& d, float seconds);
    static void draw_controls(OpenFx& d);
    void draw_library();
    // fx_panels.cpp
    void draw_system(OpenFx& d);
    void draw_emitter_name(OpenFx& d, const fx::omfx::Emitter& e);
    void draw_parameters(OpenFx& d);
    static void draw_parameter(OpenFx& d, const fx::omfx::Parameter& p);
    void draw_events(OpenFx& d);
    void draw_light(OpenFx& d);
    void draw_section(OpenFx& d, const char* section, const std::function<Value()>& fresh, const char* cannot_add);
    bool draw_entry(OpenFx& d, const std::string& section, int index, const Value& entry);  // true: it was removed
    std::optional<Value> draw_value(const OpenFx& d, const std::string& key, const Value& value, std::string_view section);
    void draw_sprites(OpenFx& d);
    void draw_thumbnail(const fx::omfx::EmbeddedSprite& s);
    // fx_stack.cpp
    void draw_stack(OpenFx& d);
    static void draw_emitter(OpenFx& d, const fx::omfx::Emitter& e);
    void draw_stage(OpenFx& d, fx::omfx::Stage stage);
    void draw_add_module(OpenFx& d, fx::omfx::Stage stage, const std::vector<fx::omfx::Module>& stack);
    void draw_events_of(OpenFx& d, const std::string& emitter);
    void draw_attributes(OpenFx& d);
    bool draw_builtin(const std::string& module);
    void draw_initialize();
    void draw_lifetime();
    void draw_render(OpenFx& d);
    void draw_textures(OpenFx& d);
    void draw_sub_emitters(const OpenFx& d);
    fx::omfx::Effect& change();  // the effect of this frame, to be edited
    void browse(OpenFx& d);      // for a picture of the effect's
    void later(std::function<void()> what) { after_.push_back(std::move(what)); }
    // fx_graph.cpp
    static void open_graph(OpenFx& d, const std::optional<fx::ModuleRef>& at);
    void draw_graph(OpenFx& d);
    static void draw_canvas(OpenFx& d, const fx::GraphDraft& draft, ImVec2 size);
    static void draw_graph_menu(OpenFx& d);
    void draw_node(OpenFx& d, const fx::DraftNode& n);
    static void draw_curve(OpenFx& d, const fx::DraftNode& n);

    SaveFlow& saving_;
    FileDialog& dialog_;
    std::function<fs::path()> folder_;
    DocumentSet documents_;
    FxExportWindow export_;
    int shown_in_ = -2;  // the last frame it was shown in

    fx::omfx::Migration library_;  // of version 1: which of its effects is opened is asked
    std::string library_name_;
    bool ask_library_ = false;

    std::string renaming_, new_name_;
    std::string new_parameter_, new_attribute_;
    int new_parameter_type_ = 0, new_attribute_type_ = 0;
    std::string text_, text_for_;  // what is typed into an entry
    float track_left_ = 0, track_right_ = 0;

    // Of the emitter stack, while it is drawn: the effect, and what this frame changed in it. All of that is one edit.
    fx::omfx::Effect effect_;
    std::optional<fx::omfx::Effect> changed_;
    std::vector<std::function<void()>> after_;  // what waits for that edit
    std::string effect_name_, effect_name_of_, new_texture_;
    std::string node_id_, node_id_of_;

    struct Thumbnail {
        unsigned texture = 0;  // 0: it cannot be read
        int width = 0;
        fx::omfx::Bytes bytes;
    };
    std::map<std::string, Thumbnail> thumbnails_;
};

}  // namespace mason::editor
