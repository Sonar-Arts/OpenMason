#include "app/uidoc/graph_panels.hpp"

#include "app/cards.hpp"
#include "app/uidoc/panel_widgets.hpp"
#include "lua_signatures.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <format>

namespace mason::editor::uiwork {

namespace {

// Does an edit and says why it could not be done. `what`: that a name is for, which has to be one of Lua.
template <typename Fn>
void attempt(GraphState& st, bool valid, const char* what, Fn&& edit) {
    if (!valid) {
        st.status = std::string("Not a valid ") + what + " (letters, digits and _, not starting with a digit)";
        return;
    }
    try {
        edit();
        st.status.clear();
    } catch (const std::invalid_argument& e) {
        st.status = e.what();
    }
}

// The word chosen from a list, else `now`.
template <std::size_t N>
std::string word_combo(const char* id, const std::string& now, const std::string_view (&words)[N]) {
    std::string out = now;
    ImGui::SetNextItemWidth(points(84));
    if (!ImGui::BeginCombo(id, now.c_str())) return out;
    for (const std::string_view w : words) {
        if (ImGui::Selectable(std::string(w).c_str(), w == now)) out = w;
    }
    ImGui::EndCombo();
    return out;
}

ui::Value fresh_value(ui::ValueType t) {
    switch (t) {
        case ui::ValueType::kBool: return ui::Value(false);
        case ui::ValueType::kInt:
        case ui::ValueType::kNumber: return ui::Value(0);
        case ui::ValueType::kString:
        case ui::ValueType::kAsset: return ui::Value("");
        case ui::ValueType::kColor: return ui::Value("#FFFFFF");
        case ui::ValueType::kList: return ui::Value(ui::Array());
        case ui::ValueType::kObject: return ui::Value(ui::Object());
    }
    return {};
}

std::string trimmed(const std::string& s) { return std::string(author::stripped(s)); }

}  // namespace

// --- Variables and functions ------------------------------------------------------------------------------

void GraphData::draw(GraphState& st) {
    variables(st);
    ImGui::Dummy({0, points(8)});
    functions(st);
}

void GraphData::variables(GraphState& st) {
    const ArchivePtr hold = st.session->document();
    ImGui::SeparatorText("Variables");
    for (const ui::Param& v : st.session->graph().variables) {
        const auto set = [&](ui::ValueType type, ui::Value value) {
            st.session->edit([&](Graphs& e) { e.set_variable({v.name, type, std::move(value)}); });
        };
        ImGui::PushID(("var-" + v.name).c_str());
        if (const auto name = fields_.text("var-name-" + v.name, v.name, points(110)); name && *name != v.name) {
            attempt(st, author::is_lua_identifier(*name), "variable name", [&] { st.session->edit([&](Graphs& e) { e.rename_variable(v.name, *name); }); });
        }
        ImGui::SameLine();
        const std::string type(ui::word(v.type));
        if (const std::string picked = word_combo("##vtype", type, ui::Words<ui::ValueType>::names); picked != type) {
            const ui::ValueType to = *ui::from_word<ui::ValueType>(picked);
            const ui::Value now = v.default_value.value_or(ui::Value());
            set(to, ui::accepts(to, now) ? now : ui::Value());
        }
        ImGui::SameLine();
        const std::string id = "var-def-" + v.name;
        if (const auto text = fields_.text(id, v.default_value ? edit_text(*v.default_value) : "", points(100))) {
            if (const std::optional<ui::Value> value = parse_literal(author::port_type(v.type), *text)) {
                set(v.type, *value);
            } else {
                st.status = "'" + *text + "' is not a valid " + type;
                fields_.revert(id);
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) st.session->edit([&](Graphs& e) { e.remove_variable(v.name); });
        ImGui::PopID();
    }
    ImGui::SetNextItemWidth(points(110));
    ImGui::InputText("##newVar", &new_variable_);
    ImGui::SameLine();
    new_type_ = *ui::from_word<ui::ValueType>(word_combo("##newVarType", std::string(ui::word(new_type_)), ui::Words<ui::ValueType>::names));
    ImGui::SameLine();
    if (ImGui::Button("Add variable")) {
        const std::string name = trimmed(new_variable_);
        attempt(st, author::is_lua_identifier(name), "variable name", [&] {
            st.session->edit([&](Graphs& e) { e.add_variable({name, new_type_, fresh_value(new_type_)}); });
            new_variable_.clear();
        });
    }
}

void GraphData::functions(GraphState& st) {
    const ArchivePtr hold = st.session->document();
    ImGui::SeparatorText("Functions");
    for (const author::GraphFunction& f : st.session->graph().functions) {
        ImGui::PushID(("fn-" + f.id).c_str());
        const bool open = ImGui::TreeNode((f.id + "###fn").c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Edit body")) {
            st.show_body(f.id);
            st.frame_all = true;
        }
        ImGui::SameLine();
        const bool gone = ImGui::SmallButton("Delete");
        if (gone) {
            if (st.body == f.id) st.show_body("");
            st.session->edit([&](Graphs& e) { e.remove_function(f.id); });
        } else if (open) {
            if (const auto name = fields_.text("fn-name-" + f.id, f.id, points(160)); name && *name != f.id) {
                attempt(st, author::is_lua_identifier(*name), "function name", [&] {
                    st.session->edit([&](Graphs& e) { e.rename_function(f.id, *name); });
                    if (st.body == f.id) st.body = *name;
                });
            }
            signature(st, f, true);
            signature(st, f, false);
        }
        if (open) ImGui::TreePop();
        ImGui::PopID();
        if (gone) break;
    }
    ImGui::SetNextItemWidth(points(160));
    ImGui::InputText("##newFn", &new_function_);
    ImGui::SameLine();
    if (ImGui::Button("Add function")) {
        const std::string name = trimmed(new_function_);
        attempt(st, author::is_lua_identifier(name), "function name", [&] {
            st.session->edit([&](Graphs& e) { e.add_function(name, {}, {}); });
            new_function_.clear();
        });
    }
}

void GraphData::signature(GraphState& st, const author::GraphFunction& f, bool inputs) {
    const std::string title = inputs ? "Inputs" : "Outputs";
    ImGui::TextDisabled("%s", title.c_str());
    std::vector<author::GraphPort> rows = inputs ? f.inputs : f.outputs;
    bool changed = false;
    for (std::size_t i = 0; i < rows.size(); i++) {
        author::GraphPort& p = rows[i];
        ImGui::PushID((title + std::to_string(i)).c_str());
        const auto name = fields_.text("sig-" + f.id + title + std::to_string(i), p.name, points(110));
        ImGui::SameLine();
        const std::string type = word_combo("##ptype", p.type, ui::Words<ui::PortType>::names);
        ImGui::SameLine();
        const bool gone = ImGui::SmallButton("x");
        ImGui::PopID();
        if (gone) {
            rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(i));
            changed = true;
            break;
        }
        const bool named = name && author::is_lua_identifier(*name);
        changed |= named || type != p.type;
        if (named) p.name = *name;
        p.type = type;
    }
    if (ImGui::SmallButton(inputs ? "+ input" : "+ output")) {
        const auto free_name = [&] {
            for (std::size_t n = rows.size() + 1;; n++) {
                std::string name = (inputs ? "in" : "out") + std::to_string(n);
                if (std::ranges::find(rows, name, &author::GraphPort::name) == rows.end()) return name;
            }
        };
        rows.push_back({free_name(), "number"});
        changed = true;
    }
    if (changed) attempt(st, true, "signature", [&] { st.session->edit([&](Graphs& e) { e.set_signature(f.id, inputs ? rows : f.inputs, inputs ? f.outputs : rows); }); });
}

// --- Problems ---------------------------------------------------------------------------------------------

void draw_graph_problems(GraphState& st) {
    const std::vector<author::GraphDiagnostic> all = st.session->diagnostics();
    if (all.empty()) return status_line(Tone::success, "No problems");
    int i = 0;
    for (const author::GraphDiagnostic& d : all) {
        const std::string where = d.node.empty() ? "graph" : (d.function.empty() ? "" : d.function + "/") + d.node + (d.port.empty() ? "" : "." + d.port);
        ImGui::PushID(i++);
        if (ImGui::Selectable((std::string(severity_name(d)) + "  " + where + "\n   " + d.message).c_str()) && !d.node.empty()) st.jump_to(d.function, d.node);
        ImGui::PopID();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", (std::string(d.code) + (d.node.empty() ? "" : "\nClick to select the node")).c_str());
        if (d.severity != ui::Finding::Severity::kInfo) ImGui::Separator();
    }
}

// --- Debugger ---------------------------------------------------------------------------------------------

namespace {

// "print" or "fn:twice/print", in the graph that is open.
void show_place(GraphState& st, const std::string& place) {
    const std::size_t slash = place.find('/');
    if (place.starts_with("fn:") && slash != std::string::npos && slash > 3) st.jump_to(place.substr(3, slash - 3), place.substr(slash + 1));
    else st.jump_to("", place);
}

}  // namespace

void draw_graph_debug(GraphState& st) {
    if (st.running == nullptr) {
        ImGui::TextWrapped("No debugger: open a document in the preview (debug build) to see live hits, values and breakpoints.");
        return;
    }
    const std::string own = st.graph() + "#";
    ImGui::SeparatorText("Paused");
    if (st.debug.paused.empty()) ImGui::TextDisabled("Nothing is paused.");
    for (const Screen::GraphDebug::Paused& p : st.debug.paused) {
        ImGui::PushID(static_cast<int>(p.token));
        status_line(Tone::warning, "paused at " + p.graph + "#" + p.node);
        ImGui::TextDisabled("%s", p.context.c_str());
        if (p.graph == st.graph()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Show")) show_place(st, p.node);
        }
        if (ImGui::SmallButton("Continue")) st.running->resume(p.token);
        ImGui::PopID();
    }
    if (!st.debug.paused.empty() && ImGui::Button("Continue all")) st.running->resume_all();

    ImGui::SeparatorText("Breakpoints");
    bool any = false;
    for (const std::string& key : st.debug.breakpoints) {
        if (!key.starts_with(own)) continue;
        any = true;
        const std::string place = key.substr(own.size());
        ImGui::PushID(place.c_str());
        if (ImGui::SmallButton("x")) st.running->set_breakpoint(key, false);
        ImGui::SameLine();
        if (ImGui::Selectable(place.c_str())) show_place(st, place);
        ImGui::PopID();
    }
    if (!any) ImGui::TextDisabled("None. Select a node and press F9.");

    ImGui::SeparatorText("Recent trace");
    if (ImGui::SmallButton("Clear history")) st.running->clear_graph_history();
    constexpr std::size_t kRows = 60;
    const std::vector<std::string>& trace = st.debug.trace;
    for (std::size_t i = trace.size(); i-- > 0 && trace.size() - i <= kRows;) {
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Selectable(trace[i].c_str()) && trace[i].starts_with(own)) show_place(st, trace[i].substr(own.size()));
        ImGui::PopID();
    }
    if (trace.empty()) ImGui::TextDisabled("Nothing has run yet. Interact with the preview.");
}

