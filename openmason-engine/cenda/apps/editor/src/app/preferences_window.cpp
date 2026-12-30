#include "app/preferences_window.hpp"

#include "app/cards.hpp"
#include "app/preference_rows.hpp"
#include "app/ui.hpp"
#include "paint/palette.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace mason::editor {

namespace {

constexpr const char* kTitle = "Preferences";
// The Java editor's measures.
constexpr float kSidebar = 170, kWidth = 800, kHeight = 600, kFooter = 40, kTitleBar = 30, kCross = 46;

constexpr std::array<const char*, 5> kSteps{"1 Block (1.0)", "1/2 Block (0.5)", "1/4 Block (0.25)", "1/8 Block (0.125)", "1/16 Block (0.0625)"};
constexpr std::array<float, 5> kStepSizes{1, 0.5f, 0.25f, 0.125f, 0.0625f};
constexpr std::array<const char*, 2> kGizmo{"Manual Toggle", "Auto-Show on Selection"}, kGizmoIds{"MANUAL_TOGGLE", "AUTO_SHOW_ON_SELECT"};

constexpr const char* kCapture = "Capture Keybind##keyCapture";
constexpr const char* kConflict = "Keybind Conflict##keybindConflict";

// What the mouse and the tools do with keys nobody can choose. What the Java editor lists here and can be chosen (J, F, X) is
// among the keys above.
struct Fixed {
    const char *what, *does;  // does null: the name of a group
};
constexpr Fixed kFixed[] = {{"Mesh Editing", nullptr},
                            {"Ctrl+Click edge", "Insert vertex (Edge mode)"},
                            {"Drag onto vertex", "Merge vertices"},
                            {"Modal Tools (G/S/I/E/K/B)", nullptr},
                            {"Click / Enter", "Confirm"},
                            {"Esc / Right click", "Cancel"},
                            {"Mouse move", "Adjust"},
                            {"Shift", "Box select: add to selection"},
                            {"Camera", nullptr},
                            {"Left drag", "Orbit"},
                            {"Middle drag", "Pan"},
                            {"Scroll", "Zoom"},
                            {"W/A/S/D", "Move (first-person)"},
                            {"Space / Ctrl", "Up / down (first-person)"}};

int nearest_step(double size) {
    std::size_t best = 0;
    for (std::size_t i = 1; i < kStepSizes.size(); ++i) {
        if (std::abs(static_cast<double>(kStepSizes[i]) - size) < std::abs(static_cast<double>(kStepSizes[best]) - size)) best = i;
    }
    return static_cast<int>(best);
}

std::string trimmed(const std::string& s) {
    const auto from = s.find_first_not_of(" \t");
    return from == std::string::npos ? std::string() : s.substr(from, s.find_last_not_of(" \t") - from + 1);
}

void wrapped(const std::string& text) { ImGui::TextWrapped("%s", text.c_str()); }

}  // namespace

PreferencesWindow::PreferencesWindow(Editor editor) : e_(std::move(editor)) {}

void PreferencesWindow::open(std::string page) {
    if (!page.empty()) page_ = std::move(page);
    if (open_) return;
    open_ = appearing_ = true;
    escape_taken_ = false;
    read();
}

void PreferencesWindow::read() {
    const Preferences& p = e_.preferences;
    values_.orbit = static_cast<float>(p.number(pref::kMouseSensitivity, 3));
    values_.pan = static_cast<float>(p.number(pref::kPanSensitivity, 1));
    values_.vertex_size = static_cast<float>(p.number(pref::kVertexSize, 5));
    values_.snap = nearest_step(p.number(pref::kSnapStep, 0.5));
    values_.gizmo = p.text(pref::kGizmoDisplay) == kGizmoIds[0] ? 0 : 1;
    values_.grid_opacity = static_cast<float>(p.number(paint::pref::kGridOpacity, 0.5));
    values_.net_opacity = static_cast<float>(p.number(paint::pref::kNetOpacity, 0.5));
    values_.turn_speed = static_cast<float>(p.number(paint::pref::kTurnSpeed, 0.5));
    values_.skip_transparent = p.flag(paint::pref::kSkipTransparent, true);
    values_.folder = p.text(pref::kProjectsFolder);
    if (values_.folder.empty()) values_.folder = to_utf8(e_.standard_projects);
    values_.theme = 0;
    const auto themes = e_.known.themes.all();
    for (std::size_t i = 0; i < themes.size(); ++i) {
        if (themes[i]->id == p.text(pref::kTheme)) values_.theme = static_cast<int>(i);
    }
    values_.density = static_cast<int>(density_from(p.text(pref::kDensity)));
    values_.display_scale = p.flag(pref::kDisplayScale, false);
    values_.vsync = p.flag(pref::kVsync, true);
    keys_before_ = own_keys();
    drafts_.clear();
    refused_.clear();
    for (OwnPage* const page : own_pages_) page->read();
}

