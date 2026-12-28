// The panels beside the canvases of the Animation Graph workspace.
#include "app/graph_workspace.hpp"
#include "app/ui.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace mason::editor {

namespace {

constexpr const char* kParameterTypes[] = {"float", "int", "bool", "trigger", "vec2"};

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

// True when something else was picked: then it is in `now`. none: what "" is called; null = it cannot be picked.
bool choose(const char* label, std::string& now, const std::vector<std::string>& from, const char* none) {
    bool picked = false;
    if (!ImGui::BeginCombo(label, !now.empty() ? now.c_str() : none ? none : "Choose...")) return false;
    const std::string before = now;
    if (none && ImGui::Selectable(none, before.empty())) now.clear(), picked = !before.empty();
    for (const std::string& n : from) {
        if (ImGui::Selectable(n.c_str(), n == before)) now = n, picked = n != before;
    }
    ImGui::EndCombo();
    return picked;
}

// A text that counts once somebody is done with it.
bool text(const char* label, std::string& now, const char* empty = "") {
    ImGui::InputTextWithHint(label, empty, &now);
    return ImGui::IsItemDeactivatedAfterEdit();
}

Value or_none(const std::string& s) { return s.empty() ? Value() : Value(s); }  // none takes the member away

// The menu at the end of a row: another name, or away with it.
void row_menu(const std::string& name, const std::function<void(const std::string&)>& rename, const std::function<void()>& remove) {
    ImGui::SameLine();
    const float width = ImGui::CalcTextSize("...").x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - width));
    if (ImGui::Button("...")) ImGui::OpenPopup("##row");
    help("Rename or remove it");
    if (!ImGui::BeginPopup("##row")) return;
    std::string to = name;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12);
    if (text("##name", to) && !to.empty() && to != name) {
        rename(to);
        ImGui::CloseCurrentPopup();
    }
    help("Its name. Everything that uses it goes along");
    if (ImGui::MenuItem("Remove")) remove();
    ImGui::EndPopup();
}

// A name to type and a button that adds it.
bool add_row(const char* id, const char* what, std::string& typed, const char* button, std::string& added) {
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
    const bool entered = ImGui::InputTextWithHint(id, what, &typed, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    const std::size_t first = typed.find_first_not_of(' ');
    ImGui::BeginDisabled(first == std::string::npos);
    const bool pressed = ImGui::Button(button);
    ImGui::EndDisabled();
    if ((!pressed && !entered) || first == std::string::npos) return false;
    added = typed.substr(first, typed.find_last_not_of(' ') - first + 1);
    typed.clear();
    return true;
}

void widths() { ImGui::PushItemWidth(-ImGui::GetFontSize() * 7); }  // room for the names beside the fields

}  // namespace

// --- Parameters, slots, masks ---

void GraphWorkspace::draw_parameters(OpenGraph& g) {
    const State s = g.state();
    section("Parameters");
    for (const Value& p : list_of(s->file["parameters"])) {
        const std::string name = p["name"].as_string(), type = p["type"].as_string();
        ImGui::PushID(("parameter " + name).c_str());
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
        auto v = g.preview.value(name);
        if (type == "float") {
            if (ImGui::DragFloat(name.c_str(), v.data(), 0.02f)) g.preview.set(name, v);
        } else if (type == "vec2") {
            if (ImGui::DragFloat2(name.c_str(), v.data(), 0.02f)) g.preview.set(name, v);
        } else if (type == "int") {
            int whole = static_cast<int>(std::lround(v[0]));
            if (ImGui::DragInt(name.c_str(), &whole, 0.1f)) g.preview.set(name, {static_cast<float>(whole), 0});
        } else if (type == "bool") {
            bool on = v[0] != 0;
            if (ImGui::Checkbox(name.c_str(), &on)) g.preview.set(name, {on ? 1.f : 0.f, 0});
        } else if (ImGui::Button(("Fire " + name).c_str())) {
            g.preview.fire(name);
        }
        help(type + ". What is set here is for the preview, and is not saved");
        row_menu(name, [&](const std::string& to) { edit(g, "Rename " + name, {}, {operation("param", {{"name", name}, {"rename", to}})}); },
                 [&] { edit(g, "Remove " + name, {}, {operation("param", {{"name", name}, {"remove", true}})}); });
        ImGui::PopID();
    }
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
    ImGui::Combo("##type", &new_type_, kParameterTypes, IM_ARRAYSIZE(kParameterTypes));
    ImGui::SameLine();
    if (std::string name; add_row("##parameter", "Name", new_parameter_, "Add###add-parameter", name)) {
        edit(g, "Add " + name, {}, {operation("param", {{"name", name}, {"type", kParameterTypes[new_type_]}})});
    }
    draw_slots(g, *s);
    draw_masks(g, *s);
}

