#include "model/graph_preview.hpp"

#include "core/log.hpp"
#include "plugin/source.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace mason::editor {

namespace {

constexpr std::string_view kInModel = "model:", kInFile = "file:", kClipExtension = ".omanim";
constexpr std::size_t kMostHeard = 30;

int checked(int result) {
    if (result < 0) throw std::runtime_error(cg_last_error());
    return result;
}

Handle<cm_clip, cm_clip_destroy> read_clip(const std::string& bytes) {
    Handle<cm_clip, cm_clip_destroy> clip(cm_clip_read(reinterpret_cast<const std::uint8_t*>(bytes.data()), static_cast<std::int64_t>(bytes.size()), nullptr));
    if (!clip) throw std::runtime_error(cm_last_error());
    return clip;
}

// "states/Idle/clip.omanim" is Idle, "clips/Jump.omanim" is Jump.
std::string clip_name(const fs::path& entry) {
    const std::string stem = to_utf8(entry.stem()), folder = to_utf8(entry.parent_path().filename());
    return stem == "clip" && !folder.empty() ? folder : stem;
}

// The parameters that weigh a layer only the character itself sees.
bool weighs_first_person(const GraphState& s, const std::string& parameter) {
    const Array* nodes = s.file["nodes"].array();
    return nodes && std::ranges::any_of(*nodes, [&](const Value& n) {
        const Array* layers = n["layers"].array();
        return layers && std::ranges::any_of(*layers, [&](const Value& l) {
            return l["view"].as_string() == "firstPerson" && l["weightParam"].as_string() == parameter;
        });
    });
}

}  // namespace

const GraphDebug::Node* GraphDebug::node(std::string_view id) const {
    const auto it = std::ranges::find(nodes, id, &Node::id);
    return it == nodes.end() ? nullptr : &*it;
}

// --- Files ---

void GraphPreview::load_character() {
    instance_.reset();
    character_.reset();
    model_clips_.clear();
    skin_.clear();
    world_.clear();
    character_problem_.clear();
    if (seen_->character.empty()) return;
    try {
        character_ = std::make_shared<CharacterDocument>(graph_.file_of(seen_->character), project_, known_);
    } catch (const std::exception& e) {
        character_problem_ = "character " + seen_->character + ": " + e.what();
        return;
    }
    // Any archive with clips in it, whoever's it is.
    const fs::path& model = character_->model_file();
    auto bytes = model.empty() ? std::nullopt : read_file(model);
    std::string error;  // a model that is no archive has none
    const auto archive = bytes ? open_archive(std::move(*bytes), model, &error) : nullptr;
    for (const std::string& entry : archive ? archive->list("") : std::vector<std::string>{}) {
        if (!lower(entry).ends_with(kClipExtension)) continue;
        try {
            model_clips_[clip_name(from_utf8(entry))] = read_clip(archive->read(entry).value_or(""));
        } catch (const std::exception& e) {
            log_warning("{} in {}: {}", entry, to_utf8(model), e.what());
        }
    }
}

const cm_clip* GraphPreview::clip_for(const std::string& source, std::string& problem) {
    if (source.starts_with(kInModel)) {
        const auto it = model_clips_.find(source.substr(kInModel.size()));
        if (it != model_clips_.end()) return it->second.get();
        problem = "The model has no such clip";
    } else if (source.starts_with(kInFile)) {
        const fs::path file = graph_.file_of(source.substr(kInFile.size()));
        std::error_code ec;
        const auto written = fs::last_write_time(file, ec);
        FileClip& known = file_clips_[to_utf8(file)];
        if ((!known.clip && known.problem.empty()) || ec || known.written != written) {
            known = {nullptr, written, {}};
            const auto bytes = read_file(file);
            try {
                if (!bytes) throw std::runtime_error("cannot be read");
                known.clip = read_clip(*bytes);
            } catch (const std::exception& e) {
                known.problem = to_utf8(file.filename()) + ": " + e.what();
            }
        }
        problem = known.problem;
        return known.clip.get();
    }
    return nullptr;
}

