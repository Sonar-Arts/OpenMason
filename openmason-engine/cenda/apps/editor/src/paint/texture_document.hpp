// A texture: an .omt with its layers, its undo history, and how somebody looks at it. Without a window; the Texture Editor paints on it
// through a Painter (paint/painter.hpp).
#pragma once

#include "core/document.hpp"
#include "paint/layers.hpp"
#include "paint/noise.hpp"

#include "omformat/image.hpp"
#include "omformat/omo.hpp"

namespace mason::editor::paint {

// PNG or JPEG. Throws std::runtime_error.
Pixels read_picture(std::string_view bytes);
std::string write_png(const Pixels& pixels);
Pixels pixels_of(const cenda::omformat::RgbaImage& image);

// How far the canvas is zoomed and moved.
struct CanvasView {
    static constexpr float kLeast = 0.25f, kMost = 32.0f, kUsual = 8.0f, kStep = 1.2f;
    float zoom = kUsual, pan_x = 0, pan_y = 0;

    void set_zoom(float z) { zoom = std::clamp(z, kLeast, kMost); }
    void zoom_in() { set_zoom(zoom * kStep); }
    void zoom_out() { set_zoom(zoom / kStep); }
    void reset() { *this = {}; }
    static float zoom_to_fit(int width, int height, float panel_width, float panel_height);
    // This part of the canvas (u0, v0, u1, v1) in the middle, as large as fits.
    void frame(const std::array<float, 4>& uv, int width, int height, float panel_width, float panel_height);
    // The pixel under the mouse, also beside the canvas. x, y: where the canvas would be without having been moved.
    Point pixel(float mouse_x, float mouse_y, float x, float y) const {
        return {static_cast<int>(std::floor((mouse_x - x - pan_x) / zoom)), static_cast<int>(std::floor((mouse_y - y - pan_y) / zoom))};
    }
};

// The face of a model whose texture this is.
struct FaceBinding {
    int face = -1, material = -1;
    std::array<float, 4> uv{0, 0, 1, 1};
    MaskPtr mask;  // the face's outline; null: a rectangle
    MaskPtr base;  // what the layer had before
};

class TextureDocument final : public Document {
public:
    static constexpr std::string_view kExtension = ".omt";

    TextureDocument(std::string name, int width, int height);
    TextureDocument(std::string name, LayerStack layers);
    explicit TextureDocument(const fs::path& omt);  // throws std::runtime_error
    // A picture as something to paint on, stretched to this size. It has no file: the first save asks for one.
    static std::shared_ptr<TextureDocument> of_picture(const fs::path& picture, int width, int height);
    // The texture of a face, which is no file: what is painted on it goes to the model.
    static std::shared_ptr<TextureDocument> of_face(Pixels pixels, int face, int material, const std::array<float, 4>& uv, MaskPtr mask);

    std::string_view type() const override { return "omt"; }
    std::string title() const override;
    std::string bytes() const override;
    bool unsaved() const override { return !face_ && (touched_ || Document::unsaved()); }
    SaveResult save(bool over, std::string* error) override;
    SaveResult save_as(const fs::path& file, std::string* error) override;

    int width() const { return layers_.width(); }
    int height() const { return layers_.height(); }
    const LayerStack& layers() const { return layers_; }
    Pixels& canvas() const { return *layers_.active().pixels; }  // of the active layer
    Surface surface(Stroke* stroke = nullptr) const { return {canvas(), selection_.get(), stroke}; }
    std::uint64_t revision() const { return layers_.composite()->revision(); }  // of how it looks

    const SelectionPtr& selection() const { return selection_; }
    bool has_selection() const { return selection_ && !selection_->empty(); }
    void select(SelectionPtr s);
    std::function<void(const SelectionPtr& now)> on_select;  // another one

    CanvasView view;

    const std::optional<FaceBinding>& face() const { return face_; }
    void set_face_number(int face) { face_->face = face; }  // the same one, after an edit of the model
    // It got another texture, of another size maybe: its history is over.
    void replace_face(Pixels pixels, const std::array<float, 4>& uv, MaskPtr mask);

    // ---- Edits, each a step to undo
    // What was painted already, or is to be: it is put there. Nothing happens when nothing was recorded.
    bool commit(const std::string& label, std::shared_ptr<Stroke> stroke);
    // What stands for a transform that was confirmed; it changes the selection, too.
    void push(StepHistory::Step step);
    void clear_selected(const std::string& label);
    void add_layer(const std::string& name);
    void duplicate_layer(int i);
    void remove_layer(int i);
    void move_layer(int from, int to);
    void merge_layer_down(int i);
    // A picture as a new layer on top, in the middle; what is beyond the edge is lost. Where it lies.
    Box add_picture(const std::string& name, const Pixels& picture);
    // The layers of another texture, or all of it as one. Throws std::runtime_error when it has another size.
    void add_layers(const std::string& name, const LayerStack& from, bool flattened);
    // Over the part of the canvas that is the face's, stretched to it.
    void paint_face(const Pixels& picture);
    // Anything at all with the layers, also what is no step below. One step in any case; what it throws goes on, and they are as before.
    void change_layers(const std::string& label, const std::function<void(LayerStack&)>& what);
    // ---- No steps, as in the Java editor: they count as changes, but cannot be undone.
    void activate_layer(int i) { layers_.activate(i); }
    void rename_layer(int i, const std::string& name);
    void show_layer(int i, bool visible);
    void set_opacity(int i, float opacity);
    // A script changed the layers itself.
    LayerStack& layers_for_scripts() { return touched_ = true, layers_; }

private:
    void insert_layer(const std::string& label, int at, Layer layer);
    StepHistory& steps() { return static_cast<StepHistory&>(*history_); }

    LayerStack layers_;
    SelectionPtr selection_;
    std::optional<FaceBinding> face_;
    bool touched_ = false;
    // The file as it was read. What nobody changed is written as it was.
    std::string read_;
    cenda::omformat::omo::omt::Texture kept_;
    struct Read {
        PixelsPtr pixels;
        std::uint64_t revision;
    };
    std::vector<Read> as_read_;
};

}  // namespace mason::editor::paint
