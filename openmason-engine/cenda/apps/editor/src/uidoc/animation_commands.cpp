#include "uidoc/animation_commands.hpp"

#include "vocabulary.hpp"

#include <algorithm>
#include <tuple>

namespace mason::editor::uidoc {

namespace {

// What fn gives; its complaints refuse the command.
template <typename Fn>
ui::Clip edited(Fn&& fn) {
    try {
        return fn();
    } catch (const std::invalid_argument& e) {
        throw Refused(e.what());
    }
}

const ui::Clip& require_clip(const Edit& e, const std::string& id) {
    const auto at = e.doc.animations.find(id);
    if (at == e.doc.animations.end()) throw Refused("No animation '" + id + "'");
    return at->second;
}

void require_new(const Edit& e, const std::string& id) {
    if (e.doc.animations.contains(id)) throw Refused("An animation named '" + id + "' already exists");
}

// Calls fn(clip id) for every one the machine plays.
template <typename Machine, typename Fn>
void each_clip(Machine& m, Fn&& fn) {
    for (auto& s : m.states) if (s.clip) fn(*s.clip);
    for (auto& t : m.transitions) {
        if (t.clip) fn(*t.clip);
        if (t.reduced) fn(*t.reduced);
    }
}

}  // namespace

Command add_clip(const std::string& id, double duration) {
    return {"Add animation " + id, [=](Edit& e) {
                require_new(e, id);
                e.doc.animations.emplace(id, edited([&] { return create_clip(id, duration); }));
            }};
}

Command edit_clip(std::string label, const std::string& id, const std::string& merge_key, ClipEdit edit) {
    return {std::move(label), [id, edit = std::move(edit)](Edit& e) {
                const ui::Clip& clip = require_clip(e, id);
                ui::Clip next = edited([&] { return edit(clip); });
                if (next.id != id) throw Refused("Use rename to change a clip's id");
                e.doc.animations.insert_or_assign(id, std::move(next));
            }, merge_key.empty() ? "" : "clip:" + id + ":" + merge_key};
}

Command remove_clip(const std::string& id) {
    return {"Delete animation " + id, [=](Edit& e) {
                require_clip(e, id);
                Keys users;
                for (const auto& [name, m] : e.doc.state_machines) {
                    bool plays = false;
                    each_clip(m, [&](const std::string& clip) { plays |= clip == id; });
                    if (plays) users.push_back(name);
                }
                if (!users.empty()) throw Refused("'" + id + "' is played by state machine " + joined(users, ", "));
                e.doc.animations.erase(id);
            }};
}

Command rename_clip(const std::string& id, const std::string& new_id) {
    return {"Rename animation " + id + " to " + new_id, [=](Edit& e) {
                const ui::Clip& clip = require_clip(e, id);
                require_new(e, new_id);
                ui::Clip next = edited([&] { return renamed(clip, new_id); });
                e.doc.animations.erase(id);
                e.doc.animations.emplace(new_id, std::move(next));
                for (auto& [name, m] : e.doc.state_machines) {
                    each_clip(m, [&](std::string& played) { if (played == id) played = new_id; });
                }
                const auto rename_in = [&](std::vector<author::GraphNode>& nodes) {
                    for (author::GraphNode& n : nodes) {
                        const auto played = n.props.find("clip");
                        if (n.kind.starts_with("ui:anim.") && played != n.props.end() && played->second == ui::Value(id)) played->second = new_id;
                    }
                };
                for (auto& [name, g] : e.doc.graphs) {
                    rename_in(g.nodes);
                    for (author::GraphFunction& f : g.functions) rename_in(f.nodes);
                }
            }};
}

Command add_state_machine(const std::string& id, bool interaction, const std::string& element) {
    return {"Add state machine " + id, [=](Edit& e) {
                if (!author::is_part_id(id)) throw Refused("'" + id + "' is not a valid id (lowercase, digits, _ - /)");
                if (e.doc.state_machines.contains(id)) throw Refused("A state machine named '" + id + "' already exists");
                if (interaction && element.empty()) throw Refused("Select the element whose hover/pressed/disabled states drive it");
                ui::StateMachine m;
                m.id = id;
                m.interaction = interaction;
                if (interaction) m.element = element;
                m.initial = "normal";
                m.states.push_back({m.initial, std::nullopt});
                e.doc.state_machines.emplace(id, std::move(m));
            }};
}

Command put_state_machine(const ui::StateMachine& m, const std::string& merge_key) {
    ui::StateMachine sorted = m;  // as a file has them
    std::ranges::stable_sort(sorted.states, {}, &ui::StateMachine::State::name);
    std::ranges::stable_sort(sorted.transitions, {}, [](const ui::StateMachine::Change& t) { return std::tie(t.from, t.to); });
    return {"Edit state machine " + m.id, [sorted = std::move(sorted)](Edit& e) { e.doc.state_machines.insert_or_assign(sorted.id, sorted); },
            merge_key.empty() ? "" : "machine:" + m.id + ":" + merge_key};
}

Command remove_state_machine(const std::string& id) {
    return {"Delete state machine " + id, [=](Edit& e) {
                if (e.doc.state_machines.erase(id) == 0) throw Refused("No state machine '" + id + "'");
            }};
}

}  // namespace mason::editor::uidoc
