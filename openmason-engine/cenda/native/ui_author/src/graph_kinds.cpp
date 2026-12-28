#include "graph_kinds.hpp"

#include <algorithm>
#include <iterator>

namespace mason::ui::author {

namespace {

template <typename T>
const T* named(const std::vector<T>& items, std::string_view name, std::string T::* key) {
    const auto it = std::ranges::find(items, name, key);
    return it == items.end() ? nullptr : &*it;
}

Ports with(std::vector<Port> inputs, std::vector<Port> outputs, bool runs) {
    if (runs) inputs.insert(inputs.begin(), exec(kExecIn));
    outputs.insert(outputs.begin(), exec(kThen));
    return {std::move(inputs), std::move(outputs)};
}

}  // namespace

const std::vector<NodeKind>& node_kinds() {
    static const std::vector<NodeKind> all = [] {
        std::vector<NodeKind> out;
        for (auto* part : {event_kinds, flow_kinds, value_kinds, element_kinds, host_kinds, call_kinds}) std::ranges::move(part(), std::back_inserter(out));
        return out;
    }();
    return all;
}

const NodeKind* node_kind(std::string_view id) {
    static const auto index = [] {
        std::map<std::string_view, const NodeKind*> out;
        for (const NodeKind& k : node_kinds()) out.emplace(k.id, &k);
        return out;
    }();
    const auto it = index.find(id);
    return it == index.end() ? nullptr : it->second;
}

const PropSpec* NodeKind::prop(std::string_view name) const {
    const auto it = std::ranges::find(props, name, &PropSpec::name);
    return it == props.end() ? nullptr : &*it;
}

bool NodeKind::waits(const KindContext& ctx, const GraphNode& n) const {
    if (id == kLuaCall) {
        const LuaFunction* f = called_lua(ctx.env, n);
        return f != nullptr && f->async;
    }
    const PropSpec* wait = prop("wait");
    return latent || (wait != nullptr && flag_prop(n, "wait", wait->default_value->is_true()));
}

const Param* KindContext::variable(std::string_view name) const { return named(graph.variables, name, &Param::name); }
const GraphFunction* KindContext::function_named(std::string_view id) const { return named(graph.functions, id, &GraphFunction::id); }

// --- Reading a node ---------------------------------------------------------------------------------------

const std::string* text_prop(const GraphNode& n, std::string_view name) {
    const auto it = n.props.find(name);
    return it == n.props.end() ? nullptr : it->second.string();
}

std::string_view text_or(const GraphNode& n, std::string_view name, std::string_view fallback) {
    const std::string* s = text_prop(n, name);
    return s == nullptr ? fallback : std::string_view(*s);
}

bool flag_prop(const GraphNode& n, std::string_view name, bool fallback) {
    const auto it = n.props.find(name);
    return it == n.props.end() || it->second.boolean() == nullptr ? fallback : *it->second.boolean();
}

const LuaFunction* called_lua(const GraphEnvironment& env, const GraphNode& n) { return env.function(text_or(n, "module"), text_or(n, "function")); }

const SignalDef* signal_of(const Component* contract, const GraphNode& n) {
    const std::string* name = text_prop(n, "signal");
    return contract == nullptr || name == nullptr ? nullptr : named(contract->signals, *name, &SignalDef::name);
}

const SignalDef* handled_signal(const GraphEnvironment& env, const GraphNode& n) {
    const ElementInfo* e = env.element(text_or(n, "target"));
    return e == nullptr ? nullptr : signal_of(e->contract(), n);
}

std::vector<Port> function_ports(const std::vector<GraphPort>& ports, bool exec) {
    std::vector<Port> out;
    for (const GraphPort& p : ports) {
        const PortType type = from_word<PortType>(p.type).value_or(PortType::kAny);
        if ((type == PortType::kExec) == exec) out.push_back({p.name, type});
    }
    return out;
}

// --- Building kinds ---------------------------------------------------------------------------------------

PropSpec required(std::string_view name, PropKind kind, std::string_view doc) { return {name, kind, true, {}, {}, doc}; }
PropSpec optional(std::string_view name, PropKind kind, std::optional<Value> fallback, std::string_view doc) { return {name, kind, false, std::move(fallback), {}, doc}; }
PropSpec choice(std::string_view name, std::string_view fallback, std::vector<std::string_view> options, std::string_view doc) {
    return {name, PropKind::kEnum, false, Value(fallback), std::move(options), doc};
}
PropSpec target(std::string_view doc) { return required("target", PropKind::kElement, doc); }

Port exec(std::string_view name) { return {std::string(name), PortType::kExec}; }
Port data(std::string_view name, PortType type, std::string_view doc) { return {std::string(name), type, {}, false, std::string(doc)}; }
Port input(std::string_view name, PortType type, Value fallback, std::string_view doc) { return {std::string(name), type, std::move(fallback), false, std::string(doc)}; }
Port optional_input(std::string_view name, PortType type, std::string_view doc) { return {std::string(name), type, {}, true, std::string(doc)}; }
Ports statement_ports(std::vector<Port> inputs, std::vector<Port> outputs) { return with(std::move(inputs), std::move(outputs), true); }
Ports event_ports(std::vector<Port> outputs) { return with({}, std::move(outputs), false); }

}  // namespace mason::ui::author
