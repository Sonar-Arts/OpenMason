#include "app/uidoc/details_host.hpp"

#include "uidoc/document_commands.hpp"

namespace mason::editor::uiwork {

namespace {

using Declared = std::vector<author::HostRequirement>;

void draw_declared(Shared& s, const Declared& list, bool provider) {
    for (const author::HostRequirement& h : list) {
        if (ImGui::SmallButton(("x##host" + h.id).c_str())) s.run(set_host_requirement(provider, h.id, std::nullopt, false));
        ImGui::SameLine();
        ImGui::TextUnformatted((h.id + " v" + std::to_string(h.version) + (h.optional ? " (optional)" : "") + (provider ? " (provider)" : "")).c_str());
    }
}

void draw_offered(Shared& s, const char* label, author::Versions offered, const Declared& declared, bool provider) {
    for (const author::HostRequirement& h : declared) offered.erase(h.id);
    if (offered.empty()) return;
    if (ImGui::Button(label)) ImGui::OpenPopup(label);
    if (!ImGui::BeginPopup(label)) return;
    for (const auto& [id, version] : offered) {
        if (ImGui::Selectable((id + " v" + std::to_string(version)).c_str())) s.run(set_host_requirement(provider, id, version, false));
    }
    ImGui::EndPopup();
}

}  // namespace

void draw_host_contracts(Shared& s) {
    const ArchivePtr archive = s.doc()->shared_archive();  // a step puts another in its place
    const author::Manifest& m = archive->manifest;
    if (m.host_apis.empty() && m.providers.empty()) ImGui::TextDisabled("None declared");
    draw_declared(s, m.host_apis, false);
    draw_declared(s, m.providers, true);
    const std::shared_ptr<const author::Host> game = s.project.game().host;
    if (!game) return;
    draw_offered(s, "+ host API##addHostApi", game->host_apis, m.host_apis, false);
    ImGui::SameLine();
    draw_offered(s, "+ provider##addProvider", game->providers, m.providers, true);
}

}  // namespace mason::editor::uiwork
