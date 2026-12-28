#include "app/project_browser.hpp"

#include "app/ui.hpp"
#include "core/log.hpp"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>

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

void ProjectBrowser::draw() {
    thumbnails_.update();
    draw_toolbar();
    if (!ImGui::BeginTabBar("##sources")) return;
    if (ImGui::BeginTabItem("Project")) {
        if (!session_.is_open()) hint("No project is open.");
        else draw_assets("##project", project(), "The project has no files yet.");
        ImGui::EndTabItem();
    }
    if (const GameTarget* t = targets_.active(); t && ImGui::BeginTabItem((t->name + "###game").c_str())) {
        draw_assets("##game", game(), "Its resources were not found. Preferences has a page for the game.");
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
    // Not before: opening a file may read the folders again, and the lists that are drawn with them.
    if (const auto a = std::exchange(opened_, std::nullopt)) actions_.open(*a);
}

void ProjectBrowser::draw_toolbar() {
    const float em = ImGui::GetFontSize();
    // In a row of their own: the panel is narrow where it is docked.
    if (ImGui::Button("New Model") && actions_.new_model) actions_.new_model();
    help("Create a new blank cube model");
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) refresh();
    help("Rescan the project folder");
    ImGui::SetNextItemWidth(std::clamp(ImGui::GetContentRegionAvail().x - em * 22, em * 6, em * 16));
    ImGui::InputTextWithHint("##search", "Search", &search_, ImGuiInputTextFlags_EscapeClearsAll);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(em * 6);
    int view = static_cast<int>(view_);
    if (ImGui::Combo("##view", &view, kViews, IM_ARRAYSIZE(kViews))) set_view(static_cast<View>(view));
    help("How the files are shown");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(em * 5);
    int order = static_cast<int>(order_);
    if (ImGui::Combo("##sort", &order, "Name\0Type\0")) {
        order_ = static_cast<AssetOrder>(order);
        preferences_.set(kOrderKey, order);
    }
    help("What they are sorted by");
    ImGui::SameLine();
    if (ImGui::ArrowButton("##direction", descending_ ? ImGuiDir_Down : ImGuiDir_Up)) {
        descending_ = !descending_;
        preferences_.set(kDownKey, descending_);
    }
    help(descending_ ? "Z to A" : "A to Z");
}

void ProjectBrowser::draw_assets(const char* id, const std::vector<Asset>& assets, const char* none) {
    if (assets.empty()) return hint(none);
    const auto shown = arranged(assets, search_, order_, descending_);
    if (shown.empty()) return hint("Nothing has that name.");
    if (ImGui::BeginChild(id)) {
        if (view_ == View::grid) draw_grid(shown);
        else if (view_ == View::list) draw_list(shown);
        else draw_compact(shown);
    }
    ImGui::EndChild();
}

void ProjectBrowser::draw_picture(const Asset& a, ImVec2 at, float size) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const Thumbnails::Picture* p = thumbnails_.of(a);
    if (p && p->texture) {
        const float longest = static_cast<float>(std::max(p->width, p->height));
        const ImVec2 half{size / 2 * static_cast<float>(p->width) / longest, size / 2 * static_cast<float>(p->height) / longest};
        const ImVec2 middle{at.x + size / 2, at.y + size / 2};
        draw->AddImage(static_cast<ImTextureID>(p->texture), {middle.x - half.x, middle.y - half.y}, {middle.x + half.x, middle.y + half.y},
                       {0, p->upwards ? 1.f : 0.f}, {1, p->upwards ? 0.f : 1.f});
        return;
    }
    // A sheet with the type's name.
    const float round = size * 0.08f;
    draw->AddRectFilled(at, {at.x + size, at.y + size}, ImGui::GetColorU32(ImGuiCol_FrameBg), round);
    draw->AddRect(at, {at.x + size, at.y + size}, ImGui::GetColorU32(ImGuiCol_Border), round);
    const float text_size = std::min(ImGui::GetFontSize(), size * 0.3f);
    const ImVec2 w = ImGui::GetFont()->CalcTextSizeA(text_size, size, 0, a.type.c_str());
    draw->AddText(ImGui::GetFont(), text_size, {at.x + (size - w.x) / 2, at.y + (size - w.y) / 2}, ImGui::GetColorU32(ImGuiCol_TextDisabled),
                  a.type.c_str());
}

