#include "model/animation_document.hpp"

#include "model/model_file.hpp"
#include "model/native_history.hpp"

#include <algorithm>
#include <span>

namespace mason::editor {

namespace {

using Clip = Handle<cm_clip, cm_clip_destroy>;
using Bytes = Handle<cc_bytes, cc_bytes_destroy>;

constexpr float kNewFps = 30, kNewDuration = 1;
constexpr int kDeepest = 5;  // folders below the project's, where a model that is only named is looked for

[[noreturn]] void refused() { throw std::runtime_error(cm_last_error()); }

const Array& list_of(const Value& v) {
    static const Array none;
    return v.array() ? *v.array() : none;
}

float number(const Value& v, double fallback = 0) { return static_cast<float>(v.as_number(fallback)); }

AnimationState::Vector vector_of(const Value& v) { return {number(v.at_pointer("/0")), number(v.at_pointer("/1")), number(v.at_pointer("/2"))}; }

// [[time, value], ...]
std::vector<AnimationState::Key> keys_of(const Value& v) {
    std::vector<AnimationState::Key> out;
    for (const Value& k : list_of(v)) out.push_back({number(k.at_pointer("/0")), number(k.at_pointer("/1"))});
    return out;
}

std::vector<std::string> texts(const Value& v) {
    std::vector<std::string> out;
    for (const Value& s : list_of(v)) out.push_back(s.as_string());
    return out;
}

// JSON without the space between its parts.
std::string on_one_line(const std::string& json) {
    std::string out;
    bool quoted = false, escaped = false;
    for (const char c : json) {
        if (quoted || !(c == ' ' || c == '\n' || c == '\t' || c == '\r')) out += c;
        if (c == '"' && !escaped) quoted = !quoted;
        escaped = quoted && c == '\\' && !escaped;
    }
    return out;
}

std::string text_of(const Bytes& b) {
    if (!b) refused();
    return {reinterpret_cast<const char*>(cc_bytes_data(b.get())), static_cast<std::size_t>(cc_bytes_size(b.get()))};
}

Clip read_clip(const std::string& bytes) {
    Clip clip(cm_clip_read(reinterpret_cast<const std::uint8_t*>(bytes.data()), static_cast<std::int64_t>(bytes.size()), nullptr));
    if (!clip) refused();
    return clip;
}

bool is_character(const fs::path& file) { return lower(to_utf8(file.extension())) == CharacterDocument::kExtension; }

// The file a clip means: absolute, beside it, in the project; or, a name alone, a model of that name anywhere in the project.
fs::path find_model(const std::string& reference, const std::string& clip, const fs::path& folder, const fs::path& project, const Contributions& known) {
    if (reference.empty()) throw ModelWanted(clip + " names no model (modelRef): choose the model to animate");
    const fs::path named = from_utf8(reference);
    std::error_code ec;
    if (named.is_absolute() && fs::is_regular_file(named, ec)) return normalized(named);
    for (const fs::path& place : {folder, project}) {
        if (!place.empty() && !named.is_absolute() && fs::is_regular_file(place / named, ec)) return normalized(place / named);
    }
    std::vector<fs::path> found;
    if (!project.empty()) {
        for (fs::recursive_directory_iterator it(project, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            if (it.depth() >= kDeepest) it.disable_recursion_pending();
            const fs::path& p = it->path();
            if (to_utf8(p.stem()) == reference && (is_character(p) || ModelFile::can_open(p, known)) && it->is_regular_file(ec)) found.push_back(p);
        }
    }
    if (found.empty()) throw ModelWanted("model '" + reference + "' of " + clip + " not found: choose the model to animate");
    return normalized(*std::ranges::min_element(found));
}

}  // namespace

const AnimationState::Effector* AnimationState::effector(std::string_view wanted) const {
    const auto it = std::ranges::find(effectors, wanted, &Effector::name);
    return it == effectors.end() ? nullptr : &*it;
}

AnimationDocument::AnimationDocument(const Source& source, const fs::path& model, const fs::path& project, const Contributions& known)
    : Document(source.name) {
    if (!source.file.empty()) {
        read_ = read(source.file);
        folder_ = read_from_ = path().parent_path();
    } else {
        read_ = source.bytes;
    }
    const bool made = source.file.empty() && read_.empty();
    const Clip start = made ? Clip(cm_clip_create()) : read_clip(read_);
    if (made) {
        cm_header h{};
        if (!start || cm_clip_header_get(start.get(), &h) < 0) refused();
        h.fps = kNewFps;
        h.duration = kNewDuration;
        if (cm_clip_header_set(start.get(), &h) < 0 || cm_clip_set_string(start.get(), CM_FIELD_NAME, source.name.c_str()) < 0) refused();
    }
    own_model_ = model.empty();
    model_path_ = own_model_ ? find_model(cm_clip_get_string(start.get(), CM_FIELD_MODEL_REF), source.file.empty() ? source.name : to_utf8(source.file.filename()), folder_, project, known) : normalized(model);
    try {
        model_ = std::make_shared<CharacterDocument>(model_path_, project, known);
    } catch (const std::exception& e) {
        throw std::runtime_error(to_utf8(model_path_.filename()) + ": " + e.what());
    }
    // Only a character file has roles that somebody gave.
    session_.reset(cm_author_create(start.get(), model_->rig(), is_character(model_path_) ? model_->definition() : nullptr));
    if (!session_) refused();
    read_as_ = written();
    history_ = std::make_unique<AnimationHistory>(session_.get());
}

std::shared_ptr<const AnimationState> AnimationDocument::state() const {
    const std::int64_t now = revision();
    if (state_ && now == revision_) return state_;
    std::string error;
    const auto parsed = parse_json(cm_author_view(session_.get()), &error);
    if (!parsed) throw std::runtime_error(error);
    const Value& v = *parsed;
    auto s = std::make_shared<AnimationState>();
    s->name = v["name"].as_string();
    s->model = v["modelRef"].as_string();
    s->fps = number(v["fps"], 30);
    s->duration = number(v["duration"], 1);
    s->loop = v["loop"].as_bool(false);
    const Value& plays = v["clipLayer"];
    s->overlay = plays["type"].as_string() == "OVERLAY";
    s->fade_in = number(plays["fadeIn"], 0.1);
    s->fade_out = number(plays["fadeOut"], 0.1);
    s->priority = static_cast<int>(plays["priority"].as_integer(0));
    s->mask = texts(plays["mask"]);
    s->root_joint = v["rootMotion"]["joint"].as_string();
    s->root_axes = texts(v["rootMotion"]["axes"]);
    s->reference = v["additive"]["reference"].as_string("none");
    s->reference_time = number(v["additive"]["time"]);
    for (const Value& l : list_of(v["layers"])) {
        AnimationState::Layer layer;
        layer.name = l["name"].as_string();
        layer.additive = l["mode"].as_string() == "additive";
        layer.mute = l["mute"].as_bool(false);
        layer.solo = l["solo"].as_bool(false);
        layer.passthrough = l["passthrough"].as_bool(true);
        layer.mesh_space = l["meshSpace"].as_bool(false);
        layer.weight = number(l["weight"], 1);
        for (const Value& m : list_of(l["mask"])) {
            layer.mask.push_back({m["joint"].as_string(), m["role"].as_string(), number(m["weight"], 1), m["branch"].as_bool(true)});
        }
        layer.weights = keys_of(l["weightKeys"]);
        for (const Value& t : list_of(l["tracks"])) {
            AnimationState::Track track;
            const std::string role = t["role"].as_string(), joint = t["joint"].as_string();
            track.target = role.empty() ? joint : "role:" + role;
            const std::string* const its = role.empty() ? &joint : model_->state()->joint_of(role);
            track.joint = its ? model_->joint_index(*its) : -1;
            track.label = role.empty() ? t["name"].as_string() : track.target;
            if (track.label.empty()) track.label = joint;
            for (const Value& k : list_of(t["keys"])) track.keys.push_back(number(k));
            layer.tracks.push_back(std::move(track));
        }
        for (const Value& m : list_of(l["morphs"])) layer.shapes.push_back({m["name"].as_string(), keys_of(m["keys"])});
        s->layers.push_back(std::move(layer));
    }
    for (const Value& e : list_of(v["effectors"])) {
        AnimationState::Effector effector{e["name"].as_string(), e["kind"].as_string(), {}};
        for (const Value& k : list_of(e["keys"])) {
            AnimationState::EffectorKey key{number(k["time"]), number(k["weight"], 1), vector_of(k["pos"]), {}, {}};
            if (k.find("rot")) key.rotation = vector_of(k["rot"]);
            if (k.find("pole")) key.pole = vector_of(k["pole"]);
            effector.keys.push_back(key);
        }
        s->effectors.push_back(std::move(effector));
    }
    for (const Value& n : list_of(v["notifies"])) {
        s->notifies.push_back({n["name"].as_string(), n.find("payload") ? on_one_line(write_json(n["payload"])) : "", number(n["time"]), number(n["duration"])});
    }
    for (const Value& m : list_of(v["markers"])) s->markers.push_back({m["name"].as_string(), number(m["time"])});
    for (const Value& c : list_of(v["curves"])) s->curves.push_back({c["name"].as_string(), keys_of(c["keys"])});
    revision_ = now;
    return state_ = std::move(s);
}

void AnimationDocument::edit(const std::string& label, const std::string& merge_key, Array operations) {
    const std::string json = write_json(std::move(operations));
    if (cm_author_apply(session_.get(), json.data(), static_cast<std::int64_t>(json.size()), label.c_str(), merge_key.c_str()) < 0) refused();
}

AnimationDocument::Local AnimationDocument::layer_value(int layer, int joint, float time) const {
    Local out{};
    if (cm_author_layer_value(session_.get(), layer, joint, time, out.data()) < 0) refused();
    return out;
}

// --- Edits that are more than an operation ---

namespace {

Value list(std::span<const float> v) {
    Array out;
    for (const float f : v) out.emplace_back(f);
    return out;
}

}  // namespace

void AnimationDocument::key(int layer, int joint, float time) {
    const Local v = layer_value(layer, joint, time);
    const auto& j = model_->joints().at(static_cast<std::size_t>(joint));
    const std::span all(v);
    edit("key " + j.label(), {},
         {operation("key", {{"layer", state()->layers.at(static_cast<std::size_t>(layer)).name}, {"joint", j.id}, {"time", time},
                            {"pos", list(all.first(3))}, {"rot", list(all.subspan(3, 3))}, {"scale", list(all.last(3))}})});
}

std::string AnimationDocument::add_layer(const std::string& name, bool additive) {
    const auto s = state();
    std::string made = name;
    for (std::size_t i = s->layers.size(); made.empty(); ++i) {
        std::string next = (additive ? "Additive " : "Layer ") + std::to_string(i);
        if (!std::ranges::contains(s->layers, next, &AnimationState::Layer::name)) made = std::move(next);
    }
    if (std::ranges::contains(s->layers, made, &AnimationState::Layer::name)) throw std::runtime_error("There is a layer " + made);
    edit("add layer " + made, {}, {operation("layer", {{"name", made}, {"mode", additive ? "additive" : "override"}})});
    return made;
}

// Where parts hang between the bones, one of them often lies on the joint of the next bone: no limb bends there.
int AnimationDocument::above(int joint) const {
    const auto& joints = model_->joints();
    if (joint < 0) return -1;
    const auto& from = joints[static_cast<std::size_t>(joint)];
    int up = from.parent;
    while (from.bone && up >= 0 && !joints[static_cast<std::size_t>(up)].bone) up = joints[static_cast<std::size_t>(up)].parent;
    return up;
}

bool AnimationDocument::has_limb(int end) const { return above(above(end)) >= 0; }

std::string AnimationDocument::add_limb(int end) {
    if (!has_limb(end)) throw std::runtime_error("A limb needs two joints above its end");
    const auto& joints = model_->joints();
    const auto& last = joints[static_cast<std::size_t>(end)];
    const auto& middle = joints[static_cast<std::size_t>(above(end))];
    const auto& upper = joints[static_cast<std::size_t>(above(above(end)))];
    const std::string name = "IK " + last.label();
    edit("add effector", {}, {operation("effector", {{"name", name}, {"kind", "twoBone"}, {"upper", upper.id}, {"mid", middle.id}, {"end", last.id}})});
    return name;
}

std::string AnimationDocument::add_look_at(int joint) {
    const auto& j = model_->joints().at(static_cast<std::size_t>(joint));
    const std::string name = "Aim " + j.label();
    edit("add look-at", {}, {operation("effector", {{"name", name}, {"kind", "aim"}, {"joints", Array{j.id}}, {"axis", Array{0, 0, -1}}})});
    return name;
}

void AnimationDocument::bake(const cm_clip* source, cc_retargeter* way, const std::string& layer) {
    if (cm_author_import_retarget(session_.get(), source, way, state()->fps, layer.c_str()) < 0) refused();
}

// --- Its file ---

std::string AnimationDocument::title() const {
    const std::string name = path().empty() ? state()->name : "";
    return name.empty() ? Document::title() : name;
}

std::string AnimationDocument::written() const { return text_of(Bytes(cm_author_write(session_.get()))); }

std::string AnimationDocument::clip() const {
    std::string now = written();
    return !read_.empty() && now == read_as_ ? read_ : now;
}

std::string AnimationDocument::model_reference() const {
    const fs::path relative = folder_.empty() ? fs::path() : model_path_.lexically_relative(folder_);
    if (relative.empty() || std::ranges::count(relative, fs::path("..")) > 2) return to_utf8(model_path_);
    return with_slashes(relative);
}

std::string AnimationDocument::bytes() const {
    const std::string now = written();
    if (own_model_ && !read_.empty() && now == read_as_ && folder_ == read_from_) return read_;
    // Where its model lies is no edit.
    const std::string reference = model_reference();
    if (state()->model == reference) return now;
    const Clip named = read_clip(now);
    if (cm_clip_set_string(named.get(), CM_FIELD_MODEL_REF, reference.c_str()) < 0) refused();
    return text_of(Bytes(cm_clip_write(named.get())));
}

SaveResult AnimationDocument::save_as(const fs::path& file, std::string* error) {
    const fs::path before = std::exchange(folder_, normalized(file).parent_path());
    const SaveResult r = Document::save_as(file, error);
    if (r != SaveResult::saved) folder_ = before;
    return r;
}

}  // namespace mason::editor
