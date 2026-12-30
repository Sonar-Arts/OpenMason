#include "app/asset/services.hpp"

#include "app/schema_editor.hpp"
#include "asset/container.hpp"
#include "core/log.hpp"

#include <algorithm>
#include <chrono>

namespace mason::editor::assetui {

Services::Services(const Contributions& k, const GameTargets& t, SaveFlow& s, FileDialog& d, AssetEditors::Around a)
    : known(k), targets(t), saving(s), dialog(d), around(std::move(a)), objects(k, t), icons(objects), sounds(t) {}

Services::~Services() {
    std::error_code ec;
    if (!files_.empty()) fs::remove_all(files_, ec);
}

void Services::pick(std::string title, std::vector<std::string> extensions, Picked picked) {
    const fs::path project = around.project();
    dialog.open_file(std::move(title), project.empty() ? around.folder() : project, std::move(extensions), [this, picked = std::move(picked)](const fs::path& p) {
        auto bytes = read_file(p);
        const std::string name = to_utf8(p.filename());
        if (!bytes) {
            log_error("Failed to read {}", to_utf8(p));
            return around.say(name + " cannot be read");
        }
        picked({asset::blob(std::move(*bytes)), name}, p);
    });
}

fs::path Services::game_folder(const AssetContainer& c, std::string_view subtype) const {
    const GameTarget* const game = targets.active();
    const fs::path tree = game ? targets.place(*game).tree : fs::path();
    if (tree.empty()) return {};
    for (const std::string& folder : {game->folder(c.id, lower(subtype)), game->folder(c.id)}) {
        std::error_code ec;
        if (const fs::path p = tree / from_utf8(folder); !folder.empty() && fs::is_directory(p, ec)) return p;
    }
    return {};
}

std::string Services::shown_folder(const AssetContainer& c, std::string_view subtype) const {
    const GameTarget* const game = targets.active();
    if (!game) return "the last used folder (the project has no game target)";
    const fs::path folder = game_folder(c, subtype);
    return folder.empty() ? "the last used folder (game resources not found)" : with_slashes(folder.lexically_relative(targets.place(*game).tree));
}

std::string Services::extension_of(const AssetContainer& c) const { return known.file_types.find(c.id)->extension; }

fs::path Services::as_file(const asset::Blob& omo) {
    if (files_.empty()) files_ = fs::temp_directory_path() / ("openmason-assets-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const fs::path file = files_ / (asset::sha256(*omo) + ".omo");
    std::error_code ec;
    if (fs::is_regular_file(file, ec)) return file;
    fs::create_directories(files_, ec);
    if (std::string error; !write_file(file, *omo, &error)) throw std::runtime_error("The model cannot be written for a moment: " + error);
    return file;
}

std::vector<AssetTab> tabs_of(const AssetContainer& c, const asset::Forms& forms, bool exporting) {
    using asset::Problem;
    std::vector<AssetTab> out{{Problem::kMetadata, "Metadata"}};
    const auto own = [&](const char* key, const char* title, int order) {
        if (order >= 0) out.push_back({key, title, order});
    };
    own(Problem::kStates, "States", c.states_tab);
    own(Problem::kVariants, "Variants", c.variants_tab);
    if (!exporting) {
        own(Problem::kSounds, "Sounds", c.sounds_tab);
        own(Problem::kFx, "FX", c.fx_tab);
        own(Problem::kCharacter, "Character", c.character_tab);
    }
    for (const AssetSection* const s : forms.sections(c.id, exporting)) {
        if (!s->metadata) out.push_back({s->id, s->title, s->order, s});
    }
    std::ranges::stable_sort(out, {}, &AssetTab::order);
    return out;
}

std::vector<std::string> titles_of(const std::vector<AssetTab>& tabs) {
    std::vector<std::string> out;
    for (const AssetTab& t : tabs) out.push_back(t.title);
    return out;
}

std::size_t tab_of(const std::vector<AssetTab>& tabs, std::string_view key) {
    const auto it = std::ranges::find(tabs, key, &AssetTab::key);
    if (it != tabs.end()) return static_cast<std::size_t>(it - tabs.begin());
    return key == asset::Problem::kMetadata ? 0 : tab_of(tabs, asset::Problem::kMetadata);
}

std::optional<Value> draw_from_schema(const AssetSection& section, const asset::AssetState& s) {
    const auto it = s.forms.find(section.id);
    Value value = it != s.forms.end() ? it->second : Value();
    SchemaEditor editor;
    editor.labels_right = true;
    ImGui::PushID(section.id.c_str());
    const bool changed = editor.draw(section.schema, value);
    ImGui::PopID();
    return changed ? std::optional(std::move(value)) : std::nullopt;
}

}  // namespace mason::editor::assetui