void ProjectBrowser::item(const Asset& a, bool pressed) {
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
        const std::string text = a.type + "\n" + to_utf8(a.path);
        ImGui::SetDragDropPayload(kPayload, text.data(), text.size());
        ImGui::TextUnformatted(a.name.c_str());
        ImGui::EndDragDropSource();
        return;
    }
    // Letting go of a file one began to drag is no click on it.
    if (pressed && !ImGui::GetDragDropPayload()) {
        selected_ = a.path;
        opened_ = a;
    }
    help(a.label() + "\n" + to_utf8(a.path));
    if (!ImGui::BeginPopupContextItem("##menu")) return;
    selected_ = a.path;
    ImGui::TextDisabled("%s", a.label().c_str());
    ImGui::Separator();
    if (ImGui::MenuItem("Open", nullptr, false, actions_.opens(a.type))) opened_ = a;
    if (ImGui::MenuItem("Copy Name")) ImGui::SetClipboardText(a.name.c_str());
    if (ImGui::MenuItem("Copy Path")) ImGui::SetClipboardText(to_utf8(a.path).c_str());
    if (ImGui::MenuItem("Refresh Thumbnail")) thumbnails_.forget(a.path);
    if (!a.packed && session_.is_open() && is_inside(a.path, session_.root())) {
        ImGui::Separator();
        if (ImGui::MenuItem("Delete...")) {
            doomed_ = a;
            ask_delete_ = true;
            error_.clear();
        }
    }
    ImGui::EndPopup();
}

void ProjectBrowser::draw_grid(const std::vector<const Asset*>& assets) {
    const float em = ImGui::GetFontSize(), picture = em * 6, gap = em * 0.5f;
    const ImVec2 tile{picture + gap, picture + gap + ImGui::GetTextLineHeightWithSpacing()};
    const int columns = std::max(1, static_cast<int>(ImGui::GetContentRegionAvail().x / tile.x));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    ImGuiListClipper rows;
    rows.Begin((static_cast<int>(assets.size()) + columns - 1) / columns, tile.y);
    while (rows.Step()) {
        for (int i = rows.DisplayStart * columns; i < std::min(rows.DisplayEnd * columns, static_cast<int>(assets.size())); ++i) {
            const Asset& a = *assets[static_cast<std::size_t>(i)];
            if (i % columns) ImGui::SameLine();
            ImGui::PushID(to_utf8(a.path).c_str());
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const bool pressed = ImGui::InvisibleButton("##file", tile);
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const ImVec2 end{at.x + tile.x, at.y + tile.y};
            if (ImGui::IsItemHovered() || selected_ == a.path) {
                draw->AddRectFilled(at, end, ImGui::GetColorU32(ImGui::IsItemHovered() ? ImGuiCol_HeaderHovered : ImGuiCol_Header), gap);
            }
            draw_picture(a, {at.x + gap / 2, at.y + gap / 2}, picture);
            if (const auto* p = thumbnails_.of(a); p && p->texture) {
                // Which of the files of that name it is.
                const float small = em * 0.75f;
                const ImVec2 w = ImGui::GetFont()->CalcTextSizeA(small, picture, 0, a.type.c_str());
                const ImVec2 corner{at.x + gap / 2 + picture, at.y + gap / 2 + picture}, from{corner.x - w.x - 6, corner.y - w.y - 2};
                draw->AddRectFilled(from, corner, IM_COL32(0, 0, 0, 150), 3, ImDrawFlags_RoundCornersTopLeft);
                draw->AddText(ImGui::GetFont(), small, {from.x + 3, from.y + 1}, IM_COL32(230, 230, 235, 255), a.type.c_str());
            }
            const float width = ImGui::CalcTextSize(a.name.c_str()).x, room = tile.x - gap;
            const ImVec2 text{at.x + gap / 2 + std::max(0.f, (room - width) / 2), at.y + gap + picture};
            ImGui::RenderTextEllipsis(draw, text, {end.x - gap / 2, end.y}, end.x - gap / 2, a.name.c_str(), nullptr, nullptr);
            ImGui::PopStyleVar();
            item(a, pressed);
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
            ImGui::PopID();
        }
    }
    ImGui::PopStyleVar();
}

