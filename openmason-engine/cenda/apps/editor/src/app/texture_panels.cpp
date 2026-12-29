#include "app/texture_panels.hpp"

#include "app/cards.hpp"
#include "view/gl.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <optional>
#include <span>

namespace mason::editor {

namespace {

constexpr const char* kDragged = "LAYER_REORDER";
constexpr int kThumbnail = 64, kChecker = 8;
constexpr float kThumbnailShown = 48, kMostCard = 92, kMostColumn = 300;

constexpr int kPicture = 64;  // cells a side of the noise panel's
constexpr float kMostPicture = 200;

ImU32 color_of(ImGuiCol c, float alpha) {
    ImVec4 color = ImGui::GetStyleColorVec4(c);
    color.w = alpha;
    return ImGui::ColorConvertFloat4ToU32(color);
}

void tooltip(const std::string& text) {
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text.c_str());
}

void sign(const std::string& tip) {
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    tooltip(tip);
}

// ---- Layers

float card_height() {
    const float content = std::max(points(kThumbnailShown), ImGui::GetFrameHeightWithSpacing() * 2);
    return std::min(content + ImGui::GetStyle().WindowPadding.y * 2, points(kMostCard));
}

// The layer over a checkerboard, from the corner on: what a canvas that is not square leaves is checkerboard, too.
std::vector<paint::Color> thumbnail_of(const paint::Pixels& pixels) {
    const float side = static_cast<float>(kThumbnail);
    const float scale = std::min(side / static_cast<float>(pixels.width()), side / static_cast<float>(pixels.height()));
    const auto scaled = [&](int length) { return static_cast<int>(static_cast<float>(length) * scale); };
    const int width = scaled(pixels.width()), height = scaled(pixels.height());
    const auto from = [&](int at, int most) { return std::min(static_cast<int>(static_cast<float>(at) / scale), most - 1); };
    std::vector<paint::Color> out;
    out.reserve(static_cast<std::size_t>(kThumbnail * kThumbnail));
    for (int y = 0; y < kThumbnail; ++y) {
        for (int x = 0; x < kThumbnail; ++x) {
            const int back = (x / kChecker + y / kChecker) % 2 == 0 ? 204 : 153;
            const bool inside = x < width && y < height;
            const paint::Color c = inside ? pixels.at(from(x, pixels.width()), from(y, pixels.height())) : paint::kTransparent;
            const float alpha = static_cast<float>(paint::alpha(c)) / 255.0f;
            const auto over = [&](int v) { return static_cast<int>(static_cast<float>(v) * alpha + static_cast<float>(back) * (1.0f - alpha)); };
            out.push_back(paint::pack(over(paint::red(c)), over(paint::green(c)), over(paint::blue(c)), 255));
        }
    }
    return out;
}

void draw_thumbnail(unsigned texture) {
    const float size = points(kThumbnailShown);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Image(static_cast<ImTextureID>(texture), {size, size});
    ImGui::GetWindowDrawList()->AddRect(at, {at.x + size, at.y + size}, ImGui::GetColorU32(ImVec4(0.3f, 0.3f, 0.3f, 1)), 0, 0, points(1.5f));
}

// An eye, or a line where it is shut. True when it was pressed.
bool eye(bool open, float size) {
    const ImVec2 at = ImGui::GetCursorScreenPos(), middle{at.x + size * 0.5f, at.y + size * 0.5f};
    const bool pressed = ImGui::InvisibleButton("##visible", {size, size}), hovered = ImGui::IsItemHovered();
    tooltip(open ? "Hide layer" : "Show layer");
    ImDrawList* const list = ImGui::GetWindowDrawList();
    const float r = size * 0.28f, line = points(1.6f);
    if (open) {
        const ImU32 ink = color_of(ImGuiCol_HeaderActive, hovered ? 1.0f : 0.8f);
        list->AddCircle(middle, r, ink, 20, line);
        list->AddCircleFilled(middle, r * 0.42f, ink, 12);
    } else {
        list->AddLine({middle.x - r, middle.y}, {middle.x + r, middle.y}, color_of(ImGuiCol_TextDisabled, hovered ? 1.0f : 0.6f), line);
    }
    return pressed;
}

void draw_arrows(paint::TextureDocument& texture, int i) {
    const auto arrow = [&](const char* id, ImGuiDir to, bool possible, int place, const char* tip) {
        ImGui::BeginDisabled(!possible);
        const bool pressed = ImGui::ArrowButton(id, to);
        if (possible) tooltip(tip);
        ImGui::EndDisabled();
        if (pressed) texture.move_layer(i, place);
    };
    const int count = texture.layers().size();
    arrow("##up", ImGuiDir_Up, i < count - 1, i + 1, "Move layer up");
    ImGui::SameLine();
    arrow("##down", ImGuiDir_Down, i > 0, i - 1, "Move layer down");
}

void take_dropped(paint::TextureDocument& texture, int i) {
    if (!ImGui::BeginDragDropTarget()) return;
    if (const ImGuiPayload* dropped = ImGui::AcceptDragDropPayload(kDragged)) {
        if (const int from = *static_cast<const int*>(dropped->Data); from != i) texture.move_layer(from, i);
    }
    ImGui::EndDragDropTarget();
}

// ---- Noise

// Java rounds a half up.
std::string percent(float v) { return std::to_string(paint::java_round(v * 100)) + "%"; }

void divide() {
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
}

bool slider(const char* id, float& value) {
    ImGui::Spacing();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    return ImGui::SliderFloat(id, &value, 0, 1, "");
}

// One of several side by side, in the accent colour when it is the one.
bool segment(const char* label, bool on, float width) {
    if (!on) return ImGui::Button(label, {width, 0});
    const ImVec4 a = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
    return filled_button(label, {width, 0}, {a.x, a.y, a.z, 1}, {a.x, a.y, a.z, 0.85f}, {a.x, a.y, a.z, 0.7f});
}

std::optional<std::int64_t> whole_number(std::string_view text) {
    if (text.starts_with('+') && !text.starts_with("+-")) text.remove_prefix(1);
    std::int64_t out = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
    if (error != std::errc() || end != text.data() + text.size()) return {};
    return out;
}

// ---- Symmetry

struct Mode {
    paint::Mirror mode;
    const char *name, *tip;
};
constexpr Mode kModes[] = {{paint::Mirror::none, "None", "No symmetry"},
                           {paint::Mirror::horizontal, "Horizontal", "Mirror across horizontal axis (top/bottom)"},
                           {paint::Mirror::vertical, "Vertical", "Mirror across vertical axis (left/right)"},
                           {paint::Mirror::quadrant, "Quadrant", "Mirror in all four quadrants"}};

struct ToolBox {
    const char *label, *tool;
};
constexpr ToolBox kDrawing[] = {{"Pencil", "PencilTool"}, {"Brush", "BrushTool"}, {"Eraser", "EraserTool"}};
constexpr ToolBox kOther[] = {{"Fill Bucket", "FillTool"}, {"Line", "LineTool"}, {"Shapes", "ShapeTool"}};

// The name of a section on a box as wide as itself, with a bar in the accent colour before it and a line below.
void heading(const char* title) {
    const ImVec2 at = ImGui::GetCursorScreenPos(), text = ImGui::CalcTextSize(title);
    const float bar = points(4), pad = points(8), height = text.y + pad * 2;
    ImVec4 back = ImGui::GetStyleColorVec4(ImGuiCol_FrameBg);
    for (float* const c : {&back.x, &back.y, &back.z}) *c *= 0.85f;
    ImDrawList* const list = ImGui::GetWindowDrawList();
    list->AddRectFilled(at, {at.x + bar, at.y + height}, ImGui::GetColorU32(ImGuiCol_HeaderActive), points(2));
    list->AddRectFilled({at.x + bar, at.y}, {at.x + bar + text.x + pad * 2, at.y + height}, ImGui::GetColorU32(back), points(2));
    ImGui::SetCursorScreenPos({at.x + bar + pad, at.y + pad});
    ImGui::TextUnformatted(title);
    ImGui::SetCursorScreenPos({at.x, at.y + height});
    ImGui::Spacing();
    ImGui::Spacing();
    const ImVec2 line = ImGui::GetCursorScreenPos();
    list->AddLine(line, {line.x + ImGui::GetContentRegionAvail().x, line.y}, color_of(ImGuiCol_Separator, 0.6f), points(2));
    ImGui::Dummy({0, points(8)});
}

void end_section() {
    ImGui::Unindent();
    ImGui::Spacing();
    ImGui::Spacing();
}

void offset(const char* label, const std::string& tip, int& value) {
    ImGui::TextUnformatted(label);
    sign(tip);
    ImGui::SliderInt((std::string("##") + label).c_str(), &value, -100, 100, "%d px");
    ImGui::Spacing();
}

void tool_boxes(const char* title, std::span<const ToolBox> boxes, paint::Symmetry& s) {
    ImGui::TextDisabled("%s", title);
    ImGui::Indent();
    for (const ToolBox& b : boxes) {
        if (bool on = s.is_on_for(b.tool); ImGui::Checkbox(b.label, &on)) s.tools[b.tool] = on;
    }
    ImGui::Unindent();
}

}  // namespace

