// "Add Part": the shapes a part can begin as, over the left edge of the view. The Java editor's (ToolPaneRenderer), to its little drawings.
#include "app/mesh_workspace.hpp"

#include "app/cards.hpp"
#include "app/ui.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mason::editor {

namespace {

struct Shape {
    const char *name, *text;
};
constexpr Shape kShapes[] = {{"Cube", "Standard 6-face cube with quad topology"},
                             {"Pyramid", "4-sided pyramid with triangular faces and a quad base"},
                             {"Pane", "Flat single-face quad for thin surfaces like leaves or signs"},
                             {"Sprite", "Single-sided flat quad with one universal texture face"},
                             {"Cylinder", "Tube/column with rounded sides and capped ends"},
                             {"Cone", "Single-apex circular base with triangular sides"},
                             {"Sphere", "UV sphere built from latitude/longitude quads"},
                             {"Hemisphere", "Half-sphere dome with a flat circular base"},
                             {"Wedge", "Triangular prism with a sloped top"},
                             {"Torus", "Ring shape with major and minor radii"},
                             {"Cross", "Two perpendicular double-faced panes forming an X (foliage-style)"}};
static_assert(IM_ARRAYSIZE(kShapes) == MED_SHAPE_COUNT);

// Lines around a middle, s from it at the most.
struct Pencil {
    ImDrawList* list;
    ImVec2 middle;
    ImU32 color;
    float thick = points(1.4f);

    void line(float x0, float y0, float x1, float y1, float part = 1) const {
        list->AddLine({middle.x + x0, middle.y + y0}, {middle.x + x1, middle.y + y1}, color, thick * part);
    }
    void arc(float y, float rx, float ry, float from, float to, float part = 1) const {
        constexpr int pieces = 24;
        const float step = (to - from) / pieces;
        for (int i = 0; i < pieces; ++i) {
            const float a = from + step * static_cast<float>(i), b = a + step;
            line(rx * std::cos(a), y + ry * std::sin(a), rx * std::cos(b), y + ry * std::sin(b), part);
        }
    }
    void ellipse(float y, float rx, float ry, float part = 1) const { arc(y, rx, ry, 0, 2 * std::numbers::pi_v<float>, part); }
};

void draw_shape(int shape, const Pencil& p, float s) {
    constexpr float pi = std::numbers::pi_v<float>;
    switch (shape) {
        case MED_CUBE: {
            const float x = s * 0.425f, low = s * 0.15f, high = low - s * 0.6f, back = s * 0.3f, side = back * 0.7f;
            p.line(-x, low, x, low);
            p.line(x, low, x, high);
            p.line(x, high, -x, high);
            p.line(-x, high, -x, low);
            p.line(-x, high, -x + side, high - back);
            p.line(x, high, x + side, high - back);
            p.line(-x + side, high - back, x + side, high - back);
            p.line(x, low, x + side, low - back);
            p.line(x + side, low - back, x + side, high - back);
            break;
        }
        case MED_PYRAMID: {
            const float w = s * 0.7f, h = s * 0.35f, base = s * 0.4f, top = -s * 0.55f;
            const ImVec2 corners[] = {{0, base - h}, {w, base}, {0, base + h}, {-w, base}};
            for (int i = 0; i < 4; ++i) p.line(corners[i].x, corners[i].y, corners[(i + 1) % 4].x, corners[(i + 1) % 4].y);
            for (const ImVec2& c : corners) p.line(c.x, c.y, 0, top);
            break;
        }
        case MED_PANE: {
            const float x = s * 0.45f, y = s * 0.3f, skew = s * 0.25f;
            p.line(-x + skew, -y, x + skew, -y);
            p.line(x + skew, -y, x - skew, y);
            p.line(x - skew, y, -x - skew, y);
            p.line(-x - skew, y, -x + skew, -y);
            p.line(-x + skew, -y, x - skew, y, 0.6f);
            break;
        }
        case MED_SPRITE: {
            const float x = s * 0.55f, y = s * 0.375f;
            p.list->AddRect({p.middle.x - x, p.middle.y - y}, {p.middle.x + x, p.middle.y + y}, p.color, 0, p.thick);
            p.line(-x, -y, x, y, 0.5f);
            p.line(x, -y, -x, y, 0.5f);
            break;
        }
        case MED_CYLINDER: {
            const float x = s * 0.55f, y = s * 0.5f, flat = s * 0.18f;
            p.ellipse(-y, x, flat);
            p.arc(y, x, flat, 0, pi);
            p.line(-x, -y, -x, y);
            p.line(x, -y, x, y);
            break;
        }
        case MED_CONE: {
            const float x = s * 0.6f, flat = s * 0.18f, base = s * 0.45f, top = -s * 0.55f;
            p.line(-x, base, 0, top);
            p.line(x, base, 0, top);
            p.arc(base, x, flat, 0, pi);
            p.arc(base, x, flat, pi, 2 * pi, 0.5f);
            break;
        }
        case MED_SPHERE: {
            const float r = s * 0.6f;
            p.list->AddCircle(p.middle, r, p.color, 24, p.thick);
            p.ellipse(0, r, r * 0.35f, 0.6f);
            p.ellipse(0, r * 0.35f, r, 0.6f);
            break;
        }
        case MED_HEMISPHERE: {
            const float r = s * 0.6f, base = s * 0.25f;
            p.arc(base, r, r, pi, 2 * pi);
            p.ellipse(base, r, s * 0.18f);
            break;
        }
        case MED_WEDGE: {
            const float x = s * 0.375f, y = s * 0.35f, back = s * 0.25f;
            p.line(-x, y, x, y);
            p.line(-x, y, -x, -y);
            p.line(-x, -y, x, y);
            p.line(-x, y, -x + back, y - back);
            p.line(x, y, x + back, y - back);
            p.line(-x + back, y - back, x + back, y - back);
            break;
        }
        case MED_TORUS:
            p.ellipse(0, s * 0.7f, s * 0.28f);
            p.ellipse(0, s * 0.28f, s * 0.11f);
            break;
        case MED_CROSS: {
            const float r = s * 0.7f, cap = points(4);
            p.line(-r, -r, r, r);
            p.line(r, -r, -r, r);
            for (const float y : {-r, r}) p.line(-r, y, -r + cap, y, 0.6f), p.line(r, y, r - cap, y, 0.6f);
            break;
        }
        default: break;
    }
}

ImU32 faded(ImGuiCol c, float alpha) {
    ImVec4 color = ImGui::GetStyleColorVec4(c);
    color.w = alpha;
    return ImGui::GetColorU32(color);
}

// Words, line by line, a pixel more apart than ImGui has them.
void draw_words(ImDrawList* list, ImVec2 at, float width, std::string_view text, ImU32 color) {
    std::string line;
    const auto put = [&] {
        list->AddText(at, color, line.c_str());
        at.y += ImGui::GetTextLineHeight() + points(1);
    };
    while (!text.empty()) {
        const std::string word(text.substr(0, text.find(' ')));
        text.remove_prefix(std::min(text.size(), word.size() + 1));
        const std::string longer = line.empty() ? word : line + " " + word;
        if (!line.empty() && ImGui::CalcTextSize(longer.c_str()).x > width) {
            put();
            line = word;
        } else {
            line = longer;
        }
    }
    if (!line.empty()) put();
}

}  // namespace

