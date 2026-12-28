// Logic to use again: the functions of a graph, and annotated Lua functions. Both compile to plain Lua calls.
#include "graph_kinds.hpp"
#include "graph_lua.hpp"

#include <algorithm>

namespace mason::ui::author {

namespace {

// The ports of a node that stands for a side of a function: its data ports, and exec ones when it is a statement.
Ports side(const GraphFunction* f, const std::vector<GraphPort>* inputs, const std::vector<GraphPort>* outputs) {
    Ports out;
    if (f == nullptr) return out;
    if (inputs != nullptr) {
        out.inputs = function_ports(*inputs, false);
        if (is_statement(*f)) out.inputs.insert(out.inputs.begin(), exec(kExecIn));
    }
    if (outputs != nullptr) out.outputs = function_ports(*outputs, false);
    return out;
}

Ports entry_ports(const KindContext& ctx, const GraphNode&) {
    Ports out = side(ctx.function, nullptr, ctx.function == nullptr ? nullptr : &ctx.function->inputs);
    if (ctx.function != nullptr && is_statement(*ctx.function)) out.outputs.insert(out.outputs.begin(), exec(kThen));
    return out;
}

Ports return_ports(const KindContext& ctx, const GraphNode&) { return side(ctx.function, ctx.function == nullptr ? nullptr : &ctx.function->outputs, nullptr); }

Ports call_ports(const KindContext& ctx, const GraphNode& n) {
    const GraphFunction* f = ctx.function_named(text_or(n, "function"));
    if (f == nullptr) return {};
    Ports out = side(f, &f->inputs, &f->outputs);
    const std::vector<Port> exits = function_ports(f->outputs, true);
    out.outputs.insert(out.outputs.begin(), exits.begin(), exits.end());
    return out;
}

std::vector<Problem> check_return(const KindContext& ctx, const GraphNode& n) {
    std::vector<Problem> out;
    if (ctx.function == nullptr) return out;
    const std::string* exit = text_prop(n, "output");
    const std::vector<Port> exits = function_ports(ctx.function->outputs, true);
    const std::string function = "function " + ctx.function->id;
    if (exit != nullptr && std::ranges::find(exits, *exit, &Port::name) == exits.end()) {
        out.push_back({"INVALID_PROP", function + " has no exec output '" + *exit + "'"});
    } else if (exit == nullptr && exits.size() > 1) {
        out.push_back({"INVALID_PROP", function + " has several exec outputs: set 'output' to the one this return fires"});
    }
    return out;
}

// "local a, b = call", the call alone when it returns nothing; the outputs get what it returned. `first`: a value of
// the call that is no output.
void write_results(Emit& e, const std::string& call, const std::string& first = {}) {
    std::vector<std::pair<std::string_view, std::string>> values;
    for (const Port& p : e.ports().outputs) if (!p.is_exec()) values.emplace_back(p.name, e.is_statement() ? e.local(p.name) : e.out(p.name));
    std::string names = first;
    for (const auto& [port, name] : values) names.append(names.empty() ? "" : ", ").append(name);
    e.line(names.empty() ? call : "local " + names + " = " + call);
    if (e.is_statement()) for (const auto& [port, name] : values) e.set(port, name);
}

void write_call(Emit& e) {
    const std::string call = lua_index("F", e.prop("function")) + "(" + e.arguments() + ")";
    std::vector<std::string_view> exits;
    for (const Port& p : e.ports().outputs) if (p.is_exec()) exits.push_back(p.name);
    if (exits.size() < 2) {
        write_results(e, call);
        if (!exits.empty()) e.follow(exits.front());
        return;
    }
    const std::string exit = e.local("exit");  // which one the function left by
    write_results(e, call, exit);
    bool first = true;
    for (std::size_t i = 0; i < exits.size(); i++) {
        if (!e.leads_on(exits[i])) continue;
        const std::string test = exit + " == " + std::to_string(i + 1) + " then";
        if (first) e.open("if " + test);
        else e.between("elseif " + test);
        first = false;
        e.follow(exits[i]);
    }
    if (!first) e.close("end");
}

Ports lua_ports(const KindContext& ctx, const GraphNode& n) {
    const LuaFunction* f = called_lua(ctx.env, n);
    if (f == nullptr) return {};
    return flag_prop(n, "pure", false) ? Ports{f->params, f->returns} : statement_ports(f->params, f->returns);
}

std::vector<Problem> check_lua(const KindContext& ctx, const GraphNode& n) {
    std::vector<Problem> out;
    const std::string* name = text_prop(n, "function");
    if (name == nullptr) return out;
    const LuaFunction* f = called_lua(ctx.env, n);
    if (f == nullptr) {
        const std::string module(text_or(n, "module"));
        out.push_back({"UNKNOWN_LUA_FUNCTION", "no annotated Lua function '" + *name + "' in " + (module.empty() ? "the code-behind" : "module " + module)
                       + " (a callable function is exported and has a ---@ signature)"});
    } else if (f->async && flag_prop(n, "pure", false)) {
        out.push_back({"LATENT_IN_SYNC", *name + " is ---@async: it may wait, so it cannot be pure"});
    }
    return out;
}

void write_lua_call(Emit& e) {
    const LuaFunction& f = *called_lua(e.context().env, e.node());
    write_results(e, (f.global ? "" : f.module.empty() ? "script." : "require(" + lua_quote(f.module) + ").") + f.name + "(" + e.arguments() + ")");
}

}  // namespace

std::vector<NodeKind> call_kinds() {
    return {
        {.id = kEntryNode, .title = "Function Entry", .category = "Functions", .doc = "Where a function body starts; its outputs are the function's inputs.", .resolve = entry_ports},
        {.id = kReturnNode, .title = "Return", .category = "Functions", .doc = "Ends the function with its outputs; 'output' picks the exec output that fires at the call.",
         .props = {optional("output", PropKind::kText, {}, "exec output to fire (multi-exit functions)")}, .resolve = return_ports, .check = check_return},
        {.id = kCallNode, .title = "Call Function", .category = "Functions", .doc = "Calls a function of this graph.",
         .props = {required("function", PropKind::kFunction, "function id")}, .resolve = call_ports, .write = write_call, .owns_flow = true},
        {.id = kLuaCall, .title = "Call Lua", .category = "Functions", .doc = "Calls an annotated Lua function of the code-behind or a declared module.",
         .props = {optional("module", PropKind::kModule, "", "empty = the code-behind"), required("function", PropKind::kLuaFunction, "function name"),
                   optional("pure", PropKind::kBool, false, "no exec pins: evaluated where read")},
         .resolve = lua_ports, .write = write_lua_call, .check = check_lua},
    };
}

}  // namespace mason::ui::author
