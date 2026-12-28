#include "app/document_tabs.hpp"

#include "app/ui.hpp"

#include <format>

namespace mason::editor {

void draw_document_tabs(DocumentSet& documents, SaveFlow& saving) {
    if (documents.all().empty()) return;
    const RightClickGuard guard;
    if (!ImGui::BeginTabBar("##documents", ImGuiTabBarFlags_FittingPolicyScroll | ImGuiTabBarFlags_AutoSelectNewTabs)) return;
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID last = ImGui::GetID("##active");
    const Document* const front = documents.active();
    // Another document came to the front from outside: the bar follows. Else the documents follow the bar.
    const bool lead = storage->GetVoidPtr(last) != front;
    std::shared_ptr<Document> closing;
    for (const auto& d : std::vector(documents.all())) {
        bool open = true;
        const ImGuiTabItemFlags flags = (d->unsaved() ? ImGuiTabItemFlags_UnsavedDocument : 0) | (lead && d.get() == front ? ImGuiTabItemFlags_SetSelected : 0);
        const bool selected = ImGui::BeginTabItem(std::format("{}###{}", d->title(), static_cast<const void*>(d.get())).c_str(), &open, flags);
        const std::string menu = std::format("##menu-{}", static_cast<const void*>(d.get()));
        guard.menu(menu.c_str());
        if (ImGui::BeginPopup(menu.c_str())) {
            if (ImGui::MenuItem("Save", nullptr, false, d->unsaved())) saving.save({d});
            if (ImGui::MenuItem("Save As...")) saving.save_as(d);
            if (ImGui::MenuItem("Close")) open = false;
            ImGui::EndPopup();
        }
        if (selected) {
            if (!lead) documents.activate(d.get());
            ImGui::EndTabItem();
        }
        if (!open) closing = d;
    }
    ImGui::EndTabBar();
    storage->SetVoidPtr(last, documents.active());
    if (closing) {
        saving.before_closing({closing}, [&documents, closing] { documents.close(closing.get()); });
    }
}

}  // namespace mason::editor