// ---- Layers ----------------------------------------------------------------------------------------------------------------------------

LayersPanel::~LayersPanel() {
    for (const Thumbnail& t : thumbnails_) {
        if (t.texture) glDeleteTextures(1, &t.texture);
    }
}

void LayersPanel::draw(paint::TextureDocument& texture) {
    ImGui::BeginChild("##layers_panel", {std::min(ImGui::GetContentRegionAvail().x, points(kMostColumn)), 0});
    draw_buttons(texture);
    ImGui::Separator();
    const int active = texture.layers().active_index();
    for (int i = texture.layers().size(); i-- > 0;) draw_layer(texture, i, i == active);
    ImGui::EndChild();
}

void LayersPanel::draw_buttons(paint::TextureDocument& texture) {
    const ImVec2 size{(ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3, 0};
    if (ImGui::Button("+ Add", size)) texture.add_layer("Layer " + std::to_string(texture.layers().size() + 1));
    ImGui::SameLine();
    const int active = texture.layers().active_index();
    if (ImGui::Button("Duplicate", size)) texture.duplicate_layer(active);
    ImGui::SameLine();
    ImGui::BeginDisabled(texture.layers().size() < 2);
    if (ImGui::Button("Delete", size)) texture.remove_layer(active);
    ImGui::EndDisabled();
}

void LayersPanel::draw_layer(paint::TextureDocument& texture, int i, bool active) {
    ImGui::PushID(i);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, points(4));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {points(8), points(8)});
    if (active) ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetColorU32(ImGuiCol_HeaderActive, 0.25f));
    ImGui::BeginChild(("##layer_" + std::to_string(i)).c_str(), {0, card_height()}, ImGuiChildFlags_Borders);
    if (!active && ImGui::IsWindowHovered()) {
        const ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
        ImGui::GetWindowDrawList()->AddRectFilled(at, {at.x + size.x, at.y + size.y}, ImGui::GetColorU32(ImVec4(0.5f, 0.5f, 0.5f, 0.15f)));
    }
    const paint::Layer layer = texture.layers().at(i);  // the buttons may put another one in its place
    draw_thumbnail(thumbnail(i, *layer.pixels));
    ImGui::SameLine();

    ImGui::BeginGroup();
    draw_name(texture, i, layer, active);
    ImGui::SameLine();
    if (eye(layer.visible, ImGui::GetFrameHeight())) texture.show_layer(i, !layer.visible);
    ImGui::SameLine();
    draw_arrows(texture, i);
    float opacity = layer.opacity * 100;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::SliderFloat("##opacity", &opacity, 0, 100, "%.0f%%")) texture.set_opacity(i, opacity / 100);
    tooltip("Layer opacity");
    ImGui::EndGroup();
    take_dropped(texture, i);
    draw_menu(texture, i);

    ImGui::EndChild();
    if (active) ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    ImGui::PopID();
}

