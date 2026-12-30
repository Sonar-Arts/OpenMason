#include "app/held_view.hpp"

#include "app/cards.hpp"
#include "app/ui.hpp"

#include <algorithm>

namespace mason::editor {

void HeldView::draw_choice(const char* view) {
    if (!items_.any()) return;
    const char* const none = "(empty hands)";
    // The files are read only when somebody wants something of them.
    const auto name = [&] {
        const auto& all = items_.list();
        const auto now = std::ranges::find(all, holding_, &HeldItems::Listed::id);
        return now == all.end() ? holding_ : now->label;
    };
    ImGui::SetNextItemWidth(points(170));
    if (ImGui::BeginCombo(("Held##" + std::string(view)).c_str(), holding_.empty() ? none : name().c_str())) {
        if (ImGui::Selectable(none, holding_.empty())) holding_.clear();
        const auto& all = items_.list();
        const bool groups = !all.empty() && all.front().group != all.back().group;
        const std::string* group = nullptr;
        for (const HeldItems::Listed& i : all) {
            if (groups && (!group || *group != i.group)) ImGui::SeparatorText(i.group.c_str());
            group = &i.group;
            if (ImGui::Selectable((i.label + "##" + i.id).c_str(), i.id == holding_)) holding_ = i.id;
        }
        ImGui::EndCombo();
    }
    if (!holding_.empty() && !problem_.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("Held: %s", problem_.c_str());
    ImGui::SameLine();
}

bool HeldView::place(const CharacterDocument& character, const float* skin, Scene& into) {
    problem_.clear();
    auto item = holding_.empty() ? nullptr : items_.find(holding_, &problem_);
    if (item != item_) {
        gpu_.reset();
        item_ = std::move(item);
    }
    if (!item_) return false;
    const auto at = held_at(*item_, character, skin, &problem_);
    if (!at) return false;
    if (!gpu_) gpu_ = std::make_unique<GpuModel>(item_->model);
    into.asset = &item_->model;
    into.model = gpu_.get();
    into.placed = *at;
    return true;
}

}  // namespace mason::editor