void GraphWorkspace::draw_slots(OpenGraph& g, const GraphState& s) {
    section("Clip Slots");
    const auto clips = g.preview.model_clips();
    for (const Value& v : list_of(s.file["slots"])) {
        const std::string slot = v.as_string();
        ImGui::PushID(("slot " + slot).c_str());
        const auto chosen = s.clips.find(slot);
        const std::string source = chosen == s.clips.end() ? "" : chosen->second;
        const std::string plays = source.empty() ? "No clip" : to_utf8(from_utf8(source.substr(source.find(':') + 1)).stem());
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
        if (ImGui::BeginCombo(slot.c_str(), plays.c_str())) {
            const auto set = [&](const std::string& to) { attempt(g, [&] { g.set_clip(slot, to); }); };
            if (ImGui::Selectable("No clip", source.empty())) set("");
            for (const std::string& c : clips) {
                if (ImGui::Selectable(c.c_str(), source == "model:" + c)) set("model:" + c);
            }
            if (ImGui::Selectable("From a File...", source.starts_with("file:")) && pick_clip) {
                pick_clip(later(g, [slot](OpenGraph& o, const std::string& p) { o.set_clip(slot, "file:" + p); }));
            }
            ImGui::EndCombo();
        }
        help(source.empty() ? "What the preview plays for it. In a game, the character brings its own" : source);
        if (const std::string trouble = g.preview.trouble(slot); !trouble.empty()) {
            ImGui::SameLine();
            ImGui::TextColored(tone(Tone::warning), "!");
            help(trouble);
        }
        row_menu(slot, [&](const std::string& to) { edit(g, "Rename " + slot, {}, {operation("slot", {{"name", slot}, {"rename", to}})}); },
                 [&] { edit(g, "Remove " + slot, {}, {operation("slot", {{"name", slot}, {"remove", true}})}); });
        ImGui::PopID();
    }
    if (std::string name; add_row("##slot", "Name", new_slot_, "Add Slot", name)) edit(g, "Add " + name, {}, {operation("slot", {{"name", name}})});
}