void MeshWorkspace::draw_add_part_pane(OpenMesh& m) {
    ImDrawList* const list = ImGui::GetWindowDrawList();
    const float width = ImGui::GetContentRegionAvail().x, icon = points(40), pad = points(10), round = points(5);
    for (int i = 0; i < MED_SHAPE_COUNT; ++i) {
        const bool chosen = shape_ == i;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float text_x = at.x + icon + pad + points(6), text_width = width - icon - pad - points(12);
        const float words = ImGui::CalcTextSize(kShapes[i].text, nullptr, false, text_width).y;
        const float height = std::max(icon + pad * 2, pad + points(16) + words + pad + points(4));
        const ImVec2 end{at.x + width, at.y + height};
        if (chosen) {
            list->AddRectFilled(at, end, faded(ImGuiCol_HeaderActive, 0.2f), round);
            list->AddRect(at, end, faded(ImGuiCol_HeaderActive, 0.7f), round, points(1.2f));
            list->AddRectFilled({at.x, at.y + points(4)}, {at.x + points(3), end.y - points(4)}, faded(ImGuiCol_HeaderActive, 0.9f), points(1));
        } else {
            list->AddRectFilled(at, end, faded(ImGuiCol_FrameBg, 0.3f), round);
        }
        if (ImGui::InvisibleButton(kShapes[i].name, {width, height})) shape_ = i;
        if (ImGui::IsItemHovered() && !chosen) list->AddRectFilled(at, end, faded(ImGuiCol_HeaderHovered, 0.12f), round);
        draw_shape(i, {list, {at.x + pad + icon * 0.5f, at.y + height * 0.5f}, chosen ? faded(ImGuiCol_HeaderActive, 0.9f) : faded(ImGuiCol_Text, 0.5f)}, points(14));
        list->AddText({text_x, at.y + pad}, faded(ImGuiCol_Text, chosen ? 1.f : 0.85f), kShapes[i].name);
        draw_words(list, {text_x, at.y + pad + points(17)}, text_width, kShapes[i].text, ImGui::GetColorU32(ImGuiCol_TextDisabled));
        ImGui::Dummy({0, points(3)});
    }
    ImGui::Spacing();
    ImGui::Spacing();
    ImGui::TextDisabled("Name (optional)");
    ImGui::Spacing();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##add_part_name", &part_name_);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Leave blank to use shape name");
    ImGui::Spacing();
    ImGui::Spacing();
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, points(4));
    const bool add = primary_button("Add Part", {-1, points(30)});
    ImGui::PopStyleVar();
    if (add && !working()) add_part(m);
}

// Beside the others, a block and a half from the last.
void MeshWorkspace::add_part(OpenMesh& m) {
    const char* const shape = kShapes[shape_].name;
    std::string name = part_name_;
    name.erase(0, std::min(name.find_first_not_of(' '), name.size()));
    name.erase(name.find_last_not_of(' ') + 1);
    if (name.empty()) name = shape;
    std::string id;
    std::int32_t added = MED_NONE;
    const std::size_t before = m.state()->parts.size();
    const bool done = edit(m, std::string("Add ") + shape, [&](MeshDocument::Edit& e) {
        id = e.new_id();
        med_geometry geometry{};
        constexpr std::array<float, 3> size{1, 1, 1};
        if (e.check(med_shape(shape_, size.data(), &geometry)) != MED_OK) return;
        med_part part{};
        part.id = id.c_str();
        part.name = name.c_str();
        part.visible = 1;
        part.scale[0] = part.scale[1] = part.scale[2] = 1.f;
        part.position[0] = before > 0 ? static_cast<float>(before + 1) * 1.5f : 0;
        added = e.check(med_part_add(e.model(), &part, &geometry, e.change()));
    });
    pane_ = Pane::none;
    if (done && added >= 0) m.choose_part(id, false);
}

}  // namespace mason::editor
