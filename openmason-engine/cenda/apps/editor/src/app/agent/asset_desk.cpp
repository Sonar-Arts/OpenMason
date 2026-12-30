#include "agent/asset_desk.hpp"

#include "app/agent/desks.hpp"
#include "app/editor.hpp"

namespace mason::editor {

namespace {

class Desk final : public agent::AssetDesk {
public:
    explicit Desk(Editor& editor) : editor_(editor) {}

    const Contributions& known() override { return editor_.known(); }
    const GameTargets& targets() override { return editor_.targets(); }
    asset::ObjectIndex& objects() override { return assets().objects(); }
    asset::Forms* forms() override { return assets().forms(); }
    fs::path project() override { return editor_.session().is_open() ? editor_.session().root() : fs::path(); }

    std::shared_ptr<asset::AssetDocument> document(std::string_view file_type) override { return assets().open_document(file_type); }
    bool open(const fs::path& file, std::string* error) override {
        editor_.leave_hub();
        return assets().replace(file, error);
    }
    void show(std::string_view file_type) override {
        editor_.leave_hub();
        assets().show(file_type);
    }
    void saved(const asset::AssetDocument& d) override {
        assets().saved(d);
        assets().files_changed();
    }
    void files_changed() override { assets().files_changed(); }

private:
    AssetEditors& assets() { return editor_.assets(); }
    Editor& editor_;
};

}  // namespace

std::unique_ptr<agent::AssetDesk> asset_desk(Editor& editor) { return std::make_unique<Desk>(editor); }

}  // namespace mason::editor
