#include "app/project_browser.hpp"

#include "app/cards.hpp"
#include "app/ui.hpp"
#include "core/log.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <cctype>

namespace mason::editor {

namespace {

constexpr const char* kPayload = "mason.asset";
constexpr const char* kViews[] = {"Grid", "List", "Compact"};
constexpr std::string_view kViewKey = "ui.shell.browser.view", kOrderKey = "ui.shell.browser.sort", kDownKey = "ui.shell.browser.descending";

}  // namespace

std::optional<DraggedAsset> accept_asset(const std::function<bool(std::string_view)>& takes) {
    const auto read = [](const ImGuiPayload& p) {
        const std::string_view text(static_cast<const char*>(p.Data), static_cast<std::size_t>(p.DataSize));
        const std::size_t cut = text.find('\n');
        return DraggedAsset{std::string(text.substr(0, cut)), from_utf8(text.substr(cut + 1))};
    };
    const ImGuiPayload* now = ImGui::GetDragDropPayload();
    if (!now || !now->IsDataType(kPayload) || !takes(read(*now).type)) return std::nullopt;
    const ImGuiPayload* dropped = ImGui::AcceptDragDropPayload(kPayload);
    return dropped ? std::optional(read(*dropped)) : std::nullopt;
}

ProjectBrowser::ProjectBrowser(const Contributions& known, const GameTargets& targets, const ProjectSession& session,
                               Preferences& preferences, Actions actions)
    : known_(known), targets_(targets), session_(session), preferences_(preferences), actions_(std::move(actions)), thumbnails_(known, targets),
      view_(static_cast<View>(std::clamp(preferences.integer(kViewKey, 0), 0, 2))),
      order_(preferences.integer(kOrderKey, 0) == 1 ? AssetOrder::type : AssetOrder::name), descending_(preferences.flag(kDownKey, false)) {}

void ProjectBrowser::set_view(View v) {
    view_ = v;
    preferences_.set(kViewKey, static_cast<int>(v));
}

const std::vector<Asset>& ProjectBrowser::project() {
    if (!project_) project_ = session_.is_open() ? assets_in(session_.root(), known_) : std::vector<Asset>{};
    return *project_;
}

const std::vector<Asset>& ProjectBrowser::game() {
    if (!game_) {
        const GameTarget* t = targets_.active();
        game_ = t ? assets_of(*t, targets_, known_, actions_.opens) : std::vector<Asset>{};
    }
    return *game_;
}

namespace {

void centered(const std::string& text, bool dim = true) {
    ImGui::SetCursorPosX(std::max(0.f, (ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(text.c_str()).x) / 2));
    if (dim) ImGui::TextDisabled("%s", text.c_str());
    else ImGui::TextUnformatted(text.c_str());
}

// At once, as every tooltip of this panel.
void tooltip(const std::string& text) {
    if (!text.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text.c_str());
}

// Between two groups of the toolbar.
void gap() {
    ImGui::SameLine();
    ImGui::Spacing();
    ImGui::SameLine();
}

// What fits into the width, "..." where it was cut.
std::string cut(std::string text, float width) {
    if (ImGui::CalcTextSize(text.c_str()).x <= width) return text;
    while (!text.empty() && ImGui::CalcTextSize((text + "...").c_str()).x > width) {
        while ((static_cast<unsigned char>(text.back()) & 0xC0) == 0x80) text.pop_back();
        text.pop_back();
    }
    return text + "...";
}

// ".OMO Model"
std::string kind(const Asset& a) {
    std::string extension = to_utf8(a.path.extension());
    std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return extension + " " + a.type_name;
}

std::string named(const Asset& a) { return a.name + " (" + kind(a) + ")"; }

}  // namespace

void ProjectBrowser::draw() {
    thumbnails_.update();
    if (session_.is_open()) {
        draw_files("##project", &ProjectBrowser::project, session_.file().name(), to_utf8(session_.root()));
    } else {
        ImGui::Dummy({0, std::max(0.f, ImGui::GetContentRegionAvail().y * 0.35f)});
        centered("No project open");
        ImGui::Spacing();
        centered("Open a project to browse its .OMO and .OMT files");
    }
    open_what_was_pressed();
}

void ProjectBrowser::draw_with_game() {
    if (!ImGui::BeginTabBar("##sources")) return;
    if (ImGui::BeginTabItem("Project")) {
        draw();
        ImGui::EndTabItem();
    }
    if (const GameTarget* t = targets_.active(); t && ImGui::BeginTabItem((t->name + "###game").c_str())) {
        thumbnails_.update();
        draw_files("##game", &ProjectBrowser::game, t->name, to_utf8(targets_.place(*t).tree));
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
    open_what_was_pressed();
}

// Not while they are drawn: opening a file may read the folders again, and with them the lists.
void ProjectBrowser::open_what_was_pressed() {
    if (const auto a = std::exchange(opened_, std::nullopt)) actions_.open(*a);
}

void ProjectBrowser::draw_toolbar(const std::string& whose, const std::string& folder) {
    if (ImGui::Button("New Model") && actions_.new_model) actions_.new_model();
    tooltip("Create a new blank cube model");
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) refresh();
    tooltip("Rescan the project folder");
    gap();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Search:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(220));
    ImGui::InputTextWithHint("##search", "Filter assets...", &search_);
    if (searching()) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) search_.clear();
    }
    gap();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("View:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(100));
    int view = static_cast<int>(view_);
    if (ImGui::Combo("##view", &view, kViews, IM_ARRAYSIZE(kViews))) set_view(static_cast<View>(view));
    if (view_ == View::list) {
        gap();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Sort:");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(points(100));
        int order = static_cast<int>(order_);
        if (ImGui::Combo("##sort", &order, "Name\0Type\0")) {
            order_ = static_cast<AssetOrder>(order);
            preferences_.set(kOrderKey, order);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(descending_ ? "\u2193###direction" : "\u2191###direction")) {
            descending_ = !descending_;
            preferences_.set(kDownKey, descending_);
        }
        tooltip(std::string("Sort order: ") + (descending_ ? "Descending" : "Ascending") + "\nClick to toggle");
    }
    ImGui::SameLine();
    const std::string text = whose + "  \u00b7  " + folder;
    const float room = ImGui::GetContentRegionAvail().x, width = ImGui::CalcTextSize(text.c_str()).x;
    if (width < room) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + room - width);
    ImGui::TextDisabled("%s", text.c_str());
    tooltip(folder);
}

