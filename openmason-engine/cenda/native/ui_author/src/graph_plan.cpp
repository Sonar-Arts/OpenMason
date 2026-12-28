#include "graph_plan.hpp"

#include "input.hpp"
#include "lua_signatures.hpp"
#include "style.hpp"
#include "text_edit.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <iterator>

namespace mason::ui::author {

namespace {

using Role = PlanNode::Role;

// Counts the links to each node, and lists the nodes in the order Java's HashMap had them (counted with `merge`). It
// decided the order of a unit's blocks, and compiled Lua has to stay the same byte by byte.
class LinkCounts {
public:
    void add(const PlanNode* n) {
        if (nodes_.size() * 4 > buckets_ * 3) buckets_ *= 2;
        if (links_[n]++ == 0) nodes_.push_back(n);
    }
    std::vector<const PlanNode*> with_several() const {
        std::vector<const PlanNode*> out;
        std::ranges::copy_if(nodes_.rbegin(), nodes_.rend(), std::back_inserter(out), [&](const PlanNode* n) { return links_.at(n) > 1; });  // the newest comes first in a bucket
        std::ranges::stable_sort(out, {}, [&](const PlanNode* n) {
            uint32_t hash = 0;
            for (const char16_t c : utf16(n->id())) hash = hash * 31 + c;
            return (hash ^ (hash >> 16)) & (buckets_ - 1);
        });
        return out;
    }

private:
    std::map<const PlanNode*, int> links_;
    std::vector<const PlanNode*> nodes_;
    std::size_t buckets_ = 16;
};

template <typename Map>
std::string keys(const Map& m) {
    std::vector<std::string_view> out;
    for (const auto& [id, part] : m) out.push_back(id);
    return bracketed(out);
}

bool is_event_name(std::string_view name) {
    for (int i = 0; i < kEventTypes; i++) if (ui::name(static_cast<EventType>(i)) == name) return true;
    return false;
}

// What is wrong with the text of a property; empty: nothing.
std::string text_problem(const Body& b, const GraphNode& n, const PropSpec& spec, const std::string& text) {
    const GraphEnvironment& env = b.ctx.env;
    const Archive& doc = *env.document;
    const std::string quoted = "'" + text + "'";
    const auto unless = [](bool fits, std::string problem) { return fits ? std::string() : std::move(problem); };
    switch (spec.kind) {
        case PropKind::kEnum: return unless(std::ranges::find(spec.options, text) != spec.options.end(), "must be one of " + bracketed(spec.options));
        case PropKind::kIdent: return unless(is_lua_identifier(text), quoted + " is not an identifier");
        case PropKind::kElement: return unless(env.element(text) != nullptr, "names no element " + quoted + " in " + doc.manifest.document_id);
        case PropKind::kVariable: return unless(b.ctx.variable(text) != nullptr, "names no graph variable " + quoted);
        case PropKind::kFunction: return unless(b.ctx.function_named(text) != nullptr, "names no function " + quoted + " in this graph");
        case PropKind::kClip: return unless(doc.animations.contains(text), "names no clip " + quoted + " (clips: " + keys(doc.animations) + ")");
        case PropKind::kStateMachine: return unless(doc.state_machines.contains(text), "names no state machine " + quoted + " (machines: " + keys(doc.state_machines) + ")");
        case PropKind::kMachineState: {  // an unknown machine is reported at its own property
            const auto m = doc.state_machines.find(text_or(n, "machine"));
            return unless(m == doc.state_machines.end() || m->second.state(text) != nullptr, m == doc.state_machines.end() ? "" : "names no state " + quoted + " of " + m->second.id);
        }
        case PropKind::kModule: return unless(std::ranges::find(env.modules, text) != env.modules.end(), "names no module " + quoted + " (modules: " + bracketed(env.modules) + ")");
        case PropKind::kDataPath:
            if (!is_data_path(text)) return quoted + " is not a data path";
            return unless(!is_relative_path(text), "must be an absolute host path (session.online)");
        case PropKind::kEventName: return unless(is_event_name(text), quoted + " is not a UI event");
        case PropKind::kStyleProperty: return unless(property_kind(text).has_value() || is_custom_property(text), quoted + " is not a style property");
        default: return {};
    }
}

std::string parameters_problem(const Value& v) {
    if (v.array() == nullptr) return "must be a list of {name, type}";
    std::set<std::string> names;
    for (const Value& item : *v.array()) {
        const Value *name = item.field("name"), *type = item.field("type");
        if (name == nullptr || name->string() == nullptr || !is_lua_identifier(*name->string()) || !names.insert(*name->string()).second || *name->string() == kExecIn
            || *name->string() == kThen) return "has a parameter without a unique identifier name";
        if (type == nullptr || type->string() == nullptr) continue;
        const auto t = from_word<PortType>(*type->string());
        if (!t || *t == PortType::kExec) return "has a parameter of unknown type '" + *type->string() + "'";
    }
    return {};
}

std::string value_problem(const Body& b, const GraphNode& n, const PropSpec& spec, const Value& v) {
    switch (spec.kind) {
        case PropKind::kBool: return v.boolean() != nullptr ? "" : "must be true or false";
        case PropKind::kInt: return v.number() != nullptr && is_integral(*v.number()) ? "" : "must be an integer";
        case PropKind::kParams: return parameters_problem(v);
        case PropKind::kNames: return v.array() != nullptr ? "" : "must be a list of names";
        default: return v.string() == nullptr ? "must be text" : text_problem(b, n, spec, *v.string());
    }
}

// Whether `n` can be reached from the unit's entry without going through `around`.
bool reached_around(const Unit& u, const PlanNode* n, const PlanNode* around) {
    if (u.entry == around) return false;
    std::set<const PlanNode*> seen;
    std::vector<const PlanNode*> open(1, u.entry);
    while (!open.empty()) {
        const PlanNode* at = open.back();
        open.pop_back();
        if (at == n) return true;
        if (at != around && seen.insert(at).second) open.insert(open.end(), at->next.begin(), at->next.end());
    }
    return false;
}

}  // namespace

const GraphEdge* Body::link_into(const PlanNode& n, std::string_view port) const {
    const auto it = data_in.find({n.id(), port});
    return it == data_in.end() ? nullptr : it->second;
}

const PlanNode* Body::source(const PlanNode& n, std::string_view port) const {
    const GraphEdge* e = link_into(n, port);
    return e == nullptr ? nullptr : &nodes.at(e->from_node);
}

const PlanNode* Body::after(const PlanNode& n, std::string_view port) const {
    const auto it = exec_out.find({n.id(), port});
    return it == exec_out.end() ? nullptr : &nodes.at(it->second->to_node);
}

GraphPlan::GraphPlan(const Graph& g, const GraphEnvironment& e) : graph(g), env(e), events{{e, g}} {
    std::set<std::string_view> names;
    for (const Param& v : graph.variables) {
        if (!is_lua_identifier(v.name) || !names.insert(v.name).second) error("DUPLICATE_NAME", events, "", "", "variable '" + v.name + "' is not a unique identifier");
    }
    for (const GraphFunction& f : graph.functions) {
        const bool exits = !function_ports(f.outputs, true).empty();
        const bool one_to_one = function_ports(f.inputs, false).size() == 1 && function_ports(f.outputs, false).size() == 1;
        facts.insert_or_assign(f.id, FunctionFacts{is_statement(f), false, !is_statement(f) && !exits && one_to_one});
        check_signature(f);
    }
    resolve(events, graph.nodes, graph.edges);
    for (const GraphFunction& f : graph.functions) {
        Body b{{env, graph, &f}};
        resolve(b, f.nodes, f.edges);
        functions.erase(f.id);
        functions.emplace(f.id, std::move(b));
    }
    std::vector<Body*> bodies(1, &events);
    for (auto& [id, b] : functions) bodies.push_back(&b);
    for (const Body* b : bodies) data_cycles(*b);
    recursion();
    latency();
    for (Body* b : bodies) {
        find_units(*b);
        for (const Unit& u : b->units) check_unit(*b, u);
        unreachable(*b);
    }
    // A node in several units (a loop two events lead to) reports each problem once.
    std::set<GraphDiagnostic> seen;
    std::erase_if(diagnostics, [&](const GraphDiagnostic& d) { return !seen.insert(d).second; });
}

void GraphPlan::report(Severity s, std::string_view code, const Body& b, std::string_view node, std::string_view port, std::string message) {
    diagnostics.push_back({s, code, std::string(b.function_id()), std::string(node), std::string(port), std::move(message)});
}

// --- Nodes and links --------------------------------------------------------------------------------------

void GraphPlan::check_signature(const GraphFunction& f) {
    const Body b{{env, graph, &f}};
    const auto ports = [&](const std::vector<GraphPort>& all, const std::string& what) {
        std::set<std::string_view> names;
        for (const GraphPort& p : all) {
            const std::string port = what + " '" + p.name + "'";
            if (!is_lua_identifier(p.name) || !names.insert(p.name).second) error("FUNCTION_SHAPE", b, "", "", port + " is not a unique identifier");
            if (!from_word<PortType>(p.type)) error("FUNCTION_SHAPE", b, "", "", port + " has unknown type '" + p.type + "'");
        }
    };
    ports(f.inputs, "input");
    ports(f.outputs, "output");
    if (function_ports(f.inputs, true).size() > 1) error("FUNCTION_SHAPE", b, "", "", "a function has at most one exec input");
    if (!is_statement(f) && !function_ports(f.outputs, true).empty()) error("FUNCTION_SHAPE", b, "", "", "exec outputs need an exec input");
}

void GraphPlan::resolve(Body& b, const std::vector<GraphNode>& nodes, const std::vector<GraphEdge>& edges) {
    int entries = 0, returns = 0;
    for (const GraphNode& n : nodes) {
        const PlanNode& r = b.nodes[n.id] = resolve_node(b, n);
        entries += r.role == Role::kEntry;
        returns += r.role == Role::kReturn;
    }
    if (b.ctx.function != nullptr) {
        const std::string& id = b.ctx.function->id;
        if (entries != 1) error("FUNCTION_SHAPE", b, "", "", "function " + id + " needs exactly one entry node, has " + std::to_string(entries));
        if (!facts.at(id).statement && returns != 1) error("FUNCTION_SHAPE", b, "", "", "pure function " + id + " needs exactly one return node, has " + std::to_string(returns));
    }
    for (const GraphEdge& e : edges) link(b, e);
    for (auto& [id, n] : b.nodes) {
        if (n.role != Role::kInvalid) check_inputs(b, n);
        for (const Port& p : n.ports.outputs) if (const PlanNode* to = p.is_exec() ? b.after(n, p.name) : nullptr) n.next.push_back(to);
    }
}

PlanNode GraphPlan::resolve_node(const Body& b, const GraphNode& n) {
    PlanNode out{&n, node_kind(n.kind)};
    const auto invalid = [&](std::string_view code, std::string why) { return error(code, b, n.id, "", std::move(why)), out; };
    if (out.kind == nullptr) return invalid("UNKNOWN_KIND", "unknown node kind '" + n.kind + "'");
    const NodeKind& kind = *out.kind;
    if (n.kind_version > kind.version) {
        return invalid("NEWER_KIND_VERSION", n.kind + " version " + std::to_string(n.kind_version) + " is newer than this compiler's " + std::to_string(kind.version));
    }
    const bool entry = n.kind == kEntryNode, returns = n.kind == kReturnNode;
    if ((entry || returns) && b.ctx.function == nullptr) return invalid("FUNCTION_SHAPE", "function entry and return nodes belong in a function body");
    if (kind.is_event() && b.ctx.function != nullptr) return invalid("FUNCTION_SHAPE", "events belong in the event graph, not in function " + b.ctx.function->id);
    check_props(b, n, kind);
    if (kind.check != nullptr) for (Problem& p : kind.check(b.ctx, n)) error(p.code, b, n.id, "", std::move(p.message));
    try {
        out.ports = kind.ports_of(b.ctx, n);
    } catch (const std::invalid_argument& e) {
        return invalid("INVALID_PROP", std::string("cannot resolve ports: ") + e.what());
    }
    out.role = entry ? Role::kEntry : returns ? Role::kReturn : kind.is_event() ? Role::kEvent : out.ports.runs() ? Role::kStatement : Role::kPure;
    return out;
}

void GraphPlan::check_props(const Body& b, const GraphNode& n, const NodeKind& kind) {
    const auto code = [](PropKind k) -> std::string_view {
        return k == PropKind::kElement ? "MISSING_ELEMENT" : k == PropKind::kVariable ? "UNKNOWN_VARIABLE" : k == PropKind::kFunction ? "UNKNOWN_FUNCTION" : k == PropKind::kClip ? "UNKNOWN_CLIP"
               : "INVALID_PROP";
    };
    for (const PropSpec& spec : kind.props) {
        const auto it = n.props.find(spec.name);
        const std::string property = "property '" + std::string(spec.name) + "' ";
        if (it == n.props.end() || it->second.is_null() || (it->second.string() != nullptr && it->second.string()->empty())) {
            if (spec.required) error(spec.kind == PropKind::kElement ? "MISSING_ELEMENT" : "INVALID_PROP", b, n.id, "", property + "is required (" + std::string(spec.doc) + ")");
        } else if (const std::string problem = value_problem(b, n, spec, it->second); !problem.empty()) {
            error(code(spec.kind), b, n.id, "", property + problem);
        }
    }
}

void GraphPlan::link(Body& b, const GraphEdge& e) {
    const auto from = b.nodes.find(e.from_node), to = b.nodes.find(e.to_node);
    if (from == b.nodes.end() || to == b.nodes.end()) return error("BROKEN_LINK", b, e.to_node, e.to_port, "link from a missing node");
    const PlanNode &source = from->second, &target = to->second;
    if (source.role == Role::kInvalid || target.role == Role::kInvalid) return;  // its own error says why
    const Port *out = source.ports.output(e.from_port), *in = target.ports.input(e.to_port);
    if (out == nullptr) {
        return error(source.ports.input(e.from_port) != nullptr ? "WRONG_DIRECTION" : "BROKEN_LINK", b, e.from_node, e.from_port, source.node->kind + " has no output '" + e.from_port + "'");
    }
    if (in == nullptr) {
        return error(target.ports.output(e.to_port) != nullptr ? "WRONG_DIRECTION" : "BROKEN_LINK", b, e.to_node, e.to_port, target.node->kind + " has no input '" + e.to_port + "'");
    }
    if (assign(out->type, in->type) == Assign::kNone) {
        return error("TYPE_MISMATCH", b, e.to_node, e.to_port, "cannot link " + std::string(word(out->type)) + " " + e.from_node + "." + e.from_port + " to " + std::string(word(in->type))
                     + " input '" + e.to_port + "'");
    }
    if (in->is_exec()) {
        if (!b.exec_out.emplace(PortKey{e.from_node, e.from_port}, &e).second) {
            error("DUPLICATE_LINK", b, e.from_node, e.from_port, "exec output '" + e.from_port + "' has more than one link; use a Sequence");
        }
    } else if (!b.data_in.emplace(PortKey{e.to_node, e.to_port}, &e).second) {
        error("DUPLICATE_LINK", b, e.to_node, e.to_port, "data input '" + e.to_port + "' has more than one link");
    } else {
        b.read.insert({e.from_node, e.from_port});
    }
}

void GraphPlan::check_inputs(const Body& b, const PlanNode& n) {
    const ValueMap& literals = n.node->inputs;
    for (const Port& p : n.ports.inputs) {
        if (p.is_exec() || b.link_into(n, p.name) != nullptr) continue;
        const std::string type(word(p.type));
        if (const auto it = literals.find(p.name); it != literals.end()) {
            if (!accepts_literal(p.type, it->second)) error("INVALID_LITERAL", b, n.id(), p.name, "literal " + std::string(it->second.type_name()) + " does not fit " + type);
        } else if (!p.default_value && !p.optional) {
            error("REQUIRED_INPUT", b, n.id(), p.name, "input '" + p.name + "' (" + type + ") needs a link or a value");
        }
    }
    for (const auto& [name, literal] : literals) {
        if (n.ports.input(name) == nullptr) report(Severity::kWarning, "BROKEN_LINK", b, n.id(), name, "value for a port the node does not have (ignored)");
    }
}

// --- Cycles, recursion, waits ----------------------------------------------------------------------------

// Pure nodes that, through others, read themselves.
void GraphPlan::data_cycles(const Body& b) {
    std::map<const PlanNode*, bool> done;  // false: on the way
    const auto visit = [&](const auto& self, const PlanNode& n) -> bool {
        const auto [it, first] = done.emplace(&n, false);
        if (!first) {
            if (!it->second) error("SYNC_CYCLE", b, n.id(), "", "data cycle: " + n.id() + " depends on its own output");
            return it->second;
        }
        bool fine = true;
        for (const Port& p : n.ports.inputs) {
            const PlanNode* source = p.is_exec() ? nullptr : b.source(n, p.name);
            if (source != nullptr && source->role == Role::kPure && !self(self, *source)) {
                fine = false;
                break;
            }
        }
        done[&n] = true;
        return fine;
    };
    for (const auto& [id, n] : b.nodes) if (n.role == Role::kPure) visit(visit, n);
}

void GraphPlan::recursion() {
    std::map<std::string_view, std::set<std::string_view>> calls;
    for (const auto& [id, b] : functions) {
        for (const auto& [node_id, n] : b.nodes) if (const std::string* f = text_prop(*n.node, "function"); f != nullptr && n.node->kind == kCallNode) calls[id].insert(*f);
    }
    for (const auto& [id, b] : functions) {
        std::set<std::string_view> seen;
        const auto reaches = [&](const auto& self, std::string_view from) -> bool {
            return std::ranges::any_of(calls[from], [&](std::string_view c) { return c == id || (seen.insert(c).second && self(self, c)); });
        };
        if (reaches(reaches, id)) {
            error("SYNC_CYCLE", b, "", "", "function " + std::string(id) + " calls itself (directly or through another function); graph functions may not recurse");
        }
    }
}

// Which functions may wait: those with a node that does, or a call of a function that may.
void GraphPlan::latency() {
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& [id, b] : functions) {
            FunctionFacts& f = facts.at(id);
            if (f.latent || std::ranges::none_of(b.nodes, [&](const auto& n) { return waits(b, n.second); })) continue;
            f.latent = changed = true;
        }
    }
    for (const auto& [id, b] : functions) {
        if (!facts.at(id).statement && facts.at(id).latent) error("LATENT_IN_SYNC", b, "", "", "pure function " + std::string(id) + " may not wait");
    }
}

