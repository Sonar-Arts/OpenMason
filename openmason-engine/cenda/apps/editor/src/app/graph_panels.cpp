// The panels beside the canvases of the Animation Graph workspace: the Java editor's AnimGraphPanels, function by function.
#include "app/graph_workspace.hpp"

#include "app/cards.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>

namespace mason::editor {

namespace {

constexpr const char* kParameterTypes[] = {"float", "int", "bool", "trigger", "vec2"};
constexpr ImVec4 kError{0.95f, 0.45f, 0.4f, 1}, kWarning{0.95f, 0.8f, 0.4f, 1}, kGood{0.35f, 0.85f, 0.45f, 1}, kNotice{0.7f, 0.72f, 0.78f, 1};
constexpr const char *kNone = "(none)", *kWholeBody = "(whole body)";

const Array& list_of(const Value& v) {
    static const Array none;
    return v.array() ? *v.array() : none;
}

// The names in one of the graph's lists; of parameters only those of this type, "" = all.
std::vector<std::string> names(const GraphState& s, const char* list, std::string_view type = {}) {
    std::vector<std::string> out;
    for (const Value& v : list_of(s.file[list])) {
        if (type.empty() || v["type"].as_string() == type) out.push_back(v.string() ? v.as_string() : v["name"].as_string());
    }
    return out;
}

// True when one was picked: then it is in `now`. empty: what "" is called. free: that can be picked too.
bool choose(const char* label, std::string& now, const std::vector<std::string>& from, const char* empty, bool free = false) {
    if (!ImGui::BeginCombo(label, now.empty() ? empty : now.c_str())) return false;
    bool picked = false;
    const std::string before = now;
    if (free && ImGui::Selectable(empty, before.empty())) now.clear(), picked = true;
    for (const std::string& n : from) {
        if (ImGui::Selectable(n.c_str(), n == before)) now = n, picked = true;
    }
    ImGui::EndCombo();
    return picked;
}

Value or_none(const std::string& s) { return s.empty() ? Value() : Value(s); }  // none takes the member away

// As somebody would write it: 0.1, not 0.10000000149.
double written(float v) { return std::strtod(std::format("{}", v).c_str(), nullptr); }

std::string trimmed(const std::string& s) {
    const std::size_t first = s.find_first_not_of(" \t");
    return first == std::string::npos ? "" : s.substr(first, s.find_last_not_of(" \t") - first + 1);
}

void tip(const char* text) {
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text);
}

}  // namespace

void GraphWorkspace::draw_message(OpenGraph& g) {
    if (g.error.empty()) return;
    ImGui::TextColored(kError, "%s", g.error.c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("ok##err")) g.error.clear();
}

// --- Parameters and slots ---

void GraphWorkspace::draw_parameters(OpenGraph& g) {
    const State s = g.state();
    ImGui::TextDisabled("Parameters (values drive the preview; not saved)");
    for (const Value& p : list_of(s->file["parameters"])) {
        const std::string name = p["name"].as_string(), type = p["type"].as_string();
        ImGui::PushID(("p" + name).c_str());
        ImGui::SetNextItemWidth(points(120));
        auto v = g.preview.given(name);
        if (type == "float") {
            if (ImGui::DragFloat(name.c_str(), v.data(), 0.02f)) g.preview.set(name, v);
        } else if (type == "int") {
            int whole = static_cast<int>(std::lround(v[0]));
            if (ImGui::DragInt(name.c_str(), &whole)) g.preview.set(name, {static_cast<float>(whole), 0});
        } else if (type == "bool") {
            bool on = v[0] != 0;
            if (ImGui::Checkbox(name.c_str(), &on)) g.preview.set(name, {on ? 1.f : 0.f, 0});
        } else if (type == "vec2") {
            if (ImGui::DragFloat2(name.c_str(), v.data(), 0.02f)) g.preview.set(name, v);
        } else if (ImGui::Button(("Fire " + name).c_str())) {
            g.preview.fire(name);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%s", type.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("rename")) ask_rename("param", name);
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) edit(g, "remove parameter", {}, {operation("param", {{"name", name}, {"remove", true}})});
        draw_rename(g, "param", name);
        ImGui::PopID();
    }
    ImGui::SetNextItemWidth(points(120));
    ImGui::InputTextWithHint("##newParam", "new parameter", &new_parameter_);
    for (const char* type : kParameterTypes) {
        ImGui::SameLine();
        if (!ImGui::SmallButton((std::string(type) + "##add").c_str())) continue;
        if (const std::string name = trimmed(new_parameter_); !name.empty()) {
            edit(g, "add parameter", {}, {operation("param", {{"name", name}, {"type", type}})});
            new_parameter_.clear();
        }
    }
    ImGui::Separator();
    draw_slots(g, *s);
    ImGui::Separator();
    draw_masks(g, *s);
}