void ProjectBrowser::draw_files(const char* id, const std::vector<Asset>& (ProjectBrowser::*files)(), const std::string& whose, const std::string& folder) {
    draw_toolbar(whose, folder);
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float footer = ImGui::GetTextLineHeightWithSpacing() + points(12);
    if (ImGui::BeginChild(id, {room.x, std::max(1.f, room.y - footer)}, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar)) {
        const auto shown = arranged((this->*files)(), searching() ? search_ : "", order_, descending_);
        if (shown.empty() && view_ == View::grid) {
            for (int i = 0; i < 3; ++i) ImGui::Spacing();
            centered("No assets in this project");
            ImGui::Spacing();
            centered(searching() ? "Try clearing your search." : "Save .OMO or .OMT files into the project folder, then click Refresh.", false);
        } else if (shown.empty()) {
            ImGui::Spacing();
            ImGui::TextDisabled("No assets in this project.");
        } else if (view_ == View::grid) {
            draw_grid(shown);
        } else if (view_ == View::list) {
            draw_list(shown);
        } else {
            draw_compact(shown);
        }
    }
    ImGui::EndChild();
    ImGui::Spacing();
    ImGui::TextDisabled("%s", selected_.empty() ? "No asset selected" : ("Selected: " + selected_).c_str());
    if (searching()) {
        ImGui::SameLine();
        ImGui::TextDisabled(" | Searching: \"%s\"", search_.c_str());
    }
}