void GraphWorkspace::draw_masks(OpenGraph& g, const GraphState& s) {
    section("Masks");
    for (const Value& mask : list_of(s.file["masks"])) {
        const std::string name = mask["name"].as_string();
        ImGui::PushID(("mask " + name).c_str());
        const bool open = ImGui::TreeNodeEx(name.c_str(), ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_FramePadding);
        row_menu(name, [&](const std::string& to) { edit(g, "Rename " + name, {}, {operation("mask", {{"name", name}, {"rename", to}})}); },
                 [&] { edit(g, "Remove " + name, {}, {operation("mask", {{"name", name}, {"remove", true}})}); });
        if (open) {
            Array entries = list_of(mask["entries"]);
            bool changed = false;
            int gone = -1;
            for (std::size_t i = 0; i < entries.size(); ++i) {
                Value& e = entries[i];
                ImGui::PushID(static_cast<int>(i));
                const char* const kind = e.find("role") ? "role" : e.find("joint") ? "joint" : "morph";
                std::string of = e[kind].as_string();
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
                if (text(kind, of) && !of.empty()) e.set(kind, of), changed = true;
                ImGui::SameLine();
                if (ImGui::SmallButton("Remove")) gone = static_cast<int>(i);
                float weight = static_cast<float>(e["weight"].as_number(1));
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
                if (ImGui::SliderFloat("weight", &weight, 0, 1, "%.2f")) e.set("weight", weight), changed = true;
                if (e.find("morph") == nullptr) {
                    bool branch = e["branch"].as_bool(true);
                    ImGui::SameLine();
                    if (ImGui::Checkbox("below", &branch)) e.set("branch", branch), changed = true;
                    help("And everything that hangs on it");
                    int depth = static_cast<int>(e["depth"].as_integer(0));
                    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
                    if (ImGui::DragInt("depth", &depth, 0.05f, 0, 32)) e.set("depth", depth), changed = true;
                    help("Over how many joints downwards it comes to its full weight");
                }
                ImGui::Separator();
                ImGui::PopID();
            }
            if (gone >= 0) entries.erase(entries.begin() + gone), changed = true;
            const auto add = [&](const char* button, const char* kind, const char* first) {
                if (ImGui::SmallButton(button)) entries.push_back(Object{{kind, first}}), changed = true;
            };
            add("+ Role", "role", "spine");
            ImGui::SameLine();
            add("+ Joint", "joint", "joint");
            ImGui::SameLine();
            add("+ Morph", "morph", "*");
            help("A shape of the model by its name. * is every one");
            if (changed) edit(g, "Mask " + name, "mask:" + name, {operation("mask", {{"name", name}, {"entries", std::move(entries)}})});
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
    if (std::string name; add_row("##mask", "Name", new_mask_, "Add Mask", name)) edit(g, "Add " + name, {}, {operation("mask", {{"name", name}})});
}

// --- Inspector ---

void GraphWorkspace::draw_inspector(OpenGraph& g) {
    const State s = g.state();
    widths();
    if (const auto& several = g.canvas.chosen(); several.size() > 1) {
        ImGui::Text("%d nodes", static_cast<int>(several.size()));
    } else if (const std::string id = g.canvas.chosen_node(); !id.empty()) {
        ImGui::PushID(id.c_str());
        draw_node(g, *s, s->member("nodes", id));
        ImGui::PopID();
    } else if (const std::string state = g.states.chosen_node(); !state.empty()) {
        ImGui::PushID(state.c_str());
        draw_state(g, *s, state);
        ImGui::PopID();
    } else if (const std::string link = g.states.chosen_link(); !link.empty()) {
        draw_transition(g, *s, std::stoi(link));
    } else {
        section("Graph");
        const auto set = [&](const char* what, Object members) { edit(g, what, {}, {operation("graph", std::move(members))}); };
        std::string name = s->file["name"].as_string(), profile = s->file["profile"].as_string();
        if (text("Name", name)) set("Rename", {{"name", or_none(name)}});
        if (text("Profile", profile, "Any")) set("Profile", {{"profile", or_none(profile)}});
        help("Whose roles its masks name: humanoid, quadruped, bird, or one of your own");
        float least = static_cast<float>(s->file["notifyThreshold"].as_number(0.1));
        if (ImGui::SliderFloat("Notify From", &least, 0, 1, "%.2f")) edit(g, "Notify From", "notify", {operation("graph", {{"notifyThreshold", least}})});
        help("How much a clip must count for its notifies to be sent");
    }
    ImGui::PopItemWidth();
}

void GraphWorkspace::draw_node(OpenGraph& g, const GraphState& s, const Value& n) {
    if (n.is_null()) return;
    const std::string id = n["id"].as_string(), type = n["type"].as_string();
    const auto set = [&](Object members, bool drag = false) {
        return edit(g, "Edit " + id, drag ? "edit:" + id : "", {operation("node", Object{{"id", id}}, std::move(members))});
    };
    const auto pick = [&](const char* label, const char* key, const std::vector<std::string>& from, const char* none) {
        std::string now = n[key].as_string();
        if (choose(label, now, from, none)) set({{key, or_none(now)}});
    };
    section(type.c_str());
    std::string name = id;
    if (text("Name", name) && !name.empty() && name != id && set({{"rename", name}})) return g.choose_node(name);

    if (type == "clip") {
        pick("Slot", "slot", names(s, "slots"), nullptr);
        help("Which of the character's clips it plays");
        float rate = static_cast<float>(n["rate"].as_number(1)), start = static_cast<float>(n["start"].as_number(0));
        if (ImGui::DragFloat("Rate", &rate, 0.01f, 0, 0, "%.2f")) set({{"rate", rate}}, true);
        pick("Rate From", "rateParam", names(s, "parameters", "float"), "None");
        help("A parameter. Its value times the rate");
        if (ImGui::SliderFloat("Start", &start, 0, 1, "%.2f")) set({{"start", start}}, true);
        help("Where the clip begins, from 0 to 1. At 1, one that does not loop holds its end");
        std::string sync = n["sync"].as_string();
        if (text("Sync Group", sync, "None")) set({{"sync", or_none(sync)}});
        help("Clips of one group keep in step with each other");
    } else if (type == "blend1d") {
        pick("Parameter", "param", names(s, "parameters", "float"), nullptr);
    } else if (type == "blend2d") {
        // By one parameter with both numbers, or by one for each.
        bool apart = n.find("paramX") || n.find("paramY");
        const auto floats = names(s, "parameters", "float");
        if (apart) {
            pick("Across", "paramX", floats, nullptr);
            pick("Up", "paramY", floats, nullptr);
        } else {
            pick("Parameter", "param", names(s, "parameters", "vec2"), nullptr);
        }
        ImGui::BeginDisabled(!apart && floats.empty());
        if (ImGui::Checkbox("Two Parameters", &apart)) {
            if (apart) set({{"param", {}}, {"paramX", floats.front()}, {"paramY", floats.back()}});
            else set({{"paramX", {}}, {"paramY", {}}});
        }
        help("One number for each direction, instead of a parameter that has both");
        ImGui::EndDisabled();
        std::string mode = n["mode"].as_string("cartesian");
        if (choose("Mode", mode, {"cartesian", "directional"}, nullptr)) set({{"mode", mode}});
        help("Directional blends by angle and speed: for walking in every direction");
    } else if (type == "stateMachine") {
        hint("Its states are in the State Machine panel.");
    } else if (type == "layer") {
        draw_layers(g, s, n);
    } else if (type == "slot") {
        std::string slot = n["name"].as_string();
        if (text("Montage Slot", slot, "Name")) set({{"name", or_none(slot)}});
        help("The game plays single clips into it by this name");
        pick("Mask", "mask", names(s, "masks"), "Whole Body");
    }
    for (const GraphState::Problem& p : s.problems) {
        if (p.node == id) toned_text(p.severity == "error" ? Tone::error : Tone::warning, (p.subject.empty() ? "" : p.subject + ": ") + p.message);
    }
    ImGui::Spacing();
    ImGui::BeginDisabled(id == s.root());
    if (ImGui::Button("Make Output")) edit(g, "Output", {}, {operation("graph", {{"root", id}})});
    ImGui::EndDisabled();
    help("The node whose pose the character gets");
    ImGui::SameLine();
    if (ImGui::Button("Delete")) set({{"remove", true}});
}

void GraphWorkspace::draw_layers(OpenGraph& g, const GraphState& s, const Value& n) {
    Array layers = list_of(n["layers"]);
    bool changed = false, dragged = false;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        Value& l = layers[i];
        ImGui::PushID(static_cast<int>(i));
        section(std::format("{}: {}###layer", i + 1, l["node"].as_string("nothing")).c_str());
        const auto pick = [&](const char* label, const char* key, const std::vector<std::string>& from, const char* none, const char* standard = "") {
            std::string now = l[key].as_string(standard);
            if (!choose(label, now, from, none)) return;
            if (now.empty()) l.erase(key);
            else l.set(key, now);
            changed = true;
        };
        const auto check = [&](const char* label, const char* key, bool standard, const char* what) {
            bool on = l[key].as_bool(standard);
            if (ImGui::Checkbox(label, &on)) l.set(key, on), changed = true;
            help(what);
        };
        pick("Mode", "mode", {"override", "additive"}, nullptr, "override");
        float weight = static_cast<float>(l["weight"].as_number(1));
        if (ImGui::SliderFloat("Weight", &weight, 0, 1, "%.2f")) l.set("weight", weight), changed = dragged = true;
        pick("Weight From", "weightParam", names(s, "parameters", "float"), "None");
        help("A parameter. Its value times the weight");
        pick("Mask", "mask", names(s, "masks"), "Whole Body");
        check("Pass Through", "passthrough", true, "Joints its clip does not move keep the pose below");
        if (l["mode"].as_string() == "additive") {
            pick("Reference", "reference", {"rest", "character"}, nullptr, "rest");
            help("The pose it is the difference to: the model at rest, or the character's reference pose");
        }
        check("In Model Space", "meshSpace", false, "Turns joints as seen from the model, not from the joint above");
        bool own = l["view"].as_string() == "firstPerson";
        if (ImGui::Checkbox("First Person Only", &own)) {
            if (own) l.set("view", "firstPerson");
            else l.erase("view");
            changed = true;
        }
        help("Only the character itself sees it. For layers of the output node");
        ImGui::PopID();
    }
    if (layers.empty()) hint("Connect a pose to its base, and more to lay over that.");
    const std::string id = n["id"].as_string();
    if (changed) edit(g, "Edit " + id, dragged ? "edit:" + id : "", {operation("node", {{"id", id}, {"layers", std::move(layers)}})});
}

void GraphWorkspace::draw_state(OpenGraph& g, const GraphState& s, const std::string& name) {
    const GraphState::Machine* const m = s.machine(g.machine);
    const GraphState::State* const k = m ? m->state(name) : nullptr;
    if (!k) return;
    const auto set = [&](const char* what, Object members) {
        return edit(g, what, {}, {operation("state", Object{{"machine", m->id}, {"name", name}}, std::move(members))});
    };
    section(k->conduit ? "Conduit" : "State");
    std::string to = name;
    if (text("Name", to) && !to.empty() && to != name && set("Rename State", {{"rename", to}})) return g.states.choose(to);
    bool conduit = k->conduit;
    if (ImGui::Checkbox("Conduit", &conduit)) set("Conduit", {{"conduit", conduit}});
    help("It has no pose of its own: its transitions are taken on at once");
    if (!k->conduit) {
        std::vector<std::string> others;
        for (const GraphState::Node& n : s.nodes) {
            if (n.id != m->id) others.push_back(n.id);
        }
        std::string node = k->node;
        if (choose("Node", node, others, "Nothing")) set("State Node", {{"node", or_none(node)}});
        help("Whose pose it shows");
    }
    ImGui::BeginDisabled(name == m->entry);
    if (ImGui::Button("Make Entry")) set("Entry", {{"entry", true}});
    ImGui::EndDisabled();
    help("The state the machine begins in");
    ImGui::SameLine();
    if (ImGui::Button("Delete")) set("Delete State", {{"remove", true}});
}

void GraphWorkspace::draw_transition(OpenGraph& g, const GraphState& s, int index) {
    const Array& all = list_of(s.member("nodes", g.machine)["transitions"]);
    if (index < 0 || index >= static_cast<int>(all.size())) return;
    const Value& t = all[static_cast<std::size_t>(index)];
    ImGui::PushID(index);
    const auto set = [&](const char* what, Object members, bool drag = false) {
        return edit(g, what, drag ? std::format("transition:{}:{}", g.machine, index) : "",
                    {operation("transition", Object{{"machine", g.machine}, {"index", index}}, std::move(members))});
    };
    const std::string from = t["from"].as_string();
    section(std::format("{} to {}###transition", from == "*" ? "Any State" : from, t["to"].as_string()).c_str());
    int priority = static_cast<int>(t["priority"].as_integer(0));
    if (ImGui::InputInt("Priority", &priority)) set("Priority", {{"priority", priority}}, true);
    help("Of several that are possible, the one with the highest is taken");
    float blend = static_cast<float>(t["blend"].as_number(0.2));
    if (ImGui::DragFloat("Blend", &blend, 0.005f, 0, 5, "%.3f s")) set("Blend", {{"blend", blend}}, true);
    std::string mode = t["mode"].as_string("inertialize");
    if (choose("Mode", mode, {"inertialize", "crossfade"}, nullptr)) set("Mode", {{"mode", mode}});
    help("Inertialize goes over from the motion there was, and stops playing the old state. Crossfade plays both meanwhile");
    const bool ends = t.find("exitTime") != nullptr;
    if (bool on = ends; ImGui::Checkbox("Exit Time", &on)) set("Exit Time", {{"exitTime", on ? Value(1.0) : Value()}});
    help("Not before the state it comes from has played this much of its clip. 1 is once through");
    if (ends) {
        float exit = static_cast<float>(t["exitTime"].as_number(1));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
        if (ImGui::DragFloat("##exit", &exit, 0.01f, 0, 10, "%.2f")) set("Exit Time", {{"exitTime", exit}}, true);
    }
    if (bool can = t["canInterrupt"].as_bool(true); ImGui::Checkbox("Can Interrupt", &can)) set("Can Interrupt", {{"canInterrupt", can}});
    help("Also while another transition is under way");

    section("Conditions");
    Array conditions = list_of(t["conditions"]);
    bool changed = false, dragged = false;
    int gone = -1;
    const auto parameters = names(s, "parameters");
    for (std::size_t i = 0; i < conditions.size(); ++i) {
        Value& c = conditions[i];
        ImGui::PushID(static_cast<int>(i));
        std::string parameter = c["param"].as_string(), op = c["op"].as_string();
        const std::string type = s.member("parameters", parameter)["type"].as_string();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7);
        if (choose("##parameter", parameter, parameters, nullptr)) c.set("param", parameter), changed = true;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 4);
        if (choose("##op", op, {"==", "!=", ">", "<", ">=", "<="}, "true")) {
            changed = true;
            if (op.empty()) {
                c.erase("op");
                c.erase("value");
            } else {
                c.set("op", op);
                if (!c.find("value")) c.set("value", 0);
            }
        }
        if (!op.empty()) {
            // A bool may be written as such.
            const bool* const b = c["value"].boolean();
            float value = b ? (*b ? 1.f : 0.f) : static_cast<float>(c["value"].as_number(0));
            ImGui::SameLine();
            if (type == "bool") {
                bool on = value != 0;
                if (ImGui::Checkbox("##value", &on)) c.set("value", on), changed = true;
            } else {
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5);
                if (ImGui::DragFloat("##value", &value, 0.05f, 0, 0, "%.2f")) c.set("value", value), changed = dragged = true;
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) gone = static_cast<int>(i);
        ImGui::PopID();
    }
    if (gone >= 0) conditions.erase(conditions.begin() + gone), changed = true;
    ImGui::BeginDisabled(parameters.empty());
    if (ImGui::SmallButton("+ Condition")) conditions.push_back(Object{{"param", parameters.front()}}), changed = true;
    ImGui::EndDisabled();
    help("All of them must hold");
    if (changed) set("Conditions", {{"conditions", std::move(conditions)}}, dragged);
    ImGui::Spacing();
    if (ImGui::Button("Delete") && set("Delete Transition", {{"remove", true}})) g.states.choose("");
    ImGui::PopID();
}

