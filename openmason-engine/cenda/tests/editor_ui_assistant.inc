// The assistant's panel and its page of the preferences (OpenMason #9), worked through their windows. What the assistant does is in
// editor_agent_assistant_test.cpp, against a server; here there is none, and a chat the Java editor kept.

void assistant_panel(const AppPaths& paths, Window& window) {
    const AppPaths local{paths.config / "assistant" / ".openmason", paths.data / "assistant"};
    CHECK(write_file(local.config / "chats" / "20261229-101112.json", *read_file(fs::path(MASON_EDITOR_FIXTURES) / "agent" / "assistant_chat.json")));
    Session s(local, window);
    std::string error;
    ProjectSession fresh;
    CHECK(fresh.save_as(local.projects() / "Chat" / "Chat.omp", "Chat", &error) && s.editor.open_project(local.projects() / "Chat" / "Chat.omp"));
    s.frames(6);
    constexpr const char* kPanel = "Assistant###model.assistant";
    ImGui::SetWindowFocus(kPanel);
    s.frames(4);
    assistant::Assistant& a = s.editor.agents().assistant();
    const auto shows = [&] {
        const ImGuiWindow* const p = ImGui::FindWindowByName(kPanel);
        return p && p->Active && !p->Hidden;
    };
    CHECK(shows());
    for (int i = 0; i < 200 && a.last_probe().error == "not probed yet"; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5)), s.frames(1);
    CHECK(!a.last_probe().online && !a.last_probe().error.empty());
    s.press(kPanel, {"Retry"});

    // A chat from the list, with everything unfolded.
    s.press(kPanel, {"History"});
    popup_press(s, "20261229-101112.json");
    const auto messages = a.chat()->messages();
    CHECK(messages.size() >= 8);
    for (std::size_t i = 0; i < messages.size(); ++i) {
        if (!messages[i]->reasoning.empty()) s.press("##assistantMessages", {("Thinking##" + std::to_string(i)).c_str()});
        for (std::size_t k = 0; k < messages[i]->calls.size(); ++k) {
            s.press("##assistantMessages", {("[err] " + messages[i]->calls[k].name + "##call" + std::to_string(i) + "_" + std::to_string(k)).c_str()});
        }
    }
    s.frames(3);
    const ImGuiWindow* const list = Session::window("##assistantMessages");
    CHECK(list && list->ContentSize.y > 300);

    // Without a server nothing is sent, and what was written stays. Commands need one too, as in the Java editor.
    s.press(kPanel, {"##assistantInput0"});
    s.type("hello");
    s.key(ImGuiKey_Enter);
    CHECK(a.chat()->messages().size() == messages.size() && !a.busy());
    s.press(kPanel, {"New Chat"});
    CHECK(a.chat()->messages().empty());

    // The View menu takes it away and brings it back; so does "Reset to Default".
    bool& shown = s.editor.models().shows_assistant();
    shown = false;
    s.frames(3);
    CHECK(!shows());
    s.editor.models().show_all_panels();
    s.frames(4);
    CHECK(shown);

    // The page. Its values count once they are applied.
    s.key(ImGuiKey_Escape);
    s.run("editor.preferences");
    s.press("##Sidebar", {"Assistant##assistant"});
    CHECK(!fs::exists(local.config / "assistant.properties") || !read_file(local.config / "assistant.properties")->contains("requiresauth"));
    s.press("##Content", {"assistant", "##Auto-compact context"});
    s.press("##Content", {"assistant", "##Requires authorization"});
    popup_press(s, "Auto-approve", 0);
    s.press("Preferences", {"Apply"});
    const auto kept = [&] { return assistant::SettingsStore(local.config / "assistant.properties").read(); };
    CHECK(!kept().compacts && kept().replacing == assistant::Consent::ask);  // nobody said that it was understood
    s.press("##Content", {"assistant", "##Requires authorization"});
    popup_press(s, "Auto-approve", 0);
    s.press("##Content", {"assistant", "I understand - allow auto-approve##assistantAuthConfirm"});
    if (ImGuiWindow* const w = Session::window("##Content")) ImGui::SetScrollY(w, w->ScrollMax.y);  // what is out of sight cannot be pressed
    s.frames(2);
    s.press("##Content", {"assistant", "##Ask policy"});
    popup_press(s, "Never ask (sandbox still applies)", 3);
    s.press("Preferences", {"Apply"});
    CHECK(kept().replacing == assistant::Consent::automatic && kept().writes == agent::WritePolicy::never_ask);
    CHECK(s.editor.agents().files().policy() == agent::WritePolicy::never_ask);
    s.press("##Content", {"assistant", "Reset to Defaults"});
    s.press("Preferences", {"Cancel"});
    CHECK(!kept().compacts);
    CHECK(glGetError() == GL_NO_ERROR);
}