// --- Lua --------------------------------------------------------------------------------------------------

void GraphLua::draw(const GraphState& st) {
    if (of_ != st.session->document() || graph_ != st.graph()) {
        of_ = st.session->document();
        graph_ = st.graph();
        compiled_ = st.session->compile(false);
        lines_.clear();
        map_.clear();
        if (compiled_.lua) {
            std::string_view rest = *compiled_.lua;
            for (std::size_t end = 0; end != std::string_view::npos;) {
                end = rest.find('\n');
                lines_.push_back(std::format("{:4}  {}", lines_.size() + 1, rest.substr(0, end)));
                rest.remove_prefix(end == std::string_view::npos ? 0 : end + 1);
            }
            map_ = author::graph_source_map(*compiled_.lua);
        }
    }
    if (ImGui::BeginChild("##graphLua", {0, 0}, ImGuiChildFlags_Borders)) {
        if (!compiled_.lua) {
            status_line(Tone::error, "The graph does not compile:");
            for (const author::GraphDiagnostic& d : compiled_.diagnostics) {
                if (d.is_error()) ImGui::TextWrapped("%s", to_text(d, graph_).c_str());
            }
        } else {
            if (ImGui::SmallButton("Copy Lua")) ImGui::SetClipboardText(compiled_.lua->c_str());
            const std::string node = st.only();
            const float height = ImGui::GetTextLineHeightWithSpacing();
            int first = -1;
            for (std::size_t i = 0; i < lines_.size(); i++) {
                const bool lit = !node.empty() && i < map_.size() && map_[i].node == node && map_[i].function == st.body;
                if (lit && !map_[i].marker && first < 0) first = static_cast<int>(i) + 1;
                const ImVec2 at = ImGui::GetCursorScreenPos();
                if (lit) ImGui::GetWindowDrawList()->AddRectFilled({at.x - 2, at.y}, {at.x + ImGui::GetContentRegionAvail().x, at.y + height}, widgets::color(ImGuiCol_CheckMark, 0.22f));
                ImGui::TextUnformatted(lines_[i].c_str());
            }
            const std::string now = node.empty() ? "" : st.body + "/" + node;
            if (std::exchange(scrolled_to_, now) != now && first > 0) ImGui::SetScrollY(std::max(0.f, static_cast<float>(first - 4) * height));
        }
    }
    ImGui::EndChild();
}

}  // namespace mason::editor::uiwork
