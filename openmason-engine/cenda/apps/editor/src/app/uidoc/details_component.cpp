// The Details panel: what binds an element to the data of the host, and the component it uses with what it changes of it.
#include "app/panel_rows.hpp"
#include "app/uidoc/details_panel.hpp"
#include "app/uidoc/glyphs.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>

namespace mason::editor::uiwork {

namespace {

std::string summary(const ui::Override& o) {
    std::string out;
    const auto add = [&](const std::string& part) { out += (out.empty() ? "" : ", ") + part; };
    if (!o.props.empty()) add(std::to_string(o.props.size()) + (o.props.size() == 1 ? " prop" : " props"));
    if (!o.style.empty()) add(std::to_string(o.style.size()) + " style");
    if (!o.add_classes.empty() || !o.remove_classes.empty()) add("classes");
    return out.empty() ? "(empty)" : out;
}

}  // namespace

ArchivePtr DetailsPanel::component(const std::string& id) {
    Screen* const screen = s_.screen();
    return screen != nullptr ? screen->assets().component(id) : nullptr;
}

// --- Bindings -----------------------------------------------------------------------------------------------

void DetailsPanel::draw_bindings(const DetailsTarget& t) {
    const ui::Node& n = *t.node();
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Data Source");
    ImGui::SameLine(DetailRows::label_width());
    if (const std::string of = n.id + "|" + n.data_source; of != source_of_ && !typing_source_) {
        source_ = n.data_source;
        source_of_ = of;
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##dataSource", "inherited (e.g. session or .item)", &source_);
    typing_source_ = ImGui::IsItemActive();
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        source_of_.clear();
        s_.run(set_data_source(n.id, fields::trimmed(source_)));
    }
    widgets::tip("The data path this element supplies to its subtree (Unity-style inherited data source).\nA leading '.' is relative to the inherited source.");
    if (n.bindings.empty()) {
        ImGui::TextDisabled("No bindings. Bind a property, style or class to host data:");
    } else if (ImGui::BeginTable("##bindings", 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Target", ImGuiTableColumnFlags_WidthStretch, 1.1f);
        ImGui::TableSetupColumn("Path", ImGuiTableColumnFlags_WidthStretch, 1.2f);
        ImGui::TableSetupColumn("Mode", ImGuiTableColumnFlags_WidthStretch, 0.8f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
        for (const ui::Binding& b : n.bindings) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(b.target.c_str());
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted((b.path + (b.converter.empty() ? "" : "  |" + b.converter)).c_str());
            widgets::tip(b.path + (b.converter.empty() ? "" : "\nconverter: " + b.converter));
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo(("##mode" + b.target).c_str(), std::string(ui::word(b.mode)).c_str())) {
                for (const std::string_view word : ui::Words<ui::BindingMode>::names) {
                    const ui::BindingMode mode = *ui::from_word<ui::BindingMode>(word);
                    if (!ImGui::Selectable(std::string(word).c_str(), mode == b.mode)) continue;
                    ui::Binding changed = b;
                    changed.mode = mode;
                    s_.run(set_binding(n.id, b.target, changed));
                }
                ImGui::EndCombo();
            }
            ImGui::TableNextColumn();
            if (widgets::icon_button(("##unbind" + b.target).c_str(), ImGui::GetFrameHeight(), glyphs::cross, "Remove binding")) s_.run(set_binding(n.id, b.target, std::nullopt));
        }
        ImGui::EndTable();
    }
    draw_new_binding(t, (w - ImGui::GetFrameHeight() - 12) / 2);
}

void DetailsPanel::draw_new_binding(const DetailsTarget& t, float width) {
    const ui::Node& n = *t.node();
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo("##bindTarget", bind_target_.empty() ? "target" : bind_target_.c_str())) {
        const auto offer = [&](const std::string& target) {
            if (ImGui::Selectable(target.c_str())) bind_target_ = target;
        };
        if (const Widget* const w = t.widget()) {
            for (const WidgetProperty& p : w->properties) offer("prop:" + p.name);
        }
        if (const ArchivePtr c = n.instance ? component(n.instance->component) : nullptr; c && c->document.component) {
            for (const ui::Param& p : c->document.component->params) offer("prop:" + p.name);
        }
        for (const char* property : {"display", "visibility", "opacity", "color", "background-color", "width", "height"}) offer(std::string("style:") + property);
        for (const std::string& c : n.classes) offer("class:" + c);
        ImGui::EndCombo();
    }
    ImGui::SameLine(0, 4);
    ImGui::SetNextItemWidth(width);
    ImGui::InputTextWithHint("##bindPath", "path (.field or root.x)", &bind_path_);
    ImGui::SameLine(0, 4);
    const std::string path = fields::trimmed(bind_path_);
    if (widgets::icon_button("##addBinding", ImGui::GetFrameHeight(), glyphs::plus, "Add binding", false, !bind_target_.empty() && !path.empty())) {
        s_.run(set_binding(n.id, bind_target_, ui::Binding{.target = bind_target_, .path = path, .converter = {}}));
        bind_path_.clear();
    }
}