void ProjectBrowser::draw_list(const std::vector<const Asset*>& assets) {
    const float em = ImGui::GetFontSize(), picture = em * 2;
    if (!ImGui::BeginTable("##list", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable)) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 2);
    ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, em * 10);
    ImGui::TableSetupColumn("Folder", ImGuiTableColumnFlags_WidthStretch, 3);
    ImGui::TableHeadersRow();
    ImGuiListClipper rows;
    rows.Begin(static_cast<int>(assets.size()));
    while (rows.Step()) {
        for (int i = rows.DisplayStart; i < rows.DisplayEnd; ++i) {
            const Asset& a = *assets[static_cast<std::size_t>(i)];
            ImGui::PushID(to_utf8(a.path).c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const bool pressed = ImGui::Selectable("##file", selected_ == a.path, ImGuiSelectableFlags_SpanAllColumns, {0, picture});
            item(a, pressed);
            draw_picture(a, at, picture);
            const float down = at.y + (picture - ImGui::GetTextLineHeight()) / 2;
            ImGui::GetWindowDrawList()->AddText({at.x + picture + em * 0.5f, down}, ImGui::GetColorU32(ImGuiCol_Text), a.name.c_str());
            for (const std::string* text : {&a.type_name, &a.folder}) {
                ImGui::TableNextColumn();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (picture - ImGui::GetTextLineHeight()) / 2);
                ImGui::TextDisabled("%s", text->c_str());
            }
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
}

void ProjectBrowser::draw_compact(const std::vector<const Asset*>& assets) {
    const float picture = ImGui::GetTextLineHeight();
    ImGuiListClipper rows;
    rows.Begin(static_cast<int>(assets.size()));
    while (rows.Step()) {
        for (int i = rows.DisplayStart; i < rows.DisplayEnd; ++i) {
            const Asset& a = *assets[static_cast<std::size_t>(i)];
            ImGui::PushID(to_utf8(a.path).c_str());
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const bool pressed = ImGui::Selectable("##file", selected_ == a.path);
            item(a, pressed);
            draw_picture(a, at, picture);
            ImGui::GetWindowDrawList()->AddText({at.x + picture * 1.4f, at.y}, ImGui::GetColorU32(ImGuiCol_Text), a.name.c_str());
            ImGui::PopID();
        }
    }
}

void ProjectBrowser::draw_dialogs() {
    constexpr const char* title = "Delete File";
    if (std::exchange(ask_delete_, false)) ImGui::OpenPopup(title);
    if (!begin_dialog(title, 460)) return;
    const float em = ImGui::GetFontSize();
    if (doomed_) {
        ImGui::TextWrapped("%s", to_utf8(doomed_->path).c_str());
        if (actions_.is_open(doomed_->path)) hint("It is open. What is open stays, and has to be saved again to be kept.");
        else hint("This cannot be undone.");
    }
    if (!error_.empty()) toned_text(Tone::error, error_);
    ImGui::Spacing();
    if (danger_button("Delete", {em * 8, 0}) && doomed_) {
        std::error_code ec;
        if (fs::remove(doomed_->path, ec)) {
            log_info("Deleted {}", to_utf8(doomed_->path));
            thumbnails_.forget(doomed_->path);
            actions_.deleted(doomed_->path);
            refresh();
            ImGui::CloseCurrentPopup();
        } else {
            error_ = "Not deleted: " + (ec ? ec.message() : std::string("it is no longer there"));
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {em * 8, 0}) || dialog_cancelled()) ImGui::CloseCurrentPopup();
    end_dialog();
}

}  // namespace mason::editor