void PreferencesWindow::apply() {
    Preferences& p = e_.preferences;
    p.set_float(pref::kMouseSensitivity, std::clamp(values_.orbit, 0.1f, 10.f));
    p.set_float(pref::kPanSensitivity, std::clamp(values_.pan, 0.1f, 5.f));
    p.set_float(pref::kVertexSize, std::clamp(values_.vertex_size, 1.f, 15.f));
    p.set_float(pref::kSnapStep, kStepSizes[static_cast<std::size_t>(values_.snap)]);
    p.set(pref::kGizmoDisplay, kGizmoIds[static_cast<std::size_t>(values_.gizmo)]);
    p.set_float(paint::pref::kGridOpacity, std::clamp(values_.grid_opacity, 0.f, 1.f));
    p.set_float(paint::pref::kNetOpacity, std::clamp(values_.net_opacity, 0.f, 1.f));
    p.set_float(paint::pref::kTurnSpeed, std::clamp(values_.turn_speed, 0.1f, 2.f));
    p.set(paint::pref::kSkipTransparent, values_.skip_transparent);
    p.set(pref::kProjectsFolder, trimmed(values_.folder).empty() ? to_utf8(e_.standard_projects) : values_.folder);
    if (const auto themes = e_.known.themes.all(); static_cast<std::size_t>(values_.theme) < themes.size()) {
        p.set(pref::kTheme, themes[static_cast<std::size_t>(values_.theme)]->id);
    }
    p.set(pref::kDensity, kDensities[values_.density].id);
    p.set(pref::kDisplayScale, values_.display_scale);
    p.set(pref::kVsync, values_.vsync);
    p.save();
    for (OwnPage* const page : own_pages_) page->apply();
    keys_before_ = own_keys();

    for (const PreferencePage* page : e_.known.preference_pages.all()) {
        const auto draft = drafts_.find(page->id);
        if (draft == drafts_.end()) continue;
        std::string error;
        for (const auto& [name, property] : page->schema.properties) {
            const GameTarget* t = target_of(*page, name);
            const Value* typed = t ? draft->second.find(name) : nullptr;
            const std::string folder = typed ? trimmed(typed->as_string()) : "";
            if (folder.empty()) continue;
            if (const auto tree = t->resources.tree_in(from_utf8(folder))) draft->second.set(name, to_utf8(*tree));
            else error = "Not applied: that folder is not a " + t->name + " checkout.";
        }
        if (error.empty() && draft->second != e_.plugins.settings(*page) && !e_.plugins.save_settings(*page, draft->second, &error)) error = "Not saved: " + error;
        refused_[page->id] = error;
        if (error.empty()) drafts_.erase(draft);
    }
    e_.look_changed();
    e_.general_changed();
}

void PreferencesWindow::cancel() {
    if (const auto now = own_keys(); now != keys_before_) {
        for (const auto& [key, value] : now) {
            if (!keys_before_.contains(key)) e_.preferences.remove(key);
        }
        for (const auto& [key, value] : keys_before_) e_.preferences.set(key, value);
        e_.preferences.save();
    }
    close();
}

void PreferencesWindow::close() {
    open_ = false;
    capture_.reset();
    conflict_.reset();
}