std::vector<std::string> GraphPreview::model_clips() const {
    std::vector<std::string> out;
    for (const auto& [name, clip] : model_clips_) out.push_back(name);
    return out;
}

std::string GraphPreview::trouble(const std::string& slot) const {
    const auto it = trouble_.find(slot);
    return it == trouble_.end() ? "" : it->second;
}

int GraphPreview::dropped(const std::string& slot) const {
    const auto it = dropped_.find(slot);
    return it == dropped_.end() ? 0 : it->second;
}

// --- Following the document ---

void GraphPreview::follow() {
    const auto now = graph_.state();
    const bool moved = project_ != graph_.project();
    if (now == seen_ && !moved) return;
    project_ = graph_.project();
    const auto before = std::exchange(seen_, now);
    const auto plays = [](const GraphState& s) {
        Value v = s.file;
        v.erase("editor");  // where things lie on the canvas
        return v;
    };
    const bool other = !before || moved || before->character != now->character;
    if (!other && before->clips == now->clips && plays(*before) == plays(*now)) return;
    remember_states();
    if (other) load_character();
    build();
}

void GraphPreview::restart() {
    states_.clear();
    time_ = 0;
    heard_.clear();
    instance_.reset();
    seen_ = graph_.state();
    project_ = graph_.project();
    if (!character_problem_.empty()) load_character();
    build();
}

void GraphPreview::remember_states() {
    // While the graph has errors nothing runs, and what was remembered before stays.
    if (!instance_) return;
    states_.clear();
    for (const GraphDebug::Node& n : debug().nodes) {
        // One that does not play begins at its entry when it does.
        if (n.active && !n.state.empty()) states_[n.id] = n.state;
    }
}

void GraphPreview::build() {
    instance_.reset();
    compiled_.reset();
    trouble_.clear();
    dropped_.clear();
    stepped_ = false;
    problem_ = !seen_->valid                 ? "the graph has errors (see Problems)"
               : !character_problem_.empty() ? character_problem_
               : !character_                 ? "no preview character"
                                             : "";
    if (!problem_.empty()) return;
    try {
        compiled_ = graph_.compile();
        if (!compiled_) throw std::runtime_error(cg_last_error());
        start();
    } catch (const std::exception& e) {
        problem_ = e.what();
        instance_.reset();
        return;
    }
    return_to_states();
}

void GraphPreview::start() {
    instance_.reset(cg_instance_create(compiled_.get(), character_->rig(), character_->definition(), nullptr));
    if (!instance_) throw std::runtime_error(cg_last_error());
    for (int i = 0; i < cg_graph_slot_count(compiled_.get()); ++i) {
        const std::string slot = cg_graph_slot_name(compiled_.get(), i);
        const auto chosen = seen_->clips.find(slot);
        if (chosen == seen_->clips.end()) continue;
        std::int32_t dropped = 0;
        const cm_clip* clip = clip_for(chosen->second, trouble_[slot]);
        if (clip) checked(cg_instance_bind_slot(instance_.get(), i, clip, &dropped));
        dropped_[slot] = dropped;
        if (dropped > 0) trouble_[slot] = std::to_string(dropped) + " tracks are for roles the character does not have";
    }
    for (int i = 0; i < cg_graph_param_count(compiled_.get()); ++i) {
        const char* name = nullptr;
        checked(cg_graph_param_get(compiled_.get(), i, &name, nullptr));
        apply(name);
    }
}

