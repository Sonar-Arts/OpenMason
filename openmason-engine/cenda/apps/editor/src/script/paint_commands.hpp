// Pixels: of the textures of faces, and of the texture that is open in the Texture Editor. Both only while an editor is there.
#pragma once

#include "paint/noise.hpp"
#include "paint/texture_document.hpp"
#include "script/model_commands.hpp"

#include <functional>
#include <map>

namespace mason::editor::script {

// What a noise op may say.
struct NoiseWish {
    Text generator;
    std::int64_t seed = 0;
    float strength = 0.5f, scale = 1.0f;
    bool gradient = false;
    float blur = 0;
    int octaves = 1;
    float spread = 0.5f, softness = 0;

    paint::NoiseSettings settings() const;
    void note(Object& op) const;
};

// Faces with the same material show the same picture, so what is painted by one shows on all of them.
class TextureCommands {
public:
    // live: the pictures of the model can be painted. False in a run without an editor, which has none.
    TextureCommands(ModelCommands& models, MeshDocument::Edit& edit, Trace& trace, bool live) : models_(models), edit_(edit), trace_(trace), live_(live) {}

    // One picture, and one material, for all of these faces, which have none yet.
    void create(const Text& part, const Ints& faces, int width, int height, const std::optional<Ints>& color, const Text& name);
    void set_pixels(const Text& part, int face, const Ints& flat);  // x, y, r, g, b, a, ...
    void fill(const Text& part, int face, const std::optional<Ints>& rect, const Ints& color);
    void rect(const Text& part, int face, const std::optional<Ints>& rect, const Ints& color, bool filled);
    void line(const Text& part, int face, paint::Point from, paint::Point to, const Ints& color);
    void flood(const Text& part, int face, paint::Point at, const Ints& color);
    void noise(const Text& part, int face, const NoiseWish& wish);
    void resize(const Text& part, int face, int width, int height);
    Value info(const Text& part, int face);
    Value region(const Text& part, int face, const paint::Box& at);

    void finish();  // the model gets what was painted

private:
    struct Target {
        PartRow part;
        std::int32_t face;  // of the model
        std::int32_t material;
        paint::Pixels& pixels;
    };
    using What = std::function<void(paint::Pixels& on, const paint::Writer& write)>;
    void need_live() const;
    std::optional<std::int32_t> material_of(std::int32_t face) const;  // one that has a picture
    paint::Pixels& pixels(std::int32_t material);
    Target target(const Text& part, int face);
    void paint(const Text& part, int face, const char* op, Object about, const What& what);
    void keep_size(std::int32_t face);  // it is this large because somebody said so

    ModelCommands& models_;
    MeshDocument::Edit& edit_;
    Trace& trace_;
    bool live_;
    std::map<std::int32_t, paint::Pixels> open_;  // by material, since this run looked at it
    std::map<std::int32_t, bool> painted_;
};

// The texture that was in front when the run began. It is painted on as with the mouse: beyond the layer's mask and the selection nothing happens.
// All that a run does there is one step in its own history.
class CanvasCommands {
public:
    CanvasCommands(std::shared_ptr<paint::TextureDocument> texture, Trace& trace) : texture_(std::move(texture)), trace_(trace) {}  // null: none is open

    // ---- On the active layer
    void set_pixels(const Ints& flat);
    void fill(const std::optional<Ints>& rect, const Ints& color);
    void rect(const std::optional<Ints>& rect, const Ints& color, bool filled);
    void ellipse(const std::optional<Ints>& rect, const Ints& color, bool filled);
    void outline(bool inside, const std::optional<Ints>& color);  // no color: a darker one of what is beside it
    void paint_grid(const std::vector<std::string>& rows, const std::vector<std::pair<std::string, std::string>>& legend, paint::Point at, bool clear_dots);
    void line(paint::Point from, paint::Point to, const Ints& color);
    void flood(paint::Point at, const Ints& color);
    void noise(const NoiseWish& wish);

    // ---- Layers
    void add_layer(const Text& name);
    void remove_layer(int i);
    void move_layer(int from, int to);
    void duplicate_layer(int i);
    void merge_down(int i);
    void set_layer(int i, const Flag& active, const Flag& visible, const Text& name, const Number& opacity);
    void export_png(const Text& path);  // written when the whole script went well

    Value info();
    Value layers();
    Value describe(const Whole& layer, const std::optional<Ints>& rect, int tolerance, int max_colors, bool rle, bool hex);  // no layer: the active one; -1: all together
    Value region(const paint::Box& at);

    std::vector<std::string> write_files();
    void finish();     // a step to undo, when something was done
    void roll_back();  // as it was before the run

private:
    struct Kept {  // the layers, and what was in them
        std::vector<paint::Layer> layers;
        std::vector<std::vector<paint::Color>> colors;
        int active = 0;
    };
    paint::TextureDocument& need();
    paint::LayerStack& change();  // to change something: what is there is kept first
    int need_layer(int i);
    using What = std::function<void(paint::Pixels& on, const paint::Surface& surface, const paint::Writer& write)>;
    void paint(const char* op, Object about, const What& what);
    static Kept keep(const paint::TextureDocument& t);
    static void put_back(paint::TextureDocument& t, const Kept& k);

    std::shared_ptr<paint::TextureDocument> texture_;
    Trace& trace_;
    std::optional<Kept> before_;
    std::vector<fs::path> exports_;
};

}  // namespace mason::editor::script