bool GraphPlan::waits(const Body& b, const PlanNode& n) const {
    if (n.role == Role::kInvalid) return false;
    if (n.node->kind != kCallNode) return n.kind->waits(b.ctx, *n.node);
    const auto f = facts.find(text_or(*n.node, "function"));
    return f != facts.end() && f->second.latent;
}

// --- Units ------------------------------------------------------------------------------------------------

void GraphPlan::find_units(Body& b) {
    for (const auto& [id, n] : b.nodes) {
        if (n.role == Role::kEvent) {
            Unit& u = b.units.emplace_back(&n);
            u.may_wait = n.kind->trigger == Trigger::kOpen || n.kind->trigger == Trigger::kHandler;
            walk(b, u);
        } else if (n.role == Role::kEntry && b.units.empty()) {
            Unit& u = b.units.emplace_back(&n);
            if (facts.at(b.function_id()).statement) {
                walk(b, u);
                continue;
            }
            u.nodes.push_back(&n);
            for (const auto& [other_id, other] : b.nodes) if (other.role == Role::kReturn) u.nodes.push_back(&other);
            u.members = {u.nodes.begin(), u.nodes.end()};
            for (const auto& [other_id, other] : b.nodes) {
                if (other.role == Role::kStatement) error("FUNCTION_SHAPE", b, other_id, "", "pure function " + std::string(b.function_id()) + " cannot run statements; give it an exec input");
            }
        }
    }
}

