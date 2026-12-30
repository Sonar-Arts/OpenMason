// A scene (.omsc): models placed in a space. This is the document with its undo history, without a window: the scene viewer shows it.
//
// Its models are in files of their own, and the scene has a copy of each. The file is used when it is there, so that edits to it show
// in every scene; else the copy; and when there is neither, what was placed of it stays in the list and in the file.
#pragma once

#include "core/document.hpp"
#include "core/project.hpp"
#include "model/model_asset.hpp"
#include "view/gizmo.hpp"

#include "omformat/omsc.hpp"

#include <map>
#include <set>

namespace mason::editor {

namespace omsc = cenda::omformat::omsc;

Transform transform_of(const omsc::Transform& t);
omsc::Transform transform_of(const Transform& t);

// Models as they are drawn, each once, however often and in however many scenes it is placed.
class ModelShelf {
public:
    // Of an .omo with these bytes. Throws std::runtime_error with the reason.
    std::shared_ptr<const ModelAsset> model(std::string_view omo);
    std::size_t size() const;  // how many are in use

private:
    std::map<std::string, std::weak_ptr<const ModelAsset>, std::less<>> models_;  // by the checksum
};

struct SceneModel {
    enum class From {
        file,
        changed_file,  // another one than when the scene was saved; the file is right
        copy,          // the scene's own: there is no such file in this project
        nowhere
    };
    std::string id;                    // as long as the scene is open; the file has others
    std::string source_name;           // its file's name
    fs::path file;                     // empty: it is not from one
    std::optional<std::string> stored; // the file as the scene stores it
    std::string checksum;              // of the copy it was read with, "" for none
    std::shared_ptr<const std::string> copy;    // the bytes it had last, or null
    std::shared_ptr<const ModelAsset> asset;    // null: it could not be found, or read
    From from = From::file;

    bool wants_import() const { return from == From::copy || from == From::nowhere; }
};
const char* name_of(SceneModel::From from);  // "REFERENCED" ... as the Java editor calls them

using SceneInstance = omsc::Instance;  // its model by SceneModel::id

class SceneDocument : public Document {
public:
    static constexpr std::string_view kExtension = omsc::kExtension;

    SceneDocument(const ProjectSession& project, std::shared_ptr<ModelShelf> shelf);  // an empty one
    // Throws std::runtime_error with the reason.
    SceneDocument(const ProjectSession& project, std::shared_ptr<ModelShelf> shelf, const fs::path& file);

    std::string_view type() const override { return "omsc"; }
    std::string bytes() const override;
    std::string title() const override { return path().empty() ? scene_name_ : to_utf8(path().stem()); }
    bool unsaved() const override { return touched_ || Document::unsaved(); }
    // One that has no file yet gets one in the project's "Scenes", under its name; without a project somebody has to say where.
    SaveResult save(bool over, std::string* error) override;
    SaveResult save_as(const fs::path& file, std::string* error) override;
    fs::path new_file() const;  // the one save would make then; empty: no project is open
    static fs::path folder_in(const fs::path& project);

    const std::string& name() const { return scene_name_; }  // which the file says
    void call(const std::string& name) { scene_name_ = name; }  // no edit
    const std::optional<std::string>& author() const { return kept_.document.author; }
    const std::optional<std::string>& description() const { return kept_.document.description; }
    const std::vector<std::string>& warnings() const { return warnings_; }  // from reading it

    // ---- What there is
    const std::vector<SceneModel>& models() const { return models_; }
    const SceneModel* model(std::string_view id) const;
    const SceneModel* model_of(const SceneInstance& i) const { return model(i.model); }
    // In the order they are listed; those whose model is missing among them.
    const std::vector<SceneInstance>& instances() const { return instances_; }
    const SceneInstance* instance(std::string_view id) const;
    bool is_missing(const SceneInstance& i) const;
    // Those that can be seen and chosen, and the others.
    std::vector<const SceneInstance*> placed() const;
    std::vector<const SceneInstance*> missing() const;
    std::uint64_t revision() const { return revision_; }  // another one after every change

    // ---- Edits, each a step to undo
    // Reads the model and gives its id. That is no step: what is placed of it is one. Throws std::runtime_error.
    std::string add_model(const fs::path& omo);
    std::string place_as(std::string_view model, const std::string& name, const Transform& at);  // gives the new one's id; its name gets a number when it is taken
    std::string place(std::string_view model, const std::string& name, const Vec3& at) { return place_as(model, name, Transform{at, {}, {1, 1, 1}}); }
    std::vector<std::string> duplicate(const std::vector<std::string>& ids);  // beside them; gives the new ones' ids
    std::vector<std::string> remove(const std::vector<std::string>& ids);     // but for locked ones; gives those that are gone
    void rename(std::string_view id, std::string_view name);
    void show(std::string_view id, bool visible);
    void lock(std::string_view id, bool locked);
    void transform(std::string_view id, const Transform& to);  // not a locked one
    // While something is dragged: begin, move as often as wanted, end. That is one step, and none when nothing moved.
    void begin();
    void move(std::string_view id, const Transform& to);
    void end(const std::string& label);
    bool dragging() const { return before_.has_value(); }

    // ---- The models' files
    // This one was saved: what is placed of it shows the new one. False when it is none of the scene's.
    bool reload(const fs::path& omo, std::string* error = nullptr);
    std::size_t wanting_import() const;
    // Writes the copies of those that are not in the project into its folder, and uses them from then on. Returns how many.
    int import_models();

protected:
    // How it is looked at, into what is written and out of what was read.
    virtual void put_view(omsc::Document& into) const { (void)into; }
    const omsc::Document& read_from() const { return kept_.document; }

private:
    using Instances = std::vector<SceneInstance>;
    SceneInstance* find(std::string_view id);
    std::string free_name(const std::string& wanted) const;
    void changed() { ++revision_; }
    void push(std::string label, Instances before);  // what is there now is after it
    void resolve(SceneModel& m) const;

    const ProjectSession& project_;
    std::shared_ptr<ModelShelf> shelf_;
    std::string scene_name_{omsc::kUntitled};  // which the file says
    omsc::Scene kept_;  // the manifest it was read from, and what this editor does not know. Without models.
    std::vector<SceneModel> models_;
    Instances instances_;
    std::optional<Instances> before_;
    std::vector<std::string> warnings_;
    std::uint64_t revision_ = 0;
    bool touched_ = false;  // changed in a way that cannot be undone
};

// Which instances are chosen, in the order that was done: the first one is what the inspector shows and the gizmo moves.
class SceneSelection {
public:
    void select(std::string_view id);
    void toggle(std::string_view id);
    // From the one chosen last to this one, in the scene's order.
    void select_to(std::string_view id, const std::vector<const SceneInstance*>& in_order);
    void remove(std::string_view id);
    void clear() { ids_.clear(), anchor_.clear(); }

    bool has(std::string_view id) const;
    bool empty() const { return ids_.empty(); }
    std::size_t size() const { return ids_.size(); }
    std::string first() const { return ids_.empty() ? std::string() : ids_.front(); }
    const std::vector<std::string>& ids() const { return ids_; }
    std::vector<std::string> in_order(const std::vector<const SceneInstance*>& of) const;

private:
    std::vector<std::string> ids_;
    std::string anchor_;
};

}  // namespace mason::editor
