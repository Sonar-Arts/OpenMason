// Colours as numbers and words, the ones that were used last, and palettes that are kept.
#pragma once

#include "core/preferences.hpp"
#include "paint/pixels.hpp"

namespace mason::editor::paint {

struct Hsv {
    float h = 0, s = 0, v = 0;  // h: 0 to 360, the others 0 to 1
};
Color from_hsv(const Hsv& c, int alpha);
Hsv to_hsv(Color c);
std::string to_hex(Color c);           // RRGGBBAA
Color from_hex(std::string_view text);  // also #RRGGBB, or the beginning of one; black when it is none

// Palettes by name, in the order they were made; one of them is in use.
class Palettes {
public:
    static constexpr const char* kFirst = "Default";
    struct Palette {
        std::string name;
        std::vector<Color> colors;
        friend bool operator==(const Palette&, const Palette&) = default;
    };

    Palettes();  // the first one, with the colours of DB32
    // As the preferences keep them, shared with the Java editor.
    static Palettes read(const Preferences& from);
    void write(Preferences& to) const;

    const std::vector<Palette>& all() const { return all_; }
    const Palette& active() const { return all_[active_]; }
    const std::vector<Color>& colors() const { return active().colors; }
    int chosen() const { return chosen_; }  // a colour of the active one; -1: none
    void choose(int i) { chosen_ = i >= 0 && i < static_cast<int>(colors().size()) ? i : -1; }

    bool activate(std::string_view name);
    // False when the name is blank or taken. Without colours it begins with those of DB32.
    bool create(std::string_view name, std::optional<std::vector<Color>> colors = {});
    bool remove(std::string_view name);  // not the last one
    void add(Color c);  // and chooses it
    void replace(int i, Color c);
    void erase(int i);
    void replace_all(std::vector<Color> colors) { own() = std::move(colors), chosen_ = -1; }

    static std::vector<Color> db32();

private:
    std::vector<Color>& own() { return all_[active_].colors; }
    std::vector<Palette> all_;
    std::size_t active_ = 0;
    int chosen_ = -1;
};

// A list of colours, as the preferences keep them.
std::vector<Color> read_colors(std::string_view text);
std::string write_colors(const std::vector<Color>& colors);

// The settings of the texture editor, by the Java editor's names.
namespace pref {
inline constexpr std::string_view kGridOpacity = "texture.editor.grid.opacity";                     // 0.5
inline constexpr std::string_view kNetOpacity = "texture.editor.cube.net.overlay.opacity";           // 0.5
inline constexpr std::string_view kTurnSpeed = "texture.editor.rotation.speed";                     // 0.5
inline constexpr std::string_view kSkipTransparent = "texture.editor.skip.transparent.paste";       // true
inline constexpr std::string_view kFillShapes = "texture.editor.shape.fill.mode";                   // true
inline constexpr std::string_view kColorHistory = "texture.editor.color.history";
inline constexpr std::string_view kPalettes = "texture.editor.palettes.json";
inline constexpr std::string_view kOnePalette = "texture.editor.palette";  // of a time when there was only one
inline constexpr std::string_view kColorColumn = "texture.editor.color.column.width";
}  // namespace pref

}  // namespace mason::editor::paint
