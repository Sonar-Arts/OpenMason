#include "app/uidoc/details_panel.hpp"

#include "app/cards.hpp"
#include "app/uidoc/details_host.hpp"
#include "app/uidoc/details_layout.hpp"
#include "app/uidoc/glyphs.hpp"
#include "core/files.hpp"
#include "uidoc/document_commands.hpp"
#include "vocabulary.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>

namespace mason::editor::uiwork {

namespace {

bool for_input(const WidgetProperty& p) { return author::prop_feature(p.name) == author::feature::kInput; }

bool is_textual(const DetailsTarget& t) {
    const std::string type = t.type();
    return type == "Label" || type == "TextField" || type == "Button" || type == "Box" || t.style("color").set() || t.style("font-size").set();
}

std::string joined(const std::vector<std::string>& words) {
    std::string out;
    for (const std::string& w : words) out += (out.empty() ? "" : ", ") + w;
    return out;
}

}  // namespace

std::string spaced(std::string_view camel) {
    const auto capital = [](char c) { return c >= 'A' && c <= 'Z'; };
    std::string out;
    for (const char c : camel) {
        if (out.empty() && c >= 'a' && c <= 'z') out += static_cast<char>(c - 'a' + 'A');
        else out.append(capital(c) && !out.empty() ? " " : "") += c;
    }
    return out;
}

void DetailsPanel::draw() {
    if (!ImGui::Begin(kTitle)) {
        hold_.drop();
        return ImGui::End();
    }
    s_.note_focus();
    if (hold_.begin(s_)) keys_ = s_.doc() != nullptr ? s_.doc()->selection() : Keys();
    draw_content();
    hold_.end(s_);
    ImGui::End();
}

void DetailsPanel::draw_content() {
    if (s_.doc() == nullptr) {
        widgets::empty_state("No document", "");
    } else if (const std::optional<DetailsTarget> t = DetailsTarget::of(s_, keys_); !t) {
        draw_document();
    } else {
        draw_head(*t);
        widgets::search_field("##detailsSearch", search_, "Search details");
        ImGui::Spacing();
        if (ImGui::BeginChild("##details")) {
            DetailRows rows(s_, *t, images_, search_);
            searching_ = !fields::trimmed(search_).empty();
            const Widget* const w = t->widget();
            const ui::Node* const one = t->internal() || t->multi() ? nullptr : t->node();
            section("Layout", true, [&] { draw_layout(s_, rows); });
            section("Appearance", true, [&] { draw_looks(rows); });
            section("Text", is_textual(*t), [&] {
                rows.color("Color", "color");
                rows.number("Font Size", "font-size", 0.25f, 0, 512, false);
                rows.asset("Font", "font", {ui::DependencyKind::kFont});
                rows.keyword("Text Align", "text-align");
            });
            if (w != nullptr) {
                if (!std::ranges::all_of(w->properties, for_input)) section(w->type, true, [&] { draw_props(rows, *w, false); });
                section("Interaction & Accessibility", false, [&] { draw_props(rows, *w, true); });
            }
            if (one != nullptr) section("Bindings", true, [&] { draw_bindings(*t); });
            if (one != nullptr && one->instance) section("Component", true, [&] { draw_component(rows); });
            if (t->internal()) section("Overrides", true, [&] { draw_overrides(*t); });
            section(t->internal() ? "Override Style" : "Inline Style", false, [&] { draw_declarations(*t); });
            section("Computed Style", false, [&] { draw_computed(*t); });
        }
        ImGui::EndChild();
    }
}

// While somebody searches all of them are open, and stay so.
bool DetailsPanel::section(const std::string& name, bool open_at_first, const std::function<void()>& draw) {
    bool& open = sections_.try_emplace(name, open_at_first).first->second;
    if (searching_) open = true;
    const bool shows = foldout(name.c_str(), open);
    ImGui::Spacing();
    if (shows) draw();
    ImGui::Spacing();
    return shows;
}

// --- The head -----------------------------------------------------------------------------------------------

void DetailsPanel::draw_head(const DetailsTarget& t) {
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x, big = ImGui::GetFrameHeight() * 1.6f, x = at.x + big + 8;
    const std::string type = t.type().empty() ? "Mixed" : t.type();
    const ImU32 tint = glyphs::type_color(type, 1);
    dl->AddRectFilled(at, {at.x + big, at.y + big}, glyphs::with_alpha(tint, 0.18f), 6);
    glyphs::widget(dl, type, at.x + 5, at.y + 5, big - 10, tint);
    ImGui::SetCursorScreenPos({x, at.y});
    const auto two_lines = [&](const std::string& title, const std::string& below) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(title.c_str());
        ImGui::SetCursorScreenPos({x, at.y + ImGui::GetFrameHeight()});
        widgets::dim_text(below);
    };
    if (t.multi()) {
        two_lines(std::to_string(t.nodes.size()) + " elements", t.type().empty() ? "Mixed types: shared properties only" : "All " + type);
    } else if (t.internal()) {
        two_lines(t.element ? t.element.label() : t.keys.front(), type + "  inside " + t.inside->instance);
    } else {
        const ui::Node& n = *t.node();
        draw_name(n, w - big - 8);
        ImGui::SetCursorScreenPos({x, at.y + ImGui::GetFrameHeight() + 2});
        widgets::dim_text(type + "   id: " + n.id);
        widgets::tip("Stable id: survives renames and moves; every reference uses it. Click to copy.");
        if (ImGui::IsItemClicked()) ImGui::SetClipboardText(n.id.c_str());
    }
    ImGui::SetCursorScreenPos({at.x, at.y + big + 6});
    if (t.internal()) {
        const ImU32 violet = glyphs::type_color(kInstance, 1);
        const ImVec2 from = ImGui::GetCursorScreenPos();
        const float line = ImGui::GetTextLineHeight(), h = line * 2 + 10;
        dl->AddRectFilled(from, {from.x + w, from.y + h}, glyphs::with_alpha(violet, 0.14f), 4);
        dl->AddRectFilled(from, {from.x + 3, from.y + h}, violet, 2);
        dl->AddText({from.x + 10, from.y + 4}, widgets::text(1), "Component internals: edits become overrides");
        dl->AddText({from.x + 10, from.y + 6 + line}, widgets::dim(1), ("of instance '" + t.inside->instance + "'. The component file is not changed.").c_str());
        ImGui::Dummy({w, h + 4});
    }
    if (!t.multi()) draw_classes(t);
    ImGui::Separator();
}

