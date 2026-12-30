#include "script/anim_commands.hpp"

#include "script/part_mesh.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::script {

namespace {

constexpr float kSameTime = 1e-4f;
constexpr std::string_view kEasings[] = {"LINEAR", "EASE_IN", "EASE_OUT", "EASE_IN_OUT", "STEP"};  // CR_EASE_*

void check(std::int32_t rc, const char* what) {
    if (rc < CM_OK) throw std::runtime_error(std::string(what) + ": " + cm_last_error());
}

int easing_of(const Text& name) {
    if (!name || blank(*name)) return CR_EASE_LINEAR;
    const auto at = std::ranges::find(kEasings, upper(trimmed(*name)));
    if (at == std::end(kEasings)) throw CommandError("Unknown easing '" + *name + "'", "valid: linear, ease_in, ease_out, ease_in_out, step");
    return static_cast<int>(at - std::begin(kEasings));
}

void need_time(const Number& n, const char* what) {
    if (n && *n < 0) throw CommandError(std::string(what) + " must be >= 0, got " + shown(*n));
}

Vec3 three(const float* v) { return {v[0], v[1], v[2]}; }
Value listed(const Vec3& v) { return numbers(std::span<const float>(v)); }

}  // namespace

cm_header AnimCommands::Clip::header() const {
    cm_header h{};
    check(cm_clip_header_get(clip.get(), &h), "header");
    return h;
}

void AnimCommands::Clip::set(const cm_header& h) const { check(cm_clip_header_set(clip.get(), &h), "setHeader"); }

const AnimCommands::Clip& AnimCommands::clip(const Text& given) const {
    const std::string& name = given && !blank(*given) ? *given : current_;
    if (name.empty()) throw CommandError("no clip exists yet", "create one first: anim_clip / om.anim.clip(name, duration=..)");
    const auto at = std::ranges::find(clips_, name, &Clip::name);
    if (at != clips_.end()) return *at;
    std::string known;
    for (const Clip& c : clips_) known += (known.empty() ? "" : ", ") + c.name;
    throw CommandError("No clip '" + name + "'. Known clips: " + known, "clip names come from anim_clip / om.anim.clip");
}

AnimCommands::Joint AnimCommands::joint(const Text& given) const {
    if (!given || blank(*given)) throw CommandError("joint (part or bone) name is required");
    std::vector<Joint> parts, bones;
    for (int i = 0; i < med_part_count(model_); ++i) {
        med_part p{};
        if (med_part_at(model_, i, &p) != MED_OK) refuse();
        parts.push_back({p.id, p.name ? p.name : "", false, three(p.position), three(p.rotation), three(p.scale)});
    }
    for (int i = 0; i < med_bone_count(model_); ++i) {
        co_bone b{};
        if (med_bone_at(model_, i, &b) != MED_OK) refuse();
        bones.push_back({b.id ? b.id : "", b.name ? b.name : "", true, three(b.pos), three(b.rot)});
    }
    for (const auto* const all : {&parts, &bones}) {
        auto at = std::ranges::find(*all, *given, &Joint::id);
        if (at == all->end()) at = std::ranges::find(*all, *given, &Joint::name);
        if (at != all->end()) return *at;
    }
    std::string known;
    int left = 20;
    for (const auto* const all : {&parts, &bones}) {
        for (const Joint& j : *all) {
            if (left-- > 0) known += (known.empty() ? "" : ", ") + j.name;
        }
    }
    throw CommandError("No part or bone '" + *given + "' (known: " + known + ")", "animation tracks bind to the model's parts and bones");
}

std::string AnimCommands::create(const Text& name, const Number& duration, const Number& fps, const Flag& loop) {
    if (!name || blank(*name)) throw CommandError("clip name is required");
    if (std::ranges::contains(clips_, *name, &Clip::name)) {
        throw CommandError("A clip named '" + *name + "' already exists in this run", "clip names identify the clip in later anim ops; pick a unique name");
    }
    Clip made{*name, Handle<cm_clip, cm_clip_destroy>(cm_clip_create())};
    if (!made.clip) throw std::runtime_error(std::string("create: ") + cm_last_error());
    check(cm_clip_set_string(made.clip.get(), CM_FIELD_NAME, name->c_str()), "setString");
    made.set({fps.value_or(30.0f), duration.value_or(1.0f), loop.value_or(true), 1, 0.1f, 0.1f, 0});
    clips_.push_back(std::move(made));
    current_ = *name;

    Object op{{"name", *name}};
    if (duration) op.emplace_back("duration", number(*duration));
    if (fps) op.emplace_back("fps", number(*fps));
    if (loop) op.emplace_back("loop", *loop);
    trace_.note("anim_clip", std::move(op));
    return *name;
}

