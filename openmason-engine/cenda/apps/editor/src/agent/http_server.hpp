// The router over HTTP, as MCP's "streamable HTTP" transport has it: http://127.0.0.1:<port>/mcp, for this computer alone.
//
// POST takes one message and gives its answer. "initialize" gives a session in Mcp-Session-Id; without one everybody shares a session, and
// ids nobody knows are taken, so a client outlives a restart of the editor. ?tools=<groups> says what the session lists from the start.
// GET with "Accept: text/event-stream" is the way back: it only says when the session's list of tools changed. DELETE ends the session.
#pragma once

#include "agent/router.hpp"

#include <memory>
#include <string>

namespace mason::editor::agent {

inline constexpr int kMcpPort = 7878;

class HttpServer {
public:
    explicit HttpServer(Router& router);
    ~HttpServer();  // stop()

    // port 0: any that is free. False with the reason, when the port is taken say.
    bool start(int port, std::string* error);
    // Ends the streams and waits for calls that run: whatever those wait for has to be closed before.
    void stop();
    int port() const { return port_; }  // 0 while it does not run

private:
    struct State;
    std::unique_ptr<State> state_;
    int port_ = 0;
};

}  // namespace mason::editor::agent
