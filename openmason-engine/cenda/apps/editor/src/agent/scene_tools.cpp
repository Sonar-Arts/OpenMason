#include "agent/args.hpp"
#include "agent/json_text.hpp"
#include "agent/scene_desk.hpp"
#include "agent/services.hpp"
#include "core/log.hpp"

#include <algorithm>

namespace mason::editor::agent {

namespace {

constexpr const char* kNotSaved = "Scene save failed — see the Open Mason log";

// A file that is placed again is another model of the scene. As in the Java editor every instance of the file then counts for each of them,
// and says it is of the last one.
bool same_model(const SceneModel& a, const SceneModel& b) { return &a == &b || (!a.file.empty() && a.file == b.file && a.asset == b.asset); }

const SceneModel& model_shown(const SceneDocument& s, const SceneInstance& i) {
    const SceneModel& own = *s.model_of(i);
    const auto last = std::ranges::find_if(s.models().rbegin(), s.models().rend(), [&](const SceneModel& m) { return same_model(m, own); });
    return *last;
}

Value xyz(const std::array<float, 3>& v) { return Object{{"x", exact(v[0])}, {"y", exact(v[1])}, {"z", exact(v[2])}}; }

Value view(const SceneDocument& s, const SceneInstance& i, bool chosen) {
    const SceneModel& m = model_shown(s, i);
    return Object{{"id", i.id}, {"name", i.name}, {"modelId", m.id}, {"modelName", m.source_name},
                  {"position", xyz(i.placed.position)}, {"rotation", xyz(i.placed.rotation)}, {"scale", xyz(i.placed.scale)},
                  {"visible", i.visible}, {"locked", i.locked}, {"selected", chosen}};
}

Array texts(const std::vector<std::string>& all) { return {all.begin(), all.end()}; }

// By its id, or its name when only one has it.
std::string instance_named(const SceneDocument& s, std::string_view given) {
    if (given.empty()) throw Refusal("instance id or name is required");
    const auto placed = s.placed();
    const SceneInstance* found = nullptr;
    for (const SceneInstance* i : placed) {
        if (i->id == given) return i->id;
        if (i->name != given) continue;
        if (found) throw Refusal("Instance name '" + std::string(given) + "' is ambiguous — use the id");
        found = i;
    }
    if (found) return found->id;
    std::string known;
    for (const SceneInstance* i : placed) known += (known.empty() ? "" : ", ") + i->name + " (" + i->id + ")";
    throw Refusal("No scene instance '" + std::string(given) + "'. Known: [" + known + "]");
}

// What is there but no boolean counts as in the Java editor.
std::optional<bool> flag(const Value& v) {
    if (v.is_null()) return std::nullopt;
    if (v.is_integer()) return v.as_integer(0) != 0;
    if (v.string()) return *v.string() == "true";
    return v.as_bool(false);
}

class Scenes {
public:
    explicit Scenes(const Services& s) : main_(s.main), files_(s.files), desk_(s.scenes) {}

    Reply info() const {
        return main_.run([&]() -> Reply {
            const auto s = scene();
            const SceneSelection& chosen = desk_->chosen();
            const History& h = s->history();
            Fields out;
            out.add("name", s->name());
            if (!s->path().empty()) out.add("path", to_utf8(s->path()));
            out.add("dirty", s->unsaved()).maybe("author", s->author()).maybe("description", s->description());
            out.add("instanceCount", size(s->placed().size())).add("modelCount", size(s->models().size())).add("orphanCount", size(s->missing().size()));
            out.add("selectedIds", texts(chosen.ids())).add("canUndo", h.can_undo()).add("canRedo", h.can_redo());
            if (h.can_undo()) out.add("undoDescription", h.undo_label());
            if (h.can_redo()) out.add("redoDescription", h.redo_label());
            return out;
        });
    }

    Reply list(const Value& args) const {
        const bool models = text_of(args, "what") == "models";
        return main_.run([&]() -> Reply {
            const auto s = scene();
            const auto placed = s->placed();
            Array out;
            if (!models) {
                const SceneSelection& chosen = desk_->chosen();
                for (const SceneInstance* i : placed) out.push_back(view(*s, *i, chosen.has(i->id)));
                return out;
            }
            for (const SceneModel& m : s->models()) {
                Fields row;
                row.add("id", m.id).add("sourceName", m.source_name);
                if (!m.file.empty()) row.add("path", to_utf8(m.file));
                else row.maybe("path", m.stored);
                const auto count = std::ranges::count_if(placed, [&](const SceneInstance* i) { return same_model(*s->model_of(*i), m); });
                out.push_back(row.add("status", name_of(m.from)).add("instanceCount", static_cast<int>(count)));
            }
            return out;
        });
    }