// The name takes what the eye and the two arrows leave.
void LayersPanel::draw_name(paint::TextureDocument& texture, int i, const paint::Layer& layer, bool active) {
    const float height = ImGui::GetFrameHeight(), buttons = (height + ImGui::GetStyle().ItemSpacing.x) * 3;
    const float width = std::max(points(40), ImGui::GetContentRegionAvail().x - buttons);
    if (renaming_ == i) {
        ImGui::SetNextItemWidth(width);
        if (ImGui::InputText("##rename", &name_, ImGuiInputTextFlags_EnterReturnsTrue)) {
            texture.rename_layer(i, name_);
            renaming_ = -1;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) renaming_ = -1;
        return;
    }
    if (ImGui::Selectable(layer.name.c_str(), active, 0, {width, height})) texture.activate_layer(i);
    if (ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload(kDragged, &i, sizeof i, ImGuiCond_Once);
        ImGui::TextUnformatted(("Moving layer: " + layer.name).c_str());
        ImGui::EndDragDropSource();
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) begin_rename(i, layer.name);
}

void LayersPanel::draw_menu(paint::TextureDocument& texture, int i) {
    if (!ImGui::BeginPopupContextItem("layer_context")) return;
    const paint::Layer layer = texture.layers().at(i);
    if (ImGui::MenuItem("Rename")) begin_rename(i, layer.name);
    if (ImGui::MenuItem("Duplicate")) texture.duplicate_layer(i);
    if (ImGui::MenuItem("Delete", nullptr, false, texture.layers().size() > 1)) texture.remove_layer(i);
    ImGui::Separator();
    if (ImGui::MenuItem(layer.visible ? "Hide Layer" : "Show Layer")) texture.show_layer(i, !layer.visible);
    if (ImGui::MenuItem("Reset Opacity to 100%")) texture.set_opacity(i, 1);
    if (ImGui::MenuItem("Merge Down", nullptr, false, i > 0)) texture.merge_layer_down(i);  // not in the Java editor
    ImGui::EndPopup();
}