void DetailsPanel::draw_name(const ui::Node& n, float width) {
    const std::string of = n.id + "|" + n.name;
    if (of != name_of_ && !typing_name_) {
        name_ = n.name;
        name_of_ = of;
    }
    ImGui::SetNextItemWidth(width);
    ImGui::InputTextWithHint("##elName", "name (#selector handle)", &name_, ImGuiInputTextFlags_AutoSelectAll);
    typing_name_ = ImGui::IsItemActive();
    if (!ImGui::IsItemDeactivatedAfterEdit()) return;
    s_.run(rename_node(n.id, name_));
    name_of_.clear();
}

void DetailsPanel::draw_classes(const DetailsTarget& t) {
    // Inside a component a class of its own is taken away, and one of the override not added.
    const auto override_with = [&](const std::string& c, bool add) {
        std::vector<std::string> added, removed;
        if (t.overridden != nullptr) added = t.overridden->add_classes, removed = t.overridden->remove_classes;
        std::vector<std::string>&back = add ? removed : added, &on = add ? added : removed;
        if (const auto it = std::ranges::find(back, c); it != back.end()) back.erase(it);
        else on.push_back(c);
        s_.run(override_classes(t.keys.front(), added, removed));
    };
    const std::vector<std::string> now = !t.internal() ? t.node()->classes : t.element ? t.element.classes() : std::vector<std::string>();
    for (const std::string& c : now) {
        const bool added = t.overridden != nullptr && std::ranges::contains(t.overridden->add_classes, c);
        if (widgets::chip(("##cls_" + c).c_str(), "." + c, true, added ? glyphs::type_color(kInstance, 1) : glyphs::rgba(0.55f, 0.62f, 0.72f, 1))) {
            if (t.internal()) {
                override_with(c, false);
            } else {
                std::vector<std::string> rest = now;
                rest.erase(std::ranges::find(rest, c));
                s_.run(set_classes(t.node()->id, rest));
            }
        }
        ImGui::SameLine(0, 4);
    }
    ImGui::SetNextItemWidth(std::clamp(ImGui::GetContentRegionAvail().x, 90.f, 160.f));
    if (ImGui::InputTextWithHint("##addClass", "+ class", &class_, ImGuiInputTextFlags_EnterReturnsTrue) && !fields::trimmed(class_).empty()) {
        std::string c = fields::trimmed(class_);
        if (c.starts_with('.')) c.erase(0, 1);
        if (t.internal()) {
            override_with(c, true);
        } else if (!std::ranges::contains(now, c)) {
            std::vector<std::string> more = now;
            more.push_back(c);
            s_.run(set_classes(t.node()->id, more));
        }
        class_.clear();
    }
    widgets::tip("Add a style class (Enter). Classes select sheet rules (.name).");
}

// --- Sections -----------------------------------------------------------------------------------------------

void DetailsPanel::draw_looks(DetailRows& rows) {
    rows.color("Background", "background-color");
    rows.image("Background Image", "background-image");
    rows.keyword("Image Scale", "-sb-image-scale");
    rows.keyword("Sampling", "-sb-sampling");
    rows.color("Tint", "-sb-tint");
    rows.unit("Opacity", "opacity");
    widgets::caption("Border");
    rows.color("Border Color", "border-color");
    rows.length("Radius", "border-radius", false);
    rows.length("Left Width", "border-left-width", false);
    rows.length("Top Width", "border-top-width", false);
    rows.length("Right Width", "border-right-width", false);
    rows.length("Bottom Width", "border-bottom-width", false);
    widgets::caption("Visibility");
    rows.keyword("Display", "display");
    rows.keyword("Visibility", "visibility");
    rows.keyword("Overflow", "overflow");
    rows.keyword("Picking", "picking-mode");
}

