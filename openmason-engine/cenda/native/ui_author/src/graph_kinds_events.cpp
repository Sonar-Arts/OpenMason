// Where chains start, and what they ask of the host, of the scripts around them and of the screen a component is in.
#include "graph_kinds.hpp"
#include "graph_lua.hpp"
#include "lua_signatures.hpp"

#include <algorithm>

namespace mason::ui::author {

namespace {

using enum PortType;

std::vector<Problem> one(std::string_view code, std::string message) {
    std::vector<Problem> out;
    out.push_back({code, std::move(message)});
    return out;
}

std::vector<Port> signal_arguments(const SignalDef* s) {
    std::vector<Port> out;
    if (s != nullptr) for (const Param& p : s->args) out.push_back({p.name, port_type(p.type), p.default_value, true});
    return out;
}

// The [{name, type}] of a custom event; malformed ones are left out.
std::vector<Port> event_arguments(const GraphNode& n) {
    std::vector<Port> out;
    const auto it = n.props.find("params");
    const Array* items = it == n.props.end() ? nullptr : it->second.array();
    if (items == nullptr) return out;
    for (const Value& item : *items) {
        const Value *name = item.field("name"), *type = item.field("type");
        if (name == nullptr || name->string() == nullptr || !is_lua_identifier(*name->string())) continue;
        const auto t = type == nullptr || type->string() == nullptr ? std::nullopt : from_word<PortType>(*type->string());
        out.push_back(optional_input(*name->string(), !t || *t == kExec ? kAny : *t));
    }
    return out;
}

// Calls fn(name) for each of a host action's "args".
template <typename Fn>
void each_argument(const GraphNode& n, Fn&& fn) {
    const auto it = n.props.find("args");
    if (it == n.props.end() || it->second.array() == nullptr) return;
    for (const Value& v : *it->second.array()) if (v.string() != nullptr) fn(*v.string());
}

std::vector<Port> action_arguments(const GraphNode& n) {
    std::vector<Port> out;
    each_argument(n, [&](const std::string& name) { if (is_lua_identifier(name)) out.push_back(optional_input(name, kAny, "argument " + name)); });
    return out;
}

bool is_action_id(std::string_view s) {
    const auto part = [](std::string_view p) {
        return !p.empty() && std::ranges::all_of(p, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-'; });
    };
    const std::size_t colon = s.find(':');
    if (colon == std::string_view::npos || colon > 64 || !part(s.substr(0, colon))) return false;
    s.remove_prefix(colon + 1);
    for (std::size_t slash; (slash = s.find('/')) != std::string_view::npos; s.remove_prefix(slash + 1)) if (!part(s.substr(0, slash))) return false;
    return part(s);
}

std::vector<Problem> check_action(const KindContext&, const GraphNode& n) {
    std::vector<Problem> out;
    const std::string* action = text_prop(n, "action");
    if (action != nullptr && !is_action_id(*action)) out.push_back({"INVALID_PROP", "action id '" + *action + "' is not ns:id (e.g. game:screen.pause.resume)"});
    each_argument(n, [&](const std::string& name) {
        if (!is_lua_identifier(name) || name == kExecIn) out.push_back({"INVALID_PROP", "argument name '" + name + "' is not an identifier"});
    });
    return out;
}

std::string no_signal(const GraphNode& n, const Component& contract) {
    std::vector<std::string_view> names;
    for (const SignalDef& s : contract.signals) names.push_back(s.name);
    return " declares no signal '" + std::string(text_or(n, "signal", "null")) + "' (signals: " + bracketed(names) + ")";
}

std::vector<Problem> check_handled_signal(const KindContext& ctx, const GraphNode& n) {
    const ElementInfo* e = ctx.env.element(text_or(n, "target"));
    if (e == nullptr) return {};  // reported as MISSING_ELEMENT
    if (e->type != "Instance") return one("UNKNOWN_SIGNAL", "target " + e->path + " is a " + e->type + ", not a component instance");
    if (e->contract() == nullptr) return one("UNKNOWN_SIGNAL", "the component of " + e->path + " cannot be resolved");
    if (signal_of(e->contract(), n) == nullptr) return one("UNKNOWN_SIGNAL", "the component of " + e->path + no_signal(n, *e->contract()));
    return {};
}

std::vector<Problem> check_emitted_signal(const KindContext& ctx, const GraphNode& n) {
    const Component* own = ctx.env.own_contract();
    if (own == nullptr) return one("UNKNOWN_SIGNAL", "only a component's graph can emit signals");
    if (signal_of(own, n) == nullptr) return one("UNKNOWN_SIGNAL", "this component" + no_signal(n, *own));
    return {};
}

void write_invoke(Emit& e) {
    const std::string result = e.local("result"), error = e.local("err");
    e.line("local " + result + ", " + error + " = ui.await(ui.action(" + e.fill("'action', {}") + "))");
    e.set("result", result);
    e.set("ok", error + " == nil");
    e.set("error", error);
}

}  // namespace

std::vector<NodeKind> event_kinds() {
    return {
        {.id = "ui:event.open", .title = "On Open", .category = "Events", .doc = "Runs once after the screen opens and its handlers are attached. May wait.",
         .ports = event_ports(), .trigger = Trigger::kOpen},
        {.id = "ui:event.close", .title = "On Close", .category = "Events", .doc = "Runs before the screen closes. Synchronous: nothing after it may wait.",
         .ports = event_ports(), .trigger = Trigger::kClose},
        {.id = "ui:event.update", .title = "On Update", .category = "Events", .doc = "Runs every frame with the frame time. Synchronous: nothing after it may wait.",
         .ports = event_ports({data("dt", kNumber, "seconds since the last frame")}), .trigger = Trigger::kUpdate, .arguments = "dt"},
        {.id = "ui:event.click", .title = "On Click", .category = "Events", .doc = "Runs when the target element is clicked (pointer or submit).",
         .props = {target("the clicked element")}, .ports = event_ports({data("x", kNumber, "pointer x, logical px"), data("y", kNumber, "pointer y, logical px")}),
         .lua = "@target:on(\"click\"", .trigger = Trigger::kHandler, .arguments = "ev"},
        {.id = "ui:event.element", .title = "On UI Event", .category = "Events", .doc = "Runs on any UI event of the target element (pointer-enter, change, commit, key-down, ...).",
         .props = {target(), {"event", PropKind::kEventName, true, "click", {}, "UI event name"}},
         .ports = event_ports({data("value", kAny, "change/commit value"), data("text", kString, "text input"), data("key", kInt, "key code"), data("x", kNumber, "pointer x"),
                               data("y", kNumber, "pointer y")}),
         .lua = "@target:on('event'", .trigger = Trigger::kHandler, .arguments = "ev"},
        {.id = kOnSignal, .title = "On Signal", .category = "Events", .doc = "Runs when a component instance raises one of its declared signals (ui.emit in its Lua or graph).",
         .props = {target("a component instance"), required("signal", PropKind::kSignal, "a signal its component declares")},
         .resolve = [](const KindContext& ctx, const GraphNode& n) { return event_ports(signal_arguments(handled_signal(ctx.env, n))); },
         .lua = "@target:on('signal'", .check = check_handled_signal, .trigger = Trigger::kHandler, .arguments = "args"},
        {.id = kOnCustom, .title = "On Custom Event", .category = "Events", .doc = "Runs when this screen (its Lua code-behind or a graph) raises the named event: ui.raise(name, args).",
         .props = {required("name", PropKind::kIdent, "event name"), optional("params", PropKind::kParams, {}, "typed arguments")},
         .resolve = [](const KindContext&, const GraphNode& n) { return event_ports(event_arguments(n)); },
         .lua = "ui.on('name'", .trigger = Trigger::kHandler, .arguments = "args"},
        {.id = "ui:event.watch", .title = "On Data Change", .category = "Events", .doc = "Runs at the next frame whenever host data at the path changes (coalesced).",
         .props = {required("path", PropKind::kDataPath, "absolute host data path")},
         .ports = event_ports({data("value", kAny, "the new value"), data("state", kString, "ready, loading, missing or failed")}),
         .lua = "ui.watch('path'", .trigger = Trigger::kHandler, .arguments = "value, state"},
    };
}

std::vector<NodeKind> host_kinds() {
    const PropSpec action = required("action", PropKind::kAction, "action id (ns:id)"), args = optional("args", PropKind::kNames, {}, "argument names");
    return {
        {.id = "ui:action.invoke", .title = "Invoke Action", .category = "Actions", .doc = "Invokes a declared host action and waits for it: 'ok' with its result, or the error.",
         .props = {action, args},
         .resolve = [](const KindContext&, const GraphNode& n) {
             return statement_ports(action_arguments(n), {data("result", kAny, "the action's result"), data("ok", kBool, "true when it succeeded"), data("error", kString, "why it failed, else nil")});
         },
         .write = write_invoke, .check = check_action, .latent = true},
        {.id = "ui:action.request", .title = "Request Action", .category = "Actions", .doc = "Invokes a declared host action without waiting for it.", .props = {action, args},
         .resolve = [](const KindContext&, const GraphNode& n) { return statement_ports(action_arguments(n)); }, .lua = "ui.request('action', {})", .check = check_action},
        {.id = "ui:navigate", .title = "Navigate", .category = "Navigation", .doc = "Asks the host to navigate to a screen.",
         .ports = statement_ports({input("target", kString, "", "screen id")}), .lua = "ui.navigate($target)"},
        {.id = "ui:screen.close", .title = "Close Screen", .category = "Navigation", .doc = "Asks the host to close this screen.", .ports = statement_ports(), .lua = "ui.close()"},
        {.id = "ui:sound.play", .title = "Play Sound", .category = "Host", .ports = statement_ports({input("sound", kString, "", "sound id"), input("volume", kNumber, 1)}),
         .lua = "ui.sound($sound, { volume = $volume })"},
        {.id = "ui:log", .title = "Log", .category = "Host", .doc = "Writes to the script console.", .ports = statement_ports({optional_input("message", kAny)}), .lua = "ui.log($message)"},
        {.id = kEmitSignal, .title = "Emit Signal", .category = "Events", .doc = "Raises one of this component's declared signals (component graphs only).",
         .props = {required("signal", PropKind::kSignal, "a signal this component declares")},
         .resolve = [](const KindContext& ctx, const GraphNode& n) { return statement_ports(signal_arguments(signal_of(ctx.env.own_contract(), n))); },
         .lua = "ui.emit('signal', {})", .check = check_emitted_signal},
        {.id = "ui:event.raise", .title = "Raise Custom Event", .category = "Events", .doc = "Raises a custom event of this screen; Lua (ui.on) and graph handlers run after the current one.",
         .props = {required("name", PropKind::kIdent, "event name"), optional("params", PropKind::kParams, {}, "typed arguments")},
         .resolve = [](const KindContext&, const GraphNode& n) { return statement_ports(event_arguments(n)); }, .lua = "ui.raise('name', {})"},
    };
}

}  // namespace mason::ui::author