unsigned LayersPanel::thumbnail(int i, const paint::Pixels& pixels) {
    const auto place = static_cast<std::size_t>(i);
    if (place >= thumbnails_.size()) thumbnails_.resize(place + 1);
    Thumbnail& t = thumbnails_[place];
    if (t.texture && t.revision == pixels.revision()) return t.texture;
    if (!t.texture) glGenTextures(1, &t.texture);
    t.revision = pixels.revision();
    glBindTexture(GL_TEXTURE_2D, t.texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kThumbnail, kThumbnail, 0, GL_RGBA, GL_UNSIGNED_BYTE, thumbnail_of(pixels).data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return t.texture;
}

// ---- Noise Filter ----------------------------------------------------------------------------------------------------------------------

NoisePanel::NoisePanel() { take_seed(); }

void NoisePanel::take_seed() {
    settings_.seed = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    seed_ = std::to_string(settings_.seed);
}

void NoisePanel::draw(const std::shared_ptr<paint::TextureDocument>& texture) {
    if (preview_.active() && preview_.on().lock() != texture) preview_.cancel();
    ImGui::BeginChild("##noise_filter_panel");
    ImGui::Spacing();
    bool changed = draw_kind();
    divide();
    ImGui::TextUnformatted("Strength");
    ImGui::SameLine();
    ImGui::TextUnformatted(percent(settings_.strength).c_str());
    changed |= slider("##strength", settings_.strength);
    divide();
    changed |= draw_mode();
    divide();
    changed |= draw_seed();
    divide();
    changed |= draw_diffusion();
    divide();
    draw_picture();
    divide();
    draw_buttons(texture);
    ImGui::Spacing();
    if (changed && preview_.active()) preview_.update(settings_);
    ImGui::EndChild();
}

bool NoisePanel::draw_kind() {
    ImGui::TextUnformatted("Algorithm");
    sign("Simplex: Smooth, natural noise (improved algorithm)\nValue: Simpler interpolated noise\nWhite: Pure random static");
    ImGui::Spacing();
    const float width = (ImGui::GetContentRegionAvail().x - points(4)) / 3;
    bool changed = false;
    for (std::size_t i = 0; i < paint::NoiseSettings::kNames.size(); ++i) {
        const auto kind = static_cast<paint::NoiseSettings::Kind>(i);
        if (i > 0) ImGui::SameLine(0, points(2));
        if (segment(paint::NoiseSettings::kNames[i], settings_.kind == kind, width)) settings_.kind = kind, changed = true;
    }
    return changed;
}

bool NoisePanel::draw_mode() {
    ImGui::TextUnformatted("Mode");
    ImGui::Spacing();
    const float width = (ImGui::GetContentRegionAvail().x - points(2)) / 2;
    const bool before = settings_.gradient;
    if (segment("Uniform", !settings_.gradient, width)) settings_.gradient = false;
    ImGui::SameLine(0, points(2));
    if (segment("Gradient", settings_.gradient, width)) settings_.gradient = true;
    return settings_.gradient != before;
}

bool NoisePanel::draw_seed() {
    ImGui::TextUnformatted("Seed");
    sign("Controls the noise pattern. Click Randomize for a new pattern, or enter a seed value manually.");
    ImGui::Spacing();
    const float width = ImGui::GetContentRegionAvail().x;
    ImGui::TextUnformatted(("Current: " + std::to_string(settings_.seed)).c_str());
    ImGui::Spacing();
    bool changed = false;
    ImGui::SetNextItemWidth(width);
    if (ImGui::InputText("##seedInput", &seed_, ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_EnterReturnsTrue)) {
        if (const auto typed = whole_number(seed_)) settings_.seed = *typed, changed = true;
        else seed_ = std::to_string(settings_.seed);
    }
    tooltip("Enter a seed value and press Enter to apply");
    ImGui::Spacing();
    if (ImGui::Button("Randomize", {width, 0})) take_seed(), changed = true;
    return changed;
}

bool NoisePanel::draw_diffusion() {
    const auto head = [](const char* name, const char* tip, const std::string& value) {
        ImGui::TextUnformatted(name);
        sign(tip);
        ImGui::SameLine();
        ImGui::TextUnformatted(value.c_str());
    };
    head("Blur/Smoothing", "Applies blur to the generated noise pattern.\n0 = no blur, 1 = maximum blur", percent(settings_.blur));
    bool changed = slider("##blur", settings_.blur);
    ImGui::Spacing();
    if (!ImGui::CollapsingHeader("More Diffusions", ImGuiTreeNodeFlags_DefaultOpen)) return changed;
    ImGui::Indent();
    head("Octaves/Fractal",
         "Number of noise layers (Fractal Brownian Motion).\nHigher values create more detailed, complex patterns.",
         std::to_string(settings_.octaves));
    ImGui::Spacing();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    changed |= ImGui::SliderInt("##octaves", &settings_.octaves, 1, 8, "");
    ImGui::Spacing();
    ImGui::Spacing();
    head("Spread/Dispersion", "Controls contrast and value distribution.\n0 = flat/minimal spread, 1 = full range", percent(settings_.spread));
    changed |= slider("##spread", settings_.spread);
    ImGui::Spacing();
    ImGui::Spacing();
    head("Edge Softness", "Softens transitions between noise values.\n0 = sharp edges, 1 = very soft gradients", percent(settings_.softness));
    changed |= slider("##edgeSoftness", settings_.softness);
    ImGui::Unindent();
    return changed;
}

// Only what the algorithm, the mode and the seed make of it.
void NoisePanel::draw_picture() {
    ImGui::TextUnformatted("Preview");
    ImGui::Spacing();
    const float width = ImGui::GetContentRegionAvail().x, size = std::min(width, points(kMostPicture)), cell = size / static_cast<float>(kPicture);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - size) / 2);
    if (picture_.empty() || picture_of_.kind != settings_.kind || picture_of_.gradient != settings_.gradient || picture_of_.seed != settings_.seed) {
        const auto source = paint::NoiseSource::of(settings_.kind, settings_.seed);
        picture_of_ = settings_;
        picture_.clear();
        for (int y = 0; y < kPicture; ++y) {
            for (int x = 0; x < kPicture; ++x) {
                const int gray = std::clamp(static_cast<int>(paint::plain_noise(*source, settings_, x, y, kPicture, kPicture) * 255), 0, 255);
                picture_.push_back(IM_COL32(gray, gray, gray, 255));
            }
        }
    }
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList* const list = ImGui::GetWindowDrawList();
    for (int i = 0; i < kPicture * kPicture; ++i) {
        const float x = at.x + static_cast<float>(i % kPicture) * cell, y = at.y + static_cast<float>(i / kPicture) * cell;
        list->AddRectFilled({x, y}, {x + cell + 1, y + cell + 1}, picture_[static_cast<std::size_t>(i)]);
    }
    list->AddRect(at, {at.x + size, at.y + size}, IM_COL32(200, 200, 200, 255));
    ImGui::Dummy({size, size});
}