void GraphWorkspace::draw_slots(OpenGraph& g, const GraphState& s) {
    ImGui::TextDisabled("Clip slots (the character binds a clip to each)");
    for (const std::string& name : names(s, "slots")) {
        ImGui::PushID(("s" + name).c_str());
        ImGui::BulletText("%s", name.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("rename")) ask_rename("slot", name);
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) edit(g, "remove slot", {}, {operation("slot", {{"name", name}, {"remove", true}})});
        draw_rename(g, "slot", name);
        ImGui::PopID();
    }
    ImGui::SetNextItemWidth(points(120));
    ImGui::InputTextWithHint("##newSlot", "new slot", &new_slot_);
    ImGui::SameLine();
    if (!ImGui::SmallButton("Add slot")) return;
    if (const std::string name = trimmed(new_slot_); !name.empty()) {
        edit(g, "add slot", {}, {operation("slot", {{"name", name}})});
        new_slot_.clear();
    }
}

// Not in the Java editor, which could only choose among masks a file came with.
void GraphWorkspace::draw_masks(OpenGraph& g, const GraphState& s) {
    ImGui::TextDisabled("Masks (the joints a layer or a montage slot moves)");
    for (const Value& mask : list_of(s.file["masks"])) {
        const std::string name = mask["name"].as_string();
        ImGui::PushID(("m" + name).c_str());
        const bool open = ImGui::TreeNodeEx("##entries", ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_NoTreePushOnOpen, "%s", name.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%d", static_cast<int>(list_of(mask["entries"]).size()));
        ImGui::SameLine();
        if (ImGui::SmallButton("rename")) ask_rename("mask", name);
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) edit(g, "remove mask", {}, {operation("mask", {{"name", name}, {"remove", true}})});
        draw_rename(g, "mask", name);
        if (open) {
            ImGui::TreePush("##entries");
            if (Array entries = list_of(mask["entries"]); draw_mask_entries(entries)) {
                edit(g, "edit mask " + name, "mask:" + name, {operation("mask", {{"name", name}, {"entries", std::move(entries)}})});
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
    ImGui::SetNextItemWidth(points(120));
    ImGui::InputTextWithHint("##newMask", "new mask", &new_mask_);
    ImGui::SameLine();
    if (!ImGui::SmallButton("Add mask")) return;
    if (const std::string name = trimmed(new_mask_); !name.empty()) {
        edit(g, "add mask", {}, {operation("mask", {{"name", name}})});
        new_mask_.clear();
    }
}

bool GraphWorkspace::draw_mask_entries(Array& entries) {
    bool changed = false;
    int gone = -1;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        Value& e = entries[i];
        ImGui::PushID(static_cast<int>(i));
        const char* const kind = e.find("role") ? "role" : e.find("joint") ? "joint" : "morph";
        std::string of = e[kind].as_string();
        ImGui::SetNextItemWidth(points(110));
        if (ImGui::InputText("##of", &of) && !trimmed(of).empty()) e.set(kind, trimmed(of)), changed = true;
        ImGui::SameLine();
        ImGui::TextDisabled("%s", kind);
        ImGui::SameLine();
        float weight = static_cast<float>(e["weight"].as_number(1));
        ImGui::SetNextItemWidth(points(70));
        if (ImGui::SliderFloat("##weight", &weight, 0, 1, "%.2f")) e.set("weight", written(weight)), changed = true;
        tip("Weight");
        if (kind != std::string_view("morph")) {
            ImGui::SameLine();
            bool branch = e["branch"].as_bool(true);
            if (ImGui::Checkbox("branch", &branch)) e.set("branch", branch), changed = true;
            tip("Everything below it too");
            ImGui::SameLine();
            int depth = static_cast<int>(e["depth"].as_integer(0));
            ImGui::SetNextItemWidth(points(45));
            if (ImGui::DragInt("##depth", &depth, 0.05f, 0, 32)) e.set("depth", depth), changed = true;
            tip("Blend depth: over how many joints downwards it reaches its full weight");
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) gone = static_cast<int>(i);
        ImGui::PopID();
    }
    if (gone >= 0) entries.erase(entries.begin() + gone), changed = true;
    const auto add = [&](const char* button, const char* kind, const char* first, const char* what) {
        if (ImGui::SmallButton(button)) entries.push_back(Object{{kind, first}}), changed = true;
        tip(what);
    };
    add("+ role", "role", "spine", "A joint by its role in the character");
    ImGui::SameLine();
    add("+ joint", "joint", "joint", "A joint by its name or id");
    ImGui::SameLine();
    add("+ morph", "morph", "*", "A shape key by its name, * for every one");
    return changed;
}

void GraphWorkspace::draw_rename(OpenGraph& g, const char* what, const std::string& name) {
    if (!renames(what, name)) return;
    const bool node = what == std::string_view("node");
    ImGui::SetNextItemWidth(points(140));
    ImGui::InputText("##rename", &new_name_);
    ImGui::SameLine();
    if (ImGui::SmallButton("OK")) {
        const std::string to = trimmed(new_name_);
        if (edit(g, "rename " + name, {}, {operation(what, {{node ? "id" : "name", name}, {"rename", to}})}) && node) g.choose_node(to);
        renaming_.clear();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Cancel")) renaming_.clear();
}

// --- Inspector ---

void GraphWorkspace::draw_inspector(OpenGraph& g) {
    const State s = g.state();
    if (const Value& node = s->member("nodes", g.canvas.chosen_node()); !node.is_null()) return draw_node(g, *s, node);
    const std::string state = g.states.chosen_node(), link = g.states.chosen_link();
    if (!state.empty()) draw_state(g, *s, state);
    else if (!link.empty()) draw_transition(g, *s, std::stoi(link));
    else draw_settings(g, *s);
}

// Of the graph itself, while nothing in it is chosen. Not in the Java editor.
void GraphWorkspace::draw_settings(OpenGraph& g, const GraphState& s) {
    ImGui::TextDisabled("Select a node, state or transition.");
    ImGui::Separator();
    ImGui::TextUnformatted("Graph");
    const auto set = [&](const char* key, Value v) { edit(g, "edit graph", std::string("graph:") + key, {operation("graph", {{key, std::move(v)}})}); };
    std::string name = s.file["name"].as_string(), profile = s.file["profile"].as_string();
    if (ImGui::InputText("Name", &name)) set("name", or_none(name));
    if (ImGui::InputTextWithHint("Profile", "(any)", &profile)) set("profile", or_none(profile));
    tip("Whose roles its masks name: humanoid, quadruped, bird, or one of your own");
    float least = static_cast<float>(s.file["notifyThreshold"].as_number(0.1));
    if (ImGui::SliderFloat("Notify threshold", &least, 0, 1, "%.2f")) set("notifyThreshold", written(least));
    tip("How much a clip must count for its notifies to be sent");
}

void GraphWorkspace::draw_node(OpenGraph& g, const GraphState& s, const Value& n) {
    const std::string id = n["id"].as_string(), type = n["type"].as_string();
    ImGui::TextUnformatted((type + "  " + id).c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("rename##node")) ask_rename("node", id);
    draw_rename(g, "node", id);

    const std::function<void(Object)> set = [&](Object members) { edit(g, "edit " + id, "edit:" + id, {operation("node", Object{{"id", id}}, std::move(members))}); };
    const auto pick = [&](const char* label, const char* key, const std::vector<std::string>& from, const char* empty, bool free = false) {
        std::string now = n[key].as_string();
        if (choose(label, now, from, empty, free)) set({{key, or_none(now)}});
    };
    const auto text = [&](const char* label, const char* key) {
        std::string now = n[key].as_string();
        if (ImGui::InputText(label, &now)) set({{key, or_none(now)}});
    };
    if (type == "clip") {
        pick("Slot", "slot", names(s, "slots"), kNone);
        float rate = static_cast<float>(n["rate"].as_number(1));
        if (ImGui::DragFloat("Rate", &rate, 0.01f)) set({{"rate", written(rate)}});
        pick("Rate param", "rateParam", names(s, "parameters", "float"), kNone, true);
        text("Sync group", "sync");
        float start = static_cast<float>(n["start"].as_number(0));
        if (ImGui::SliderFloat("Start", &start, 0, 1, "%.2f")) set({{"start", written(start)}});
        tip("Where in the clip it begins, 0 to 1. At 1, a clip that does not loop holds its last pose");
    } else if (type == "blend1d") {
        pick("Parameter", "param", names(s, "parameters", "float"), kNone);
    } else if (type == "blend2d") {
        const auto floats = names(s, "parameters", "float");
        std::string now = n["param"].as_string(), mode = n["mode"].as_string("cartesian");
        bool apart = n.find("paramX") || n.find("paramY");
        if (apart) {
            pick("Parameter X", "paramX", floats, kNone);
            pick("Parameter Y", "paramY", floats, kNone);
        } else if (choose("Parameter (vec2)", now, names(s, "parameters", "vec2"), kNone)) {
            set({{"param", now}, {"paramX", {}}, {"paramY", {}}});
        }
        if (choose("Mode", mode, {"cartesian", "directional"}, "")) set({{"mode", mode}});
        ImGui::BeginDisabled(!apart && floats.empty());
        if (ImGui::Checkbox("Separate X and Y", &apart)) {
            if (apart) set({{"param", {}}, {"paramX", floats.front()}, {"paramY", floats.back()}});
            else set({{"paramX", {}}, {"paramY", {}}});
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("A float parameter for each direction instead of one vec2");
    } else if (type == "stateMachine") {
        ImGui::TextDisabled("Edit its states in the State Machine panel.");
    } else if (type == "layer") {
        draw_layers(g, s, n, set);
    } else if (type == "slot") {
        text("Montage slot name", "name");
        pick("Mask", "mask", names(s, "masks"), kWholeBody, true);
    }
    ImGui::Separator();
    if (ImGui::Button("Delete node")) {
        edit(g, "delete " + id, {}, {operation("node", {{"id", id}, {"remove", true}})});
        g.choose_node({});
    }
    ImGui::SameLine();
    if (id != s.root() && ImGui::Button("Make output")) edit(g, "set output", {}, {operation("graph", {{"root", id}})});
}

void GraphWorkspace::draw_layers(OpenGraph&, const GraphState& s, const Value& n, const std::function<void(Object)>& set) {
    Array layers = list_of(n["layers"]);
    bool changed = false;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        Value& l = layers[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::TextUnformatted(std::format("Layer {}: {}", i, l["node"].as_string(kNone)).c_str());
        const auto pick = [&](const char* label, const char* key, const std::vector<std::string>& from, const char* empty) {
            std::string now = l[key].as_string();
            if (!choose(label, now, from, empty, true)) return;
            if (now.empty()) l.erase(key);
            else l.set(key, now);
            changed = true;
        };
        std::string mode = l["mode"].as_string("override");
        if (choose("Mode", mode, {"override", "additive"}, "")) l.set("mode", mode), changed = true;
        float weight = static_cast<float>(l["weight"].as_number(1));
        if (ImGui::SliderFloat("Weight", &weight, 0, 1)) l.set("weight", written(weight)), changed = true;
        pick("Mask", "mask", names(s, "masks"), kWholeBody);
        pick("Weight param", "weightParam", names(s, "parameters", "float"), kNone);
        bool pass = l["passthrough"].as_bool(true);
        if (ImGui::Checkbox("Passthrough", &pass)) l.set("passthrough", pass), changed = true;
        ImGui::SameLine();
        bool model = l["meshSpace"].as_bool(false);
        if (ImGui::Checkbox("Mesh space", &model)) l.set("meshSpace", model), changed = true;
        tip("Turns joints as seen from the model, not from the joint above them (an aim offset)");
        ImGui::SameLine();
        bool own = l["view"].as_string() == "firstPerson";
        if (ImGui::Checkbox("First person", &own)) {
            if (own) l.set("view", "firstPerson");
            else l.erase("view");
            changed = true;
        }
        tip("Only the character itself sees this layer. For layers of the output node");
        if (l["mode"].as_string() == "additive") {
            std::string reference = l["reference"].as_string("rest");
            if (choose("Reference", reference, {"rest", "character"}, "")) l.set("reference", reference), changed = true;
            tip("The pose it is the difference to: the model at rest, or the character's reference pose");
        }
        ImGui::PopID();
        ImGui::Separator();
    }
    if (changed) set({{"layers", std::move(layers)}});
    ImGui::TextDisabled("Connect the base and layers on the canvas (drag an output onto an input).");
}

void GraphWorkspace::draw_state(OpenGraph& g, const GraphState& s, const std::string& name) {
    const GraphState::Machine* const m = s.machine(g.machine);
    const GraphState::State* const k = m ? m->state(name) : nullptr;
    if (!k) return;
    const auto set = [&](const char* what, Object members) {
        return edit(g, what, {}, {operation("state", Object{{"machine", m->id}, {"name", name}}, std::move(members))});
    };
    ImGui::TextUnformatted(("State " + name + " of " + m->id).c_str());
    bool conduit = k->conduit;
    if (ImGui::Checkbox("Conduit", &conduit)) set("conduit", {{"conduit", conduit}});
    if (!k->conduit) {
        std::vector<std::string> others;
        for (const GraphState::Node& n : s.nodes) {
            if (n.id != m->id) others.push_back(n.id);
        }
        std::string node = k->node;
        if (choose("Node", node, others, kNone)) set("state node", {{"node", node}});
    }
    if (ImGui::Button("Rename state")) ask_rename("state", name);
    if (!renames("state", name)) return;
    ImGui::SetNextItemWidth(points(140));
    ImGui::InputText("##renameState", &new_name_);
    ImGui::SameLine();
    if (!ImGui::SmallButton("OK")) return;
    if (const std::string to = trimmed(new_name_); set("rename state", {{"rename", to}})) g.states.choose(to);
    renaming_.clear();
}

void GraphWorkspace::draw_transition(OpenGraph& g, const GraphState& s, int index) {
    const Array& all = list_of(s.member("nodes", g.machine)["transitions"]);
    if (index < 0 || index >= static_cast<int>(all.size())) return;
    const Value& t = all[static_cast<std::size_t>(index)];
    const auto set = [&](Object members) {
        edit(g, "edit transition", std::format("transition:{}:{}", g.machine, index), {operation("transition", Object{{"machine", g.machine}, {"index", index}}, std::move(members))});
    };
    ImGui::TextUnformatted(("Transition " + t["from"].as_string() + " -> " + t["to"].as_string()).c_str());
    int priority = static_cast<int>(t["priority"].as_integer(0));
    if (ImGui::InputInt("Priority", &priority)) set({{"priority", priority}});
    float blend = static_cast<float>(t["blend"].as_number(0.2));
    if (ImGui::DragFloat("Blend (s)", &blend, 0.005f, 0, 5)) set({{"blend", written(blend)}});
    std::string mode = t["mode"].as_string("inertialize");
    if (choose("Mode##t", mode, {"inertialize", "crossfade"}, "")) set({{"mode", mode}});
    const bool ends = t.find("exitTime") != nullptr;
    if (bool on = ends; ImGui::Checkbox("Exit time", &on)) set({{"exitTime", on ? Value(1.0) : Value()}});
    if (ends) {
        float exit = static_cast<float>(t["exitTime"].as_number(0));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(points(100));
        if (ImGui::DragFloat("##exit", &exit, 0.01f, 0, 10)) set({{"exitTime", written(exit)}});
    }
    if (bool can = t["canInterrupt"].as_bool(true); ImGui::Checkbox("Can interrupt", &can)) set({{"canInterrupt", can}});

    ImGui::Separator();
    ImGui::TextDisabled("Conditions (all must hold)");
    Array conditions = list_of(t["conditions"]);
    if (draw_conditions(s, conditions)) set({{"conditions", std::move(conditions)}});
    ImGui::Separator();
    if (ImGui::Button("Delete transition")) {
        edit(g, "delete transition", {}, {operation("transition", {{"machine", g.machine}, {"index", index}, {"remove", true}})});
        g.states.choose({});
    }
}

bool GraphWorkspace::draw_conditions(const GraphState& s, Array& conditions) {
    bool changed = false;
    int gone = -1;
    const auto parameters = names(s, "parameters");
    for (std::size_t i = 0; i < conditions.size(); ++i) {
        Value& c = conditions[i];
        ImGui::PushID(static_cast<int>(i));
        std::string parameter = c["param"].as_string(), op = c["op"].as_string();
        ImGui::SetNextItemWidth(points(110));
        if (choose("##param", parameter, parameters, "")) c.set("param", parameter), changed = true;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(points(55));
        if (choose("##op", op, {"==", "!=", ">", "<", ">=", "<="}, "true", true)) {
            changed = true;
            if (op.empty()) {
                c.erase("op");
                c.erase("value");
            } else {
                c.set("op", op);
                if (!c.find("value")) c.set("value", 0);
            }
        }
        if (c.find("op")) {
            // A bool may be written as such.
            const bool* const b = c["value"].boolean();
            float value = b ? (*b ? 1.f : 0.f) : static_cast<float>(c["value"].as_number(0));
            ImGui::SameLine();
            ImGui::SetNextItemWidth(points(70));
            if (ImGui::DragFloat("##v", &value, 0.05f)) c.set("value", written(value)), changed = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) gone = static_cast<int>(i);
        ImGui::PopID();
    }
    if (gone >= 0) conditions.erase(conditions.begin() + gone), changed = true;
    if (ImGui::SmallButton("+ condition")) conditions.push_back(Object{{"param", parameters.empty() ? "" : parameters.front()}}), changed = true;
    return changed;
}

// --- Debugger ---

void GraphWorkspace::draw_debugger(OpenGraph& g) {
    if (ImGui::Button(g.playing ? "Pause###play" : "Play###play")) toggle_play();
    ImGui::SameLine();
    if (ImGui::Button("Step")) {
        g.playing = false;
        g.preview.step(1.f / 60);
        g.debug = g.preview.debug();
    }
    ImGui::SameLine();
    if (ImGui::Button("Restart")) g.preview.restart();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(90));
    ImGui::SliderFloat("speed", &g.speed, 0.05f, 2, "%.2fx");
    if (!g.preview.running()) return ImGui::TextColored(kWarning, "Preview: %s", g.preview.problem().c_str());
    ImGui::TextUnformatted(std::format("t {:.2f}s", g.debug.time).c_str());

    constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (ImGui::BeginTable("##debug", 5, flags, {0, std::max(points(120), ImGui::GetContentRegionAvail().y - points(90))})) {
        for (const char* column : {"Node", "Influence", "Time / progress", "State / blend", "Input weights"}) ImGui::TableSetupColumn(column);
        ImGui::TableHeadersRow();
        for (const GraphDebug::Node& n : g.debug.nodes) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (n.active) ImGui::TextUnformatted(n.id.c_str());
            else ImGui::TextDisabled("%s", n.id.c_str());
            ImGui::TableNextColumn();
            ImGui::ProgressBar(n.influence, {-1, 0}, std::format("{:.3f}", n.influence).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted((n.clip ? std::format("{:.2f} / {:.2f}", n.time, n.progress) : std::format("{:.2f}", n.progress)).c_str());
            ImGui::TableNextColumn();
            if (!n.state.empty()) ImGui::TextUnformatted(std::format("{} {:.2f}", n.state, n.blend).c_str());
            ImGui::TableNextColumn();
            std::string weights;
            for (const float w : n.weights) weights += std::format("{}{:.2f}", weights.empty() ? "" : " ", w);
            if (!weights.empty()) ImGui::TextUnformatted(weights.c_str());
        }
        ImGui::EndTable();
    }
    std::string notifies, curves;
    for (const std::string& n : g.debug.notifies) notifies += " " + n;
    for (const auto& [name, value] : g.debug.curves) curves += std::format("{}{} {:.3f}", curves.empty() ? " " : "  ", name, value);
    ImGui::TextUnformatted(("Notifies:" + (notifies.empty() ? " -" : notifies)).c_str());
    ImGui::TextUnformatted(("Curves:" + (curves.empty() ? " -" : curves)).c_str());
}

// --- Problems ---

void GraphWorkspace::draw_problems(OpenGraph& g) {
    const State s = g.state();
    const auto errors = std::ranges::count(s->problems, "error", &GraphState::Problem::severity);
    if (errors == 0) ImGui::TextColored(kGood, "No errors: the graph compiles");
    else ImGui::TextColored(kError, "%d error(s)", static_cast<int>(errors));
    for (std::size_t i = 0; i < s->problems.size(); ++i) {
        const GraphState::Problem& p = s->problems[i];
        std::string line;
        for (const std::string& part : {p.node, p.subject}) line += part.empty() ? "" : part + ": ";
        ImGui::PushStyleColor(ImGuiCol_Text, p.severity == "error" ? kError : p.severity == "warning" ? kWarning : kNotice);
        const bool pressed = ImGui::Selectable(std::format("{}{}###problem-{}", line, p.message, i).c_str());
        ImGui::PopStyleColor();
        if (!pressed || p.node.empty()) continue;
        g.choose_node(p.node);
        // Not in the Java editor: with Ctrl it is also brought into view, and its state chosen.
        if (!ImGui::GetIO().KeyCtrl) continue;
        g.canvas.show(p.node);
        if (p.subject.starts_with("state:")) g.states.choose(p.subject.substr(6));
    }
}

// --- What it is tried out with ---

void GraphWorkspace::draw_setup(OpenGraph& g) {
    const State s = g.state();
    if (!ImGui::IsAnyItemActive()) character_ = s->character;
    ImGui::SetNextItemWidth(std::max(points(120), ImGui::GetContentRegionAvail().x - points(170)));
    ImGui::InputTextWithHint("##character", "character (.omchar) or model", &character_);
    ImGui::SameLine();
    if (ImGui::Button("Set")) attempt(g, [&] { g.set_character(trimmed(character_)); });
    ImGui::SameLine();
    if (ImGui::Button("Browse...") && pick_character) pick_character(later(g, [](OpenGraph& o, const fs::path& p) { o.set_character(o.reference_to(p)); }));
    const auto clips = g.preview.model_clips();
    for (const std::string& slot : names(*s, "slots")) {
        ImGui::PushID(("slot" + slot).c_str());
        const auto chosen = s->clips.find(slot);
        const std::string source = chosen == s->clips.end() ? "" : chosen->second;
        const auto set = [&](const std::string& to) { attempt(g, [&] { g.set_clip(slot, to); }); };
        ImGui::SetNextItemWidth(points(160));
        if (ImGui::BeginCombo(slot.c_str(), source.empty() ? "(no clip)" : source.c_str())) {
            if (ImGui::Selectable("(no clip)", source.empty())) set("");
            for (const std::string& c : clips) {
                if (ImGui::Selectable(c.c_str(), source == "model:" + c)) set("model:" + c);
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("file...") && pick_clip) pick_clip(later(g, [slot](OpenGraph& o, const fs::path& p) { o.set_clip(slot, "file:" + o.reference_to(p)); }));
        if (const int dropped = g.preview.dropped(slot); dropped > 0) {
            ImGui::SameLine();
            ImGui::TextColored(kWarning, "%d track(s) dropped", dropped);
        }
        ImGui::PopID();
    }
}

}  // namespace mason::editor
