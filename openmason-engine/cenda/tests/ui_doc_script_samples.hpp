// Documents and a host that several tests of scripts use (Java: ScriptBehaviourTest.Host, obj, button, root, declared, counterComponent; ScriptSafetyTest.twoButtons).
#pragma once

#include "ui_doc_rig.hpp"

namespace doc_rig {

// Data "session" {online} and an action "test:net.ping" {n} -> {pong} that waits until the test completes it.
struct PingHost {
    Host host;
    Host::Root& session = host.cell("session", type_object("online", "bool"), obj("online", false), {.contract = "test:session"});
    std::vector<double> held;  // tokens of the pings, in order
    Array calls;               // their arguments

    PingHost() {
        host.action("test:net.ping", type_object("n", "int"), [this](const Call& c) -> std::optional<Value> {
            calls.push_back(c.args);
            held.push_back(c.token);
            return std::nullopt;
        }, {.contract = "test:net", .result = type_object("pong", "int")});
    }
    void complete(std::size_t i, int pong) { host.complete(held.at(i), obj("pong", pong)); }
};

inline N button(const std::string& id) { return node(id, "Button").name(id).style("width", 100).style("height", 30); }
template <typename... Nodes>
N root(const Nodes&... kids) { return box("root").style("width", 400).style("height", 300).kids(kids...); }
inline Doc declared(const Doc& doc) { return declare(doc, {}, list("test:session@1", "test:net@1")); }

// Two buttons "bad" and "quit", labels "out" (with "start") and "closed".
inline Doc two_buttons(const std::string& script) {
    return screen("t:ui/safety", root(button("bad"), button("quit"), label("out", "start").name("out"), label("closed", "").name("closed"))).with_code(script);
}

// "t:ui/counter": a button "plus", a label "value"; it raises "changed" {value} and logs its opening and closing.
inline Doc counter_component() {
    return component("t:ui/counter", box("frame").style("flex-direction", "row").kids(button("plus"), label("value", "0").name("value")),
                     contract({}, {}, {signal("changed", {param("value", "int")})})).with_code(R"(
        local M = {}
        count = count or 0 -- an env global: per instance, kept across hot reload
        function M.on_open(ui)
          ui.log("open " .. ui.key)
          ui.root:q("#plus"):on("click", function()
            count = count + 1
            ui.get("value"):setText(tostring(count))
            ui.emit("changed", { value = count })
          end)
        end
        function M.on_close(ui) ui.log("close " .. ui.key) end
        return M
    )", "counter");
}

}  // namespace doc_rig