void NoisePanel::draw_buttons(const std::shared_ptr<paint::TextureDocument>& texture) {
    const ImVec2 size{(ImGui::GetContentRegionAvail().x - points(2)) / 2, 0};
    if (preview_.active()) {
        const bool accepts = success_button("Accept", size);
        ImGui::SameLine(0, points(2));
        const bool cancels = danger_button("Cancel", size);
        if (accepts) preview_.accept();
        else if (cancels) preview_.cancel();
        return;
    }
    if (!texture) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.5f);
    const bool starts = ImGui::Button("Start Preview", size);
    if (!texture) {
        ImGui::PopStyleVar();
        tooltip("No active layer selected");
    } else if (starts) {
        preview_.start(texture, settings_);
    }
}

// ---- Symmetry --------------------------------------------------------------------------------------------------------------------------

void draw_symmetry(paint::Symmetry& symmetry, int canvas_width, int canvas_height) {
    ImGui::Spacing();
    heading("Symmetry Mode");
    ImGui::Indent();
    ImGui::TextUnformatted("Select symmetry mode:");
    ImGui::Spacing();
    for (const Mode& m : kModes) {
        if (ImGui::RadioButton(m.name, symmetry.mode == m.mode)) symmetry.mode = m.mode;
        tooltip(m.tip);
    }
    end_section();
    if (symmetry.active()) {
        heading("Axis Position");
        ImGui::Indent();
        ImGui::TextUnformatted("Offset from center (pixels):");
        ImGui::Spacing();
        const auto middle = [](int length) { return "\nCanvas center: " + std::to_string(length / 2) + " pixels"; };
        offset("X Offset", "Horizontal offset from canvas center.\nNegative = left, Positive = right" + middle(canvas_width), symmetry.offset_x);
        offset("Y Offset", "Vertical offset from canvas center.\nNegative = up, Positive = down" + middle(canvas_height), symmetry.offset_y);
        end_section();

        heading("Display");
        ImGui::Indent();
        ImGui::Checkbox("Show Axis Lines", &symmetry.show_axes);
        sign("Display visual indicators showing the symmetry axes on the canvas.\n"
             "When enabled, you'll see lines marking the horizontal and/or vertical symmetry axes.");
        ImGui::Spacing();
        end_section();

        heading("Enabled Tools");
        ImGui::Indent();
        ImGui::TextUnformatted("Enable symmetry for these tools:");
        ImGui::Spacing();
        tool_boxes("Drawing Tools:", kDrawing, symmetry);
        ImGui::Spacing();
        tool_boxes("Other Tools:", kOther, symmetry);
        end_section();
    }
    ImGui::Separator();
    ImGui::Spacing();
    if (ImGui::Button("Reset to Defaults", {points(150), 0})) symmetry = {};
}

}  // namespace mason::editor
