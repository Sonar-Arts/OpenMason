// Lists of the game's objects: "Pick Ingredient" (SBOObjectPickerPopup), "Taken Numeric IDs" (TakenIdsPopup), the ids of a file type (SBEObjectIndexPopup),
// the question about a number that is taken (NumericIdConflictPopup); and their pictures as textures. As in the Java plugin.
#pragma once

#include "asset/objects.hpp"

#include <imgui.h>

#include <functional>

namespace mason::editor::assetui {

class ObjectIcons {
public:
    explicit ObjectIcons(asset::ObjectIndex& objects) : objects_(objects) {}
    ~ObjectIcons();
    ObjectIcons(const ObjectIcons&) = delete;
    ObjectIcons& operator=(const ObjectIcons&) = delete;
    ImTextureID of(std::string_view ref);  // 0: there is none. Hard pixels: draw it with Painter::image, sharp_image or sharp_button.

private:
    void forget();
    asset::ObjectIndex& objects_;
    std::map<const void*, unsigned> textures_;  // by the picture
    std::vector<std::pair<int, unsigned>> retired_;  // with the frame that may still draw them
    std::uint64_t revision_ = 0;
};
void sharp_image(ImTextureID picture, float size);  // at the standard font size
bool sharp_button(const char* id, ImTextureID picture, float size);

class ObjectPicker {
public:
    ObjectPicker(asset::ObjectIndex& objects, asset::Recents& recents, ObjectIcons& icons) : objects_(objects), recents_(recents), icons_(icons) {}
    // key: whoever asked; picked() gives it the answer once, "" for an empty slot. The window that is drawn asks.
    void open(std::string key, std::string title = "Pick Object");
    std::optional<std::string> picked(const std::string& key);
    void forget();  // whoever asked is gone: nobody gets an answer, and the list closes
    // Once a frame in each window whose content may ask, at its top level. The popup is called kPopup, whatever its title.
    void draw();
    static constexpr const char* kPopup = "###object_picker";

private:
    struct Row {
        std::string value, name, type;
    };
    std::vector<Row> rows() const;
    void search_row();
    void recent_row();
    void table(const std::vector<Row>& rows);
    void buttons(const std::vector<Row>& rows);
    void choose(const std::string& value);

    asset::ObjectIndex& objects_;
    asset::Recents& recents_;
    ObjectIcons& icons_;
    std::string key_, title_, filter_;
    std::size_t type_ = 0;  // of the buttons: all, the sets of numbers, the kinds of groups. Stays as it was
    ImGuiID ask_ = 0;       // the window that wants it opened
    bool shut_ = false;
    bool focus_ = false;
    std::optional<std::pair<std::string, std::string>> answer_;
};

class IdPopups {
public:
    explicit IdPopups(asset::ObjectIndex& objects) : objects_(objects) {}
    void show_taken(std::string_view file_type, std::string_view type);
    void show_ids(const AssetContainer& c);
    // "Numeric ID Conflict": runs `then` when somebody says so.
    void ask(asset::ObjectIndex::Taken holder, std::function<void()> then);
    void forget();  // what the question was about is gone
    void draw();  // as ObjectPicker::draw
    static constexpr const char *kTaken = "Taken Numeric IDs", *kIds = "###registered_ids", *kConflict = "Numeric ID Conflict";

private:
    void draw_taken();
    void draw_ids();
    void draw_conflict();

    asset::ObjectIndex& objects_;
    std::string title_;
    std::vector<asset::ObjectIndex::Taken> taken_;
    int next_ = -1;
    std::string ids_name_, ids_title_;  // "SBE", "entities"
    std::vector<std::array<std::string, 3>> ids_;
    std::optional<asset::ObjectIndex::Taken> holder_;
    std::function<void()> then_;
    ImGuiID open_taken_ = 0, open_ids_ = 0, open_conflict_ = 0;  // the windows that want them opened
    bool understood_ = false;
};

}  // namespace mason::editor::assetui
