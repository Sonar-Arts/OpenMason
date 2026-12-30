// Which FX play on which events of an asset: Java's FxBindingsEditor. The rules are in asset/fx_checks.
#include "app/asset/editor_window.hpp"
#include "app/asset/tab_widgets.hpp"
#include "app/panel_rows.hpp"
#include "asset/container.hpp"
#include "asset/fx_checks.hpp"

#include <algorithm>

namespace mason::editor::assetui {

namespace {
constexpr const char* kEvents[] = {"break", "hit", "place", "step", "ambient", "hurt", "death"};
constexpr int kComponents[] = {1, 3, 4};
}  // namespace

const fx::FxCatalog& EditorWindow::catalog() {
    if (!catalog_) {
        catalog_ = std::make_shared<const fx::FxCatalog>(fx::FxCatalog::scan(services_.around.project(), services_.known, services_.targets));
        document_->know(catalog_);
    }
    return *catalog_;
}

void EditorWindow::draw_fx() {
    const auto bindings = state().fx;
    if (bindings.empty()) dim("No FX bound - nothing plays on this asset's events.");
    else line("FX bindings (" + std::to_string(bindings.size()) + ")");
    dim("Events: break, hit, place, step, ambient (runs while the asset exists), or any custom name the game raises.");
    dim("Known FX: " + std::to_string(catalog().entries().size()) + " (project .omfx files, plugin FX + engine presets)");
    ImGui::SameLine();
    if (ImGui::SmallButton("Rescan")) catalog_.reset();
    for (const std::string& problem : catalog().problems()) toned_text(Tone::warning, "Unreadable FX file " + problem);

    gap(4);
    dim("Add:");
    const auto add = [&](const char* label, const char* event) {
        ImGui::SameLine();
        if (ImGui::SmallButton(label)) edit("Bind FX", "", [&](asset::AssetState& s) { s.fx.emplace_back().event = event; });
    };
    for (const char* event : kEvents) add(event, event);
    add("+ custom", "");
    gap(6);
    ImGui::Separator();
    gap(4);

    std::optional<std::size_t> gone;
    for (std::size_t i = 0; i < bindings.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (draw_binding(i, bindings[i])) gone = i;
        if (const std::string problem = asset::fx_problem(state(), i, &catalog()); !problem.empty()) error_line(problem);
        for (const std::string& warning : asset::fx_warnings(state(), i, catalog())) toned_text(Tone::warning, warning);
        gap(8);
        ImGui::PopID();
    }
    if (gone) edit("Remove FX Binding", "", [&](asset::AssetState& s) { s.fx.erase(s.fx.begin() + static_cast<std::ptrdiff_t>(*gone)); });
}

void EditorWindow::edit_binding(std::size_t row, const char* label, const char* key, const std::function<void(asset::FxBinding&)>& change) {
    edit(label, *key ? std::string("fx.") + key + "." + std::to_string(row) : "", [&](asset::AssetState& s) { change(s.fx[row]); });
}

bool EditorWindow::draw_binding(std::size_t row, const asset::FxBinding& b) {
    const std::string event = asset::trimmed(b.event), fx = asset::trimmed(b.fx);
    line((event.empty() ? "(no event)" : event) + "  ->  " + (fx.empty() ? "(no FX)" : fx));
    ImGui::SameLine();
    const bool remove = soft_danger_button("Remove", {points(kRemoveButton), 0});

    if (const auto text = text_field("Event", "event name", b.event, kNameField)) edit_binding(row, "Rename FX Event", "event", [&](asset::FxBinding& f) { f.event = *text; });
    ImGui::SameLine();
    if (const auto text = text_field("FX", "fx id", b.fx, 220)) edit_binding(row, "Choose FX", "fx", [&](asset::FxBinding& f) { f.fx = *text; });
    ImGui::SameLine();
    if (ImGui::BeginCombo("##pick_fx", "Pick...", ImGuiComboFlags_NoPreview)) {
        for (const fx::FxCatalog::Entry& e : catalog().entries()) {
            if (ImGui::Selectable((e.id + "  (" + e.origin + ")").c_str(), e.id == fx)) edit_binding(row, "Choose FX", "", [&](asset::FxBinding& f) { f.fx = e.id; });
        }
        ImGui::EndCombo();
    }

    auto offset = b.offset;
    bool tint = b.tint;
    ImGui::SetNextItemWidth(points(260));
    if (ImGui::DragFloat3("Offset", offset.data(), 0.01f)) edit_binding(row, "Move FX", "offset", [&](asset::FxBinding& f) { f.offset = offset; });
    tip("Where the FX plays, in blocks, relative to the event position the game reports (a block's centre, an entity's feet), in the asset's local space.");
    ImGui::SameLine();
    if (ImGui::Checkbox("Tint from texture", &tint)) edit_binding(row, "Tint FX", "", [&](asset::FxBinding& f) { f.tint = tint; });
    tip("The game tints the FX with a colour sampled from this asset's texture (debris coloured like the block).");
    draw_params(row, b);
    return remove;
}

void EditorWindow::draw_params(std::size_t row, const asset::FxBinding& b) {
    std::optional<std::size_t> gone;
    for (std::size_t k = 0; k < b.params.size(); ++k) {
        asset::FxBinding::Param p = b.params[k];
        const std::string place = "param." + std::to_string(k);
        const auto change = [&](const char* label, const char* key) {
            edit_binding(row, label, *key ? (place + key).c_str() : "", [&](asset::FxBinding& f) { f.params[k] = p; });
        };
        ImGui::PushID(static_cast<int>(k));
        dim("  ");
        ImGui::SameLine();
        if (auto name = text_field("##name", "parameter", p.name, 120)) p.name = std::move(*name), change("Rename FX Parameter", ".name");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(points(120));
        if (ImGui::BeginCombo("##kind", fx::FxCatalog::kind_name(p.components).c_str())) {
            for (const int components : kComponents) {
                if (!ImGui::Selectable(fx::FxCatalog::kind_name(components).c_str(), components == p.components) || components == p.components) continue;
                p.components = components;
                change("Set FX Parameter's Kind", "");
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(points(240));
        if (p.components == 1   ? ImGui::DragFloat("##v", p.values.data(), 0.01f)
            : p.components == 3 ? ImGui::DragFloat3("##v", p.values.data(), 0.01f)
                                : ImGui::ColorEdit4("##v", p.values.data())) {
            change("Set FX Parameter", ".value");
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) gone = k;
        ImGui::PopID();
    }
    if (gone) edit_binding(row, "Remove FX Parameter", "", [&](asset::FxBinding& f) { f.params.erase(f.params.begin() + static_cast<std::ptrdiff_t>(*gone)); });
    dim("  ");
    ImGui::SameLine();
    draw_new_param(row, b);
}

// Those the FX declares and the binding does not set yet, and any other.
void EditorWindow::draw_new_param(std::size_t row, const asset::FxBinding& b) {
    if (!ImGui::BeginCombo("##add_param", "Override a parameter...", ImGuiComboFlags_NoPreview)) return;
    const auto add = [&](const asset::FxBinding::Param& p) { edit_binding(row, "Add FX Parameter", "", [&](asset::FxBinding& f) { f.params.push_back(p); }); };
    if (const fx::FxCatalog::Entry* const e = catalog().find(asset::trimmed(b.fx))) {
        for (const fx::FxCatalog::Param& p : e->params) {
            if (std::ranges::any_of(b.params, [&](const auto& set) { return asset::trimmed(set.name) == p.name; })) continue;
            if (ImGui::Selectable((p.name + "  (" + fx::FxCatalog::kind_name(p.components) + ")").c_str())) add({p.name, p.components, p.usual});
        }
        if (e->params.empty()) dim(e->id + " declares no parameters");
    }
    if (ImGui::Selectable("Custom...")) add({});
    ImGui::EndCombo();
}

}  // namespace mason::editor::assetui
