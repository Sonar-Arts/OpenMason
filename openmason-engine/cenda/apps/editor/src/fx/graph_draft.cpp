#include "fx/graph_draft.hpp"

#include <algorithm>
#include <numbers>
#include <set>
#include <stdexcept>

namespace mason::editor::fx {

namespace {

using omfx::Op;

std::size_t inputs_of(Op op) { return static_cast<std::size_t>(omfx::arity(op)); }

[[noreturn]] void refuse(const std::string& why) { throw std::invalid_argument(why); }

void refuse_intrinsic(Op op) {
    if (is_intrinsic(op)) refuse(std::string(name_of(op)) + " is only used by built-in modules");
}

bool has_attribute(Op op) { return op == Op::read || op == Op::write; }

// "node 'a': why" taken apart. The node is "" when the message names none.
std::pair<std::string, std::string> node_and_reason(const std::string& message) {
    constexpr std::string_view begin = "node '";
    const std::size_t at = message.find(begin);
    const std::size_t end = at == std::string::npos ? at : message.find('\'', at + begin.size());
    if (end == std::string::npos || end == at + begin.size()) return {"", message};
    std::string node = message.substr(at + begin.size(), end - at - begin.size());
    return {std::move(node), at == 0 && message.compare(end, 3, "': ") == 0 ? message.substr(end + 3) : message};
}

}  // namespace

GraphDraft GraphDraft::empty(std::string name) {
    GraphDraft d{std::move(name), {}};
    d.add(Op::dt, 0, 0);
    return d;
}

GraphDraft GraphDraft::of(const omfx::Module& module, const NodePlaces& places) {
    GraphDraft d{module.name, {}};
    std::map<std::string, int> depth;
    std::map<int, int> rows;
    for (const omfx::Node& n : module.nodes) {
        int column = 0;
        for (const std::string& in : n.inputs) {
            const auto it = depth.find(in);
            column = std::max(column, (it == depth.end() ? 0 : it->second) + 1);
        }
        depth[n.id] = column;
        const int row = rows[column]++;
        const auto place = places.find(n.id);
        const bool placed = place != places.end();
        DraftNode node{n.id, n.op, n.inputs, n.values, n.attribute, placed ? place->second.first : static_cast<float>(column) * kColumn,
                       placed ? place->second.second : static_cast<float>(row) * kRow};
        node.inputs.resize(inputs_of(n.op));
        d.nodes.push_back(std::move(node));
    }
    return d;
}

const DraftNode* GraphDraft::node(std::string_view id) const {
    const auto it = std::ranges::find(nodes, id, &DraftNode::id);
    return it == nodes.end() ? nullptr : &*it;
}

DraftNode& GraphDraft::at(std::string_view id) {
    const auto it = std::ranges::find(nodes, id, &DraftNode::id);
    if (it == nodes.end()) refuse("no node '" + std::string(id) + "'");
    return *it;
}

NodePlaces GraphDraft::places() const {
    NodePlaces out;
    for (const DraftNode& n : nodes) out[n.id] = {n.x, n.y};
    return out;
}

std::string GraphDraft::add(Op op, float x, float y) {
    refuse_intrinsic(op);
    DraftNode n;
    n.id = unique_name(name_of(op), [this](const std::string& id) { return node(id) != nullptr; });
    n.op = op;
    n.inputs.resize(inputs_of(op));
    if (op == Op::constant) n.values = {0};
    if (op == Op::curve) n.values = {0, 0, 1, 1};
    if (op == Op::read) n.attribute = "position";
    if (op == Op::write) n.attribute = "velocity";
    n.x = x;
    n.y = y;
    nodes.push_back(std::move(n));
    return nodes.back().id;
}

void GraphDraft::remove(const std::string& id) {
    const std::string gone = id;  // `id` may be the node's own
    std::erase_if(nodes, [&](const DraftNode& n) { return n.id == gone; });
    for (DraftNode& n : nodes) std::ranges::replace(n.inputs, gone, std::string());
}

void GraphDraft::link(const std::string& from, const std::string& to, int input) {
    if (from == to) refuse("a node cannot read itself");
    const DraftNode* const source = node(from);
    if (!source) refuse("no node '" + from + "'");
    if (source->op == Op::write) refuse("'" + from + "' writes an attribute and has no output");
    DraftNode& n = at(to);
    if (input < 0 || static_cast<std::size_t>(input) >= n.inputs.size()) refuse("'" + to + "' has no input " + std::to_string(input));
    n.inputs[static_cast<std::size_t>(input)] = from;
}

void GraphDraft::unlink(const std::string& to, int input) {
    DraftNode& n = at(to);
    if (input >= 0 && static_cast<std::size_t>(input) < n.inputs.size()) n.inputs[static_cast<std::size_t>(input)].clear();
}

void GraphDraft::move(const std::string& id, float x, float y) {
    DraftNode& n = at(id);
    n.x = x;
    n.y = y;
}

void GraphDraft::set_values(const std::string& id, std::vector<float> values) { at(id).values = std::move(values); }

void GraphDraft::set_attribute(const std::string& id, const std::string& attribute) {
    const std::string read = trimmed(attribute);
    at(id).attribute = read.empty() ? std::nullopt : std::optional(read);
}

void GraphDraft::set_op(const std::string& id, Op op) {
    refuse_intrinsic(op);
    DraftNode& n = at(id);
    if (op != n.op) {
        if (op == Op::curve) n.values = {0, 0, 1, 1};
        else if (op == Op::constant) n.values = {0};
        else n.values.clear();
    }
    if (!has_attribute(op)) n.attribute.reset();
    else if (!n.attribute) n.attribute = "position";
    n.op = op;
    n.inputs.resize(inputs_of(op));
}

void GraphDraft::rename(const std::string& id, const std::string& to) {
    const std::string was = id, now = trimmed(to);
    if (now.empty()) refuse("a node id cannot be empty");
    if (now != was && node(now)) refuse("node '" + now + "' already exists");
    for (DraftNode& n : nodes) {
        if (n.id == was) n.id = now;
        std::ranges::replace(n.inputs, was, now);
    }
}

GraphDraft::Lowered GraphDraft::lower() const {
    Lowered out;
    if (nodes.empty()) {
        out.problems[""] = "a custom module needs at least one node";
        return out;
    }
    const auto complain = [&](const DraftNode& n, std::string why) { out.problems.emplace(n.id, std::move(why)); };  // the first counts
    std::map<std::string, const DraftNode*> by_id;
    for (const DraftNode& n : nodes) {
        if (!by_id.insert_or_assign(n.id, &n).second) complain(n, "duplicate node id");
    }
    for (const DraftNode& n : nodes) {
        for (std::size_t i = 0; i < n.inputs.size(); ++i) {
            const std::string& in = n.inputs[i];
            const std::string which = "input " + std::to_string(i + 1);
            if (in.empty()) complain(n, which + " is not connected");
            else if (!by_id.contains(in)) complain(n, which + " reads '" + in + "', which is gone");
            else if (by_id[in]->op == Op::write) complain(n, which + " reads a write node, which has no value");
        }
        if (has_attribute(n.op) && !n.attribute) complain(n, std::string(name_of(n.op)) + " needs an attribute");
    }
    if (!out.problems.empty()) return out;

    // Inputs before what reads them; else in the order they were made.
    std::vector<const DraftNode*> order;
    std::set<std::string> placed;
    for (bool progress = true; order.size() < nodes.size() && progress;) {
        progress = false;
        for (const DraftNode& n : nodes) {
            if (placed.contains(n.id) || !std::ranges::all_of(n.inputs, [&](const std::string& in) { return placed.contains(in); })) continue;
            order.push_back(&n);
            placed.insert(n.id);
            progress = true;
        }
    }
    if (order.size() < nodes.size()) {
        for (const DraftNode& n : nodes) {
            if (!placed.contains(n.id)) complain(n, "is part of a cycle");
        }
        return out;
    }
    try {
        omfx::Module m{name, std::nullopt, {}};
        for (const DraftNode* n : order) {
            m.nodes.push_back({n->id, n->op, n->inputs, n->values, n->attribute});
            omfx::validate(m.nodes.back());
        }
        omfx::validate(m);
        out.module = std::move(m);
    } catch (const std::invalid_argument& e) {
        const auto [node, why] = node_and_reason(e.what());
        out.problems[node] = why;
    }
    return out;
}

// --- Ready ones ---

namespace {
omfx::Node read(const char* id, const char* attribute) { return {id, Op::read, {}, {}, attribute}; }
omfx::Node write(const char* id, const char* attribute, const char* from) { return {id, Op::write, {from}, {}, attribute}; }
omfx::Node constant(const char* id, std::vector<float> values) { return {id, Op::constant, {}, std::move(values), std::nullopt}; }
omfx::Node node(const char* id, Op op, std::vector<std::string> inputs) { return {id, op, std::move(inputs), {}, std::nullopt}; }
}  // namespace

omfx::Module curl_noise_velocity(float strength, float frequency, float drift) {
    return {"curl noise velocity", std::nullopt,
            {read("p", "position"), read("age", "age"), constant("freq", {frequency}), constant("drift", {0, drift, 0}), node("scroll", Op::mul, {"drift", "age"}),
             node("ps", Op::mul, {"p", "freq"}), node("sample", Op::add, {"ps", "scroll"}), node("curl", Op::curl, {"sample"}), constant("k", {strength}),
             node("dt", Op::dt, {}), node("kdt", Op::mul, {"k", "dt"}), node("dv", Op::mul, {"curl", "kdt"}), read("v", "velocity"), node("v2", Op::add, {"v", "dv"}),
             write("out", "velocity", "v2")}};
}

omfx::Module attractor(float x, float y, float z, float strength) {
    return {"attractor", std::nullopt,
            {read("p", "position"), constant("c", {x, y, z}), node("d", Op::sub, {"c", "p"}), node("dir", Op::normalize, {"d"}), constant("k", {strength}),
             node("dt", Op::dt, {}), node("kdt", Op::mul, {"k", "dt"}), node("dv", Op::mul, {"dir", "kdt"}), read("v", "velocity"), node("v2", Op::add, {"v", "dv"}),
             write("out", "velocity", "v2")}};
}

omfx::Module pulsing_rate(float hz) {
    return {"pulsing rate", std::nullopt,
            {read("age", "emitterAge"), constant("w", {static_cast<float>(2 * std::numbers::pi) * hz}), node("phase", Op::mul, {"age", "w"}), node("s", Op::sin, {"phase"}),
             constant("half", {0.5f}), node("hs", Op::mul, {"s", "half"}), node("m", Op::add, {"hs", "half"}), read("rate", "spawnRate"), node("r", Op::mul, {"rate", "m"}),
             write("out", "spawnRate", "r")}};
}

omfx::Module builtin_module(const std::string& name) { return {name, name, {}}; }

}  // namespace mason::editor::fx
