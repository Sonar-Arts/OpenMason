#include "agent/animation_desk.hpp"
#include "agent/args.hpp"
#include "agent/character_desk.hpp"  // need_character_file
#include "agent/json_text.hpp"
#include "agent/loose_args.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::agent {

namespace {

constexpr DocumentWords kWords{"no animation is open: anim_new or anim_open first", "the Animation workspace", "anim_save", "omanim", "Animation"};

// To five digits behind the point.
Value short_list(std::span<const float> v) {
    Array out;
    for (const float f : v) out.push_back(exact(static_cast<float>(std::floor(static_cast<double>(f * 1e5f) + 0.5)) / 1e5f));
    return out;
}

Value parsed(const char* json) { return parse_json(json).value_or(Value()); }

class Animations {
public:
    explicit Animations(const Services& s) : s_(s), main_(s.main) {}

    Reply create(const Value& args) const {
        const auto model = text_of(args, "model");
        if (!model) throw Refusal("'model' (.omo, a plugin's model container, or an .omchar) is required");
        const fs::path file = s_.files.sandbox().existing(*model);
        AnimationDocument::Source start;
        if (const auto name = text_of(args, "name")) start.name = *name;
        if (!args["fps"].is_null()) start.fps = static_cast<float>(loose_number(args["fps"]));
        if (!args["duration"].is_null()) start.duration = static_cast<float>(loose_number(args["duration"]));
        return main_.run([&]() -> Reply {
            AnimationDesk& d = desk();
            const bool discard = flag_or(args, "discard", false);
            if (discard) need_free(d, kWords);
            // As the engine puts it.
            if (!(start.fps > 0 && start.fps <= 1000)) throw Refusal("ops[0] (header): fps must be in (0, 1000]");
            if (!(start.duration >= 0)) throw Refusal("ops[0] (header): duration must be >= 0");
            d.put(d.make(start, file), discard);
            return info();
        });
    }

    Reply open(const Value& args) const {
        const auto path = text_of(args, "path");
        if (!path) throw Refusal("'path' (an .omanim) is required");
        const auto model = text_of(args, "model");
        const fs::path file = s_.files.sandbox().existing(*path), on = model ? s_.files.sandbox().existing(*model) : fs::path();
        return main_.run([&]() -> Reply {
            AnimationDesk& d = desk();
            bool discard = flag_or(args, "discard", false);
            if (discard) need_free(d, kWords);
            if (const auto there = open_already(d, file, discard)) {
                auto& a = static_cast<AnimationDocument&>(*there);
                if (on.empty() || a.model_path() == normalized(on)) return info();
                // On another model it has to be read anew.
                need_saved(a, name_of(a), kWords);
                discard = true;
            }
            d.put(d.make({file, {}, {}}, on), discard);
            return info();
        });
    }

    Reply close(const Value& args) const {
        return main_.run([&]() -> Reply { return closed(desk(), kWords, name_of, flag_or(args, "discard", false)); });
    }

    Reply look() const {
        return main_.run([&]() -> Reply { return info(); });
    }

    Reply pose(const Value& args) const {
        const Value &wanted = args["joints"], &at = args["time"];
        const std::vector<std::string> only = loose_texts(wanted);
        const auto layer = text_of(args, "layer");
        const bool fk_only = flag_or(args, "fk_only", false);
        return main_.run([&]() -> Reply {
            const auto a = need();
            const float t = at.is_null() ? desk().time(*a) : static_cast<float>(loose_number(at));
            const cm_author* const session = a->session();
            const auto& joints = a->model().joints();
            const auto done = [](int result) {
                if (result < 0) throw std::runtime_error(cm_last_error());
            };
            std::vector<float> locals(joints.size() * 9), skin(joints.size() * 16), world(joints.size() * 16);
            done(cm_author_pose(session, t, fk_only ? CM_STAGE_LAYERS : CM_STAGE_FINAL, locals.data()));
            if (cr_rig_pose_locals(a->model().rig(), locals.data(), nullptr, 0, nullptr, skin.data(), world.data(), nullptr) < 0) throw std::runtime_error(cr_last_error());
            int of = -1;
            if (layer) {
                const auto state = a->state();
                for (std::size_t i = 0; i < state->layers.size(); ++i) {
                    if (state->layers[i].name == *layer || (*layer == "base" && i == 0)) of = static_cast<int>(i);
                }
                if (of < 0) throw Refusal("no layer " + *layer);
            }
            Array rows;
            for (std::size_t j = 0; j < joints.size(); ++j) {
                if (!wanted.is_null() && !std::ranges::contains(only, joints[j].id) && !std::ranges::contains(only, joints[j].name)) continue;
                const std::span<const float> own(locals.data() + j * 9, 9);
                Object row{{"joint", joints[j].id}, {"name", joints[j].name}, {"pos", short_list(own.first(3))}, {"rot", short_list(own.subspan(3, 3))}, {"scale", short_list(own.last(3))},
                           {"world", short_list({world.data() + j * 16 + 12, 3})}};
                if (of >= 0) {
                    const AnimationDocument::Local v = a->layer_value(of, static_cast<int>(j), t);
                    const std::span<const float> its(v);
                    row.emplace_back("layerValue", Object{{"pos", short_list(its.first(3))}, {"rot", short_list(its.subspan(3, 3))}, {"scale", short_list(its.last(3))}});
                }
                rows.push_back(std::move(row));
            }
            Object out{{"time", exact(t)}, {"stage", fk_only ? "layers" : "final"}, {"joints", std::move(rows)}, {"handles", without_nulls(parsed(cm_author_handles(session, t)))}};
            std::array<float, 4> way{};
            done(cm_author_root_motion(session, t, way.data()));
            if (std::ranges::any_of(way, [](float f) { return f != 0; })) out.emplace_back("rootMotion", exact(way));
            return out;
        });
    }

