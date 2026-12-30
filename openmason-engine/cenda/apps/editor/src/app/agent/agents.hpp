// What agents have of the editor: the MCP server, the assistant, the tools behind both, and the questions they may put to whoever sits here.
#pragma once

#include "agent/http_server.hpp"
#include "agent/services.hpp"
#include "assistant/assistant.hpp"

#include <memory>

namespace mason::editor {

class Editor;

class Agents {
public:
    // Everything of the editor has to be there, its plugins too.
    explicit Agents(Editor& editor);
    ~Agents();
    Agents(const Agents&) = delete;
    Agents& operator=(const Agents&) = delete;

    // False when the port is taken: by the Java editor, or another one of these.
    bool serve(int port, const std::string& preset);
    int port() const;  // 0: nobody can call
    void begin_frame();  // what tools do in the editor happens here
    void draw();         // the questions; from the outermost window

    void show_scripting();

    const agent::ToolBox& tools() const;
    agent::MainThread& main_thread();
    agent::ApprovalGate& approvals();
    agent::SaveSheetGate& save_sheet();
    agent::FileWriter& files();
    assistant::Assistant& assistant();

private:
    struct Parts;
    std::unique_ptr<Parts> parts_;
};

}  // namespace mason::editor
