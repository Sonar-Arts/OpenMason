// Preferences: the editor's own pages, the keys, the plugins, and a page made from its schema for each a plugin brings.
#pragma once

#include "app/file_dialog.hpp"
#include "app/schema_editor.hpp"
#include "plugin/host.hpp"

namespace mason::editor {

class PreferencesWindow {
public:
    struct Editor {
        Preferences& preferences;
        Contributions& known;
        PluginHost& plugins;
        Keybinds& keys;
        FileDialog& dialog;
        std::function<void()> look_changed;     // theme or density
        std::function<void()> general_changed;  // everything else of the editor's own
    };
    explicit PreferencesWindow(Editor editor);

    void open(std::string page = {});
    void draw();

private:
    void general();
    void appearance();
    void keyboard();
    void plugins();
    void contributed(const PreferencePage& page);

    Editor e_;
    bool open_ = false;
    std::string page_ = "general", capturing_, search_, message_;
    bool saved_ = false;
    std::map<std::string, Value> drafts_;  // of the plugins' pages
    std::string folder_, picked_;
};

}  // namespace mason::editor
