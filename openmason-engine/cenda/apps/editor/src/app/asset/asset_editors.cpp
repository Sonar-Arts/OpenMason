#include "app/asset/asset_editors.hpp"

#include "app/asset/editor_window.hpp"
#include "app/asset/export_window.hpp"
#include "core/log.hpp"

#include <algorithm>

namespace mason::editor {

using assetui::EditorWindow;
using assetui::ExportWindow;

struct AssetEditors::Impl {
    Impl(const Contributions& known, const GameTargets& targets, SaveFlow& saving, FileDialog& dialog, Around around)
        : services(known, targets, saving, dialog, std::move(around)) {}

    // Null when there is none.
    EditorWindow* editor(std::string_view file_type) const {
        const auto it = std::ranges::find_if(editors, [&](const auto& w) { return w->container().id == file_type; });
        return it != editors.end() ? it->get() : nullptr;
    }
    EditorWindow* editor_of(const Savable& s) const {
        const auto it = std::ranges::find_if(editors, [&](const auto& w) { return w->document().get() == &s; });
        return it != editors.end() ? it->get() : nullptr;
    }
    ExportWindow* exporter(std::string_view file_type) const {
        const auto it = exporters.find(file_type);
        return it != exporters.end() ? it->second.get() : nullptr;
    }