// The statements the entry leads to, and those that several links lead to.
void GraphPlan::walk(const Body& b, Unit& u) {
    LinkCounts links;
    std::vector<const PlanNode*> open(1, u.entry);
    u.members.insert(u.entry);
    while (!open.empty()) {
        const PlanNode* n = open.back();
        open.pop_back();
        for (auto it = n->next.rbegin(); it != n->next.rend(); ++it) {
            links.add(*it);
            if (u.members.insert(*it).second) open.push_back(*it);
        }
    }
    u.blocks = links.with_several();
    std::set<const PlanNode*> seen;
    const auto visit = [&](const auto& self, const PlanNode* n) -> void {
        if (!seen.insert(n).second) return;
        u.nodes.push_back(n);
        for (const PlanNode* next : n->next) self(self, next);
    };
    visit(visit, u.entry);
    idle_loops(b, u);
}

// Every way around a loop has to wait, or it would spin within one call: without the nodes that wait, no loop is left.
void GraphPlan::idle_loops(const Body& b, const Unit& u) {
    std::map<const PlanNode*, bool> done;  // false: on the path
    std::vector<const PlanNode*> path;
    std::set<std::set<const PlanNode*>> reported;
    const auto visit = [&](const auto& self, const PlanNode* n) -> void {
        done[n] = false;
        path.push_back(n);
        for (const PlanNode* next : n->next) {
            if (waits(b, *next)) continue;
            const auto state = done.find(next);
            if (state == done.end()) {
                self(self, next);
            } else if (!state->second) {
                const auto from = std::ranges::find(path, next);
                if (!reported.emplace(from, path.end()).second) continue;
                std::string way;
                for (auto it = from; it != path.end(); ++it) way.append((*it)->id()).append(" > ");
                error("SYNC_CYCLE", b, next->id(), "", "exec loop " + way + next->id() + " never waits: it would run forever within one event; add a Wait on every way around the loop");
            }
        }
        path.pop_back();
        done[n] = true;
    };
    for (const PlanNode* n : u.nodes) if (!done.contains(n) && !waits(b, *n)) visit(visit, n);
}