std::optional<GraphDebug> GraphPreview::rehearse(const std::vector<std::string>& triggers, int steps, float seconds) {
    if (!instance_) return std::nullopt;
    auto instance = std::move(instance_);
    auto skin = skin_, world = world_;
    const float time = std::exchange(time_, 0.f);
    const bool stepped = stepped_;
    std::optional<GraphDebug> out;
    std::string failed;
    try {
        start();
        for (const std::string& t : triggers) fire(t);
        for (int i = 0; i < steps && evaluate(seconds); ++i) time_ += seconds;
        if (instance_) out = debug();
        else failed = std::exchange(problem_, {});
    } catch (const std::exception& e) {
        failed = e.what();
    }
    instance_ = std::move(instance);
    skin_ = std::move(skin), world_ = std::move(world);
    time_ = time, stepped_ = stepped;
    if (!out) throw std::runtime_error(failed);
    return out;
}

void GraphPreview::return_to_states() {
    std::map<std::string, std::string> on_the_way;
    for (const auto& [machine, state] : states_) {
        if (travel(machine, state)) on_the_way[machine] = state;
    }
    // They go one transition a step. One within a state of another plays once that got there, which a blend can put off until
    // time passes: it goes then.
    constexpr int most = 16;
    bool moving = !states_.empty();
    for (int i = 0; i < most && moving && evaluate(0); ++i) {
        const GraphDebug now = debug();
        std::erase_if(on_the_way, [&](const auto& m) { return now.node(m.first)->active && now.node(m.first)->state == m.second; });
        moving = std::ranges::any_of(on_the_way, [&](const auto& m) { return now.node(m.first)->active; });
    }
}

bool GraphPreview::evaluate(float seconds) {
    if (!instance_) return false;
    const auto size = character_->joints().size() * 16;
    skin_.resize(size);
    world_.resize(size);
    if (cg_instance_evaluate(instance_.get(), seconds, nullptr, 0, nullptr, skin_.data(), world_.data(), nullptr) < 0) {
        problem_ = cg_last_error();
        instance_.reset();
        return false;
    }
    return stepped_ = true;
}

bool GraphPreview::step(float seconds) {
    if (!evaluate(seconds)) return false;
    time_ += seconds;
    for (int i = 0; i < cg_instance_notify_count(instance_.get()); ++i) {
        cg_notify n{};
        const char* name = nullptr;
        checked(cg_instance_notify_get(instance_.get(), i, &n, &name, nullptr));
        heard_.emplace_front(time_, name);
    }
    if (heard_.size() > kMostHeard) heard_.resize(kMostHeard);
    return true;
}

// --- Parameters ---

void GraphPreview::apply(const std::string& parameter) {
    if (!instance_) return;
    const int p = cg_graph_param_find(compiled_.get(), parameter.c_str());
    if (p < 0) return;
    const bool full = first_person_ && weighs_first_person(*seen_, parameter);
    const Number v = full ? Number{1, 0} : value(parameter);
    std::int32_t type = 0;
    checked(cg_graph_param_get(compiled_.get(), p, nullptr, &type));
    cg_instance* const i = instance_.get();
    switch (type) {
        case CG_PARAM_FLOAT: checked(cg_instance_set_float(i, p, v[0])); break;
        case CG_PARAM_INT: checked(cg_instance_set_int(i, p, static_cast<int>(std::lround(v[0])))); break;
        case CG_PARAM_BOOL: checked(cg_instance_set_bool(i, p, v[0] != 0)); break;
        case CG_PARAM_VEC2: checked(cg_instance_set_vec2(i, p, v[0], v[1])); break;
        default: break;  // a trigger is fired
    }
}

void GraphPreview::set(const std::string& parameter, const Number& value) {
    values_[parameter] = value;
    apply(parameter);
}

GraphPreview::Number GraphPreview::value(const std::string& parameter) const {
    if (const auto it = values_.find(parameter); it != values_.end()) return it->second;
    const auto s = graph_.state();
    const Value& own = s->member("parameters", parameter)["default"];
    if (const bool* b = own.boolean()) return {*b ? 1.f : 0.f, 0};
    if (const Array* a = own.array(); a && a->size() == 2) return {static_cast<float>((*a)[0].as_number(0)), static_cast<float>((*a)[1].as_number(0))};
    return {static_cast<float>(own.as_number(0)), 0};
}