// --- The component an instance uses -------------------------------------------------------------------------

void DetailsPanel::draw_component(DetailRows& rows) {
    const DetailsTarget& t = rows.target();
    const ui::Node& n = *t.node();
    const ui::ComponentUse& use = *n.instance;
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Component");
    ImGui::SameLine(DetailRows::label_width());
    ImGui::TextUnformatted(use.component.c_str());
    ImGui::SameLine();
    if (const author::Dependency* const row = t.doc.archive().dependencies.find(use.component)) {
        widgets::badge(row->embedded() ? "embedded" : "shared", row->embedded() ? glyphs::rgba(0.86f, 0.62f, 0.30f, 1) : glyphs::rgba(0.40f, 0.72f, 0.95f, 1));
    } else {
        widgets::badge("missing row", ImGui::ColorConvertFloat4ToU32(tone(Tone::error)));
    }
    const std::vector<ProjectContext::Entry> files = s_.project.components();
    const auto file = std::find_if(files.rbegin(), files.rend(), [&](const ProjectContext::Entry& e) { return e.document_id == use.component; });
    if (file != files.rend()) {
        const bool open = ImGui::Button("Open Component");
        widgets::tip("Opens " + file->relative + " in a new tab");
        if (open) s_.documents.open(file->path);
    }
    const ArchivePtr found = component(use.component);
    widgets::caption("Parameters");
    if (!found || !found->document.component) {
        toned_text(Tone::warning, "The component cannot be resolved, so its parameters are unknown. Existing values are kept.");
        for (const auto& [name, value] : use.params) ImGui::BulletText("%s = %s", name.c_str(), fields::display(value).c_str());
    } else {
        const ui::Component& contract = *found->document.component;
        for (const ui::Param& p : contract.params) {
            const auto it = use.params.find(p.name);
            const fields::Maybe value = it == use.params.end() ? fields::Maybe() : it->second, effective = p.default_value.value_or(ui::Value());
            const std::string tip = p.name + " (" + std::string(ui::word(p.type)) + ")\nDefault: " + fields::display(effective);
            const float width = rows.begin(spaced(p.name), tip, value.has_value(), t.bound("prop:" + p.name));
            rows.apply(value_field(rows, "par_" + p.name, p.type, value, effective, width, [](const std::string& v) { return ui::Value(v); }),
                       [&](const fields::Maybe& v) { return set_param(n.id, p.name, v); });
            if (rows.end(value.has_value(), p.name)) s_.run(set_param(n.id, p.name, std::nullopt));
        }
        if (!contract.slots.empty()) {
            widgets::caption("Slots");
            for (const ui::Slot& slot : contract.slots) {
                const auto it = use.slots.find(slot.name);
                const std::size_t count = it == use.slots.end() ? 0 : it->second.size();
                ImGui::BulletText("%s  (%zu%s", slot.name.c_str(), count, count == 1 ? " element)" : " elements)");
            }
            ImGui::TextDisabled("Drop elements on a slot row in the Hierarchy to fill it.");
        }
    }
    widgets::caption("Overrides");
    if (use.overrides.empty()) ImGui::TextDisabled("None. Double-click into the instance on the canvas to override its internals.");
    for (const ui::Override& o : use.overrides) {
        const std::string key = n.id + "/" + o.target;
        ImGui::AlignTextToFramePadding();
        if (ImGui::Selectable((o.target + ":  " + summary(o) + "##ov" + o.target).c_str(), false, 0, {ImGui::GetContentRegionAvail().x - 70, 0})) t.doc.select({key});
        ImGui::SameLine();
        if (ImGui::SmallButton(("Reset##ov" + o.target).c_str())) s_.run(reset_override(key));
    }
}

void DetailsPanel::draw_overrides(const DetailsTarget& t) {
    const ui::Override* const o = t.overridden;
    if (o == nullptr || (o->props.empty() && o->style.empty() && o->add_classes.empty() && o->remove_classes.empty())) {
        ImGui::TextDisabled("Nothing overridden: this element shows the component's own values.");
        return;
    }
    ImGui::TextUnformatted(("Overridden here: " + summary(*o)).c_str());
    if (soft_danger_button("Reset All to Component Source")) s_.run(reset_override(t.keys.front()));
}

}  // namespace mason::editor::uiwork
