// The character definition an asset can embed, and whether it fits the model: Java's SBECharacterTab, with its colours.
#include "app/asset/editor_window.hpp"
#include "app/asset/tab_widgets.hpp"

#include <format>

namespace mason::editor::assetui {

namespace {
constexpr ImVec4 kWrong{0.95f, 0.45f, 0.4f, 1}, kNote{0.95f, 0.8f, 0.4f, 1}, kFits{0.45f, 0.85f, 0.5f, 1};
void colored(ImVec4 c, const std::string& text) { ImGui::TextColored(c, "%s", text.c_str()); }
}  // namespace

void EditorWindow::draw_character() {
    ImGui::TextWrapped("The entity's character definition (.omchar): role map, reference pose, limits, chains, sockets and metrics, made in Open Mason's Character workspace. "
                       "Character and creature types embed one; the game reads proportions and sockets from it.");
    ImGui::Spacing();
    if (ImGui::Button(state().character ? "Replace..." : "Embed .omchar...")) {
        services_.pick("Open Character", {".omchar"}, [apply = later()](asset::Part file, const fs::path&) {
            apply("Embed Character", [&](asset::AssetState& s) { s.character = std::move(file); });
        });
    }
    if (state().character) {
        ImGui::SameLine();
        if (ImGui::Button("Remove")) edit("Remove Character", "", [](asset::AssetState& s) { s.character = {}; });
    }
    ImGui::Separator();
    if (!state().character) return dim("No character definition embedded.");

    const asset::Part& omchar = state().character;
    if (character_.omchar != omchar.bytes || character_.omo != state().content.bytes) {
        character_ = {omchar.bytes, state().content.bytes, asset::check_character(omchar.bytes, state().content.bytes)};
    }
    const asset::CharacterReport& r = character_.report;
    line("Source: " + omchar.label + "  (" + std::to_string(omchar.bytes->size()) + " bytes)");
    if (!r.unreadable.empty()) return colored(kWrong, "Unreadable: " + r.unreadable);
    line("Profile: " + r.profile + "   roles mapped: " + std::to_string(r.roles));
    line(std::format("Height {:.3f}   eye height {:.3f}   width {:.3f}   hip height {:.3f}", r.height, r.eye_height, r.width, r.hip_height));
    std::string sockets;
    for (const std::string& s : r.sockets) sockets += (sockets.empty() ? "" : ", ") + s;
    ImGui::TextWrapped("Sockets: %s", sockets.empty() ? "(none)" : sockets.c_str());
    if (r.errors.empty()) colored(kFits, "Fits the model's skeleton.");
    for (const std::string& e : r.errors) colored(kWrong, e);
    for (const std::string& w : r.warnings) colored(kNote, w);
}

}  // namespace mason::editor::assetui
