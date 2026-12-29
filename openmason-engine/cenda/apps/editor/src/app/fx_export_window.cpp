#include "app/fx_export_window.hpp"

#include "app/cards.hpp"
#include "app/panel_rows.hpp"
#include "app/schema_editor.hpp"
#include "app/ui.hpp"

#include <algorithm>
#include <cctype>

namespace mason::editor {

namespace {

constexpr float kWidth = 560, kHeight = 400;

// A dim heading in capitals, with room around it.
void group(std::string title) {
    std::ranges::transform(title, title.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    ImGui::Dummy({0, points(6)});
    ImGui::TextDisabled("%s", title.c_str());
    ImGui::Separator();
    ImGui::Dummy({0, points(2)});
}

}  // namespace

void FxExportWindow::show(cenda::omformat::omfx::Document document, std::vector<std::string> notes) {
    export_.open(std::move(document), std::move(notes));
    center_ = true;
}

void FxExportWindow::draw() {
    if (!export_.is_open()) return;
    const ImVec2 size{points(kWidth), points(kHeight)};
    ImGui::SetNextWindowSize(size, ImGuiCond_FirstUseEver);
    if (std::exchange(center_, false)) {
        const ImGuiViewport* const v = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos({v->Pos.x + (v->Size.x - size.x) * 0.5f, v->Pos.y + (v->Size.y - size.y) * 0.5f}, ImGuiCond_Always);
        ImGui::SetNextWindowFocus();
    }
    bool open = true;
    if (ImGui::Begin(("Export FX - " + export_.id() + "###fx_export").c_str(), &open, ImGuiWindowFlags_NoCollapse)) draw_tabs();
    ImGui::End();
    if (!open) export_.close();
}

void FxExportWindow::draw_tabs() {
    for (const std::string& note : export_.notes()) toned_text(Tone::warning, note);
    if (!ImGui::BeginTabBar("##fxExportTabs")) return;
    // "Export" has the order 0; before it only what asked for that.
    bool drawn = false;
    const auto own = [&] {
        if (std::exchange(drawn, true) || !ImGui::BeginTabItem("Export##export")) return;
        draw_export();
        ImGui::EndTabItem();
    };
    for (fx::FxExport::Section& s : export_.sections()) {
        if (s.order >= 0) own();
        if (!ImGui::BeginTabItem((s.title + "##" + s.id).c_str())) continue;
        s.there |= SchemaEditor{}.draw(s.schema, s.value);
        ImGui::EndTabItem();
    }
    own();
    ImGui::EndTabBar();
}

void FxExportWindow::draw_export() {
    const auto formats = export_.formats();
    group("Format");
    if (ImGui::BeginCombo("##fxTarget", export_.format()->title.c_str())) {
        for (int i = 0; i < static_cast<int>(formats.size()); ++i) {
            const fx::ExportFormat& f = formats[static_cast<std::size_t>(i)];
            if (ImGui::Selectable((f.title + "##" + f.id).c_str(), i == export_.selected())) export_.select(i);
        }
        ImGui::EndCombo();
    }
    const fx::ExportFormat format = *export_.format();
    std::string name;
    try {
        name = export_.file_name();
    } catch (const std::invalid_argument& e) {
        return toned_text(Tone::error, e.what());
    }
    ImGui::TextDisabled("File: %s", name.c_str());

    const auto deployment = export_.deployment();
    ImGui::Dummy({0, points(6)});
    if (ImGui::Button("Export...")) {
        dialog_.save_file("Export " + format.name, folder_() / from_utf8(name), format.extension, [this](const fs::path& p) { export_.export_to(p); });
    }
    if (deployment.possible) {
        ImGui::SameLine();
        if (primary_button("Deploy to Game")) export_.deploy();
        ImGui::TextDisabled("Deploys to %s", to_utf8(deployment.folder).c_str());
    } else if (format.deploys()) {
        toned_text(Tone::warning, "Deploy unavailable: " + deployment.reason);
    }

    if (export_.has_conflict()) {
        ImGui::Dummy({0, points(6)});
        toned_text(Tone::warning, "The game already has a different " + to_utf8(export_.conflict_file().filename()) + ":");
        ImGui::TextWrapped("%s", to_utf8(export_.conflict_file()).c_str());
        const bool replace = soft_danger_button("Replace");
        ImGui::SameLine();
        const bool keep = ImGui::Button("Keep the game's file");
        if (replace || keep) export_.resolve_conflict(replace);
    }
    if (!export_.message().empty()) {
        ImGui::Dummy({0, points(6)});
        toned_text(export_.failed() ? Tone::error : Tone::success, export_.message());
    }
}

}  // namespace mason::editor
