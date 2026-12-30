// A file with models in it: a bare .omo, or a game's container as its plugin describes it.
#pragma once

#include "model/model_asset.hpp"
#include "plugin/contributions.hpp"

namespace mason::editor {

class ModelFile {
public:
    // Throws std::runtime_error with the reason.
    static ModelFile open(const fs::path& name, std::string bytes, const Contributions& known);
    // An .omo, or a container somebody describes.
    static bool can_open(const fs::path& name, const Contributions& known);

    const fs::path& path() const { return path_; }
    const std::string& title() const { return title_; }
    const std::string& object_id() const { return object_id_; }
    const std::string& type() const { return type_; }  // the file type's id; "omo"
    const Value& manifest() const { return manifest_; }  // null for an .omo
    // Without the default one, which is the file's own model.
    const std::vector<std::string>& variants() const { return variant_names_; }
    const std::vector<std::string>& states() const { return state_names_; }
    bool has_clip(std::string_view state) const;
    bool has_model(std::string_view state) const;  // of its own

    // "" = the default / none. A state without a model of its own shows the variant's.
    ModelAsset model(std::string_view variant, std::string_view state) const;
    ModelClip clip(std::string_view state) const;
    // Which of its tracks the clip does without, and why; "" = none.
    std::string left_out(const ModelClip& clip) const;

private:
    struct Entry {
        std::string model, clip;
    };
    fs::path path_;
    std::string title_, object_id_, type_ = "omo";
    std::string bytes_;                      // of an .omo
    std::shared_ptr<PluginSource> archive_;  // of a container
    Value manifest_;
    std::string model_;
    Handle<cc_char, cc_char_destroy> character_;  // or null, then
    std::string no_character_;                    // why
    std::vector<std::string> variant_names_, state_names_;
    std::map<std::string, Entry, std::less<>> variants_, states_;
};

}  // namespace mason::editor
