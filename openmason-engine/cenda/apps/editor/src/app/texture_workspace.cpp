#include "app/texture_workspace.hpp"

#include "app/cards.hpp"  // points

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace mason::editor {

using paint::TextureDocument;

namespace {

constexpr float kMenuHeight = 26, kStatusHeight = 26, kToolsWidth = 48, kSplitter = 6, kLeastColumn = 240, kMostColumn = 480;

std::string size_text(const TextureDocument* t) { return t ? std::format("{}x{}", t->width(), t->height()) : "16x16"; }

int percent(const TextureDocument* t) { return paint::java_round((t ? t->view.zoom : paint::CanvasView::kUsual) * 100.0f); }

}  // namespace

// Flat and darker than the theme, as the Java editor has it here.
struct TextureWorkspace::Style {
    Style() {
        constexpr std::pair<ImGuiCol, ImU32> kColors[] = {
            {ImGuiCol_WindowBg, 0xFF22201E},      {ImGuiCol_FrameBg, 0xFF2E2B28},     {ImGuiCol_FrameBgHovered, 0xFF383430},
            {ImGuiCol_FrameBgActive, 0xFF403B36}, {ImGuiCol_Tab, 0xFF262422},         {ImGuiCol_TabHovered, 0xFF3A3631},
            {ImGuiCol_TabSelected, 0xFF322F2B},   {ImGuiCol_TabDimmed, 0xFF262422},   {ImGuiCol_TabDimmedSelected, 0xFF322F2B},
            {ImGuiCol_Separator, 0xFF3A3631},     {ImGuiCol_Border, 0xFF323029},      {ImGuiCol_CheckboxSelectedBg, 0xFF2E2B28}};
        for (const auto& [what, color] : kColors) ImGui::PushStyleColor(what, color);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 2);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {6, 4});
    }
    ~Style() {
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(12);
    }
    Style(const Style&) = delete;
    Style& operator=(const Style&) = delete;
};

TextureWorkspace::TextureWorkspace(Preferences& preferences, SaveFlow& saving, FileDialog& dialog)
    : preferences_(preferences), saving_(saving), dialog_(dialog), colors_(preferences) {
    read_preferences();
    column_ = static_cast<float>(preferences.number(paint::pref::kColorColumn, 320));
    painter_.on_picked = [this](paint::Color c) { colors_.take(c); };
    painter_.on_used = [this](paint::Color c) { colors_.used(c); };
    new_.on_create = [this](int width, int height) { create(width, height); };
    export_.on_export = [this](bool png) { png ? export_png() : export_omt(); };
    import_.on_import = [this](const fs::path& omt, bool flattened) {
        TextureDocument* const t = active();
        if (!t) return;
        try {
            t->add_layers(to_utf8(omt.stem()), TextureDocument(omt).layers(), flattened);
        } catch (const std::exception& e) {
            if (say) say(to_utf8(omt.filename()) + ": " + e.what());
        }
    };
    resize_.on_resize = [this](int width, int height) {
        if (TextureDocument* const t = active(); t && t->face() && on_resize_face) on_resize_face(*t, width, height);
    };
}

void TextureWorkspace::read_preferences() {
    const auto number = [&](std::string_view key, float low, float high) {
        return std::clamp(static_cast<float>(preferences_.number(key, 0.5)), low, high);
    };
    grid_opacity_ = number(paint::pref::kGridOpacity, 0, 1);
    painter_.move_options.turn_speed = number(paint::pref::kTurnSpeed, 0.1f, 2);
    painter_.move_options.skip_transparent = preferences_.flag(paint::pref::kSkipTransparent, true);
    painter_.fill_shapes = preferences_.flag(paint::pref::kFillShapes, true);
}

// ---- What is open

std::shared_ptr<TextureDocument> TextureWorkspace::shared() const {
    const auto it = std::ranges::find(documents_.all(), documents_.active(), &std::shared_ptr<Document>::get);
    return it == documents_.all().end() ? nullptr : std::static_pointer_cast<TextureDocument>(*it);
}

