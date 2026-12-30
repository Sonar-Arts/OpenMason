#include "app/asset/editor_window.hpp"
#include "app/asset/tab_widgets.hpp"
#include "asset/container.hpp"

#include <algorithm>

namespace mason::editor::assetui {

void EditorWindow::draw_field(const std::string& name, const std::string& hint, std::string asset::AssetState::* field) {
    if (const auto text = text_field(name.c_str(), hint, state().*field)) {
        edit("Edit " + name, "metadata." + name, [&](asset::AssetState& s) { s.*field = *text; });
    }
}

void EditorWindow::draw_metadata() {
    if (const asset::Blob omo = state().model ? state().main(container_) : nullptr) {
        if (ImGui::Button("Open Model in Editor")) services_.around.open_model(*omo, state().name.find_first_not_of(" \t") == std::string::npos ? state().id : state().name);
        tip("Loads a COPY of the embedded model into the viewport (the " + services_.extension_of(container_) + " file itself is not touched; Save becomes Save As)");
        ImGui::Separator();
    }
    group_heading("Identity");
    draw_field(container_.noun + " ID", "e.g. " + asset::qualified(services_.targets.active(), container_.example_id), &asset::AssetState::id);
    if (!container_.id_list.empty()) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Taken IDs...##taken")) ids_.show_ids(container_);
    }
    draw_field(container_.noun + " Name", "e.g. " + container_.example_name, &asset::AssetState::name);

    group_heading("Classification");
    draw_types();
    draw_field("Pack", "e.g. default, expansion_1", &asset::AssetState::pack);
    for (const AssetSection* const s : services_.forms->sections(container_.id, false)) {
        if (!s->metadata || (!s->form.empty() && !services_.forms->draws(*s))) continue;
        group_heading(s->title);
        draw_section_tab(*s);
    }

    group_heading("Attribution");
    draw_field("Author", "Creator name or studio", &asset::AssetState::author);
    ImGui::TextUnformatted("Description");
    if (const auto text = text_area("##desc", state().description)) {
        edit("Edit Description", "metadata.description", [&](asset::AssetState& s) { s.description = *text; });
    }
    if (!container_.states.own() && state().model) draw_base_model();
}

void EditorWindow::draw_types() {
    if (container_.types.empty()) return;
    const auto known = std::ranges::find(container_.types, lower(state().type), &AssetContainer::Type::id);
    const std::string& now = known != container_.types.end() ? known->id : container_.types.front().id;
    const std::string name = container_.noun + " Type";
    if (!ImGui::BeginCombo(name.c_str(), now.c_str())) return;
    for (const AssetContainer::Type& t : container_.types) {
        const bool chosen = t.id == now;
        if (ImGui::Selectable(t.id.c_str(), chosen) && !chosen) edit("Edit " + name, "", [&](asset::AssetState& s) { s.type = t.id; });
        if (chosen) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
}

// Every variant and state has this model where it brings none of its own.
void EditorWindow::draw_base_model() {
    group_heading("Base Model");
    dim("Embedded OMO applied to every variant/state unless overridden.");
    dim("Model:");
    ImGui::SameLine(points(80));
    if (const asset::Part& model = state().content) {
        line(model.label.empty() ? "(loaded)" : model.label);
        ImGui::SameLine();
        dim("(" + asset::human_bytes(model.bytes->size()) + ")");
    } else {
        dim("(none)");
    }
    ImGui::SameLine();
    if (!ImGui::SmallButton("Replace...")) return;
    services_.pick_model([this, apply = later()](asset::Part file, const fs::path&) {
        services_.around.say("Base model set to " + file.label);
        apply("Replace Base Model", [&](asset::AssetState& s) { s.content = std::move(file); });
    });
}

}  // namespace mason::editor::assetui
