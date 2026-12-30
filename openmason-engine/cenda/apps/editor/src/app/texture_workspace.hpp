// The Texture Editor: paints .omt textures and the faces of models. The painting itself is paint/painter.hpp; this is the Java editor's
// screen around it: its menu bar, the options of the tool, colours and tools at the left, the canvas, and three panels at the right.
#pragma once

#include "app/file_dialog.hpp"
#include "app/save_flow.hpp"
#include "app/texture_canvas.hpp"
#include "app/texture_color.hpp"
#include "app/texture_dialogs.hpp"
#include "app/texture_panels.hpp"
#include "app/texture_tools.hpp"
#include "app/workspaces.hpp"

namespace mason::editor {

class TextureWorkspace final : public Workspace {
public:
    static constexpr const char* kId = "texture";
    static constexpr int kLayoutVersion = 1;
    static constexpr const char *kCanvas = "Canvas###texture.canvas", *kLayers = "Layers###texture.layers", *kNoise = "Noise Filter###texture.noise",
                                *kSymmetry = "Symmetry###texture.symmetry";

    TextureWorkspace(Preferences& preferences, SaveFlow& saving, FileDialog& dialog);

    // ---- What is open
    paint::TextureDocument* active() const { return static_cast<paint::TextureDocument*>(documents_.active()); }
    std::shared_ptr<paint::TextureDocument> shared() const;  // the active one
    paint::Painter& painter() { return painter_; }
    void create(int width, int height);
    void ensure();  // an empty one when nothing is open
    void add(std::shared_ptr<paint::TextureDocument> texture);
    void close_face(const paint::TextureDocument& texture);  // its model has let go of it
    void let_go(const std::vector<std::shared_ptr<Document>>& which);  // closes them without asking
    // What is painted is no step yet: in the middle of a stroke, or noise that is tried.
    bool unsettled() const { return painter_.painting() || noise_.preview().active(); }
    void settle();  // ends that, and what floats over the texture
    const paint::Palettes& palettes() const { return colors_.palettes(); }
    void set_palettes(paint::Palettes palettes) { colors_.set_palettes(std::move(palettes)); }

    // ---- Commands. Each does nothing when there is nothing for it to do.
    void ask_for_new() { new_.open(); }
    void open_texture();
    void import_picture();
    void export_png();
    void export_omt();
    void drop(const std::vector<fs::path>& files);
    void close_active();
    bool any() const { return active() != nullptr; }
    bool& shows_grid() { return grid_; }
    void show_all_panels() { shows_colors_ = shows_layers_ = shows_noise_ = shows_symmetry_ = true; }
    const TextureCanvas& canvas() const { return canvas_; }
    // Preferences changed: what the tools take from them is read again.
    void read_preferences();

    // Given by the editor.
    std::function<void(const std::string&)> say;
    std::function<std::string(const char*)> key_of;  // a command's key, "" for none
    std::function<void(const char*)> run;            // a command
    std::function<fs::path()> folder;                // where dialogs begin
    std::function<void()> on_home, on_quit, on_about;
    std::function<void(const paint::TextureDocument&)> on_face_closed;  // by somebody, before it goes
    std::function<void(const paint::TextureDocument&, int width, int height)> on_resize_face;
    // What plugins add to "Tools"; none: there is no such menu.
    struct PluginEntry {
        std::string title;
        bool divided = false, needs_texture = true;
        std::function<void()> run;
    };
    std::function<std::vector<PluginEntry>()> plugin_entries;

    void build_layout(ImGuiID dock_space, ImVec2 size) override;
    std::vector<std::string> panels() const override { return {kCanvas, kLayers, kNoise, kSymmetry}; }
    std::vector<JavaPanel> java_panels() const override;
    void draw_toolbar() override;
    float draw_beside(float height) override;
    float footer_height() const override;
    void draw_footer() override;
    void draw_panels(float seconds, bool shown) override;
    bool open_file(const fs::path& file, std::string* error) override;
    DocumentSet* documents() override { return &documents_; }
    void close_documents() override { let_go(std::vector(documents_.all())); }

private:
    struct Style;  // the editor's darker look, for as long as it lives

    void follow();  // the painter paints on what is in front
    void draw_menus();
    void draw_file_menu();
    void draw_edit_menu();
    void draw_view_menu();
    void draw_tools_menu();
    void draw_tabs();
    void draw_nothing_open();
    void draw_canvas();
    void draw_dialogs();
    void draw_splitter(float height);
    void close(const std::vector<std::shared_ptr<Document>>& which);
    std::string shortcut(const char* command) const { return key_of ? key_of(command) : ""; }

    Preferences& preferences_;
    SaveFlow& saving_;
    FileDialog& dialog_;
    DocumentSet documents_;
    paint::Painter painter_;
    TextureCanvas canvas_;
    ColorColumn colors_;
    ToolStrip strip_;
    LayersPanel layers_;
    NoisePanel noise_;
    NewTextureDialog new_;
    ExportTextureDialog export_;
    ImportLayersDialog import_;
    ResizeFaceDialog resize_;

    bool grid_ = true, shows_colors_ = true, shows_layers_ = true, shows_noise_ = false, shows_symmetry_ = false;
    bool noise_was_shown_ = false, symmetry_was_shown_ = false, was_shown_ = false;
    float grid_opacity_ = 0.5f, column_ = 320;
    int untitled_ = 1;
    std::string status_ = "Ready";  // what the last file dialog led to
    const Document *tab_shown_ = nullptr, *tab_asked_ = nullptr;
};

}  // namespace mason::editor