void AnimCommands::key(const Text& given, const Text& target, float time, const Vector& position, const Vector& rotation, const Vector& scale, const Text& easing) {
    const Clip& c = clip(given);
    const Joint j = joint(target);
    const float duration = c.header().duration;
    if (time < 0) throw CommandError("keyframe time must be >= 0, got " + shown(time));
    if (time > duration + kSameTime) {
        throw CommandError("keyframe time " + shown(time) + " is past clip '" + c.name + "' duration " + shown(duration),
                           "extend the clip duration first (anim_clip / om.anim.clip(duration=...))");
    }
    cr_key made{};
    made.time = time;
    made.easing = easing_of(easing);
    const Vec3 at = position.value_or(j.position), turned = rotation.value_or(j.rotation), size = scale.value_or(j.scale);
    std::ranges::copy(at, made.pos);
    std::ranges::copy(turned, made.rot_deg);
    std::ranges::copy(size, made.scale);

    std::vector<cr_key> keys;
    for (std::int32_t t = 0; t < cm_clip_track_count(c.clip.get()); ++t) {
        const char *id = nullptr, *name = nullptr, *role = nullptr;
        std::int32_t bone = 0, count = 0;
        check(cm_clip_track_get(c.clip.get(), t, &id, &name, &role, &bone, &count), "tracks");
        if (*role || j.id != id) continue;
        keys.resize(static_cast<std::size_t>(count));
        cm_clip_track_keys(c.clip.get(), t, keys.data(), count);
    }
    std::erase_if(keys, [&](const cr_key& k) { return std::fabs(k.time - time) <= kSameTime; });
    keys.push_back(made);
    std::ranges::stable_sort(keys, {}, &cr_key::time);
    check(cm_clip_track_set(c.clip.get(), j.id.c_str(), j.name.c_str(), nullptr, j.bone, keys.data(), static_cast<std::int32_t>(keys.size())), "setTrack");

    Object op{{"clip", c.name}, {"part", j.name}, {"time", number(time)}, {"position", listed(at)}, {"rotation", listed(turned)}, {"scale", listed(size)}};
    if (made.easing != CR_EASE_LINEAR) op.emplace_back("easing", kEasings[made.easing]);
    trace_.note("anim_key", std::move(op));
}

void AnimCommands::layer(const Text& given, const Text& type, const std::optional<std::vector<std::string>>& mask, const Number& fade_in, const Number& fade_out,
                         const Whole& priority) {
    const Clip& c = clip(given);
    if (!type && !mask && !fade_in && !fade_out && !priority) throw CommandError("pass at least one of type, mask, fade_in, fade_out, priority");
    need_time(fade_in, "fade_in");
    need_time(fade_out, "fade_out");
    Object op{{"clip", c.name}};
    if (type) {
        const std::string wanted = upper(trimmed(*type));
        if (wanted != "BASE" && wanted != "OVERLAY") {
            throw CommandError("Unknown layer type '" + *type + "'", "valid: base (drives the whole model), overlay (owns only its masked parts)");
        }
        check(cm_clip_set_string(c.clip.get(), CM_FIELD_LAYER_TYPE, wanted.c_str()), "setString");
        op.emplace_back("type", wanted);
    }
    if (mask) {
        std::vector<std::string> names;  // a mask goes by names
        for (const std::string& m : *mask) names.push_back(joint(m).name);
        std::vector<const char*> pointers;
        for (const std::string& n : names) pointers.push_back(n.c_str());
        check(cm_clip_mask_set(c.clip.get(), pointers.empty() ? nullptr : pointers.data(), static_cast<std::int32_t>(pointers.size())), "setMask");
        op.emplace_back("mask", Array(names.begin(), names.end()));
    }
    cm_header h = c.header();
    h.has_layer = 1;
    h.fade_in = fade_in.value_or(h.fade_in);
    h.fade_out = fade_out.value_or(h.fade_out);
    h.priority = priority.value_or(h.priority);
    c.set(h);
    if (fade_in) op.emplace_back("fade_in", number(*fade_in));
    if (fade_out) op.emplace_back("fade_out", number(*fade_out));
    if (priority) op.emplace_back("priority", *priority);
    trace_.note("anim_layer", std::move(op));
}

void AnimCommands::save(const Text& given, const Text& path) {
    const Clip& c = clip(given);
    if (!path || blank(*path)) throw CommandError("save path is required", "e.g. \"idle.omanim\" (relative to the CLI output) or an absolute path");
    if (cm_clip_track_count(c.clip.get()) == 0) throw CommandError("clip '" + c.name + "' has no keyframes to save", "add at least one key before saving");
    fs::path file = from_utf8(lower(*path).ends_with(".omanim") ? *path : *path + ".omanim");
    if (!file.is_absolute()) {
        if (folder_.empty()) throw CommandError("relative save path '" + *path + "' needs a working directory", "live runs have none — use an absolute path");
        file = folder_ / file;
    }
    saves_.emplace_back(c.name, file.lexically_normal());
    trace_.note("anim_save", {{"clip", c.name}, {"path", *path}});
}

Value AnimCommands::info(const Text& given) const {
    const Clip& c = clip(given);
    const cm_header h = c.header();
    const std::int32_t tracks = cm_clip_track_count(c.clip.get());
    int keys = 0;
    for (std::int32_t t = 0; t < tracks; ++t) keys += cm_clip_track_keys(c.clip.get(), t, nullptr, 0);
    return Object{{"name", c.name}, {"duration", number(h.duration)}, {"fps", number(h.fps)}, {"loop", h.loop != 0}, {"tracks", tracks}, {"keyframes", keys}};
}

std::vector<std::string> AnimCommands::write_files() {
    std::vector<std::string> out;
    for (const auto& [name, file] : saves_) {
        const std::string path = to_utf8(file);
        std::error_code e;
        fs::create_directories(file.parent_path(), e);
        if (e) throw CommandError("Cannot create directory for " + path + ": " + e.message());
        const Handle<cc_bytes, cc_bytes_destroy> bytes(cm_clip_write(clip(name).clip.get()));
        std::string error = bytes ? "" : cm_last_error();
        if (!bytes || !write_file(file, {reinterpret_cast<const char*>(cc_bytes_data(bytes.get())), static_cast<std::size_t>(cc_bytes_size(bytes.get()))}, &error)) {
            throw CommandError("Failed to write " + path + ": " + error, "check the directory exists and is writable");
        }
        out.push_back(path);
    }
    saves_.clear();
    return out;
}

}  // namespace mason::editor::script