    Reply edit(const Value& args) const {
        const Array* const ops = args["ops"].array();
        if (!ops || ops->empty()) throw Refusal("'ops' must be a non-empty array");
        const std::string label = text_of(args, "label").value_or("anim_edit");
        return main_.run([&]() -> Reply {
            const auto a = need();
            need_free(desk(), kWords);
            a->edit(label, {}, *ops);
            a->seal();
            return Object{{"ok", true}, {"applied", a->results()}, {"dirty", a->unsaved()}, {"steps", cm_author_step_count(a->session())}};
        });
    }

    Reply transport(const Value& args) const {
        const std::string action = text_of(args, "action").value_or("");
        const Value& time = args["time"];
        const bool on = loose_flag(args["value"]);
        return main_.run([&]() -> Reply {
            const auto a = need();
            AnimationDesk& d = desk();
            AnimationPlayer& p = d.player(*a);
            if (action == "play") {
                d.play(*a);
            } else if (action == "pause") {
                d.stop(*a);
            } else if (action == "seek") {
                if (time.is_null()) throw Refusal("seek needs 'time'");
                d.stop(*a);
                p.seek(static_cast<float>(loose_number(time)));
            } else if (action == "fk_only") {
                p.joints_only = on;
            } else if (action == "in_place") {
                p.in_place = on;
            } else {
                throw Refusal("action: play, pause, seek, fk_only, in_place");
            }
            return Object{{"ok", true}, {"time", exact(d.time(*a))}, {"playing", p.playing}, {"fkOnly", p.joints_only}, {"inPlace", p.in_place}};
        });
    }

    Reply retarget(const Value& args) const {
        const auto character = text_of(args, "source_character"), clip = text_of(args, "source_clip");
        if (!character || !clip) throw Refusal("'source_character' (.omchar) and 'source_clip' (.omanim) are required");
        const fs::path from = s_.files.sandbox().existing(*character), what = s_.files.sandbox().existing(*clip);
        const std::string layer = text_of(args, "layer").value_or("Retarget");
        return main_.run([&]() -> Reply {
            const auto a = need();
            AnimationDesk& d = desk();
            need_free(d, kWords);
            need_character_file(from);
            RetargetSource(from, what, d.project(), d.known()).bake_onto(*a, layer);
            return Object{{"ok", true}, {"layer", layer}, {"dirty", a->unsaved()}, {"steps", cm_author_step_count(a->session())}};
        });
    }

    Reply save(const Value& args) const {
        if (!s_.animations) throw Refusal("animations are unavailable");
        return save_document(s_, *s_.animations, kWords, [this] { return need(); }, name_of, args);
    }

private:
    AnimationDesk& desk() const {
        if (!s_.animations) throw Refusal("animations are unavailable");
        return *s_.animations;
    }
    std::shared_ptr<AnimationDocument> need() const {
        auto a = desk().animation();
        if (!a) throw Refusal(kWords.none);
        return a;
    }
    static std::string name_of(const Document& d) {
        const std::string& name = static_cast<const AnimationDocument&>(d).state()->name;
        return !name.empty() ? name : d.path().empty() ? "clip" : to_utf8(d.path().stem());
    }

    Value info() const {
        const auto a = need();
        AnimationDesk& d = desk();
        const std::string& model = a->model().state()->name;
        Fields out;
        if (!a->path().empty()) out.add("file", to_utf8(a->path()));
        return out.add("model", model.empty() ? to_utf8(a->model_path().stem()) : model)
            .add("character", lower(to_utf8(a->model_path().extension())) == CharacterDocument::kExtension)
            .add("dirty", a->unsaved())
            .add("time", exact(d.time(*a)))
            .add("playing", d.player(*a).playing)
            .add("clip", without_nulls(parsed(cm_author_view(a->session()))));
    }

    Services s_;
    MainThread& main_;
};

}  // namespace

ToolGroup animation_tools(const Services& s) {
    ToolGroup g = contract_group("animation");
    const Animations a(s);
    g.handle("anim_new", [a](const Value& v) { return a.create(v); });
    g.handle("anim_open", [a](const Value& v) { return a.open(v); });
    g.handle("anim_get_info", [a](const Value&) { return a.look(); });
    g.handle("anim_get_pose", [a](const Value& v) { return a.pose(v); });
    g.handle("anim_edit", [a](const Value& v) { return a.edit(v); });
    g.handle("anim_transport", [a](const Value& v) { return a.transport(v); });
    g.handle("anim_retarget", [a](const Value& v) { return a.retarget(v); });
    g.handle("anim_save", [a](const Value& v) { return a.save(v); });
    g.handle("anim_close", [a](const Value& v) { return a.close(v); });
    return g;
}

}  // namespace mason::editor::agent