    Reply get(const Value& args) const {
        return at(args, [](SceneDocument&, const std::string&) {});
    }

    Reply place(const Value& args) const {
        const std::string given = need_text(args, "omo_path"), name = text_of(args, "name").value_or("");
        const auto position = vec3_of(args, "position"), rotation = vec3_of(args, "rotation"), scale = vec3_of(args, "scale");
        return main_.run([&]() -> Reply {
            const auto s = free_scene();
            const fs::path file = in_project(from_utf8(given));
            std::error_code e;
            if (!fs::is_regular_file(file, e)) throw Refusal("No such .omo file: " + to_utf8(file));
            std::string model;
            try {
                model = s->add_model(file);
            } catch (const std::exception& why) {
                throw Refusal("Cannot load model " + to_utf8(file) + ": " + why.what());
            }
            Transform to;
            if (position) to.position = *position;
            if (rotation) to.rotation = *rotation;
            if (scale) to.scale = *scale;
            const std::string id = s->place_as(model, name, to);
            desk_->chosen().select(id);
            return view(*s, *s->instance(id), true);
        });
    }

    Reply transform(const Value& args) const {
        const auto position = vec3_of(args, "position"), rotation = vec3_of(args, "rotation"), scale = vec3_of(args, "scale");
        return at(args, [&](SceneDocument& s, const std::string& id) {
            const SceneInstance& i = *s.instance(id);
            if (i.locked) throw Refusal("Instance '" + i.name + "' is locked");
            Transform to = transform_of(i.placed);
            if (position) to.position = *position;
            if (rotation) to.rotation = *rotation;
            if (scale) to.scale = *scale;
            need_free();
            s.transform(id, to);
        });
    }

    Reply change(const Value& args) const {
        const auto name = text_of(args, "name");
        const auto visible = flag(args["visible"]), locked = flag(args["locked"]);
        return at(args, [&](SceneDocument& s, const std::string& id) {
            if (name || visible || locked) need_free();
            if (name) s.rename(id, *name);
            if (visible) s.show(id, *visible);
            if (locked) s.lock(id, *locked);
        });
    }

    Reply remove(const Value& args) const {
        const auto given = texts_of(args, "ids_or_names");
        return main_.run([&]() -> Reply {
            const auto s = free_scene();
            choose(*s, given);
            SceneSelection& chosen = desk_->chosen();
            for (const std::string& id : s->remove(chosen.in_order(s->placed()))) chosen.remove(id);
            return Object{{"ok", true}};
        });
    }

    Reply duplicate(const Value& args) const {
        const auto given = texts_of(args, "ids_or_names");
        return main_.run([&]() -> Reply {
            const auto s = free_scene();
            choose(*s, given);
            SceneSelection& chosen = desk_->chosen();
            const auto ids = chosen.in_order(s->placed());
            if (ids.empty()) return Array();  // the same one twice: not chosen any more
            chosen.clear();
            Array out;
            for (const std::string& id : s->duplicate(ids)) {
                chosen.toggle(id);
                out.push_back(view(*s, *s->instance(id), true));
            }
            return out;
        });
    }

    Reply select(const Value& args) const {
        const auto given = texts_of(args, "ids_or_names");
        return main_.run([&]() -> Reply {
            const auto s = scene();
            if (given.empty()) desk_->chosen().clear();
            else choose(*s, given);
            return texts(desk_->chosen().ids());
        });
    }

    Reply focus(const Value& args) const {
        const auto given = text_of(args, "id_or_name");
        return main_.run([&]() -> Reply {
            const auto s = scene();
            if (given) {
                desk_->chosen().select(instance_named(*s, *given));
                desk_->look_at_chosen();
            } else {
                desk_->look_at_all();
            }
            return Object{{"ok", true}};
        });
    }

    Reply create(const Value& args) const {
        const auto name = text_of(args, "name");
        main_.run([&] {
            free_scene();
            desk_->create();
            if (name) scene()->call(*name);
        });
        return info();
    }

    Reply open(const Value& args) const {
        const std::string given = need_text(args, "path");
        main_.run([&] {
            free_scene();
            // A name alone is one of the project's scenes.
            fs::path file = from_utf8(given);
            if (!file.has_parent_path() && !desk_->project().empty()) file = SceneDocument::folder_in(desk_->project()) / file;
            std::string why;
            if (!desk_->open(in_project(file), &why)) {
                log_warning("The scene {} does not open: {}", given, why);
                throw Refusal("Could not open scene: " + given);
            }
        });
        return info();
    }