std::vector<PreferencesWindow::Page> PreferencesWindow::pages() {
    std::vector<Page> out{{"model_editor", "Model Editor", 100, [this] { model_editor(); }},
                          {"texture_editor", "Texture Editor", 200, [this] { texture_editor(); }},
                          {"folders", "Folders", 300, [this] { folders(); }},
                          {"keybinds", "Keybinds", 400, [this] { keybinds(); }},
                          {"common", "Common", 600, [this] { common(); }},
                          {"plugins", "Plugins", 700, [this] { plugins(); }}};
    for (OwnPage* const p : own_pages_) out.push_back({p->id(), p->title(), p->order(), [p] { p->draw(); }});
    for (const PreferencePage* p : e_.known.preference_pages.all()) out.push_back({"page:" + p->id, p->title, p->order, [this, p] { contributed(*p); }});
    std::ranges::stable_sort(out, {}, &Page::order);
    return out;
}

void PreferencesWindow::draw() {
    in_front_ = false;
    if (!open_) return;
    if (std::exchange(appearing_, false)) ImGui::SetNextWindowFocus();
    if (!std::exchange(placed_, true)) {
        const ImVec2 size{points(kWidth), points(kHeight)}, middle = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowSize(size);
        ImGui::SetNextWindowPos({middle.x - size.x / 2, middle.y - size.y / 2});
    }
    ImGui::SetNextWindowSizeConstraints({points(kWidth), points(kHeight)}, {FLT_MAX, FLT_MAX});
    const ImVec2 padding = ImGui::GetStyle().WindowPadding;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    if (ImGui::Begin(kTitle, nullptr, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar)) {
        if (!draw_title()) {
            cancel();
        } else {
            draw_content();
            in_front_ = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
            // The widget that takes an Escape is done with it in the same frame, so the last one counts too.
            const bool taken = ImGui::IsAnyItemActive() || ImGui::GetIO().WantTextInput ||
                               ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) || capture_ || conflict_;
            if (in_front_ && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !escape_taken_ && !taken) cancel();
            escape_taken_ = taken;
        }
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
        e_.dialog.draw();
        ImGui::PopStyleVar();
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

bool PreferencesWindow::draw_title() {
    const ImVec2 at = ImGui::GetWindowPos();
    const float width = ImGui::GetWindowWidth(), height = points(kTitleBar), cross = points(kCross);
    ImDrawList* const draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(at, {at.x + width, at.y + height}, ImGui::GetColorU32(ImGuiCol_TitleBgActive));

    ImGui::SetCursorPos({0, 0});
    ImGui::InvisibleButton("##TitleBarDrag", {width - cross, height});
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    if (ImGui::IsItemActivated()) grab_ = {mouse.x - at.x, mouse.y - at.y}, at_ = at;
    dragging_ = ImGui::IsItemActive() && ImGui::IsMouseDragging(0);
    if (dragging_) {
        // Its place is kept here and eased: where a window of the desktop is comes back late, and following that makes it shake.
        constexpr float ease = 0.35f;
        at_.x += (mouse.x - grab_.x - at_.x) * ease;
        at_.y += (mouse.y - grab_.y - at_.y) * ease;
        ImGui::SetWindowPos({std::round(at_.x), std::round(at_.y)});
    }

    ImGui::SetCursorPos({points(10), (height - ImGui::GetFrameHeight()) * 0.5f});
    ImGui::TextUnformatted(kTitle);

    ImGui::SetCursorPos({width - cross, 0});
    const ImVec4 red = tone(Tone::danger);
    ImGui::PushStyleColor(ImGuiCol_Button, {0, 0, 0, 0});
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, red);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, {red.x * 0.85f, red.y * 0.85f, red.z * 0.85f, 1});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0);
    const bool closes = ImGui::Button("##TBClose", {cross, height});
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(3);
    ImVec4 text = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    text.w = 0.85f;
    const ImU32 ink = ImGui::GetColorU32(ImGui::IsItemHovered() ? ImVec4(1, 1, 1, 1) : text);
    const ImVec2 middle{at.x + width - cross * 0.5f, at.y + height * 0.5f};
    const float half = points(5);
    draw->AddLine({middle.x - half, middle.y - half}, {middle.x + half, middle.y + half}, ink, points(1.2f));
    draw->AddLine({middle.x + half, middle.y - half}, {middle.x - half, middle.y + half}, ink, points(1.2f));

    ImGui::SetCursorPosY(height);
    ImGui::Separator();
    ImGui::SetCursorPosY(height + points(2));
    ImGui::Dummy({0, 0});
    return !closes;
}

