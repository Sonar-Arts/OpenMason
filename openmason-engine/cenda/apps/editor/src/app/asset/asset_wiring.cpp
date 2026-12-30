// The asset windows among the rest of the editor: what they need of it, their commands, and their entries in "Tools". The Java plugin's StonebreakEditors
// and AssetExportMenuActions.
#include "app/editor.hpp"

#include <algorithm>
#include <utility>

namespace mason::editor {

AssetEditors::Around Editor::around_assets() {
    AssetEditors::Around a;
    a.project = [this] { return session_.is_open() ? session_.root() : fs::path(); };
    a.folder = [this] { return folder(); };
    a.say = [this](const std::string& text) { say(text); };
    a.open_model = [this](const std::string& omo, const std::string& name) {
        in_hub_ = false;
        workspaces_.open(MeshWorkspace::kId);
        std::string error;
        say(models_->create(name, omo, true, &error) ? "Opened a copy of " + name + " - use Save As to keep it" : name + ": " + error);
    };
    a.clip = [this]() -> std::optional<AssetEditors::Around::Clip> {
        const OpenAnimation* const open = animations_->active();
        if (!open) return say("No clip is open in the Animation Editor"), std::nullopt;
        return AssetEditors::Around::Clip{open->clip(), open->state()->name};
    };
    a.open_clip = [this](const std::string& bytes, const std::string& name, const fs::path& model, std::string* error) {
        in_hub_ = false;
        workspaces_.open(AnimationWorkspace::kId);
        const bool good = animations_->open_clip(bytes, name, model, error);
        if (good) say("Opened " + name);
        return good;
    };
    a.has_model = [this] { return models_->active() != nullptr; };
    a.model_file = [this] { return saved_file(*models_->document_sets().front()); };
    a.model_name = [this] { return models_->active()->file().name; };
    a.texture_file = [this] { return saved_file(*textures_->documents()); };
    a.on_file = [this] { browser_.refresh(); };
    return a;
}

std::string Editor::saved_file(DocumentSet& documents) {
    const auto open = std::ranges::find(documents.all(), documents.active(), &std::shared_ptr<Document>::get);
    if (open == documents.all().end()) return {};
    const std::shared_ptr<Document> d = *open;
    if (d->path().empty()) return saving_.save_as(d), std::string();
    if (d->unsaved()) saving_.save({d});
    return d->unsaved() ? "" : to_utf8(d->path());
}

// "Export SBO..." and "SBO Editor..." for each container, where its plugin wants them; a line before the first of either kind.
void Editor::register_asset_commands() {
    struct Entry {
        std::string command;
        int order;
    };
    std::vector<Entry> exports, editors;
    const auto command = [&](const std::string& id, const std::string& title, std::function<void()> run, std::function<bool()> enabled = {}) {
        known_.commands.add(kCoreId, {id, title, "Assets", std::string(kGlobalContext), {}, std::move(run), std::move(enabled)});
    };
    for (const AssetContainer* const c : std::as_const(known_.asset_containers).all()) {
        const std::string id = "asset." + c->id, title = "Export " + c->name + "...";
        if (c->export_order >= 0) {
            command(id + ".export", title, [this, type = c->id] { assets_->show_export(type, true); }, [this] { return !in_hub_ && models_->active(); });
            exports.push_back({id + ".export", c->export_order});
        }
        if (c->texture_export_order >= 0) {
            command(id + ".texture_export", "Export Texture as " + c->name + "...", [this, type = c->id] { assets_->show_export(type, false); },
                    [this] { return !in_hub_ && textures_->active() && !textures_->active()->path().empty(); });
        }
        if (!assets_->opens(c->id)) continue;
        command(id + ".editor", c->name + " Editor...", [this, type = c->id] { assets_->ask_for_file(type); }, [this] { return !in_hub_; });
        if (c->editor_order >= 0) editors.push_back({id + ".editor", c->editor_order});
    }
    for (auto* const kind : {&exports, &editors}) {
        std::ranges::stable_sort(*kind, {}, &Entry::order);
        for (const Entry& e : *kind) known_.menu_entries.add(kCoreId, {e.command, "Tools", e.command, e.order, &e == &kind->front()});
    }
}

// What plugins add to "Tools" in the Texture Editor: their actions and the exports, then after a line the editors.
std::vector<TextureWorkspace::PluginEntry> Editor::texture_entries() {
    struct Placed {
        int order;
        TextureWorkspace::PluginEntry entry;
    };
    std::vector<Placed> all, editors;
    for (const TextureAction* const a : std::as_const(known_.texture_actions).all()) {
        const Command* const c = known_.commands.find(a->command);
        if (c) all.push_back({a->order, {c->title, a->separator, a->needs_texture, [this, id = c->id] { keys_.run(id); }}});
    }
    for (const AssetContainer* const c : std::as_const(known_.asset_containers).all()) {
        const std::string id = "asset." + c->id;
        if (c->texture_export_order >= 0) all.push_back({c->texture_export_order, {"Export " + c->name + "...", false, true, [this, id] { keys_.run(id + ".texture_export"); }}});
        if (c->texture_editor_order >= 0) editors.push_back({c->texture_editor_order, {c->name + " Editor...", false, false, [this, id] { keys_.run(id + ".editor"); }}});
    }
    std::ranges::stable_sort(editors, {}, &Placed::order);
    if (!editors.empty()) editors.front().entry.divided = true;
    std::ranges::move(editors, std::back_inserter(all));
    std::ranges::stable_sort(all, {}, &Placed::order);
    std::vector<TextureWorkspace::PluginEntry> out;
    for (Placed& p : all) out.push_back(std::move(p.entry));
    return out;
}

}  // namespace mason::editor
