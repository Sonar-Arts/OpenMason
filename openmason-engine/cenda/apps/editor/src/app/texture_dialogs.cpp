#include "app/texture_dialogs.hpp"

#include "app/cards.hpp"

#include <algorithm>

namespace mason::editor {

namespace {

constexpr const char *kNew = "New Texture##newTexture", *kExport = "Export Format##exportFormat", *kImport = "Import OMT File##importOmt",
                     *kResize = "Resize Face Texture##FaceTextureResizeDialog";
constexpr int kMostSide = 4096, kMostFaceSide = 1024;
constexpr float kLabel = 70, kField = 140, kPreview = 80;

// True while it is there to be drawn into.
bool begin(const char* id, float width, bool open) {
    if (!open) return false;
    if (!ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id);
    return begin_dialog(id, width);
}

void end(bool closes) {
    if (closes) ImGui::CloseCurrentPopup();
    end_dialog();
}

ImU32 accent(float alpha) {
    ImVec4 c = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
    c.w = alpha;
    return ImGui::ColorConvertFloat4ToU32(c);
}

void to_the_middle(const std::string& text, float width) { ImGui::SetCursorPosX((width - ImGui::CalcTextSize(text.c_str()).x) / 2); }

// Twice, half a pixel apart: that is its bold.
void title(const char* text, float width) {
    to_the_middle(text, width);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::TextUnformatted(text);
    ImGui::GetWindowDrawList()->AddText({at.x + 0.5f, at.y}, ImGui::GetColorU32(ImGuiCol_Text), text);
}

void dim_in_the_middle(const char* text, float width) {
    to_the_middle(text, width);
    ImGui::TextDisabled("%s", text);
}

// Brightest in the middle.
void fading_line(float width) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float right = at.x + width - ImGui::GetStyle().WindowPadding.x * 2, middle = (at.x + right) / 2;
    const ImU32 bright = accent(0.3f), none = accent(0);
    ImDrawList* const list = ImGui::GetWindowDrawList();
    list->AddRectFilledMultiColor(at, {middle, at.y + 1}, none, bright, bright, none);
    list->AddRectFilledMultiColor({middle, at.y}, {right, at.y + 1}, bright, none, none, bright);
    ImGui::Dummy({0, 1});
}

void side(const char* label, const char* id, int& value) {
    ImGui::TextDisabled("%s", label);
    ImGui::SameLine(points(kLabel));
    ImGui::SetNextItemWidth(points(kField));
    ImGui::InputInt(id, &value, 1, 16);
}

// The shape of the canvas, with its size below.
void shape(int width, int height) {
    const float room = points(kPreview), scale = std::min(room / static_cast<float>(width), room / static_cast<float>(height));
    const ImVec2 corner = ImGui::GetCursorScreenPos(), size{static_cast<float>(width) * scale, static_cast<float>(height) * scale};
    const ImVec2 at{corner.x + (room - size.x) / 2, corner.y + (room - size.y) / 2}, end{at.x + size.x, at.y + size.y};
    const ImVec4 back = ImGui::GetStyleColorVec4(ImGuiCol_FrameBg);
    const auto lighter = [&](float by) { return ImGui::ColorConvertFloat4ToU32({back.x + by, back.y + by, back.z + by, 1}); };
    const ImU32 checks[]{lighter(0.05f), lighter(0.12f)};
    ImDrawList* const list = ImGui::GetWindowDrawList();
    const float check = points(6);
    // Which shade comes from where it is, to the last bit as in the Java editor: two rows can come out the same.
    for (float y = at.y; y < end.y; y += check) {
        for (float x = at.x; x < end.x; x += check) {
            const int place = static_cast<int>((x - at.x) / check) + static_cast<int>((y - at.y) / check);
            list->AddRectFilled({x, y}, {std::min(x + check, end.x), std::min(y + check, end.y)}, checks[place % 2]);
        }
    }
    list->AddRect(at, end, accent(0.5f));
    ImGui::Dummy({room, room});
    const std::string text = std::to_string(width) + "x" + std::to_string(height);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (room - ImGui::CalcTextSize(text.c_str()).x) / 2);
    ImGui::TextDisabled("%s", text.c_str());
}

void option(const char* label, const char* what, bool& chosen, bool value) {
    if (ImGui::RadioButton(label, chosen == value)) chosen = value;
    ImGui::Indent();
    ImGui::TextWrapped("%s", what);
    ImGui::Unindent();
    ImGui::Spacing();
}

}  // namespace