void GraphPlan::check_unit(const Body& b, const Unit& u) {
    for (const PlanNode* n : u.nodes) {
        if (!u.may_wait && n != u.entry && waits(b, *n)) {
            error("LATENT_IN_SYNC", b, n->id(), "", n->node->kind + " waits, but " + u.entry->node->kind + " runs synchronously (nothing after it may wait)");
        }
        for (const Port& p : n->ports.inputs) {
            if (p.is_exec()) continue;
            // What it reads, directly or through pure nodes, comes from a statement that always runs before it.
            std::set<const PlanNode*> seen;
            const auto check = [&](const auto& self, const PlanNode& at, std::string_view port) -> void {
                const PlanNode* source = b.source(at, port);
                if (source == nullptr) return;
                const std::string value = source->id() + "." + b.link_into(at, port)->from_port;
                if (source->role == Role::kPure) {
                    if (seen.insert(source).second) for (const Port& i : source->ports.inputs) if (!i.is_exec()) self(self, *source, i.name);
                } else if (source == n) {
                    error("OUT_OF_SCOPE", b, n->id(), p.name, "reads its own output " + b.link_into(at, port)->from_port);
                } else if (!u.runs(source)) {
                    error("OUT_OF_SCOPE", b, n->id(), p.name, "reads " + value + ", which does not run in " + u.entry->id() + "; share values through a variable");
                } else if (reached_around(u, n, source)) {
                    error("OUT_OF_SCOPE", b, n->id(), p.name, "reads " + value + ", which does not always run before it (later in the chain, or on another branch); share values through a variable");
                }
            };
            check(check, *n, p.name);
        }
    }
}

void GraphPlan::unreachable(const Body& b) {
    const bool returns = b.ctx.function != nullptr && facts.at(b.function_id()).statement;
    for (const auto& [id, n] : b.nodes) {
        if (n.role != Role::kStatement && !(n.role == Role::kReturn && returns)) continue;
        if (std::ranges::any_of(b.units, [&](const Unit& u) { return u.runs(&n); })) continue;
        report(Severity::kWarning, "UNREACHABLE", b, id, "", "no event or entry reaches this node; it is not compiled");
    }
}

}  // namespace mason::ui::author