// A file that has no picture gets a dark tile with its type, framed as the pictures are. The Java editor leaves it empty; it lists only one
// such type.
void ProjectBrowser::draw_picture(const Asset& a, ImVec2 at, View view) {
    const Thumbnails::Picture* const p = thumbnails_.of(a);
    const auto which = static_cast<std::size_t>(view);
    const float size = points(static_cast<float>(Thumbnails::kSizes[which]));
    if (!p || !p->textures[which]) {
        if (!p && thumbnails_.makes(a)) return;  // it is being made
        ImDrawList* const draw = ImGui::GetWindowDrawList();
        const ImVec2 end{at.x + size, at.y + size};
        draw->AddRectFilled(at, end, ImGui::GetColorU32(ImGuiCol_FrameBg));
        draw->AddRect(at, end, IM_COL32(0x66, 0x66, 0x66, 255));
        if (view != View::grid) return;
        const std::string type = to_utf8(a.path.extension()).substr(1);
        ImFont* const font = ImGui::GetFont();
        float letters = ImGui::GetFontSize();
        const float width = font->CalcTextSizeA(letters, FLT_MAX, 0, type.c_str()).x, room = size - points(8);
        if (width > room) letters *= room / width;
        const ImVec2 text = font->CalcTextSizeA(letters, FLT_MAX, 0, type.c_str());
        draw->AddText(font, letters, {at.x + (size - text.x) / 2, at.y + (size - text.y) / 2}, ImGui::GetColorU32(ImGuiCol_TextDisabled), type.c_str());
        return;
    }
    ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(p->textures[which]), at, {at.x + size, at.y + size},
                                         {0, p->upwards ? 1.f : 0.f}, {1, p->upwards ? 0.f : 1.f});
}

void ProjectBrowser::item(const Asset& a, bool pressed, const std::string& tip) {
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
        const std::string text = a.type + "\n" + to_utf8(a.path);
        ImGui::SetDragDropPayload(kPayload, text.data(), text.size());
        ImGui::Text("Place: %s", a.name.c_str());
        ImGui::EndDragDropSource();
        return;
    }
    const auto select = [&] {
        selected_ = named(a);
        opened_ = a;
    };
    // Letting go of a file one began to drag is no click on it.
    if (pressed && !ImGui::GetDragDropPayload()) select();
    tooltip(tip);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##menu");
    if (!ImGui::BeginPopup("##menu")) return;
    ImGui::TextUnformatted(a.name.c_str());
    ImGui::Separator();
    if (ImGui::MenuItem("Select")) select();
    if (ImGui::MenuItem("Copy Name")) ImGui::SetClipboardText(a.name.c_str());
    if (ImGui::MenuItem("Copy Path")) ImGui::SetClipboardText(to_utf8(a.path).c_str());
    ImGui::Separator();
    if (ImGui::MenuItem("Refresh Thumbnail")) thumbnails_.forget(a.path);
    if (!a.packed && session_.is_open() && is_inside(a.path, session_.root()) && ImGui::MenuItem("Delete...")) {
        doomed_ = a;
        ask_delete_ = true;
        error_.clear();
    }
    ImGui::EndPopup();
}

void ProjectBrowser::draw_grid(const std::vector<const Asset*>& assets) {
    const float picture = points(64), width = points(100), between = points(8);
    const int columns = std::max(1, static_cast<int>((ImGui::GetContentRegionAvail().x + between) / (width + between)));
    const int count = static_cast<int>(assets.size());
    ImGuiListClipper rows;
    rows.Begin((count + columns - 1) / columns);
    while (rows.Step()) {
        for (int i = rows.DisplayStart * columns; i < std::min(rows.DisplayEnd * columns, count); ++i) {
            const Asset& a = *assets[static_cast<std::size_t>(i)];
            if (i % columns) ImGui::SameLine();
            ImGui::PushID(to_utf8(a.path).c_str());
            ImGui::BeginGroup();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const bool pressed = ImGui::InvisibleButton("##file", {picture, picture});
            draw_picture(a, at, View::grid);
            if (ImGui::IsItemHovered()) {
                ImGui::GetWindowDrawList()->AddRect(at, {at.x + picture, at.y + picture}, ImGui::GetColorU32(ImGuiCol_HeaderHovered), 0.f, 2.f);
            }
            item(a, pressed, a.name + "\n" + kind(a));
            ImGui::TextUnformatted(cut(a.name, picture).c_str());
            ImGui::Dummy({width, 0});
            ImGui::EndGroup();
            ImGui::PopID();
        }
    }
}

