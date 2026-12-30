// The variants of an asset, each with a model instead of the asset's or none: Java's SBEVariantsEditor.
#include "app/asset/editor_window.hpp"
#include "app/asset/tab_widgets.hpp"
#include "asset/container.hpp"

namespace mason::editor::assetui {

void EditorWindow::draw_variants() {
    const auto variants = state().variants;
    if (variants.empty()) {
        dim("No variants declared. Add one to attach a per-variant OMO override.");
    } else {
        line("Declared variants (" + std::to_string(variants.size()) + ")");
        dim("Per-variant model overrides fall back to the base OMO when unset.");
    }
    gap(6);
    ImGui::Separator();
    gap(4);

    std::optional<std::size_t> gone;
    for (std::size_t i = 0; i < variants.size(); ++i) {
        const asset::Variant& v = variants[i];
        ImGui::PushID(static_cast<int>(i));
        const auto use = draw_head(i, {"VARIANT", false, asset::trimmed(v.name), "model: " + (!v.model ? "base OMO" : v.model.label.empty() ? "(loaded)" : v.model.label), {}});
        if (use.hovered == "remove") ImGui::SetTooltip("Remove this variant");
        if (use.clicked == "remove") gone = i;
        gap(2);
        dim("  ");
        ImGui::SameLine();
        if (const auto name = text_field("Name##variant", "variant name", v.name, kNameField)) {
            edit("Rename Variant", "variant.name." + std::to_string(i), [&](asset::AssetState& s) { s.variants[i].name = *name; });
        }
        const SlotUse model = file_slot("Model:", v.model);
        if (model == SlotUse::pick) {
            services_.pick_model([apply = later(), i](asset::Part file, const fs::path&) {
                apply("Set Variant Model", [&](asset::AssetState& s) {
                    if (i < s.variants.size()) s.variants[i].model = std::move(file);
                });
            });
        }
        if (model == SlotUse::clear) edit("Clear Variant Model", "", [&](asset::AssetState& s) { s.variants[i].model = {}; });
        if (const std::string problem = asset::variant_problem(state(), i); !problem.empty()) error_line(problem);
        gap(8);
        ImGui::PopID();
    }
    if (gone) edit("Remove Variant", "", [&](asset::AssetState& s) { s.variants.erase(s.variants.begin() + static_cast<std::ptrdiff_t>(*gone)); });
    if (ImGui::Button("+ Add variant")) {
        edit("Add Variant", "", [](asset::AssetState& s) { s.variants.push_back({"variant" + std::to_string(s.variants.size() + 1), {}}); });
    }
}

}  // namespace mason::editor::assetui
