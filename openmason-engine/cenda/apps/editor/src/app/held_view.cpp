#include "app/held_view.hpp"

#include "app/ui.hpp"

namespace mason::editor {

void HeldView::draw_choice() {
    if (!items_.any()) return;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
    if (!ImGui::BeginCombo("Held", holding_.empty() ? "Empty Hands" : item_ ? item_->label.c_str() : holding_.c_str())) {
        return help("An item of the game, held as it is there. It is not saved");
    }
    if (ImGui::Selectable("Empty Hands", holding_.empty())) holding_.clear();
    for (const HeldItems::Listed& i : items_.list()) {
        if (ImGui::Selectable((i.label + "###" + i.id).c_str(), i.id == holding_)) holding_ = i.id;
    }
    ImGui::EndCombo();
}

void HeldView::draw_problem() const {
    if (!holding_.empty() && !problem_.empty()) toned_text(Tone::warning, problem_);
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
