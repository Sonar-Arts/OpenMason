#include "agent/script_desk.hpp"

#include "app/agent/desks.hpp"
#include "app/agent/script_window.hpp"
#include "app/editor.hpp"

namespace mason::editor {

namespace {

class Desk final : public agent::ScriptDesk {
public:
    Desk(Editor& editor, fs::path library, ScriptWindow& window) : editor_(editor), library_(std::move(library)), window_(window) {}

    std::shared_ptr<paint::TextureDocument> texture() override {
        if (editor_.textures().unsettled()) editor_.textures().settle();
        return editor_.textures().shared();
    }
    std::vector<std::shared_ptr<uidoc::UiDocument>> ui_documents() override { return editor_.ui_documents().open_documents().all(); }
    fs::path library() override { return library_; }
    bool show_window(const std::string& script) override {
        script.empty() ? window_.show() : window_.show(script);
        return true;
    }

private:
    Editor& editor_;
    fs::path library_;
    ScriptWindow& window_;
};

}  // namespace

std::unique_ptr<agent::ScriptDesk> script_desk(Editor& editor, const fs::path& config, ScriptWindow& window) { return std::make_unique<Desk>(editor, config / "scripts", window); }

}  // namespace mason::editor