// What floats over the texture before is put down first, so this comes before anything else looks at the new one.
void TextureWorkspace::follow() {
    if (painter_.texture() != active()) painter_.show(active());
}

void TextureWorkspace::settle() {
    noise_.cancel();
    painter_.settle();
}

void TextureWorkspace::add(std::shared_ptr<TextureDocument> texture) {
    painter_.settle();
    documents_.add(std::move(texture));
    follow();
}

void TextureWorkspace::create(int width, int height) {
    add(std::make_shared<TextureDocument>("Untitled-" + std::to_string(untitled_++), width, height));
}

void TextureWorkspace::ensure() {
    if (!active()) create(16, 16);
}

void TextureWorkspace::close(const std::vector<std::shared_ptr<Document>>& which) {
    const std::vector<std::shared_ptr<Savable>> all(which.begin(), which.end());
    saving_.before_closing(all, [this, which] { let_go(which); });
}

void TextureWorkspace::let_go(const std::vector<std::shared_ptr<Document>>& which) {
    settle();
    // The one that comes to the front is the next that stays, else the one before.
    for (const auto& d : which) {
        if (const auto& t = static_cast<const TextureDocument&>(*d); t.face() && on_face_closed) on_face_closed(t);
        if (d.get() == painter_.texture()) painter_.show(nullptr);
        documents_.close(d.get());
    }
    follow();
}

void TextureWorkspace::close_active() {
    if (const auto t = shared()) close({t});
}

void TextureWorkspace::close_face(const TextureDocument& t) {
    if (painter_.texture() == &t) settle(), painter_.show(nullptr);
    documents_.close(&t);
    follow();
}

