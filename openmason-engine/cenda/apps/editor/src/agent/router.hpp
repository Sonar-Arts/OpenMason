// The Model Context Protocol, one JSON-RPC message at a time: what a client asks, answered from the tool box. Which tools a session lists is
// the engine's catalogue (cenda/tool_catalog.h). Any thread may call it.
#pragma once

#include "agent/tool.hpp"

#include <memory>

struct ct_catalog;

namespace mason::editor::agent {

class Router {
public:
    // The box must stay as it is from now on. preset: groups or profiles a session lists from the start, separated by commas ("all").
    explicit Router(const ToolBox& box, std::string preset = {});
    ~Router();
    Router(const Router&) = delete;
    Router& operator=(const Router&) = delete;

    struct Outcome {
        std::string response;       // JSON; "" for a notification, which has none
        bool list_changed = false;  // the client is to be told that its list of tools is another one
        std::string session;        // that "initialize" opened
    };
    // session: as the transport has it, "" for the one everybody shares.
    Outcome handle(std::string_view message, const std::string& session, const std::string& preset = {});
    void close_session(const std::string& session);

private:
    Value initialize(const Value& params) const;
    Value call(const Value& params, const std::string& session, bool& list_changed);

    const ToolBox& box_;
    std::string preset_;
    std::unique_ptr<ct_catalog, void (*)(ct_catalog*)> catalog_;
};

// What became of a tool there was once: "merged into part_transform"; "" for a name that never was one.
std::string_view retired_tool(std::string_view name);

}  // namespace mason::editor::agent
