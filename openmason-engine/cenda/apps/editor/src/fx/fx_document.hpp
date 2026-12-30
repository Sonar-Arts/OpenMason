// An .omfx: an FX system with the effects its emitters play, and the pictures, sounds and extra files that lie in it. Without a
// window; the Particles workspace edits through it.
//
// Most edits go through the system's JSON (omfx::system_json) and the engine's strict reader, so each is done whole or not at all,
// and names stay what refers to things. What the reader refuses is thrown as std::invalid_argument, and nothing changed then.
//
// A custom module that is open in the graph is edited as a draft. Whenever that makes a module that compiles, the one in the
// document becomes it; until then the last that worked stays, and `problems` says why. Drafts are part of the steps to undo, and
// where their nodes lie is kept in a file of its own in the archive.
#pragma once

#include "core/document.hpp"
#include "core/value.hpp"
#include "fx/graph_draft.hpp"

#include <functional>
#include <memory>
#include <stdexcept>

namespace mason::editor::fx {

// A module: of an effect's stage, by its place there.
struct ModuleRef {
    std::string effect;
    omfx::Stage stage = omfx::Stage::particle_update;
    int index = 0;
    bool operator==(const ModuleRef&) const = default;
};

const omfx::Effect* find_effect(const omfx::Document& d, std::string_view name);
const omfx::Emitter* find_emitter(const omfx::System& s, std::string_view name);
std::vector<omfx::Module> stack_of(const omfx::Effect& e, omfx::Stage stage);  // the engine's own when it has none
// Textures the effects name that are not in the document, in the order they are used.
std::vector<std::string> external_textures(const omfx::Document& d);
// In the system's JSON: whatever refers to an entry of "effects", "emitters" or "parameters" by its old name follows it.
void follow_rename(Value& view, std::string_view section, const std::string& from, const std::string& to);
// Throws std::invalid_argument for one the engine would not run, its graph compiled.
void check_effect(const omfx::Effect& e);

class FxDocument : public Document {
public:
    static constexpr std::string_view kExtension = ".omfx";
    static constexpr const char* kLayoutFile = "editor/graph-layout.json";

    // A version 1 file is a library of effects, not a document: migrate() makes one of each.
    struct IsLibrary : std::runtime_error {
        using std::runtime_error::runtime_error;
    };
    // Opens a file. Throws IsLibrary, or std::runtime_error.
    explicit FxDocument(const fs::path& file);
    // One without a file yet: a preset (fx/presets.hpp), or out of a library. Not unsaved until it is edited.
    explicit FxDocument(omfx::Document content);
    ~FxDocument() override;
    static omfx::Migration migrate(const fs::path& library);

    std::shared_ptr<const omfx::Document> content() const;  // another one after each edit; never null
    const omfx::System& system() const { return content_()->system; }
    const std::string& id() const { return system().name; }
    const Value& view() const;  // the system's JSON
    const omfx::Emitter* emitter(std::string_view name) const { return find_emitter(system(), name); }
    const omfx::Effect* effect(std::string_view name) const { return find_effect(*content_(), name); }
    std::vector<std::string> emitters_playing(std::string_view effect) const;
    // The folder its picture files are looked for in: its own. Empty without a file.
    fs::path folder() const { return path().parent_path(); }

    // Steps with the same key in a row are one, until seal(). "" = one of its own.
    void seal();
    void edit(const std::string& key, const std::function<void(Value& view)>& change);
    void replace(const std::string& key, omfx::Document next);

    // Emitters. Those that make one return its name.
    std::string add_emitter(const std::string& preset);  // with a copy of that effect
    std::string duplicate_emitter(const std::string& name);  // and its effect, so that the copy can be edited alone
    // With what names it, and an effect nothing plays any more. Returns how many bindings, events and cues went.
    int remove_emitter(const std::string& name);
    void rename_emitter(const std::string& from, const std::string& to);
    void move_emitter(const std::string& name, int by);
    void set_emitter_field(const std::string& name, const std::string& field, Value value);

    // Effects. Another name takes everything along that plays or spawns it.
    void put_effect(const std::string& key, const std::string& name, const omfx::Effect& next);
    std::vector<omfx::Module> stack(const std::string& effect, omfx::Stage stage) const;
    void set_stack(const std::string& effect, omfx::Stage stage, std::vector<omfx::Module> modules);
    std::vector<omfx::Attribute> attributes(const std::string& effect) const;
    void set_attributes(const std::string& effect, std::vector<omfx::Attribute> attributes);
    void add_module(const std::string& effect, omfx::Stage stage, omfx::Module module, int index);
    void remove_module(const std::string& effect, omfx::Stage stage, int index);
    void move_module(const std::string& effect, omfx::Stage stage, int index, int by);
    std::optional<omfx::Module> module(const ModuleRef& at) const;

    // previous: the name it had; "" adds one.
    void put_parameter(const std::string& key, const std::string& previous, const omfx::Parameter& p);
    int remove_parameter(const std::string& name);  // returns how many bindings went with it
    // Entries of "bindings", "events" and "cues".
    void add_entry(const std::string& section, Value entry);
    void remove_entry(const std::string& section, int index);
    void set_entry_field(const std::string& section, int index, const std::string& field, Value value);
    void set_light(const std::string& key, Value light);  // null takes it away

    void embed_sprite(const std::string& name, omfx::Bytes bytes);  // std::runtime_error for no picture
    void remove_sprite(const std::string& name);
    std::vector<std::string> sprite_users(const std::string& sprite) const;

    // The graph of a custom module. Opening one is no step; nothing closes it.
    void open_graph(const std::optional<ModuleRef>& at);
    const std::optional<ModuleRef>& graph_at() const { return now_.at; }
    std::shared_ptr<const GraphDraft> draft() const { return now_.draft; }  // null: none is open
    const Problems& problems() const { return problems_; }
    void edit_graph(const std::string& key, const std::function<void(GraphDraft&)>& change);
    NodePlaces places_of(const ModuleRef& at, const std::string& module) const;

    std::string_view type() const override { return "omfx"; }
    std::string bytes() const override;

private:
    struct Moment {
        std::shared_ptr<const omfx::Document> content;
        std::optional<ModuleRef> at;
        std::shared_ptr<const GraphDraft> draft;
    };
    class Steps;

    const std::shared_ptr<const omfx::Document>& content_() const { return now_.content; }
    void commit(const std::string& key, omfx::Document next, std::shared_ptr<const GraphDraft> draft);
    void set_graph(const std::string& effect, const omfx::Graph& graph);
    void follow_document();  // the draft, after what is below it changed
    const omfx::Effect& require_effect(const std::string& name) const;

    Moment now_;
    Problems problems_;
    std::string read_;                                   // the file, while
    std::shared_ptr<const omfx::Document> read_as_;      // this is what is in it
    mutable Value view_;
    mutable std::shared_ptr<const omfx::Document> view_of_;
};

// The effects of `now` that were there before, too, and are not the same any more, those that are spawned first: what a simulation
// has to exchange.
std::vector<const omfx::Effect*> changed_effects(const omfx::Document& before, const omfx::Document& now);

}  // namespace mason::editor::fx
