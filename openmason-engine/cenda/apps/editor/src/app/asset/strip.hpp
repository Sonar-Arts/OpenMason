// Something painted that can be pressed in several places: a row of pills, a card with its buttons. The Java editor's MortarRegion with
// MortarPainter and MortarTheme, on ImGui's draw list; lengths are at the standard font size, colours 0xAARRGGBB, both as there.
#pragma once

#include <imgui.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mason::editor::assetui {

using Argb = std::uint32_t;
Argb mix(Argb from, Argb to, float t);
Argb shade(Argb c, float by);        // above 0 towards white, below towards black
Argb alpha(Argb c, float a);         // with this alpha
Argb readable_on(Argb background);   // white or nearly black

struct StripTheme {  // of the ImGui style in use
    Argb surface, hover, accent, accent_hover, on_accent, text, dim, faint, border, strong, separator, badge, error, danger;
    static StripTheme now();
};

enum class Weight { regular, medium, bold };
enum class Align { left, center, right };
inline constexpr float kControl = 13, kLabel = 12, kCaption = 11;  // sizes of letters

class Painter {
public:
    Painter(ImDrawList* draw, ImVec2 origin, float scale) : theme(StripTheme::now()), draw_(draw), origin_(origin), scale_(scale) {}

    StripTheme theme;
    void fill(float x, float y, float w, float h, Argb c);
    void round(float x, float y, float w, float h, float radius, Argb c);
    void outline(float x, float y, float w, float h, float radius, float width, Argb c);
    // cy: the middle of the line.
    void text(std::string_view s, float x, float cy, Align align, Weight weight, float size, Argb c);
    void fit(std::string_view s, float x, float cy, float max_width, Weight weight, float size, Argb c);  // cut with "..."
    float measure(std::string_view s, Weight weight, float size) const;
    float badge(float x, float cy, std::string_view s);  // returns its width
    float badge_width(std::string_view s) const;
    void image(ImTextureID picture, float x, float y, float w, float h);  // hard pixels

private:
    friend class Strip;
    ImVec2 at(float x, float y) const { return {origin_.x + x * scale_, origin_.y + y * scale_}; }
    // The colour that looks as in the Java editor on what was filled there before. covers: it is a fill itself.
    ImU32 ink(Argb c, float x, float y, float w, float h, bool covers = false);
    struct Filled {
        float x = 0, y = 0, right = 0, bottom = 0;
        float color[3]{};  // multiplied by alpha
        float alpha = 0;
    };
    std::vector<Filled> filled_;
    ImDrawList* draw_;
    ImVec2 origin_;
    float scale_;
};

class Strip {
public:
    struct Ease {
        float hover = 0, press = 0, selected = 0;
    };
    using Paint = std::function<void(Painter& g, float x, float y, float w, float h, const Ease& s)>;
    void add(std::string id, float x, float y, float w, float h, Paint paint, bool selected = false);
    // Draws it at the cursor as one item. The ids of the parts the mouse is on, the last one added first; "" = none. A click counts when the
    // button goes down, as in Java.
    struct Use {
        std::string hovered, clicked, right;
    };
    Use draw(const char* id, float width, float height);

    // The same for a script, which paints each part itself in between: with no painter there is nothing to paint.
    struct Open {
        Use use;
        std::optional<Painter> painter;
        std::vector<Ease> eases;  // of each part
    };
    Open open(const char* id, float width, float height);
    static void close(Open& open);

    // For tests: the next time a strip with this id is drawn and has the part, it is pressed there.
    static void press_next(std::string id, std::string part, bool right = false);

    static float available();  // the width that is left

private:
    struct Part {
        std::string id;
        float x, y, w, h;
        Paint paint;
        bool selected;
    };
    std::vector<Part> parts_;
};

}  // namespace mason::editor::assetui
