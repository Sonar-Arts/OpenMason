#include "model/graph_document.hpp"

#include "model/native_history.hpp"

#include <algorithm>
#include <iterator>
#include <stdexcept>

namespace mason::editor {

namespace {

constexpr const char *kNewName = "New graph", *kNewProfile = "humanoid";

const Value kNothing;

const Array& list_of(const Value& v) {
    static const Array none;
    return v.array() ? *v.array() : none;
}

Value parsed(const char* json) {
    std::string error;
    auto v = parse_json(json, &error);
    if (!v) throw std::runtime_error(error);
    return std::move(*v);
}

// The first of base1, base2, ... that is not taken.
template <typename Taken>
std::string fresh(const std::string& base, const Taken& taken) {
    for (int i = 1;; ++i) {
        if (std::string name = base + std::to_string(i); !taken(name)) return name;
    }
}

template <typename List, typename Member>
auto found(const List& list, std::string_view name, Member member) -> decltype(list.data()) {
    const auto it = std::ranges::find(list, name, member);
    return it == list.end() ? nullptr : &*it;
}

}  // namespace

const GraphState::State* GraphState::Machine::state(std::string_view name) const { return found(states, name, &State::name); }
const GraphState::Node* GraphState::node(std::string_view id) const { return found(nodes, id, &Node::id); }
const GraphState::Machine* GraphState::machine(std::string_view id) const { return found(machines, id, &Machine::id); }

const Value& GraphState::member(std::string_view list, std::string_view name) const {
    for (const Value& v : list_of(file[list])) {
        if (v[list == "nodes" ? "id" : "name"].as_string() == name) return v;
    }
    return kNothing;
}

Value operation(const char* what, Object members, Object more) {
    members.insert(members.begin(), Field{"op", what});
    members.insert(members.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
    return members;
}

GraphDocument::GraphDocument(const fs::path& file) : Document(kNewName) {
    if (file.empty()) {
        doc_.reset(cg_doc_create(kNewName, kNewProfile));
    } else {
        read_ = read(file);
        doc_.reset(cg_doc_read(read_.data(), static_cast<std::int64_t>(read_.size()), nullptr));
    }
    if (!doc_) throw std::runtime_error(cg_last_error());
    if (!file.empty()) read_as_ = cg_doc_json(doc_.get());
    history_ = std::make_unique<GraphHistory>(doc_.get());
}

std::shared_ptr<const GraphState> GraphDocument::state() const {
    const std::int64_t revision = cg_doc_revision(doc_.get());
    if (state_ && revision == revision_) return state_;
    auto s = std::make_shared<GraphState>();
    s->file = parsed(cg_doc_json(doc_.get()));
    const Value view = parsed(cg_doc_view(doc_.get()));
    for (const Value& n : list_of(view["nodes"])) {
        GraphState::Node node{n["id"].as_string(), n["type"].as_string(), n["title"].as_string(), n["x"].as_number(0), n["y"].as_number(0), {},
                              static_cast<int>(n["errors"].as_integer(0))};
        for (const Value& i : list_of(n["inputs"])) node.inputs.push_back({i["at"].as_string(), i["label"].as_string(), i["child"].as_string()});
        s->nodes.push_back(std::move(node));
    }
    if (const Object* machines = view["machines"].object()) {
        for (const auto& [id, m] : *machines) {
            GraphState::Machine machine{id, m["entry"].as_string(), {}, {}};
            for (const Value& k : list_of(m["states"])) {
                machine.states.push_back({k["name"].as_string(), k["node"].as_string(), k["conduit"].as_bool(false), k["x"].as_number(0), k["y"].as_number(0)});
            }
            for (const Value& t : list_of(m["transitions"])) {
                machine.transitions.push_back({t["from"].as_string(), t["to"].as_string(), t["label"].as_string()});
            }
            s->machines.push_back(std::move(machine));
        }
    }
    for (const Value& p : list_of(view["problems"])) {
        s->problems.push_back({p["severity"].as_string(), p["node"].as_string(), p["subject"].as_string(), p["message"].as_string()});
    }
    s->valid = cg_doc_valid(doc_.get()) > 0;
    const Value& preview = view["preview"];
    s->character = preview["character"].as_string();
    if (const Object* slots = preview["slots"].object()) {
        for (const auto& [slot, clip] : *slots) s->clips[slot] = clip.as_string();
    }
    revision_ = revision;
    return state_ = std::move(s);
}

void GraphDocument::edit(const std::string& label, const std::string& merge_key, Array operations) {
    const std::string json = write_json(std::move(operations));
    if (cg_doc_apply(doc_.get(), json.data(), static_cast<std::int64_t>(json.size()), label.c_str(), merge_key.c_str()) < 0) {
        throw std::runtime_error(cg_last_error());
    }
}

std::string GraphDocument::add_node(const std::string& type, double x, double y) {
    std::string id = fresh(type, [s = state()](const std::string& name) { return s->node(name) != nullptr; });
    edit("add " + type, {}, {operation("node", {{"id", id}, {"type", type}}), operation("position", {{"node", id}, {"x", x}, {"y", y}})});
    return id;
}

std::string GraphDocument::add_state(const std::string& machine, bool conduit, double x, double y) {
    const auto s = state();
    const GraphState::Machine* m = s->machine(machine);
    if (!m) throw std::runtime_error("no state machine " + machine);
    std::string name = fresh(conduit ? "conduit" : "state", [m](const std::string& n) { return m->state(n) != nullptr; });
    edit(conduit ? "add conduit" : "add state", {}, {operation("state", {{"machine", machine}, {"name", name}, {"x", x}, {"y", y}}, conduit ? Object{{"conduit", true}} : Object{})});
    return name;
}

void GraphDocument::set_preview(const std::string& character, const std::map<std::string, std::string>& clips) {
    Object slots, preview;
    for (const auto& [slot, clip] : clips) slots.emplace_back(slot, clip);
    if (!character.empty()) preview.emplace_back("character", character);
    preview.emplace_back("slots", std::move(slots));
    edit("preview setup", {}, {operation("editor", {{"key", "preview"}, {"value", std::move(preview)}})});
}

void GraphDocument::set_character(const std::string& path) { set_preview(path, state()->clips); }

void GraphDocument::set_clip(const std::string& slot, const std::string& source) {
    auto clips = state()->clips;
    if (source.empty()) clips.erase(slot);
    else clips[slot] = source;
    set_preview(state()->character, clips);
}

Handle<cg_graph, cg_graph_destroy> GraphDocument::compile() const { return Handle<cg_graph, cg_graph_destroy>(cg_doc_compile(doc_.get())); }

std::string GraphDocument::title() const {
    const std::string name = path().empty() ? state()->file["name"].as_string() : "";
    return name.empty() ? Document::title() : name;
}

std::string GraphDocument::bytes() const {
    std::string now = cg_doc_json(doc_.get());
    return !read_as_.empty() && now == read_as_ ? read_ : now;
}

}  // namespace mason::editor
