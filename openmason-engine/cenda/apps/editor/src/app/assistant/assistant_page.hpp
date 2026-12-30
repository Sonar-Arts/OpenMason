// "Assistant" in the preferences: the server, what may run without a question, when agents ask before they write. The Java editor's page.
#pragma once

#include "app/preferences_window.hpp"
#include "assistant/settings.hpp"

#include <future>

namespace mason::editor {

class AssistantPage final : public PreferencesWindow::OwnPage {
public:
    // home: where libalex is looked for. Settings count for the next message, once they are applied.
    AssistantPage(assistant::SettingsStore& store, fs::path home) : store_(store), home_(std::move(home)) {}

    std::string id() const override { return "assistant"; }
    std::string title() const override { return "Assistant"; }
    int order() const override { return 500; }
    void read() override;
    void apply() override;
    void draw() override;

private:
    void draw_server();
    void draw_approvals();
    void set(const assistant::Settings& s);

    assistant::SettingsStore& store_;
    fs::path home_;
    assistant::Settings s_;
    int context_ = 0;
    bool sure_ = false;  // that nobody is asked before what is open is replaced
    bool has_libalex_ = false;
    std::future<std::string> test_;
    std::string tested_;  // what came of it
};

}  // namespace mason::editor
