// What a plugin's asset forms draw with (docs/plugins.md, "Asset forms"): `ui` and `g` on Dear ImGui.
#pragma once

#include "app/asset/object_picker.hpp"
#include "app/asset/strip.hpp"
#include "asset/asset_document.hpp"

namespace mason::editor::assetui {

class ImGuiForm final : public asset::FormUi {
public:
    // file_type: of the asset, for lists of numbers.
    ImGuiForm(std::string file_type, ObjectPicker& picker, IdPopups& ids, ObjectIcons& icons);
    ~ImGuiForm() override;
    Value call(std::string_view what, const std::vector<Value>& arguments) override;
    void end();  // after a section: a strip that a script left open is closed

private:
    struct Painting;
    Value nested(std::string_view what, const std::function<Value()>& run);
    Value begin_strip(const std::vector<Value>& arguments);
    Value paint(std::string_view what, const std::vector<Value>& arguments);  // `g`
    std::string file_type_;
    ObjectPicker& picker_;
    IdPopups& ids_;
    ObjectIcons& icons_;
    std::vector<std::string> open_;  // what the script began and did not end yet: "combo", "group"
    std::unique_ptr<Painting> painting_;  // the strip between its beginning and its end
};

// Draws a section that has a form, whatever the script does: ImGui is as before afterwards. Where a script fails, its line stands instead. True when the
// document was edited. exporting: `s` is an export's form and changed in place, document null.
bool draw_section(asset::Forms& forms, const AssetContainer& c, const AssetSection& section, asset::AssetDocument* document, asset::AssetState& s, ImGuiForm& ui, bool exporting);

}  // namespace mason::editor::assetui
