#include "agent/args.hpp"
#include "agent/graph_desk.hpp"
#include "agent/loose_args.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::agent {

namespace {

constexpr DocumentWords kWords{"no animation graph is open: animgraph_new or animgraph_open first", "the Animation Graph workspace", "animgraph_save", "omanimgraph", "Animation graph"};

constexpr int kMostFrames = 100'000;

// To five digits behind the point.
double shorter(float v) { return std::floor(static_cast<double>(v) * 1e5 + 0.5) / 1e5; }

int count(const GraphState& s, std::string_view severity) { return static_cast<int>(std::ranges::count(s.problems, severity, &GraphState::Problem::severity)); }

Array problems_of(const GraphState& s) {
    Array out;
    for (const GraphState::Problem& p : s.problems) out.push_back(Object{{"severity", p.severity}, {"node", p.node}, {"subject", p.subject}, {"message", p.message}});
    return out;
}

Value told(const GraphDebug& debug, const GraphState& s) {
    Array nodes, notifies;
    Object curves;
    for (const GraphDebug::Node& n : debug.nodes) {
        const GraphState::Node* const node = s.node(n.id);
        const std::string type = node ? node->type : "";
        Object row{{"id", n.id}, {"active", n.active}, {"influence", shorter(n.influence)}};
        if (n.clip) row.emplace_back("time", shorter(n.time)), row.emplace_back("bound", n.bound);
        row.emplace_back("progress", shorter(n.progress));
        if (!n.clip && type != "slot") {
            Array weights;
            for (const float w : n.weights) weights.push_back(shorter(w));
            row.emplace_back("weights", std::move(weights));
        }
        if (type == "stateMachine") row.emplace_back("state", n.state.empty() ? Value() : Value(n.state)), row.emplace_back("blend", shorter(n.blend));
        nodes.push_back(std::move(row));
    }
    for (const std::string& n : debug.notifies) notifies.push_back(n);
    for (const auto& [name, value] : debug.curves) curves.emplace_back(name, shorter(value));
    return Object{{"time", shorter(debug.time)}, {"nodes", std::move(nodes)}, {"notifies", std::move(notifies)}, {"curves", std::move(curves)}};
}

class Graphs {
public:
    explicit Graphs(const Services& s) : s_(s), main_(s.main) {}

    Reply create(const Value& args) const {
        const GraphDocument::New start{text_of(args, "name").value_or(""), text_of(args, "profile").value_or("")};
        return main_.run([&]() -> Reply {
            GraphDesk& d = desk();
            const bool discard = flag_or(args, "discard", false);
            if (discard) need_free(d, kWords);
            d.put(d.make(start), discard);
            return summary();
        });
    }

    Reply open(const Value& args) const {
        const fs::path file = s_.files.sandbox().existing(need_text(args, "path"));
        return main_.run([&]() -> Reply {
            GraphDesk& d = desk();
            const bool discard = flag_or(args, "discard", false);
            if (discard) need_free(d, kWords);
            if (open_already(d, file, discard)) return summary();
            std::shared_ptr<GraphDocument> g;
            try {
                g = d.make(file);
            } catch (const std::exception& e) {
                throw Refusal(to_utf8(file.filename()) + ": " + e.what());
            }
            d.put(std::move(g), discard);
            return summary();
        });
    }

    Reply close(const Value& args) const {
        return main_.run([&]() -> Reply { return closed(desk(), kWords, name_of, flag_or(args, "discard", false)); });
    }

    Reply get(const Value& args) const {
        const std::string section = text_of(args, "section").value_or("view");
        return main_.run([&]() -> Reply {
            const auto g = need();
            if (section == "view") return g->view();
            if (section == "json") return g->state()->file;
            if (section == "problems") return problems_of(*g->state());
            throw Refusal("section: view, json or problems");
        });
    }

    Reply apply(const Value& args) const {
        const Array* const ops = args["ops"].array();
        if (!ops) throw Refusal("ops must be an array");
        return main_.run([&]() -> Reply {
            const auto g = need();
            need_free(desk(), kWords);
            g->apply(text_of(args, "label").value_or("edit graph"), *ops);
            return with_state(*g, Object{{"ok", true}, {"applied", g->results()}});
        });
    }

    Reply undo(const Value& args) const {
        const bool redo = flag_or(args, "redo", false);
        return main_.run([&]() -> Reply {
            const auto g = need();
            need_free(desk(), kWords);
            History& h = g->history();
            const std::string label = redo ? h.redo_label() : h.undo_label();
            Object out{{"ok", true}};
            if (redo ? h.redo() : h.undo()) out.emplace_back(redo ? "redone" : "undone", label);
            return with_state(*g, std::move(out));
        });
    }

    Reply preview(const Value& args) const {
        const auto character = text_of(args, "character");
        return main_.run([&]() -> Reply {
            const auto g = need();
            const Object* const slots = args["slots"].object();
            if (character || (slots && !slots->empty())) {
                need_free(desk(), kWords);
                auto clips = g->state()->clips;
                for (const auto& [slot, clip] : slots ? *slots : Object{}) {
                    if (const std::string source = loose_text(clip); source.find_first_not_of(" \t\r\n") == std::string::npos) clips.erase(slot);
                    else clips[slot] = source;
                }
                g->set_preview(character.value_or(g->state()->character), clips);
            }
            GraphPreview& p = desk().preview(*g);
            p.follow();
            const auto s = g->state();
            Object sources, bound;
            Array embedded;
            for (const auto& [slot, clip] : s->clips) sources.emplace_back(slot, clip);
            for (const std::string& name : p.model_clips()) embedded.push_back(name);
            // How many tracks of its clip a slot had to leave out; -1: it has none.
            for (const std::string& name : p.running() ? loose_texts(s->file["slots"]) : std::vector<std::string>{}) {
                bound.emplace_back(name, s->clips.contains(name) && (p.dropped(name) > 0 || p.trouble(name).empty()) ? p.dropped(name) : -1);
            }
            Fields out;
            out.add("ok", true).unless_empty("character", s->character).add("slots", std::move(sources)).add("embeddedClips", std::move(embedded)).add("bound", std::move(bound));
            return out.unless_empty("problem", p.problem());
        });
    }