void ProjectBrowser::draw_list(const std::vector<const Asset*>& assets) {
    constexpr ImGuiTableFlags flags =
        ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("##list", 4, flags)) return;
    ImGui::TableSetupColumn("Icon", ImGuiTableColumnFlags_WidthFixed, points(40));
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, points(240));
    ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, points(110));
    ImGui::TableSetupColumn("Path", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableHeadersRow();
    ImGuiListClipper rows;
    rows.Begin(static_cast<int>(assets.size()));
    while (rows.Step()) {
        for (int i = rows.DisplayStart; i < rows.DisplayEnd; ++i) {
            const Asset& a = *assets[static_cast<std::size_t>(i)];
            const std::string path = to_utf8(a.path);
            ImGui::PushID(path.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            draw_picture(a, ImGui::GetCursorScreenPos(), View::list);
            ImGui::Dummy({points(32), points(32)});
            ImGui::TableNextColumn();
            item(a, ImGui::Selectable((a.name + "###file").c_str()), "");
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(kind(a).c_str());
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", path.c_str());
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
}

void ProjectBrowser::draw_compact(const std::vector<const Asset*>& assets) {
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 2});
    ImGuiListClipper rows;
    rows.Begin(static_cast<int>(assets.size()));
    while (rows.Step()) {
        for (int i = rows.DisplayStart; i < rows.DisplayEnd; ++i) {
            const Asset& a = *assets[static_cast<std::size_t>(i)];
            const std::string path = to_utf8(a.path);
            ImGui::PushID(path.c_str());
            draw_picture(a, ImGui::GetCursorScreenPos(), View::compact);
            ImGui::Dummy({points(16), points(16)});
            ImGui::SameLine(0, points(4));
            item(a, ImGui::Selectable((a.name + "###file").c_str()), path);
            ImGui::PopID();
        }
    }
    ImGui::PopStyleVar();
}

void ProjectBrowser::draw_dialogs() {
    constexpr const char* title = "Delete Asset";
    if (std::exchange(ask_delete_, false)) ImGui::OpenPopup(title);
    if (!begin_dialog(title, 460)) return;
    if (doomed_) {
        ImGui::TextWrapped("Permanently delete '%s' (%s) from disk?", doomed_->name.c_str(), kind(*doomed_).c_str());
        ImGui::TextDisabled("%s", to_utf8(doomed_->path).c_str());
        ImGui::Spacing();
        toned_text(Tone::error, "This permanently deletes the file from disk. This cannot be undone.");
    }
    if (!error_.empty()) toned_text(Tone::error, error_);
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    const ImVec2 size{points(110), points(26)};
    if ((danger_button("Delete", size) || (!ImGui::IsWindowAppearing() && dialog_confirmed())) && doomed_) {
        std::error_code ec;
        if (fs::remove(doomed_->path, ec)) {
            log_info("Deleted {}", to_utf8(doomed_->path));
            thumbnails_.forget(doomed_->path);
            actions_.deleted(doomed_->path);
            if (selected_ == named(*doomed_)) selected_.clear();
            refresh();
            ImGui::CloseCurrentPopup();
        } else {
            error_ = "Not deleted: " + (ec ? ec.message() : std::string("it is no longer there"));
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", size) || dialog_cancelled()) ImGui::CloseCurrentPopup();
    end_dialog();
}

}  // namespace mason::editor