GraphPreview::Number GraphPreview::given(const std::string& parameter) const {
    const auto it = values_.find(parameter);
    return it == values_.end() ? Number{} : it->second;
}

void GraphPreview::fire(const std::string& trigger) {
    if (instance_) cg_instance_fire_trigger(instance_.get(), cg_graph_param_find(compiled_.get(), trigger.c_str()));
}

bool GraphPreview::travel(const std::string& machine, const std::string& state) {
    if (!instance_) return false;
    const int m = cg_graph_node_find(compiled_.get(), machine.c_str());
    std::int32_t type = -1;
    if (m < 0 || cg_graph_node_get(compiled_.get(), m, nullptr, &type, nullptr) < 0 || type != CG_NODE_STATE_MACHINE) return false;
    const int s = cg_graph_state_find(compiled_.get(), m, state.c_str());
    return s >= 0 && cg_instance_travel(instance_.get(), m, s) == CG_OK;
}

// --- What it did ---

GraphDebug GraphPreview::debug() const {
    GraphDebug out;
    out.time = time_;
    if (!instance_) return out;
    const cg_graph* const g = compiled_.get();
    const cg_instance* const i = instance_.get();
    std::vector<cg_node_debug> nodes(static_cast<std::size_t>(cg_graph_node_count(g)));
    checked(cg_instance_debug(i, nodes.data()));
    for (std::size_t n = 0; n < nodes.size(); ++n) {
        const int index = static_cast<int>(n);
        const char* id = nullptr;
        std::int32_t type = 0;
        checked(cg_graph_node_get(g, index, &id, &type, nullptr));
        const cg_node_debug& d = nodes[n];
        GraphDebug::Node node{id, (d.flags & CG_DEBUG_ACTIVE) != 0, type == CG_NODE_CLIP, (d.flags & CG_DEBUG_BOUND) != 0, d.influence, d.time, d.progress, {}, {}, {}};
        if (type != CG_NODE_CLIP && type != CG_NODE_SLOT) {
            node.weights.resize(static_cast<std::size_t>(checked(cg_instance_debug_weights(i, index, nullptr, 0))));
            checked(cg_instance_debug_weights(i, index, node.weights.data(), static_cast<std::int32_t>(node.weights.size())));
        }
        if (type == CG_NODE_STATE_MACHINE) {
            std::int32_t now = -1, before = -1;
            checked(cg_instance_state(i, index, &now, &before, &node.blend));
            if (now >= 0) node.state = cg_graph_state_name(g, index, now);
            if (before >= 0) node.previous = cg_graph_state_name(g, index, before);
        }
        out.nodes.push_back(std::move(node));
    }
    for (int n = 0; n < cg_instance_notify_count(i); ++n) {
        cg_notify what{};
        const char* name = nullptr;
        checked(cg_instance_notify_get(i, n, &what, &name, nullptr));
        out.notifies.emplace_back(name);
    }
    for (int c = 0; c < cg_instance_curve_count(i); ++c) out.curves.emplace_back(cg_instance_curve_name(i, c), cg_instance_curve_value(i, c));
    return out;
}

// --- As the character sees itself ---

void GraphPreview::set_first_person(bool on) {
    if (std::exchange(first_person_, on) == on || !instance_) return;
    for (int i = 0; i < cg_graph_param_count(compiled_.get()); ++i) {
        const char* name = nullptr;
        checked(cg_graph_param_get(compiled_.get(), i, &name, nullptr));
        if (weighs_first_person(*seen_, name)) apply(name);
    }
}

bool GraphPreview::pose_first_person(const float* base, std::vector<float>& skin, std::vector<float>& world) const {
    if (!instance_ || !stepped_) return false;
    skin.resize(skin_.size());
    world.resize(world_.size());
    return cg_instance_compose_view(instance_.get(), CG_VIEW_FIRST_PERSON, nullptr, 0, base, skin.data(), world.data(), nullptr) >= 0;
}

}  // namespace mason::editor
