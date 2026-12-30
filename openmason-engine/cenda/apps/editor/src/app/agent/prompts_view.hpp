// The questions agents may put to whoever sits here: "Agent Request" (may it do this?) and the Save Sheet (where does this file go?).
#pragma once

#include "agent/prompts.hpp"
#include "agent/write_sandbox.hpp"
#include "app/file_dialog.hpp"

namespace mason::editor {

class PromptsView {
public:
    struct Around {
        std::function<bool()> unsaved;               // the model in front
        std::function<void()> save;                  // begins to save it; may ask where
        std::function<bool()> saving;                // it still does
        std::function<const agent::WriteKind*(std::string_view id)> kind;
    };
    PromptsView(agent::ApprovalGate& approvals, agent::SaveSheetGate& sheet, const agent::WriteSandbox& sandbox, Around around)
        : approvals_(approvals), gate_(sheet), sandbox_(sandbox), around_(std::move(around)) {}

    void draw();  // once a frame, from the outermost window

private:
    void draw_approval();
    void draw_sheet();
    void begin(const agent::SaveSheetQuestion& q);
    void choose_root(agent::WriteRoot root, const agent::SaveSheetQuestion& q);
    fs::path folder() const;           // empty: no root
    std::string file_name() const;     // with the ending; "" without a name
    void look();                       // what lies there, when the folder is another one
    void accept(const fs::path& file, const char* outside);

    agent::ApprovalGate& approvals_;
    agent::SaveSheetGate& gate_;
    const agent::WriteSandbox& sandbox_;
    Around around_;

    bool saves_first_ = false;  // the approval waits for that

    std::shared_ptr<const void> shown_;  // the question these belong to
    const agent::WriteKind* kind_ = nullptr;
    std::optional<agent::WriteRoot> root_;
    std::string folder_, name_, new_folder_, error_;
    fs::path looked_;
    std::vector<std::string> files_, folders_;
    FileDialog elsewhere_;
};

}  // namespace mason::editor