void PreferencesWindow::draw_content() {
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float sidebar = points(kSidebar), height = room.y - points(kFooter);
    const std::vector<Page> all = pages();
    const auto found = std::ranges::find(all, page_, &Page::id);
    const Page& current = found == all.end() ? all.front() : *found;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {points(10), points(10)});
    ImGui::BeginChild("##Sidebar", {sidebar, height}, ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, points(4)});
    for (const Page& p : all) {
        if (nav_row((p.title + "##" + p.id).c_str(), p.id == current.id, 36)) page_ = p.id;
    }
    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGui::PopStyleVar();

    ImGui::SameLine();
    const ImVec2 line = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddLine(line, {line.x, line.y + height}, ImGui::GetColorU32(ImGuiCol_Separator), 1);
    ImGui::SameLine();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {points(10), points(10)});
    ImGui::BeginChild("##Content", {room.x - sidebar - points(10), height});
    ImGui::Indent(points(15));
    ImGui::PushID(current.id.c_str());
    current.draw();
    ImGui::PopID();
    ImGui::Unindent(points(15));
    ImGui::EndChild();
    ImGui::PopStyleVar();
    draw_buttons();
}

void PreferencesWindow::draw_buttons() {
    const ImVec2 at = ImGui::GetWindowPos(), size{points(88), points(26)};
    const float width = ImGui::GetWindowWidth(), footer = points(kFooter), top = at.y + ImGui::GetWindowHeight() - footer;
    ImGui::GetWindowDrawList()->AddLine({at.x, top}, {at.x + width, top}, ImGui::GetColorU32(ImGuiCol_Separator), 1);
    const float y = top + (footer - size.y) * 0.5f, last = at.x + width - points(15) - size.x, step = size.x + points(8);
    ImGui::SetCursorScreenPos({last - step * 2, y});
    const bool ok = primary_button("OK", size);
    ImGui::SetCursorScreenPos({last - step, y});
    const bool applies = ImGui::Button("Apply", size);
    ImGui::SetCursorScreenPos({last, y});
    const bool cancels = ImGui::Button("Cancel", size);
    if (ok || applies) apply();
    if (ok) close();
    else if (cancels) cancel();
}

bool PreferencesWindow::reset_button(const char* tip) {
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    const bool pressed = ImGui::Button("Reset to Defaults");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip ? tip : "Resets this page's values. Takes effect when you click OK or Apply");
    return pressed;
}

// ---- Pages ----------------------------------------------------------------------------------------------------------------------------

void PreferencesWindow::model_editor() {
    rows::section("Camera Settings");
    rows::group("Orbit");
    rows::slider("Orbit Speed", "Controls how fast the camera orbits when dragging with the left mouse button.\nHigher values = faster rotation.\nDefault: 3.0",
                 values_.orbit, 0.1f, 10, "%.1f");
    rows::group("Pan");
    rows::slider("Pan Speed", "Controls how fast the camera pans when dragging with the middle mouse button.\n"
                              "Pan speed also scales with zoom distance for consistent feel.\nDefault: 1.0", values_.pan, 0.1f, 5, "%.1f");
    rows::section("Grid Settings");
    rows::combo("Grid Snapping Increment", "Controls the snapping precision when grid snapping is enabled.\nSmaller increments allow for finer positioning control.\n"
                                           "Enable grid snapping in the Viewport Controls window.\nDefault: 1/16 Block", kSteps, values_.snap);
    rows::slider("Vertex Point Size", "Controls the size of vertex points when 'Show Mesh' is enabled.\nLarger values make vertices more visible.\n"
                                      "Enable mesh display (vertices + edges) with the 'Mesh' checkbox in the viewport toolbar.\nDefault: 5.0",
                 values_.vertex_size, 1, 15, "%.1f");
    rows::section("Gizmo Settings");
    rows::combo("Display Mode", "Controls how the transform gizmo is shown/hidden.\nManual Toggle: Show/hide with Ctrl+T or checkbox.\n"
                                "Auto-Show on Selection: Gizmo appears when parts are selected,\nhides when no parts are selected. Ctrl+T temporarily overrides.\n"
                                "Default: Auto-Show on Selection", kGizmo, values_.gizmo);
    if (!reset_button()) return;
    values_.orbit = 3, values_.pan = 1, values_.vertex_size = 5;
    values_.snap = nearest_step(0.0625);  // not what a new editor has, which is 1/2; the Java editor's button does the same
    values_.gizmo = 1;
}