void NewTextureDialog::draw() {
    if (!begin(kNew, 360, open_)) return;
    const float width = ImGui::GetWindowWidth();
    ImGui::Spacing();
    title("New Texture", width);
    ImGui::Dummy({0, points(2)});
    dim_in_the_middle("Set the canvas dimensions for your new texture.", width);
    ImGui::Dummy({0, points(6)});
    fading_line(width);
    ImGui::Dummy({0, points(8)});

    ImGui::SetCursorPosX((width - points(kLabel + kField + 16 + 20 + kPreview)) / 2);
    ImGui::BeginGroup();
    side("Width", "##tex_w", width_);
    ImGui::Dummy({0, points(4)});
    side("Height", "##tex_h", height_);
    ImGui::Dummy({0, points(8)});
    width_ = std::clamp(width_, 1, kMostSide), height_ = std::clamp(height_, 1, kMostSide);
    ImGui::TextDisabled("%d x %d  (%d px)", width_, height_, width_ * height_);
    ImGui::EndGroup();
    ImGui::SameLine(0, points(20));
    ImGui::BeginGroup();
    shape(width_, height_);
    ImGui::EndGroup();
    ImGui::Dummy({0, points(8)});
    fading_line(width);
    ImGui::Dummy({0, points(6)});

    DialogButtons buttons;
    const bool creates = buttons.primary("Create", true, DialogButtons::Enter::while_typing), cancels = buttons.cancel();
    end(creates || cancels);
    if (creates || cancels) open_ = false;
    if (creates && on_create) on_create(width_, height_);
}

void ExportTextureDialog::draw() {
    if (!begin(kExport, 380, open_)) return;
    ImGui::TextUnformatted("Choose export format:");
    ImGui::Spacing();
    option("PNG Image", "Export flattened image (all visible layers combined)", png_, true);
    option("OMT Project", "Export project with all layers preserved", png_, false);
    ImGui::Separator();
    ImGui::Spacing();
    DialogButtons buttons;
    const bool exports = buttons.primary("Export"), cancels = buttons.cancel();
    end(exports || cancels);
    if (exports || cancels) open_ = false;
    if (exports && on_export) on_export(png_);
}

void ImportLayersDialog::draw() {
    constexpr float kWidth = 480;
    if (!begin(kImport, kWidth, open_)) return;
    // In the middle of the least width, though the buttons can make it wider: as in the Java editor.
    const float width = points(kWidth);
    ImGui::Spacing();
    title("Import .OMT File", width);
    ImGui::Spacing();
    const std::string name = to_utf8(file_.filename());
    to_the_middle(name, width);
    ImGui::PushStyleColor(ImGuiCol_Text, accent(1));
    ImGui::TextUnformatted(name.c_str());
    ImGui::PopStyleColor();
    ImGui::Spacing();
    ImGui::Spacing();
    dim_in_the_middle("How would you like to import this file?", width);
    ImGui::Spacing();
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::Spacing();
    DialogButtons buttons;
    const bool all = buttons.primary("Import All Layers");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Add each layer separately with original names");
    const bool flattened = buttons.plain("Flatten to Single Layer");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Combine all layers into one new layer");
    const bool cancels = buttons.cancel(), closes = all || flattened || cancels;
    end(closes);
    if (closes) open_ = false;
    if ((all || flattened) && on_import) on_import(file_, flattened);
}

void ResizeFaceDialog::draw() {
    if (!begin(kResize, 280, open_)) return;
    ImGui::TextUnformatted(("Face " + std::to_string(face_)).c_str());
    ImGui::Separator();
    ImGui::TextUnformatted("New dimensions (pixels):");
    for (const auto& [label, value] : {std::pair{"Width", &width_}, std::pair{"Height", &height_}}) {
        ImGui::SetNextItemWidth(points(120));
        ImGui::InputInt(label, value);
        *value = std::clamp(*value, 1, kMostFaceSide);
    }
    ImGui::Spacing();
    ImGui::TextDisabled("Nearest-neighbor scaling preserves pixel art.");
    ImGui::TextDisabled("Size range: 1 to %d px.", kMostFaceSide);
    DialogButtons buttons;
    const bool applies = buttons.primary("Apply", true, DialogButtons::Enter::while_typing), cancels = buttons.cancel();
    end(applies || cancels);
    if (applies || cancels) open_ = false;
    if (applies && on_resize) on_resize(width_, height_);
}

}  // namespace mason::editor
