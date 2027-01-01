// What painted documents share (native/ui_host/paint_objects.hpp): an .omt becomes one picture, and the same bytes one object.
#include "editor_uidoc_files.hpp"
#include "paint/texture_document.hpp"
#include "ui_host/paint_objects.hpp"

#include <functional>

using namespace mason::ui::host;
using namespace mason::editor::uidoc::test;
namespace author = mason::ui::author;
using cenda::omformat::RgbaImage;

namespace {

struct Layer {
    bool visible;
    const char* opacity;
    int width, height;
    std::function<std::uint32_t(int, int)> color;  // 0xAARRGGBB
};

// An archive of the Texture Editor, bottom layer first.
author::Bytes omt(int width, int height, const std::vector<Layer>& layers) {
    std::string manifest = R"({"version":"1.0","canvasSize":{"width":)" + std::to_string(width) + R"(,"height":)" + std::to_string(height) + R"(},"layers":[)";
    author::Entries files;
    for (std::size_t i = 0; i < layers.size(); i++) {
        const Layer& l = layers[i];
        RgbaImage image{l.width, l.height, {}};
        for (int y = 0; y < l.height; y++)
            for (int x = 0; x < l.width; x++)
                for (const int shift : {16, 8, 0, 24}) image.pixels.push_back(static_cast<unsigned char>(l.color(x, y) >> shift));
        const std::string file = "layer_" + std::to_string(i) + ".png";
        manifest += std::string(i == 0 ? "" : ",") + R"({"name":"l)" + std::to_string(i) + R"(","visible":)" + (l.visible ? "true" : "false") + R"(,"opacity":)" + l.opacity + R"(,"dataFile":")" + file + "\"}";
        files.put(file, author::Bytes(mason::editor::paint::write_png(mason::editor::paint::pixels_of(image))));
    }
    files.put("manifest.json", author::Bytes(manifest + R"(],"activeLayerIndex":0})"));
    return author::Bytes(author::write_zip(files));
}

std::vector<int> pixel(const TexturePtr& t, std::size_t i) {
    const RgbaImage all = pixels_of(*t);
    return {all.pixels.begin() + static_cast<std::ptrdiff_t>(i * 4), all.pixels.begin() + static_cast<std::ptrdiff_t>(i * 4 + 4)};
}

void layers_are_straight_alpha_over_each_other() {
    const TexturePtr t = texture_from(omt(2, 1, {{true, "1.0", 2, 1, [](int, int) { return 0xFFFF0000u; }},
                                                 {true, "0.5", 2, 1, [](int x, int) { return x == 0 ? 0x800000FFu : 0xFF00FF00u; }}}));
    CHECK(t != nullptr);
    if (t == nullptr) return;
    CHECK((pixel(t, 0) == std::vector<int>{191, 0, 64, 255}));   // 128/255 * 0.5 = 0.251; red * 0.749 + blue * 0.251
    CHECK((pixel(t, 1) == std::vector<int>{128, 128, 0, 255}));  // an opaque layer at 50 %: half red, half green
}

void layers_of_another_size_are_scaled_and_hidden_ones_leave_nothing() {
    const TexturePtr t = texture_from(omt(4, 2, {{true, "1.0", 2, 1, [](int x, int) { return x == 0 ? 0xFFFF0000u : 0xFF0000FFu; }}}));
    CHECK(t != nullptr && t->width == 4 && pixel(t, 0)[0] == 255 && pixel(t, 3)[2] == 255);
    const TexturePtr hidden = texture_from(omt(5, 3, {{false, "1.0", 5, 3, [](int, int) { return 0xFFFFFFFFu; }}}));
    CHECK(hidden != nullptr && hidden->width == 5 && hidden->height == 3 && pixel(hidden, 0)[3] == 0);  // transparent, not missing
}

void the_same_bytes_are_one_object() {
    const std::string font = content_of(mason::editor::fs::path(UI_DOCUMENTS).parent_path() / "fonts/JetBrainsMono-Regular.ttf");
    const Typeface face = typeface_of(author::Bytes(font));
    CHECK(face != nullptr && face == typeface_of(author::Bytes(font)));
    CHECK(typeface_of(author::Bytes("no font")) == nullptr);

    const auto art = [](std::uint32_t color) { return omt(1, 1, {{true, "1.0", 1, 1, [color](int, int) { return color; }}}); };
    const TexturePtr red = texture_from(art(0xFFFF0000u));
    CHECK(red != nullptr && red == texture_from(art(0xFFFF0000u)) && red != texture_from(art(0xFF00FF00u)));
}

}  // namespace

int main() {
    if (paint_problem().empty()) {
        layers_are_straight_alpha_over_each_other();
        layers_of_another_size_are_scaled_and_hidden_ones_leave_nothing();
        the_same_bytes_are_one_object();
    }
    if (failures == 0) std::puts("editor_uidoc_shared_objects: ok");
    return failures == 0 ? 0 : 1;
}