    Reply save(const Value& args) const {
        const auto path = text_of(args, "path");
        const bool prompt = flag_or(args, "prompt", false);
        std::shared_ptr<SceneDocument> s;
        fs::path place;  // where it goes without being asked: its file, or one of the project's scenes
        main_.run([&] {
            s = free_scene();
            place = s->path().empty() ? s->new_file() : s->path();
        });
        SaveResult result = SaveResult::failed;
        const auto done = [&](SaveResult r, const std::string& error) {
            result = r;
            if (r == SaveResult::saved) return desk_->saved(*s), true;
            if (!error.empty()) log_error("The scene {} is not saved: {}", s->name(), error);
            return false;
        };
        std::string error;
        if (path || prompt) {
            const WriteOutcome out = files_.save({.kind = core_write_kind("omsc"), .path = path, .prompt = prompt, .overwrite = flag_or(args, "overwrite", false), .name = "scene"},
                                                 [&](const fs::path& to) { return done(s->save_as(to, &error), error); });
            return out.ok ? info() : Reply(out.value());
        }
        if (place.empty()) throw Refusal(kNotSaved);
        const WriteOutcome out = files_.save_in_place(place, [&](const fs::path&) { return done(s->save(false, &error), error); });
        if (result == SaveResult::changed) {
            throw Refusal(to_utf8(place.filename()) + " was changed on disk after it was opened here — pass its path and overwrite:true to replace it");
        }
        if (!out.ok) throw Refusal(kNotSaved);
        return info();
    }

    Reply step(bool back) const {
        return main_.run([&]() -> Reply {
            const auto s = free_scene();
            History& h = s->history();
            const std::string what = back ? h.undo_label() : h.redo_label();
            back ? h.undo() : h.redo();
            desk_->chosen();  // without those that are gone
            if (back) return Object{{"undone", what}, {"canUndo", h.can_undo()}};
            return Object{{"redone", what}, {"canRedo", h.can_redo()}};
        });
    }

private:
    static int size(std::size_t n) { return static_cast<int>(n); }

    std::shared_ptr<SceneDocument> scene() const {
        auto s = desk_ ? desk_->scene() : nullptr;
        if (!s) throw Refusal("The scene is not available (is a project open?)");
        return s;
    }
    void need_free() const {
        if (desk_->busy()) throw Refusal("busy: somebody is dragging in the scene viewer — try again when it is done");
    }
    std::shared_ptr<SceneDocument> free_scene() const {
        auto s = scene();
        need_free();
        return s;
    }
    fs::path in_project(const fs::path& given) const { return given.is_absolute() || desk_->project().empty() ? given : desk_->project() / given; }

    // Does something to the one that is asked for, and says how it is then.
    template <typename F>
    Reply at(const Value& args, F&& what) const {
        const std::string given = need_text(args, "id_or_name");
        return main_.run([&]() -> Reply {
            const auto s = scene();
            const std::string id = instance_named(*s, given);
            what(*s, id);
            return view(*s, *s->instance(id), desk_->chosen().has(id));
        });
    }

    // These instead of what is chosen; one that is named twice is not.
    void choose(const SceneDocument& s, const std::vector<std::string>& given) const {
        if (given.empty()) throw Refusal("at least one instance id or name is required");
        SceneSelection& chosen = desk_->chosen();
        chosen.clear();
        for (const std::string& one : given) chosen.toggle(instance_named(s, one));
    }

    MainThread& main_;
    FileWriter& files_;
    SceneDesk* desk_;
};

}  // namespace

ToolGroup scene_tools(const Services& s) {
    ToolGroup g = contract_group("core.scene");
    const Scenes t(s);
    g.handle("scene_info", [t](const Value&) { return t.info(); });
    g.handle("scene_list", [t](const Value& a) { return t.list(a); });
    g.handle("scene_get", [t](const Value& a) { return t.get(a); });
    g.handle("scene_place", [t](const Value& a) { return t.place(a); });
    g.handle("scene_set_transform", [t](const Value& a) { return t.transform(a); });
    g.handle("scene_set_properties", [t](const Value& a) { return t.change(a); });
    g.handle("scene_delete", [t](const Value& a) { return t.remove(a); });
    g.handle("scene_duplicate", [t](const Value& a) { return t.duplicate(a); });
    g.handle("scene_select", [t](const Value& a) { return t.select(a); });
    g.handle("scene_focus", [t](const Value& a) { return t.focus(a); });
    g.handle("scene_new", [t](const Value& a) { return t.create(a); });
    g.handle("scene_open", [t](const Value& a) { return t.open(a); });
    g.handle("scene_save", [t](const Value& a) { return t.save(a); });
    g.handle("scene_undo", [t](const Value&) { return t.step(true); });
    g.handle("scene_redo", [t](const Value&) { return t.step(false); });
    return g;
}

}  // namespace mason::editor::agent
