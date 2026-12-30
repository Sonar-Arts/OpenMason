// "Export SBO": what a new asset container of a model or a texture needs, and where it goes; it then opens in its editor. The Java editor's SBOExportWindow,
// SBEExportWindow and SBTExportWindow, over asset/asset_export.
#pragma once

#include "app/asset/chrome.hpp"
#include "app/asset/services.hpp"
#include "app/asset/tab_widgets.hpp"

namespace mason::editor::assetui {

class ExportWindow {
public:
    ExportWindow(const AssetContainer& c, Services& services);

    // A clean form for this .omo or .omt.
    void show(bool model, const fs::path& source, const std::string& name);
    void close() { export_.reset(), in_front_.reset(); }
    void draw();
    bool in_front() const { return static_cast<bool>(in_front_); }
    void show_tab(std::string_view title);
    asset::AssetExport* current() { return export_ ? &*export_ : nullptr; }

    std::function<void(const fs::path& file)> on_written;

private:
    void draw_tab(const AssetTab& tab);
    void draw_section_tab(const AssetSection& section);
    void draw_metadata();
    void draw_types();
    const std::string& subtype();  // for the folder it goes to
    void draw_field(const std::string& name, const std::string& hint, std::string asset::AssetState::* field);
    void draw_states();
    void draw_own_states();
    void draw_own_state(std::size_t row);
    bool draw_state_head(std::size_t row);
    void draw_variants();
    // A list of rows with a name and files instead of the asset's own. Used by both of the above.
    void draw_rows(std::vector<asset::AssetExport::Row>& rows, const char* name_hint, bool clips, const char* add);
    // Puts the path of a file into a field, if that row is still there.
    Services::Picked into(std::vector<asset::AssetExport::Row> asset::AssetExport::* rows, std::size_t row, std::string asset::AssetExport::Row::* field);
    void write();
    bool refused(std::optional<asset::Problem> problem);  // shows it
    void ask_where();
    void write_to(const fs::path& file);

    const AssetContainer& container_;
    Services& services_;
    ObjectPicker picker_;
    IdPopups ids_;
    ImGuiForm form_;
    std::vector<AssetTab> tabs_;
    std::optional<asset::AssetExport> export_;
    int opened_ = 0;  // another one each time it opens: what was picked for an earlier one goes nowhere
    std::size_t selected_ = 0;
    std::string message_;
    struct Subtype {
        std::string type;                    // what it was worked out for
        std::map<std::string, Value> forms;
        std::string is;
    };
    std::optional<Subtype> subtype_;
    bool center_ = false, focus_ = false;
    InFront in_front_;
};

}  // namespace mason::editor::assetui