    Reply evaluate(const Value& args) const {
        const int frames = int_or(args, "frames", 1);
        const auto dt = static_cast<float>(number_of(args, "dt").value_or(static_cast<double>(1.f / 60.f)));
        if (frames < 0 || frames > kMostFrames) throw Refusal("frames must be 0..100000");
        if (!(dt >= 0 && dt <= 1)) throw Refusal("dt must be in [0, 1]");
        const std::vector<std::string> triggers = loose_texts(args["triggers"]);
        return main_.run([&]() -> Reply {
            const auto g = need();
            GraphPreview& p = desk().preview(*g);
            p.follow();
            const auto s = g->state();
            for (const auto& [name, v] : args["params"].object() ? *args["params"].object() : Object{}) set(p, *s, name, v);
            if (flag_or(args, "headless", false)) {
                const auto debug = p.rehearse(triggers, frames, dt);
                return debug ? told(*debug, *s) : Object{{"problem", p.problem()}};
            }
            desk().hold(*g);
            if (flag_or(args, "restart", false)) p.restart();
            for (const std::string& t : triggers) p.fire(t);
            for (int i = 0; i < frames && p.step(dt); ++i) {}
            if (!p.running()) return Object{{"time", shorter(p.debug().time)}, {"problem", p.problem()}};
            return told(p.debug(), *s);
        });
    }

    Reply save(const Value& args) const {
        return save_document(s_, desk(), kWords, [this] { return need(); }, name_of, args, [](const Document& d) {
            const bool valid = static_cast<const GraphDocument&>(d).state()->valid;
            return valid ? Object{} : Object{{"note", "saved as a draft: the graph still has errors (animgraph_get section:problems)"}};
        });
    }

private:
    GraphDesk& desk() const {
        if (!s_.graphs) throw Refusal("animation graphs are unavailable");
        return *s_.graphs;
    }
    std::shared_ptr<GraphDocument> need() const {
        auto g = desk().graph();
        if (!g) throw Refusal(kWords.none);
        return g;
    }
    static std::string name_of(const Document& d) {
        const std::string name = static_cast<const GraphDocument&>(d).state()->file["name"].as_string();
        return !name.empty() ? name : d.path().empty() ? "graph" : to_utf8(d.path().stem());
    }

    static void set(GraphPreview& p, const GraphState& s, const std::string& name, const Value& v) {
        const Value& parameter = s.member("parameters", name);
        if (parameter.is_null()) throw Refusal("unknown parameter " + name);
        const std::string type = parameter["type"].as_string();
        if (type == "trigger") throw Refusal("parameter " + name + " is a trigger: list it in triggers");
        if (type == "vec2") {
            const Array* const a = v.array();
            if (!a || a->size() < 2) throw Refusal("parameter " + name + " is a vec2: give [x, y]");
            p.set(name, {static_cast<float>(loose_number((*a)[0])), static_cast<float>(loose_number((*a)[1]))});
        } else if (type == "bool") {
            p.set(name, {loose_flag(v) ? 1.f : 0.f, 0});
        } else {
            const double n = loose_number(v);
            p.set(name, {static_cast<float>(type == "int" ? std::trunc(n) : n), 0});
        }
    }

    Value summary() const {
        const auto g = need();
        const auto s = g->state();
        Fields out;
        out.add("name", name_of(*g));
        if (!g->path().empty()) out.add("file", to_utf8(g->path()));
        return out.add("nodes", static_cast<int>(s->nodes.size())).add("errors", count(*s, "error")).add("valid", s->valid).add("dirty", g->unsaved());
    }

    static Value with_state(const GraphDocument& g, Object out) {
        const auto s = g.state();
        out.emplace_back("valid", s->valid), out.emplace_back("errors", count(*s, "error"));
        out.emplace_back("warnings", count(*s, "warning")), out.emplace_back("dirty", g.unsaved());
        return out;
    }

    Services s_;
    MainThread& main_;
};

}  // namespace

ToolGroup graph_tools(const Services& s) {
    ToolGroup g = contract_group("animgraph");
    const Graphs a(s);
    g.handle("animgraph_new", [a](const Value& v) { return a.create(v); });
    g.handle("animgraph_open", [a](const Value& v) { return a.open(v); });
    g.handle("animgraph_get", [a](const Value& v) { return a.get(v); });
    g.handle("animgraph_apply", [a](const Value& v) { return a.apply(v); });
    g.handle("animgraph_undo", [a](const Value& v) { return a.undo(v); });
    g.handle("animgraph_preview", [a](const Value& v) { return a.preview(v); });
    g.handle("animgraph_evaluate", [a](const Value& v) { return a.evaluate(v); });
    g.handle("animgraph_save", [a](const Value& v) { return a.save(v); });
    g.handle("animgraph_close", [a](const Value& v) { return a.close(v); });
    return g;
}

}  // namespace mason::editor::agent