fields::Result DetailsPanel::value_field(DetailRows& rows, const std::string& id, ui::ValueType type, const fields::Authored& authored, const fields::Maybe& effective, float width,
                                         const std::function<fields::Maybe(const std::string&)>& parse) {
    switch (type) {
        case ui::ValueType::kBool: return fields::boolean(id, authored, effective);
        case ui::ValueType::kInt: return fields::number(id, authored, effective, 0.2f, -1'000'000, 1'000'000, true, width);
        case ui::ValueType::kNumber: return fields::number(id, authored, effective, 0.25f, -1'000'000, 1'000'000, false, width);
        case ui::ValueType::kColor: return fields::color(id, authored, effective, rows.tokens(), width);
        case ui::ValueType::kList:
        case ui::ValueType::kObject: return fields::json(id, authored, width);
        case ui::ValueType::kString:
        case ui::ValueType::kAsset: break;
    }
    const std::string* const text = authored.value ? authored.value->string() : nullptr;
    return fields::text(id, text != nullptr ? std::optional(*text) : std::nullopt, fields::display(effective), width, parse);
}

void DetailsPanel::draw_props(DetailRows& rows, const Widget& w, bool common) {
    const DetailsTarget& t = rows.target();
    for (const WidgetProperty& p : w.properties) {
        if (for_input(p) != common || !rows.visible(p.name, p.name)) continue;
        const std::string_view feature = author::prop_feature(p.name);
        std::string tip = p.name + (p.description.empty() ? "" : "\n" + p.description) + "\nDefault: " + fields::display(p.default_value);
        if (!feature.empty()) tip.append("\nNeeds \"").append(feature).append("\" (added automatically)");
        const fields::Authored authored = t.prop(p.name);
        const float width = rows.begin(spaced(p.name), tip, authored.set(), t.bound("prop:" + p.name));
        const fields::Maybe effective = t.element ? t.effective_prop(p.name) : p.default_value;
        const std::string id = "pr_" + p.name;
        fields::Result r;
        if (p.type == ui::ValueType::kAsset && t.type() == "Image" && p.name == "source") {
            ImGui::BeginGroup();
            r = images_.draw(id, authored, effective, width);
            ImGui::EndGroup();
        } else if (p.type == ui::ValueType::kAsset) {
            r = fields::asset(id, authored, effective, rows.asset_ids({}), width);
        } else if (p.type == ui::ValueType::kString && !p.keywords.empty()) {
            r = fields::keyword(id, authored, effective, p.keywords, width);
        } else {
            r = value_field(rows, id, p.type, authored, effective, width,
                            [&](const std::string& v) { return v.empty() && p.default_value.is_null() ? fields::Maybe() : ui::Value(v); });
        }
        rows.apply(r, [&](const fields::Maybe& v) { return t.set_prop(p.name, v); });
        if (rows.end(authored.set(), p.name)) s_.run(t.set_prop(p.name, std::nullopt));
    }
}

// --- The document itself ------------------------------------------------------------------------------------

void DetailsPanel::draw_document() {
    const UiDocument& d = *s_.doc();
    const ArchivePtr archive = d.shared_archive();  // a step puts another in its place
    const author::Manifest& m = archive->manifest;
    const auto row = [](const char* label, const std::string& value) {
        ImGui::TextDisabled("%s", label);
        ImGui::SameLine(DetailRows::label_width());
        ImGui::TextWrapped("%s", value.c_str());
    };
    widgets::caption("Document");
    if (m.document_id != display_name_of_) {
        display_name_ = m.display_name;
        display_name_of_ = m.document_id;
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Display Name");
    ImGui::SameLine(DetailRows::label_width());
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##docName", &display_name_);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        s_.run(set_display_name(display_name_));
        s_.end_interaction();
        display_name_of_.clear();
    }
    row("Id", m.document_id);
    row("Kind", m.is_component ? "component" : "screen");
    row("Schema", m.schema.text() + "   ui api " + std::to_string(m.ui_api) + "   " + m.layout_semantics);
    row("Requires", m.features.empty() ? "(none)" : joined(m.features));
    row("File", d.path().empty() ? "(unsaved)" : shown_path(s_, d.path()));
    if (!d.imported_from().empty()) row("Copied From", to_utf8(d.imported_from().filename()));
    widgets::caption("Host Contracts");
    draw_host_contracts(s_);
    if (const std::optional<ui::Component>& c = archive->document.component) {
        widgets::caption("Component Contract");
        for (const ui::Param& p : c->params) {
            ImGui::BulletText("param %s: %s%s", p.name.c_str(), std::string(ui::word(p.type)).c_str(), p.default_value ? (" = " + fields::display(p.default_value)).c_str() : "");
        }
        for (const ui::SignalDef& e : c->signals) ImGui::BulletText("event %s", e.name.c_str());
        for (const ui::Slot& slot : c->slots) ImGui::BulletText("slot %s -> %s", slot.name.c_str(), slot.host.c_str());
    }
    ImGui::Spacing();
    ImGui::TextDisabled("Select an element on the canvas or in the Hierarchy to edit it.");
}

}  // namespace mason::editor::uiwork