bool TextureWorkspace::open_file(const fs::path& file, std::string* error) {
    if (const Document* open = documents_.find(file)) {
        documents_.activate(open);
        return true;
    }
    try {
        add(std::make_shared<TextureDocument>(file));
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

// ---- Commands

void TextureWorkspace::open_texture() {
    dialog_.open_file("Open Texture", folder ? folder() : fs::path(), {std::string(TextureDocument::kExtension)}, [this](const fs::path& p) {
        status_ = "Opened: " + to_utf8(p.filename());
        if (std::string error; !open_file(p, &error) && say) say(to_utf8(p.filename()) + ": " + error);
    });
}

void TextureWorkspace::import_picture() {
    dialog_.open_file("Import PNG", folder ? folder() : fs::path(), {".png"}, [this](const fs::path& p) {
        status_ = "Opened: " + to_utf8(p.filename());
        try {
            const auto bytes = read_file(p);
            if (!bytes) throw std::runtime_error("cannot be read");
            const paint::Pixels picture = paint::read_picture(*bytes);
            if (TextureDocument* const t = active(); t && t->face()) t->paint_face(picture);
            else add(TextureDocument::of_picture(p, picture.width(), picture.height()));
        } catch (const std::exception& e) {
            if (say) say(to_utf8(p.filename()) + ": " + e.what());
        }
    });
}

void TextureWorkspace::export_png() {
    const auto t = shared();
    if (!t) return;
    const fs::path name = from_utf8(to_utf8(from_utf8(t->title()).stem()) + ".png");
    dialog_.save_file("Export as PNG", (folder ? folder() : fs::path()) / name, ".png", [this, t](const fs::path& p) {
        status_ = "Saved: " + to_utf8(p.filename());
        std::string error;
        const bool done = write_file(p, paint::write_png(*t->layers().composite()), &error);
        if (say) say(done ? "Exported " + to_utf8(p.filename()) : to_utf8(p.filename()) + ": " + error);
    });
}

void TextureWorkspace::export_omt() {
    if (const auto t = shared()) saving_.save_as(t);
}

void TextureWorkspace::drop(const std::vector<fs::path>& files) {
    std::vector<fs::path> pictures, textures;
    for (const fs::path& f : files) {
        const std::string type = lower(to_utf8(f.extension()));
        if (type == ".png") pictures.push_back(f);
        else if (type == TextureDocument::kExtension) textures.push_back(f);
    }
    if (!pictures.empty()) {
        ensure();
        std::vector<std::pair<std::string, paint::Pixels>> read;
        for (const fs::path& f : pictures) {
            try {
                const auto bytes = read_file(f);
                if (!bytes) throw std::runtime_error("cannot be read");
                read.emplace_back(to_utf8(f.stem()), paint::read_picture(*bytes));
            } catch (const std::exception& e) {
                if (say) say(to_utf8(f.filename()) + ": " + e.what());
            }
        }
        painter_.drop_pictures(read);
    }
    if (textures.empty()) return;
    if (active()) return import_.open(textures.front());
    for (const fs::path& f : textures) {
        if (std::string error; !open_file(f, &error) && say) say(to_utf8(f.filename()) + ": " + error);
    }
}

// ---- The frame around the panels

void TextureWorkspace::build_layout(ImGuiID dock, ImVec2) {
    ImGuiID middle = dock;
    const ImGuiID right = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Right, 0.25f, nullptr, &middle);
    ImGui::DockBuilderDockWindow(kCanvas, middle);
    Workspaces::dock_tabs(right, {kLayers, kNoise, kSymmetry});
}

std::vector<JavaPanel> TextureWorkspace::java_panels() const {
    return {{"Canvas", kCanvas}, {"Layers", kLayers}, {"Noise Filter", kNoise}, {"Symmetry", kSymmetry}};
}

void TextureWorkspace::draw_toolbar() {
    follow();
    const Style style;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {4, 2});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {4, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {4, 2});
    if (ImGui::BeginChild("##texture-menus", {0, kMenuHeight}, ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_MenuBar)) {
        if (ImGui::BeginMenuBar()) {
            draw_menus();
            ImGui::EndMenuBar();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(3);
    draw_tool_options(painter_, preferences_);
}

void TextureWorkspace::draw_menus() {
    draw_file_menu();
    draw_edit_menu();
    draw_view_menu();
    if (ImGui::BeginMenu("Filters")) {
        if (ImGui::MenuItem("Noise...")) shows_noise_ ^= true;
        ImGui::EndMenu();
    }
    draw_tools_menu();
    if (ImGui::MenuItem("About") && on_about) on_about();
    ImGui::Separator();
    ImGui::SameLine();
    const ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
    ImGui::PushStyleColor(ImGuiCol_Button, {0, 0, 0, 0});
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, {accent.x, accent.y, accent.z, 0.4f});
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, {accent.x, accent.y, accent.z, 1});
    if (ImGui::Button("Preferences") && run) run("editor.preferences");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Open preferences window (%s)", shortcut("editor.preferences").c_str());
    ImGui::PopStyleColor(3);
    const std::string status = std::format("Canvas: {} | Zoom: {:4}%", size_text(active()), percent(active()));
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(status.c_str()).x);
    ImGui::TextUnformatted(status.c_str());
}