void PreferencesWindow::texture_editor() {
    rows::section("Grid Overlay");
    rows::slider("Grid Opacity", "Controls the opacity of the pixel grid overlay (toggleable with 'G' key).\n"
                                 "Includes both minor grid lines (every pixel) and major lines (every 4th pixel).\nGrid only visible when zoomed in 3x or more.",
                 values_.grid_opacity, 0, 1, "%.2f");
    rows::section("Cube Net Reference (64x48)");
    rows::slider("Reference Opacity", "Controls opacity of the cube-net reference overlay (independent of grid).\n"
                                      "Shows face labels (TOP, LEFT, FRONT, RIGHT, BACK, BOTTOM) and boundaries.\n"
                                      "Always visible under pixels, renders over grid when enabled.\nOnly appears when editing 64x48 canvases.",
                 values_.net_opacity, 0, 1, "%.2f");
    rows::section("Tool Behavior");
    rows::group("Move Tool");
    rows::slider("Rotation Speed", "Controls rotation speed when using the move tool's rotate handle.\nHigher values = faster rotation.\n"
                                   "Default: 0.5 degrees per pixel of mouse movement", values_.turn_speed, 0.1f, 2, "%.2f deg/px");
    rows::group("Paste/Move Operations");
    rows::checkbox("Skip Transparent Pixels", "When enabled, fully transparent pixels (alpha = 0) won't overwrite existing pixels\n"
                                              "during paste or move operations. When disabled, transparent pixels will clear\n"
                                              "the destination, allowing you to erase with transparent selections.", values_.skip_transparent);
    if (!reset_button()) return;
    values_.grid_opacity = values_.net_opacity = values_.turn_speed = 0.5f;
    values_.skip_transparent = true;
}

