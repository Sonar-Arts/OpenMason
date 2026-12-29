#include "app/uidoc/graph_inspector.hpp"

#include "app/cards.hpp"
#include "app/uidoc/graph_canvas.hpp"

#include <algorithm>

namespace mason::editor::uiwork {

namespace {

using Maybe = std::optional<ui::Value>;

void set_prop(GraphState& st, const author::GraphNode& n, const std::string& name, const Maybe& v) {
    st.session->edit([&](Graphs& e) { e.set_prop(st.body, n.id, name, v); });
}
void set_input(GraphState& st, const author::GraphNode& n, const std::string& port, const Maybe& v) {
    st.session->edit([&](Graphs& e) { e.set_input(st.body, n.id, port, v); });
}

std::string field_id(const GraphState& st, const author::GraphNode& n, const std::string& what) { return st.body + "/" + n.id + "/" + what; }

const ui::Value* value_at(const ui::ValueMap& of, std::string_view name) {
    const auto v = of.find(name);
    return v == of.end() ? nullptr : &v->second;
}

std::string text_at(const ui::Value& row, std::string_view key, const char* otherwise) {
    const ui::Value* const v = row.field(key);
    return v == nullptr || v->string() == nullptr ? otherwise : *v->string();
}

ui::Array rows_of(const ui::Value* v) { return v == nullptr || v->array() == nullptr ? ui::Array() : *v->array(); }

bool blank(const std::string& s) { return s.find_first_not_of(" \t\n\v\f\r") == std::string::npos; }

void tip(std::string_view text) {
    if (!text.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", std::string(text).c_str());
}

}  // namespace

void GraphInspector::draw(GraphState& st) {
    if (!st.comment.empty()) {
        const std::vector<author::GraphComment> all = st.session->layout().comments;
        const auto c = std::ranges::find(all, st.comment, &author::GraphComment::id);
        if (c == all.end()) st.comment.clear();
        else comment(st, *c);
        return;
    }
    if (st.chosen.size() > 1) {
        ImGui::Text("%d nodes selected", static_cast<int>(st.chosen.size()));
        ImGui::TextDisabled("Select one node to edit its properties.");
        return;
    }
    const ArchivePtr hold = st.session->document();  // what is drawn stays while a field changes it
    const author::GraphNode* const n = st.only().empty() ? nullptr : st.session->node(st.body, st.only());
    if (n == nullptr) {
        ImGui::TextDisabled("Select a node or a comment to edit it.");
        return;
    }
    const author::NodeKind* const kind = author::node_kind(n->kind);
    ImGui::TextUnformatted(kind == nullptr ? "Unknown node kind" : std::string(kind->title).c_str());
    ImGui::TextDisabled("%s   id: %s", n->kind.c_str(), n->id.c_str());
    if (kind == nullptr) return toned_text(Tone::error, "This node kind is not known to this build; it is kept as is.");
    if (!kind->doc.empty()) ImGui::TextWrapped("%s", std::string(kind->doc).c_str());
    for (const std::string& path : st.ask().targets(st.body, n->id)) {
        if (ImGui::SmallButton(("Show " + path + " in preview").c_str())) st.jump(path);
    }
    ImGui::Separator();
    ImGui::PushID(n->id.c_str());
    for (const author::PropSpec& p : kind->props) property(st, *n, p);
    inputs(st, *n);
    ImGui::PopID();
}

void GraphInspector::comment(GraphState& st, const author::GraphComment& c) {
    const auto change = [&](const std::string& text, const std::string& color) {
        st.session->edit([&](Graphs& e) { e.edit_comment(c.id, c.x, c.y, c.width, c.height, text, color); });
    };
    ImGui::TextUnformatted("Comment");
    ImGui::TextDisabled("%s", c.id.c_str());
    if (const auto text = fields_.text("cmt-text-" + c.id, c.text, -1)) change(*text, c.color);
    ImGui::TextDisabled("Color (#RRGGBB, empty for default)");
    if (const auto color = fields_.text("cmt-color-" + c.id, c.color, -1)) {
        if (color->empty() || graph_hex(*color) != 0) {
            change(c.text, *color);
        } else {
            st.status = "'" + *color + "' is not a #RRGGBB color";
            fields_.revert("cmt-color-" + c.id);
        }
    }
    if (danger_button("Delete comment")) {
        st.session->edit([&](Graphs& e) { e.remove_comment(c.id); });
        st.comment.clear();
    }
}

void GraphInspector::property(GraphState& st, const author::GraphNode& n, const author::PropSpec& p) {
    const std::string name(p.name);
    const ui::Value* const now = value_at(n.props, p.name);
    const std::string id = field_id(st, n, name);
    ImGui::PushID(name.c_str());
    ImGui::TextUnformatted((name + (p.required ? " *" : "")).c_str());
    tip(p.doc);
    switch (p.kind) {
        case ui::PropKind::kBool: {
            bool on = now != nullptr && now->boolean() != nullptr ? now->is_true() : p.default_value && p.default_value->is_true();
            if (ImGui::Checkbox("##v", &on)) set_prop(st, n, name, ui::Value(on));
            break;
        }
        case ui::PropKind::kParams: parameters(st, n, name, now); break;
        case ui::PropKind::kNames: names(st, n, name, now); break;
        case ui::PropKind::kInt:
            if (const auto text = fields_.text(id, now == nullptr ? "" : edit_text(*now), -1)) {
                const Maybe v = blank(*text) ? std::nullopt : parse_literal(ui::PortType::kInt, *text);
                if (v || blank(*text)) {
                    set_prop(st, n, name, v);
                } else {
                    st.status = "'" + *text + "' is not an integer";
                    fields_.revert(id);
                }
            }
            break;
        default: {
            const std::vector<std::string> options = st.ask().options(st.body, n.id, name);
            const std::string current = now == nullptr ? "" : edit_text(*now);
            const auto set = [&](const std::string& text) { set_prop(st, n, name, text.empty() && !p.required ? Maybe() : ui::Value(text)); };
            if (options.empty()) {
                if (const auto text = fields_.text(id, current, -1)) set(*text);
                break;
            }
            ImGui::SetNextItemWidth(-1);
            if (!ImGui::BeginCombo("##opt", current.empty() ? "(none)" : current.c_str())) break;
            for (const std::string& o : options) {
                if (ImGui::Selectable(o.empty() ? "(none)" : o.c_str(), o == current)) set(o);
            }
            ImGui::EndCombo();
        }
    }
    if (!p.required && now != nullptr && p.kind != ui::PropKind::kBool) {
        ImGui::SameLine();
        if (ImGui::SmallButton("clear")) set_prop(st, n, name, std::nullopt);
    }
    ImGui::PopID();
}

void GraphInspector::parameters(GraphState& st, const author::GraphNode& n, const std::string& prop, const ui::Value* now) {
    ui::Array rows = rows_of(now);
    const auto row = [](const std::string& name, const std::string& type) { return ui::Value(ui::Object{{"name", name}, {"type", type}}); };
    bool changed = false;
    for (std::size_t i = 0; i < rows.size(); i++) {
        const std::string name = text_at(rows[i], "name", ""), type = text_at(rows[i], "type", "string");
        ImGui::PushID(static_cast<int>(i));
        const std::optional<std::string> typed = fields_.text(field_id(st, n, prop + "#" + std::to_string(i)), name, points(120));
        std::string picked = type;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(points(90));
        if (ImGui::BeginCombo("##type", type.c_str())) {
            for (const std::string_view t : ui::Words<ui::ValueType>::names) {
                if (ImGui::Selectable(std::string(t).c_str(), t == type)) picked = t;
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        const bool gone = ImGui::SmallButton("x");
        ImGui::PopID();
        if (gone) {
            rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(i));
            changed = true;
            break;
        }
        if (!typed && picked == type) continue;
        rows[i] = row(typed.value_or(name), picked);
        changed = true;
    }
    if (ImGui::SmallButton("+ parameter")) {
        rows.push_back(row("value" + std::to_string(rows.size() + 1), "string"));
        changed = true;
    }
    if (changed) set_prop(st, n, prop, ui::Value(std::move(rows)));
}

void GraphInspector::names(GraphState& st, const author::GraphNode& n, const std::string& prop, const ui::Value* now) {
    ui::Array rows = rows_of(now);
    bool changed = false;
    for (std::size_t i = 0; i < rows.size(); i++) {
        ImGui::PushID(static_cast<int>(i));
        const std::optional<std::string> typed = fields_.text(field_id(st, n, prop + "#" + std::to_string(i)), rows[i].string() == nullptr ? "" : *rows[i].string(), points(160));
        ImGui::SameLine();
        const bool gone = ImGui::SmallButton("x");
        ImGui::PopID();
        if (gone) {
            rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(i));
            changed = true;
            break;
        }
        if (!typed) continue;
        rows[i] = ui::Value(*typed);
        changed = true;
    }
    if (ImGui::SmallButton("+ name")) {
        rows.push_back(ui::Value("arg" + std::to_string(rows.size() + 1)));
        changed = true;
    }
    if (changed) set_prop(st, n, prop, ui::Value(std::move(rows)));
}

void GraphInspector::inputs(GraphState& st, const author::GraphNode& n) {
    std::vector<author::Port> ports = st.ask().ports(st.body, n.id).inputs;
    std::erase_if(ports, [](const author::Port& p) { return p.is_exec(); });
    if (ports.empty()) return;
    ImGui::Separator();
    ImGui::TextDisabled("Inputs");
    const std::vector<author::GraphEdge> edges = st.session->edges(st.body);
    for (const author::Port& p : ports) {
        ImGui::PushID(("in-" + p.name).c_str());
        const std::string type(ui::word(p.type));
        ImGui::TextUnformatted((p.name + " : " + type).c_str());
        tip(p.doc);
        if (std::ranges::any_of(edges, [&](const author::GraphEdge& e) { return e.to_node == n.id && e.to_port == p.name; })) {
            ImGui::TextDisabled("  connected");
            ImGui::PopID();
            continue;
        }
        const ui::Value* const literal = value_at(n.inputs, p.name);
        const Maybe shown = literal != nullptr ? Maybe(*literal) : p.default_value;
        if (p.type == ui::PortType::kBool) {
            bool on = shown && shown->is_true();
            if (ImGui::Checkbox("##v", &on)) set_input(st, n, p.name, ui::Value(on));
        } else if (const std::string id = field_id(st, n, "in-" + p.name); const auto text = fields_.text(id, shown ? edit_text(*shown) : "", -1)) {
            if (const Maybe v = parse_literal(p.type, *text)) {
                set_input(st, n, p.name, v);
            } else if (blank(*text) && p.optional) {
                set_input(st, n, p.name, std::nullopt);
            } else {
                st.status = "'" + *text + "' is not a valid " + type;
                fields_.revert(id);
            }
        }
        if (literal != nullptr) {
            ImGui::SameLine();
            if (ImGui::SmallButton("clear")) set_input(st, n, p.name, std::nullopt);
        }
        ImGui::PopID();
    }
}

}  // namespace mason::editor::uiwork