void TextureWorkspace::draw_file_menu() {
    if (!ImGui::BeginMenu("File")) return;
    const auto item = [this](const char* title, const char* command) {
        if (ImGui::MenuItem(title, shortcut(command).c_str()) && run) run(command);
    };
    item("New...", "texture.new_texture");
    item("Open Project...", "texture.open_project");
    item("Save Project", "file.save");
    item("Save Project As...", "file.save_as");
    ImGui::Separator();
    if (ImGui::MenuItem("Import PNG...")) import_picture();
    if (ImGui::BeginMenu("Export")) {
        if (ImGui::MenuItem("Export...")) export_.open();
        if (ImGui::MenuItem("Export as PNG...")) export_png();
        if (ImGui::MenuItem("Export as OMT...")) export_omt();
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Close Texture", nullptr, false, any())) close_active();
    ImGui::Separator();
    if (ImGui::MenuItem("Home Screen") && on_home) on_home();
    ImGui::Separator();
    if (ImGui::MenuItem("Exit") && on_quit) on_quit();
    ImGui::EndMenu();
}

void TextureWorkspace::draw_edit_menu() {
    if (!ImGui::BeginMenu("Edit")) return;
    const TextureDocument* const t = active();
    const auto item = [this](const char* title, const char* command, bool enabled) {
        if (ImGui::MenuItem(title, shortcut(command).c_str(), false, enabled) && run) run(command);
    };
    item("Undo", "edit.undo", t && t->history().can_undo());
    item("Redo", "edit.redo", t && t->history().can_redo());
    ImGui::Separator();
    item("Delete Selection", "texture.delete_selection", t && t->has_selection());
    item("Deselect All", "texture.deselect", t && t->has_selection());
    ImGui::Separator();
    if (ImGui::MenuItem("Resize Face Texture...", nullptr, false, t && t->face() && t->face()->material > 0)) {
        resize_.open(t->face()->face, t->width(), t->height());
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Symmetry...")) shows_symmetry_ ^= true;
    ImGui::EndMenu();
}

void TextureWorkspace::draw_view_menu() {
    if (!ImGui::BeginMenu("View")) return;
    if (ImGui::BeginMenu("Panels")) {
        if (ImGui::MenuItem("Layers", nullptr, shows_layers_)) shows_layers_ ^= true;
        if (ImGui::MenuItem("Color", nullptr, shows_colors_)) shows_colors_ ^= true;
        ImGui::EndMenu();
    }
    ImGui::Separator();
    ImGui::MenuItem("Grid", shortcut("texture.toggle_grid").c_str(), &grid_);
    ImGui::Separator();
    for (const auto& [title, command] : {std::pair{"Zoom In", "texture.zoom_in"}, {"Zoom Out", "texture.zoom_out"}, {"Reset View", "texture.reset_view"}}) {
        if (ImGui::MenuItem(title, shortcut(command).c_str()) && run) run(command);
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Reset Layout") && run) run("layout.reset");
    ImGui::EndMenu();
}

void TextureWorkspace::draw_tools_menu() {
    const auto entries = plugin_entries ? plugin_entries() : std::vector<PluginEntry>{};
    if (entries.empty() || !ImGui::BeginMenu("Tools")) return;
    const bool saved = active() && !active()->path().empty();
    for (const PluginEntry& e : entries) {
        if (e.divided && &e != &entries.front()) ImGui::Separator();
        if (ImGui::MenuItem(e.title.c_str(), nullptr, false, saved || !e.needs_texture)) e.run();
    }
    ImGui::EndMenu();
}

float TextureWorkspace::draw_beside(float height) {
    const Style style;
    const ImVec2 at = ImGui::GetCursorScreenPos(), room = ImGui::GetContentRegionAvail();
    ImGui::GetWindowDrawList()->AddRectFilled(at, {at.x + room.x, at.y + room.y}, ImGui::GetColorU32(ImGuiCol_WindowBg));
    constexpr ImGuiWindowFlags kFixed = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (shows_colors_) {
        ImGui::BeginChild("##color_column", {column_, height}, ImGuiChildFlags_None, kFixed);
        colors_.draw(painter_);
        ImGui::EndChild();
        ImGui::SameLine(0, 0);
        draw_splitter(height);
        ImGui::SameLine(0, 0);
    }
    ImGui::BeginChild("##tools_column", {points(kToolsWidth), height}, ImGuiChildFlags_None, kFixed);
    strip_.draw(painter_);
    ImGui::EndChild();
    const float x = ImGui::GetItemRectMax().x - 0.5f;
    ImGui::GetForegroundDrawList()->AddLine({x, ImGui::GetItemRectMin().y}, {x, ImGui::GetItemRectMax().y}, ImGui::GetColorU32(ImGuiCol_Separator));
    return ImGui::GetItemRectMax().x - at.x;
}

void TextureWorkspace::draw_splitter(float height) {
    ImGui::InvisibleButton("##color_column_splitter", {kSplitter, height});
    const bool hovered = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    if (hovered || held) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (held) column_ = std::clamp(column_ + ImGui::GetIO().MouseDelta.x, kLeastColumn, kMostColumn);
    if (ImGui::IsItemDeactivated()) {
        preferences_.set_float(paint::pref::kColorColumn, column_);
        preferences_.save();
    }
    const float x = ImGui::GetItemRectMin().x + kSplitter / 2;
    ImGui::GetWindowDrawList()->AddLine({x, ImGui::GetItemRectMin().y}, {x, ImGui::GetItemRectMax().y},
                                        ImGui::GetColorU32(held ? ImGuiCol_SeparatorActive : hovered ? ImGuiCol_SeparatorHovered : ImGuiCol_Separator));
}

float TextureWorkspace::footer_height() const { return kStatusHeight + 4; }

void TextureWorkspace::draw_footer() {
    const Style style;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {8, 4});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    if (ImGui::BeginChild("##texture-status", {0, kStatusHeight}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::Separator();
        ImGui::TextDisabled("%s", status_.c_str());
        const TextureDocument* const t = active();
        std::string right = painter_.tool().name();
        right += canvas_.hovered() && t ? std::format("  |  {:4},{:4}", canvas_.hovered()->x, canvas_.hovered()->y) : "  |     -,   -";
        right += std::format("  |  {}  |  {:4}%", size_text(t), percent(t));
        if (t && t->has_selection()) right += std::format("  |  sel {}x{}", t->selection()->bounds().w, t->selection()->bounds().h);
        const float x = ImGui::GetWindowWidth() - ImGui::CalcTextSize(right.c_str()).x - 12;
        if (x > ImGui::GetCursorPosX()) ImGui::SameLine(x);
        else ImGui::SameLine();
        ImGui::TextDisabled("%s", right.c_str());
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
}

// ---- The panels

void TextureWorkspace::draw_panels(float, bool shown) {
    follow();
    if (!shown) {
        was_shown_ = false;
        return;
    }
    const Style style;
    draw_canvas();
    if (shows_layers_) {
        ImGui::SetNextWindowSizeConstraints({220, 160}, {400, std::max(160.f, ImGui::GetMainViewport()->WorkSize.y)});
        ImGui::SetNextWindowSize({280, 360}, ImGuiCond_FirstUseEver);
        if (ImGui::Begin(kLayers, &shows_layers_)) {
            if (active()) layers_.draw(*active());
            else ImGui::TextDisabled("No texture open");
        }
        ImGui::End();
    }
    draw_dialogs();
    if (shows_noise_) {
        if (!noise_was_shown_) ImGui::SetNextWindowFocus();
        if (ImGui::Begin(kNoise, &shows_noise_)) noise_.draw(shared());
        ImGui::End();
    }
    noise_was_shown_ = shows_noise_;
    if (shows_symmetry_) {
        if (!symmetry_was_shown_) ImGui::SetNextWindowFocus();
        if (ImGui::Begin(kSymmetry, &shows_symmetry_)) draw_symmetry(painter_.symmetry, active() ? active()->width() : 16, active() ? active()->height() : 16);
        ImGui::End();
    }
    symmetry_was_shown_ = shows_symmetry_;
    if (!was_shown_) ImGui::SetWindowFocus(kCanvas);
    was_shown_ = true;
}

void TextureWorkspace::draw_dialogs() {
    new_.draw();
    export_.draw();
    import_.draw();
    resize_.draw();
}

void TextureWorkspace::draw_canvas() {
    // It has its place, without a tab of its own.
    ImGuiWindowClass fixed;
    fixed.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_NoTabBar | ImGuiDockNodeFlags_NoWindowMenuButton | ImGuiDockNodeFlags_NoDockingOverMe;
    ImGui::SetNextWindowClass(&fixed);
    if (ImGui::Begin(kCanvas)) {
        draw_tabs();
        follow();
        if (active()) canvas_.draw(painter_, grid_, grid_opacity_);
        else draw_nothing_open();
    }
    ImGui::End();
}

void TextureWorkspace::draw_nothing_open() {
    constexpr const char *kTitle = "No texture open", *kHint = "Open a texture, or Edit Texture on a model face.";
    constexpr float kButton = 130;
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const auto middle = [&](float width) { ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, (room.x - width) / 2)); };
    const float height = ImGui::GetTextLineHeightWithSpacing() * 2 + ImGui::GetFrameHeightWithSpacing() + 12;
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::max(0.f, (room.y - height) / 2));
    middle(ImGui::CalcTextSize(kTitle).x);
    ImGui::TextUnformatted(kTitle);
    middle(ImGui::CalcTextSize(kHint).x);
    ImGui::TextDisabled("%s", kHint);
    ImGui::Dummy({0, 8});
    middle(kButton * 2 + ImGui::GetStyle().ItemSpacing.x);
    if (ImGui::Button("New Texture...", {kButton, 0})) new_.open();
    ImGui::SameLine();
    if (ImGui::Button("Open Project...", {kButton, 0})) open_texture();
}

void TextureWorkspace::draw_tabs() {
    const Document* const front = documents_.active();
    if (!front) {
        tab_shown_ = nullptr;
        return;
    }
    // Another one came to the front from outside: the bar follows, a frame later. An agent may have gone on to the next by then.
    const bool lead = front != tab_shown_ || (tab_asked_ && tab_asked_ != front);
    tab_asked_ = lead ? front : nullptr;
    const auto all = documents_.all();
    std::vector<std::shared_ptr<Document>> closing;
    const Document* chosen = nullptr;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {10, 4});
    {
        const RightClickGuard guard;
        if (ImGui::BeginTabBar("##textureDocTabs", ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_FittingPolicyScroll)) {
            for (const auto& d : all) {
                const auto& t = static_cast<const TextureDocument&>(*d);
                const std::string id = std::format("{}", static_cast<const void*>(d.get())), file = to_utf8(t.path());
                bool keep = true;
                const bool selected = ImGui::BeginTabItem((t.title() + "###texdoc" + id).c_str(), &keep,
                                                          (t.unsaved() ? ImGuiTabItemFlags_UnsavedDocument : 0) | (lead && d.get() == front ? ImGuiTabItemFlags_SetSelected : 0));
                if (ImGui::IsItemHovered()) {
                    if (t.face()) ImGui::SetTooltip("%s of the model (%s)\nEdits preview live on the model;\nclosing saves the model.", t.title().c_str(), size_text(&t).c_str());
                    else ImGui::SetTooltip("%s\n%s%s", file.empty() ? "Not saved yet" : file.c_str(), size_text(&t).c_str(), t.unsaved() ? "  -  unsaved changes" : "");
                    if (ImGui::IsMouseReleased(ImGuiMouseButton_Middle)) keep = false;
                }
                const std::string menu = "##texdocctx" + id;
                guard.menu(menu.c_str());
                if (ImGui::BeginPopup(menu.c_str())) {
                    if (ImGui::MenuItem("Close")) keep = false;
                    if (ImGui::MenuItem("Close Others", nullptr, false, all.size() > 1)) std::ranges::copy_if(all, std::back_inserter(closing), [&](const auto& o) { return o != d; });
                    if (ImGui::MenuItem("Close All")) closing = all;
                    if (!file.empty() && ImGui::MenuItem("Copy Path")) ImGui::SetClipboardText(file.c_str());
                    ImGui::EndPopup();
                }
                if (selected) {
                    chosen = d.get();
                    ImGui::EndTabItem();
                }
                if (!keep && std::ranges::find(closing, d) == closing.end()) closing.push_back(d);
            }
            ImGui::EndTabBar();
        }
    }
    ImGui::PopStyleVar();
    if (!closing.empty()) close(closing);
    else if (!lead && chosen && chosen != front) documents_.activate(chosen);
    if (!lead || chosen == front) tab_shown_ = documents_.active();
}

}  // namespace mason::editor