    assetui::Services services;
    std::vector<std::unique_ptr<EditorWindow>> editors;
    std::map<std::string, std::unique_ptr<ExportWindow>, std::less<>> exporters;
};

AssetEditors::AssetEditors(const Contributions& known, const GameTargets& targets, SaveFlow& saving, FileDialog& dialog, Around around)
    : impl_(std::make_unique<Impl>(known, targets, saving, dialog, std::move(around))) {}
AssetEditors::~AssetEditors() = default;

void AssetEditors::start() {
    assetui::Services& services = impl_->services;
    try {
        services.forms = std::make_unique<asset::Forms>(services.known, services.objects);
    } catch (const std::exception& e) {
        log_error("The asset editors are not there: {}", e.what());
        return services.around.say(std::string("The asset editors are not there: ") + e.what());
    }
    for (const AssetContainer* const c : services.known.asset_containers.all()) {
        if (c->editor_order >= 0 || c->texture_editor_order >= 0) impl_->editors.push_back(std::make_unique<EditorWindow>(*c, services));
        if (c->export_order < 0 && c->texture_export_order < 0) continue;
        auto& exporter = impl_->exporters[c->id] = std::make_unique<ExportWindow>(*c, services);
        exporter->on_written = [this, id = c->id](const fs::path& file) {
            EditorWindow* const editor = impl_->editor(id);
            if (std::string error; editor && !editor->open(file, &error)) impl_->services.around.say(to_utf8(file.filename()) + ": " + error);
        };
    }
}

void AssetEditors::game_changed() {
    impl_->services.objects.refresh();
    for (const auto& w : impl_->editors) w->game_changed();
}

bool AssetEditors::opens(std::string_view file_type) const { return impl_->editor(file_type) != nullptr; }

bool AssetEditors::open(const fs::path& file, std::string* error) {
    const FileType* const type = impl_->services.known.type_of(file);
    EditorWindow* const w = type ? impl_->editor(type->id) : nullptr;
    if (w) return w->open(file, error);
    if (error) *error = "it is no asset";
    return false;
}

void AssetEditors::ask_for_file(std::string_view file_type) {
    if (EditorWindow* const w = impl_->editor(file_type)) w->ask_for_file();
}

void AssetEditors::show_export(std::string_view file_type, bool model) {
    ExportWindow* const w = impl_->exporter(file_type);
    if (!w) return;
    const Around& around = impl_->services.around;
    if (model && !around.has_model()) return around.say("No model to export");
    const std::string source = model ? around.model_file() : around.texture_file();
    if (!source.empty()) {
        const std::string name = model ? around.model_name() : std::string();
        return w->show(model, from_utf8(source), name.empty() ? to_utf8(from_utf8(source).filename()) : name);
    }
    around.say(std::string("Save ") + (model ? "model as .OMO" : "texture as .OMT") + " before exporting to ." + impl_->services.known.asset_containers.find(file_type)->name);
}

void AssetEditors::draw() {
    impl_->services.sounds.update();
    for (const auto& [id, w] : impl_->exporters) w->draw();
    for (const auto& w : impl_->editors) w->draw();
}

bool AssetEditors::in_front() const {
    return std::ranges::any_of(impl_->editors, [](const auto& w) { return w->in_front(); }) || std::ranges::any_of(impl_->exporters, [](const auto& w) { return w.second->in_front(); });
}

Document* AssetEditors::in_use() const {
    const auto it = std::ranges::find_if(impl_->editors, [](const auto& w) { return w->in_front(); });
    return it != impl_->editors.end() ? (*it)->document().get() : nullptr;
}

std::vector<std::shared_ptr<Savable>> AssetEditors::documents() const {
    std::vector<std::shared_ptr<Savable>> out;
    for (const auto& w : impl_->editors) {
        if (w->document()) out.push_back(w->document());
    }
    return out;
}

void AssetEditors::close_documents() {
    for (const auto& w : impl_->editors) w->close();
    for (const auto& [id, w] : impl_->exporters) w->close();
}

SaveFlow::Held AssetEditors::hold(const Savable& s, std::function<void()> go_on) {
    EditorWindow* const w = impl_->editor_of(s);
    return w ? w->hold(std::move(go_on)) : SaveFlow::Held::no;
}

std::optional<fs::path> AssetEditors::starts_at(const Savable& s) const {
    const EditorWindow* const w = impl_->editor_of(s);
    if (!w) return std::nullopt;
    const assetui::Services& services = impl_->services;
    const fs::path folder = services.game_folder(w->container(), w->container().open_in);
    return (folder.empty() ? s.path().parent_path() : folder) / from_utf8(w->container().file_name + services.extension_of(w->container()));
}

void AssetEditors::saved(const Savable& s) {
    EditorWindow* const w = impl_->editor_of(s);
    if (!w) return;
    impl_->services.objects.refresh();
    w->saved();
}

asset::AssetDocument* AssetEditors::document(std::string_view file_type) const {
    const EditorWindow* const w = impl_->editor(file_type);
    return w ? w->document().get() : nullptr;
}

asset::AssetExport* AssetEditors::exporting(std::string_view file_type) const {
    ExportWindow* const w = impl_->exporter(file_type);
    return w ? w->current() : nullptr;
}

void AssetEditors::show_tab(std::string_view file_type, std::string_view title) {
    if (exporting(file_type)) impl_->exporter(file_type)->show_tab(title);
    else if (EditorWindow* const w = impl_->editor(file_type)) w->show_tab(title);
}

asset::ObjectIndex& AssetEditors::objects() { return impl_->services.objects; }

asset::Forms* AssetEditors::forms() { return impl_->services.forms.get(); }

std::shared_ptr<asset::AssetDocument> AssetEditors::open_document(std::string_view file_type) const {
    const EditorWindow* const w = impl_->editor(file_type);
    return w ? w->document() : nullptr;
}

bool AssetEditors::replace(const fs::path& file, std::string* error) {
    const FileType* const type = impl_->services.known.type_of(file);
    EditorWindow* const w = type ? impl_->editor(type->id) : nullptr;
    if (w) return w->replace(file, error);
    if (error) *error = "it is no asset";
    return false;
}

void AssetEditors::show(std::string_view file_type) {
    if (EditorWindow* const w = impl_->editor(file_type)) w->show();
}

void AssetEditors::files_changed() {
    impl_->services.objects.refresh();
    impl_->services.around.on_file();
}

}  // namespace mason::editor
