// "SBO Editor": an asset container that is open, one tab for each part of it. The Java editor's SBOEditorWindow and SBEEditorWindow; which of the two a
// tab is like follows from what the plugin describes. The tabs are in files of their own: *_tab.cpp.
#pragma once

#include "app/asset/chrome.hpp"
#include "app/asset/services.hpp"
#include "app/asset/tab_widgets.hpp"

namespace mason::editor::assetui {

class EditorWindow {
public:
    EditorWindow(const AssetContainer& c, Services& services);

    const AssetContainer& container() const { return container_; }
    const std::shared_ptr<asset::AssetDocument>& document() const { return document_; }

    void ask_for_file();
    // Shows it once nothing unsaved is in the way. False with the reason when that went wrong at once.
    bool open(const fs::path& file, std::string* error);
    bool replace(const fs::path& file, std::string* error) { return load(file, error); }  // what is open is lost
    void show();
    void close();
    void draw();
    bool in_front() const { return static_cast<bool>(in_front_); }
    void show_tab(std::string_view title);
    void game_changed() { catalog_.reset(); }  // or the project

    // Before its document is written: whether that has to wait, for whoever has to mend something or to answer.
    SaveFlow::Held hold(std::function<void()> go_on);
    void saved();

private:
    using Change = std::function<void(asset::AssetState&)>;
    bool load(const fs::path& file, std::string* error);
    // One step to undo; steps with the same key in a row are one for as long as a widget is held.
    void edit(const std::string& label, const std::string& key, const Change& change) { document_->edit(label, key, change); }
    // For what was picked in a dialog: the same, if that document is still the open one.
    std::function<void(const std::string& label, const Change& change)> later();
    const asset::AssetState& state() const { return document_->state(); }

    void draw_tab(const AssetTab& tab);
    void draw_section_tab(const AssetSection& section);

    // metadata_tab.cpp
    void draw_metadata();
    void draw_field(const std::string& name, const std::string& hint, std::string asset::AssetState::* field);
    void draw_types();
    void draw_base_model();
    // states_tab.cpp
    void draw_states();
    bool draw_state_head(std::size_t row, const asset::State& s);  // true: remove it
    void draw_state_clip(std::size_t row, const asset::State& s);
    void draw_state_files(std::size_t row, const asset::State& s);
    void draw_clip_links(std::size_t row, const asset::State& s);
    void pick_content(std::size_t row);
    void pick_state_clip(std::size_t row);
    void set_clip(std::size_t row, asset::Part clip);
    void open_clip(const asset::State& s);
    // variants_tab.cpp
    void draw_variants();
    // sounds_tab.cpp
    void draw_sounds();
    void draw_new_sounds();
    bool draw_sound_head(std::size_t row, const asset::Sound& s);
    void draw_sound(std::size_t row, const asset::Sound& s);
    void pick_sample(std::size_t row);
    // fx_tab.cpp
    const fx::FxCatalog& catalog();  // of the project; the document gets to know it too
    void draw_fx();
    bool draw_binding(std::size_t row, const asset::FxBinding& b);
    void draw_params(std::size_t row, const asset::FxBinding& b);
    void draw_new_param(std::size_t row, const asset::FxBinding& b);
    void edit_binding(std::size_t row, const char* label, const char* key, const std::function<void(asset::FxBinding&)>& change);
    // character_tab.cpp
    void draw_character();

    const AssetContainer& container_;
    Services& services_;
    ObjectPicker picker_;
    IdPopups ids_;
    ImGuiForm form_;
    std::shared_ptr<asset::AssetDocument> document_;
    std::vector<AssetTab> tabs_;
    std::size_t selected_ = 0;
    std::string message_;  // why it was not saved
    std::function<void()> ask_conflict_;  // a question for the next frame: a popup belongs to the window that is being drawn
    bool visible_ = false, held_ = false;
    InFront in_front_;
    int raise_ = 0;  // for so many frames it takes the focus: windows that appear beside it would else have it
    fs::path last_folder_;

    std::shared_ptr<const fx::FxCatalog> catalog_;  // read when it is first needed
    std::map<std::size_t, std::string> sound_notes_;  // why a row did not play
    struct {
        asset::Blob omchar, omo;
        asset::CharacterReport report;
    } character_;
};

}  // namespace mason::editor::assetui