void PreferencesWindow::folders() {
    rows::section("Projects Folder");
    wrapped("The Project Hub scans this folder for projects, and new projects are created here by default. Changes are applied when you click OK or Apply.");
    ImGui::Spacing();
    const float browse = ImGui::CalcTextSize("Browse...").x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SetNextItemWidth(-browse - ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputText("##projectsFolder", &values_.folder);
    ImGui::SameLine();
    if (ImGui::Button("Browse...")) {  // not in the Java editor
        e_.dialog.choose_folder("Projects Folder", from_utf8(values_.folder), [this](const fs::path& f) { values_.folder = to_utf8(f); });
    }
    if (reset_button()) values_.folder = to_utf8(e_.standard_projects);
}

void PreferencesWindow::common() {
    rows::section("Appearance");
    std::vector<const char*> themes;
    for (const Theme* t : e_.known.themes.all()) themes.push_back(t->name.c_str());
    rows::combo("Theme", "Select the color theme for Open Mason.\nThemes define the overall look and color scheme of the interface.\nApplied when OK or Apply is clicked.",
                themes, values_.theme);
    std::array<const char*, std::size(kDensities)> densities{};
    for (std::size_t i = 0; i < densities.size(); ++i) densities[i] = kDensities[i].name.data();
    rows::combo("UI Density", "Controls the spacing and size of UI elements.\nCompact: Minimal padding, more content visible\nNormal: Balanced spacing\n"
                              "Comfortable: Generous spacing\nSpacious: Maximum spacing for accessibility\nApplied when OK or Apply is clicked.", densities, values_.density);
    // Not in the Java editor.
    rows::section("Display");
    rows::checkbox("Follow Display Scaling", "Draws everything as large as the display's scaling asks for.\nOff: the same size on every display.\n"
                                             "Applied when OK or Apply is clicked.", values_.display_scale);
    rows::checkbox("VSync", "Waits for the screen before each picture.\nOff: faster, with torn pictures and more work for the graphics card.\n"
                            "Applied when OK or Apply is clicked.", values_.vsync);
    if (!reset_button()) return;
    values_.theme = 0;
    values_.density = static_cast<int>(Density::normal);
    values_.display_scale = false;
    values_.vsync = true;
}

std::string PreferencesWindow::adds(std::string_view owner) const {
    std::string out;
    const auto count = [&](const auto& registry) {
        std::size_t n = 0;
        for (const auto* item : registry.all()) n += registry.owner_of(item->id) == owner;
        if (n > 0) out += (out.empty() ? "" : ", ") + std::to_string(n) + " " + registry.kind() + (n == 1 ? "" : "s");
    };
    const Contributions& k = e_.known;
    count(e_.workspaces);
    count(k.menu_entries), count(k.commands), count(k.file_types), count(k.containers), count(k.preference_pages), count(k.asset_sections), count(k.held_items), count(k.fx_containers);
    count(k.templates), count(k.targets), count(k.themes);
    return out.empty() ? "-" : out;
}

void PreferencesWindow::plugins() {
    wrapped("Plugins add menus, commands, file types, game targets and more. They are found as folders, .zip and .jar files in the plugin folder at start-up; "
            "changes take effect after a restart.");
    for (const fs::path& folder : e_.plugin_folders) ImGui::TextDisabled("Plugin folder: %s", to_utf8(folder).c_str());
    ImGui::TextDisabled("Built into Open Mason (always present): %s", adds(kCoreId).c_str());
    ImGui::Spacing();
    if (e_.plugins.statuses().empty()) return ImGui::TextDisabled("No plugins installed.");
    if (!ImGui::BeginTable("##plugins", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) return;
    for (const char* column : {"Plugin", "Version", "Status", "Contributes"}) ImGui::TableSetupColumn(column);
    ImGui::TableHeadersRow();
    for (const PluginHost::Status& s : e_.plugins.statuses()) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.name.c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s\nmade for plugin API %s, this is %s", s.id.c_str(), to_utf8(s.location).c_str(), s.api.c_str(), kPluginApi.text().c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.version.c_str());
        ImGui::TableNextColumn();
        using State = PluginHost::State;
        constexpr const char* names[] = {"Active", "Failed", "Blocked", "Duplicate", "Incompatible", "Unreadable"};
        ImGui::PushStyleColor(ImGuiCol_Text, tone(s.state == State::active ? Tone::success : s.state == State::failed ? Tone::error : Tone::warning));
        ImGui::TextUnformatted(names[static_cast<int>(s.state)]);
        ImGui::PopStyleColor();
        if (!s.detail.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", s.detail.c_str());
        ImGui::TableNextColumn();
        wrapped(s.state == State::duplicate ? "-" : adds(s.id));
    }
    ImGui::EndTable();
}

// ---- A plugin's page, from its schema --------------------------------------------------------------------------------------------------

const GameTarget* PreferencesWindow::target_of(const PreferencePage& page, std::string_view key) const {
    for (const GameTarget* t : e_.known.targets.all()) {
        if (t->resources.settings_page == page.id && t->resources.settings_key == key) return t;
    }
    return nullptr;
}

// A folder has a section of its own, with where a game's resources are, as the Java editor's page for Stonebreak. Everything else is a row.
void PreferencesWindow::contributed(const PreferencePage& page) {
    auto draft = drafts_.find(page.id);
    if (draft == drafts_.end()) draft = drafts_.emplace(page.id, e_.plugins.settings(page)).first;
    SchemaEditor editor;
    editor.as_preferences = true;
    editor.pick = [this](bool folder, std::function<void(std::string)> done) {
        const auto chosen = [done](const fs::path& p) { done(to_utf8(p)); };
        if (folder) e_.dialog.choose_folder("Choose a Folder", {}, chosen);
        else e_.dialog.open_file("Choose a File", {}, {}, chosen);
    };
    const auto draw_field = [&](const std::string& name, const Schema& property) {
        const Value* now = draft->second.find(name);
        Value v = now ? *now : property.defaults();
        if (!editor.field(name, property, v)) return;
        draft->second.set(name, std::move(v));
        refused_.erase(page.id);
    };
    bool headed = false;
    for (const auto& [name, property] : page.schema.properties) {
        if (SchemaEditor::is_path(property)) continue;
        if (!std::exchange(headed, true)) rows::section(page.title);
        draw_field(name, property);
    }
    for (const auto& [name, property] : page.schema.properties) {
        if (!SchemaEditor::is_path(property)) continue;
        rows::section(property.title.empty() ? name : property.title);
        if (!property.description.empty()) wrapped(property.description), ImGui::Spacing();
        const GameTarget* const target = target_of(page, name);
        editor.empty_path = target ? "Not set: looked for from Open Mason's working folder" : "";
        draw_field(name, property);
        if (!target) continue;
        const Value* now = draft->second.find(name);
        const std::string typed = now ? trimmed(now->as_string()) : "";
        if (typed.empty()) {
            ImGui::TextDisabled("Not set.");
        } else if (const auto tree = target->resources.tree_in(from_utf8(typed))) {
            toned_text(Tone::success, target->name + " resources: " + to_utf8(*tree));
        } else {
            std::string places = "it";
            std::vector<std::string> below;
            for (const std::string& w : target->resources.within) {
                if (!w.empty()) below.push_back("its " + w);
            }
            for (std::size_t i = 0; i < below.size(); ++i) places += (i + 1 == below.size() ? " or " : ", ") + below[i];
            toned_text(Tone::error, "Not a " + target->name + " checkout: no " + target->resources.marker + " folder in " + places + ".");
        }
        draw_place(*target);
    }
    if (const auto why = refused_.find(page.id); why != refused_.end() && !why->second.empty()) toned_text(Tone::error, why->second);
}

void PreferencesWindow::draw_place(const GameTarget& target) {
    rows::section("In use");
    const ResourceRoot::Place place = e_.targets.place(target);
    const std::string tree = to_utf8(place.tree);
    using Origin = ResourceRoot::Origin;
    switch (place.origin) {
        case Origin::environment:
            wrapped(tree);
            toned_text(Tone::warning, "Set at launch with " + target.resources.environment + "; it overrides the folder above until Open Mason is started without it.");
            break;
        case Origin::setting: wrapped(tree + "  (this setting)"); break;
        case Origin::search: wrapped(tree + "  (found from Open Mason's working folder)"); break;
        case Origin::packaged:
            toned_text(Tone::warning, "No " + target.name + " checkout. Assets are read from the copy bundled with the plugin (read-only, as of the plugin's build): "
                                      "exports go to the project folder, UI deploy is unavailable and numeric ids are checked against the bundled copy.");
            break;
        case Origin::none: toned_text(Tone::warning, "No " + target.name + " checkout, and the plugin has no copy of its resources."); break;
    }
}

// ---- Keys -----------------------------------------------------------------------------------------------------------------------------

std::map<std::string, std::string> PreferencesWindow::own_keys() const {
    std::map<std::string, std::string> out;
    for (const auto& [key, value] : e_.preferences.all()) {
        if (key.starts_with(pref::kKeybindPrefix)) out[key] = value;
    }
    return out;
}

// Sections and groups stand in the order their first command was registered in.
void PreferencesWindow::keybinds() {
    draw_capture();
    draw_conflict();
    wrapped("Keybind changes take effect immediately. Cancel reverts any keybind changes made since Preferences was opened (or last applied).");
    ImGui::Spacing();
    ImGui::SetNextItemWidth(points(rows::kControls));
    ImGui::InputTextWithHint("##searchKeybinds", "Filter keybinds...", &search_);  // not in the Java editor
    const std::string wanted = lower(search_);
    std::vector<const Command*> commands = e_.known.commands.all();
    std::erase_if(commands, [&](const Command* c) { return !lower(c->title).contains(wanted) && !lower(e_.keys.label_of(c->id)).contains(wanted); });
    const auto each_once = [](const auto& items, auto&& key_of, auto&& visit) {
        std::vector<std::string> seen;
        for (const Command* c : items) {
            const std::string& key = key_of(*c);
            if (std::ranges::contains(seen, key)) continue;
            seen.push_back(key);
            visit(key);
        }
    };
    each_once(commands, [](const Command& c) -> const std::string& { return c.context; }, [&](const std::string& context) {
        const WorkspaceInfo* const w = e_.workspaces.find(context);
        std::string title = w ? w->title : context;
        if (context == "model") title = "Model Editor";
        if (context == "scene") title = "Scene";
        rows::section(title);
        std::vector<const Command*> here;
        std::ranges::copy_if(commands, std::back_inserter(here), [&](const Command* c) { return c->context == context; });
        each_once(here, [](const Command& c) -> const std::string& { return c.category; }, [&](const std::string& category) {
            rows::group(category);
            for (const Command* c : here) {
                if (c->category == category) draw_key(*c);
            }
        });
    });
    rows::section("Built-in Controls (fixed)");
    for (const Fixed& f : kFixed) {
        if (!f.does) {
            rows::group(f.what);
            continue;
        }
        const float left = ImGui::GetCursorPosX();
        ImGui::TextUnformatted(f.what);
        ImGui::SameLine(left + points(rows::kLabels));
        ImGui::TextDisabled("%s", f.does);
    }
    if (reset_button("Resets every keybind. Applies immediately; Cancel reverts it")) {
        e_.keys.reset_all();
        e_.preferences.save();
    }
}

void PreferencesWindow::draw_key(const Command& command) {
    ImGui::PushID(command.id.c_str());
    rows::begin(command.title, {});
    const std::string key = e_.keys.label_of(command.id);
    rows::keycap(key.empty() ? "None" : key, {points(150), 0});
    ImGui::SameLine();
    if (ImGui::Button("Rebind")) capture_ = Capture{command.id, command.title, "Press any key combination... (Esc to cancel)", {}, 0};
    if (e_.keys.is_custom(command.id)) {
        ImGui::SameLine();
        if (ImGui::Button("Reset")) {
            e_.keys.reset(command.id);
            e_.preferences.save();
        }
    }
    ImGui::PopID();
}

void PreferencesWindow::draw_capture() {
    if (!capture_) return;
    if (!ImGui::IsPopupOpen(kCapture)) ImGui::OpenPopup(kCapture);
    if (!begin_dialog(kCapture, 320)) return;
    Capture& c = *capture_;
    ImGui::TextUnformatted(("Rebind: " + c.title).c_str());
    ImGui::Spacing();
    bool refused = c.status.starts_with("Invalid");
    if (!c.key && !ImGui::IsWindowAppearing()) {
        const KeyChord pressed = pressed_key();
        const bool reserved = std::ranges::any_of(std::array{ImGuiKey_F11, ImGuiKey_ScrollLock, ImGuiKey_PrintScreen, ImGuiKey_Pause},
                                                  [](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); });
        if (pressed && !ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            c.key = pressed;
            c.frame = ImGui::GetFrameCount();
            c.status = "Captured: " + pressed.text();
            refused = false;
        } else if (reserved) {
            c.status = "Invalid key! Reserved for system use. Try another key...";
            refused = true;
        }
    }
    if (refused) toned_text(Tone::error, c.status);
    else wrapped(c.status);
    if (c.key) {
        ImGui::Spacing();
        ImGui::TextUnformatted("New Keybind: ");
        ImGui::SameLine();
        rows::keycap(c.key.text(), {points(120), points(26)});
    }
    DialogButtons buttons;
    // Enter is a key to choose too, so it presses the button only after the frame it was chosen in.
    const bool assign = c.key && buttons.primary("Assign", true, ImGui::GetFrameCount() > c.frame ? DialogButtons::Enter::on : DialogButtons::Enter::off);
    const bool cancelled = buttons.cancel();
    if (assign || cancelled) ImGui::CloseCurrentPopup();
    end_dialog();
    if (assign) {
        const Capture done = std::move(*capture_);
        if (const Command* other = e_.keys.conflict(done.command, done.key)) {
            conflict_ = Conflict{done.command,
                                 "The key '" + done.key.text() + "' is already bound to:\n  '" + other->title + "'\n\nDo you want to reassign it to:\n  '" + done.title +
                                     "'?\n\nThis will clear the old binding.",
                                 done.key};
        } else {
            e_.keys.bind(done.command, done.key);
            e_.preferences.save();
        }
    }
    if (assign || cancelled) capture_.reset();
}

void PreferencesWindow::draw_conflict() {
    if (!conflict_) return;
    if (!ImGui::IsPopupOpen(kConflict)) ImGui::OpenPopup(kConflict);
    if (!begin_dialog(kConflict, 320)) return;
    wrapped(conflict_->text);
    DialogButtons buttons;
    const bool reassign = buttons.danger("Reassign");
    const bool cancelled = buttons.cancel();
    if (reassign || cancelled) ImGui::CloseCurrentPopup();
    end_dialog();
    if (reassign) {
        e_.keys.bind(conflict_->command, conflict_->key);
        e_.preferences.save();
    }
    if (reassign || cancelled) conflict_.reset();
}

}  // namespace mason::editor