// --- Debugger ---

void GraphWorkspace::draw_debugger(OpenGraph& g) {
    if (ImGui::Button(g.playing ? "Pause###play" : "Play###play", {ImGui::GetFontSize() * 4, 0})) toggle_play();
    ImGui::SameLine();
    if (ImGui::Button("Step")) {
        g.playing = false;
        g.preview.step(1.f / 60);
        g.debug = g.preview.debug();
    }
    help("A sixtieth of a second");
    ImGui::SameLine();
    if (ImGui::Button("Restart")) g.preview.restart();
    help("From the entry states, and with the clip files as they are now");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7);
    ImGui::SliderFloat("##speed", &g.speed, 0.05f, 2, "%.2fx");
    help("How fast it plays");
    ImGui::SameLine();
    ImGui::TextDisabled("%.2f s", g.debug.time);
    if (!g.preview.running()) return toned_text(Tone::warning, g.preview.problem());

    const float below = ImGui::GetTextLineHeightWithSpacing() * static_cast<float>(2 + std::min<std::size_t>(g.debug.curves.size(), 4)) + ImGui::GetStyle().ItemSpacing.y * 2;
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (ImGui::BeginTable("##nodes", 5, flags, {0, std::max(ImGui::GetFontSize() * 6, ImGui::GetContentRegionAvail().y - below)})) {
        ImGui::TableSetupScrollFreeze(0, 1);
        for (const auto& [column, share] : {std::pair{"Node", 1.4f}, {"Influence", 0.9f}, {"Time", 1.2f}, {"State", 1.2f}, {"Inputs", 1.3f}}) {
            ImGui::TableSetupColumn(column, ImGuiTableColumnFlags_WidthStretch, share);
        }
        ImGui::TableHeadersRow();
        for (const GraphDebug::Node& n : g.debug.nodes) {
            ImGui::TableNextColumn();
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(n.active ? ImGuiCol_Text : ImGuiCol_TextDisabled));
            if (ImGui::Selectable(n.id.c_str(), g.canvas.chosen().contains(n.id), ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) g.choose_node(n.id);
            ImGui::TableNextColumn();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            if (n.influence > 0) ImGui::GetWindowDrawList()->AddRectFilled(at, {at.x + ImGui::GetContentRegionAvail().x * std::min(n.influence, 1.f), at.y + ImGui::GetTextLineHeight()},
                                                                                ImGui::GetColorU32(ImGuiCol_PlotHistogram, 0.6f), 2);
            ImGui::Text("%.3f", n.influence);
            ImGui::TableNextColumn();
                        ImGui::TextUnformatted((n.clip ? std::format("{:.2f} / {:.2f}", n.time, n.progress) : std::format("{:.2f}", n.progress)).c_str());
            help(!n.clip ? "How far it is, in lengths of the clip that counts most" : n.bound ? "Seconds, and lengths of the clip" : "Its slot has no clip");
            ImGui::TableNextColumn();
            if (!n.state.empty()) {
                ImGui::TextUnformatted((n.previous.empty() ? n.state : std::format("{} > {} {:.2f}", n.previous, n.state, n.blend)).c_str());
            }
            ImGui::TableNextColumn();
            std::string weights;
            for (const float w : n.weights) weights += std::format("{}{:.2f}", weights.empty() ? "" : " ", w);
            ImGui::TextUnformatted(weights.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::EndTable();
    }
    std::string heard;
    for (const auto& [time, name] : g.preview.heard()) heard += std::format("{}{} {:.2f}", heard.empty() ? "" : ", ", name, time);
    ImGui::TextDisabled("Notifies");
    help("The last ones that came, with their times");
    ImGui::SameLine();
    ImGui::TextUnformatted(heard.empty() ? "none" : heard.c_str());
    ImGui::TextDisabled("Curves");
    if (g.debug.curves.empty()) {
        ImGui::SameLine();
        ImGui::TextUnformatted("none");
    }
    for (const auto& [name, value] : g.debug.curves) ImGui::TextUnformatted(std::format("  {} {:.3f}", name, value).c_str());
}

// --- Problems ---

void GraphWorkspace::draw_problems(OpenGraph& g) {
    const State s = g.state();
    const auto errors = std::ranges::count(s->problems, "error", &GraphState::Problem::severity);
    if (errors == 0) ImGui::TextColored(tone(Tone::success), "No errors");
    else ImGui::TextColored(tone(Tone::error), "%d error%s", static_cast<int>(errors), errors == 1 ? "" : "s");
    for (std::size_t i = 0; i < s->problems.size(); ++i) {
        const GraphState::Problem& p = s->problems[i];
        std::string line;
        for (const std::string& part : {p.node, p.subject}) line += part.empty() ? "" : part + ": ";
        ImGui::PushStyleColor(ImGuiCol_Text, p.severity == "error"     ? tone(Tone::error)
                                             : p.severity == "warning" ? tone(Tone::warning)
                                                                       : ImGui::GetStyleColorVec4(ImGuiCol_Text));
        const bool pressed = ImGui::Selectable(std::format("{}{}###problem-{}", line, p.message, i).c_str());
        ImGui::PopStyleColor();
        if (!pressed || p.node.empty()) continue;
        g.choose_node(p.node);
        g.canvas.show(p.node);
        if (p.subject.starts_with("state:")) g.states.choose(p.subject.substr(6));
    }
}

}  // namespace mason::editor
