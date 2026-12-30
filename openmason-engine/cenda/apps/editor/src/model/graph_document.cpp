#include "model/graph_document.hpp"

#include "model/native_history.hpp"

#include <algorithm>
#include <iterator>
#include <stdexcept>

namespace mason::editor {

namespace {

constexpr const char *kNewName = "New graph", *kNewProfile = "humanoid";
constexpr std::string_view kInFile = "file:";
constexpr int kMostFoldersUp = 2;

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

struct Preview {
    std::string character;
    std::map<std::string, std::string> clips;
};

Preview preview_of(const Value& file) {
    const Value& v = file["editor"]["preview"];
    Preview p{v["character"].as_string(), {}};
    if (const Object* slots = v["slots"].object()) {
        for (const auto& [slot, clip] : *slots) p.clips[slot] = clip.as_string();
    }
    return p;
}

bool same_file(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return normalized(a) == normalized(b) || fs::equivalent(a, b, ec);
}

void apply(cg_doc* d, const std::string& label, const std::string& merge_key, Array operations) {
    const std::string json = write_json(std::move(operations));
    if (cg_doc_apply(d, json.data(), static_cast<std::int64_t>(json.size()), label.c_str(), merge_key.c_str()) < 0) throw std::runtime_error(cg_last_error());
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

GraphDocument::GraphDocument(const fs::path& file, const fs::path& project) : Document(kNewName) {
    set_project(project);
    if (file.empty()) {
        doc_.reset(cg_doc_create(kNewName, kNewProfile));
    } else {
        read_ = read(file);
        folder_ = normalized(file).parent_path();
        doc_.reset(cg_doc_read(read_.data(), static_cast<std::int64_t>(read_.size()), nullptr));
    }
    begin();
}

GraphDocument::GraphDocument(const New& start, const fs::path& project) : Document(kNewName) {
    set_project(project);
    doc_.reset(cg_doc_create(start.name.c_str(), start.profile.c_str()));
    begin();
}

void GraphDocument::begin() {
    if (!doc_) throw std::runtime_error(cg_last_error());
    if (!read_.empty()) read_as_ = cg_doc_json(doc_.get());
    history_ = std::make_unique<GraphHistory>(doc_.get());
    const auto [character, clips] = preview_of(state()->file);
    kept(character);
    for (const auto& [slot, clip] : clips) {
        if (clip.starts_with(kInFile)) kept(clip.substr(kInFile.size()));
    }
}

std::shared_ptr<const GraphState> GraphDocument::state() const {
    const std::int64_t revision = cg_doc_revision(doc_.get());
    if (state_ && revision == revision_) return state_;
    auto s = std::make_shared<GraphState>();
    s->file = parsed(text().c_str());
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
    Preview preview = preview_of(s->file);
    s->character = std::move(preview.character);
    s->clips = std::move(preview.clips);
    revision_ = revision;
    return state_ = std::move(s);
}

void GraphDocument::edit(const std::string& label, const std::string& merge_key, Array operations) {
    editor::apply(doc_.get(), label, merge_key, std::move(operations));
}

Array GraphDocument::results() const { return list_of(parsed(cg_doc_results(doc_.get()))); }

void GraphDocument::apply(const std::string& label, Array operations) {
    for (Value& o : operations) {
        if (o["op"].as_string() != "editor" || o["key"].as_string() != "preview" || !o["value"].object()) continue;
        const auto [character, clips] = preview_of(Object{{"editor", Object{{"preview", o["value"]}}}});
        const Value preview = kept_preview(character, clips);
        for (const auto& [name, value] : *preview.object()) {
            if (o["value"].find(name)) o.find("value")->set(name, value);
        }
    }
    edit(label, {}, std::move(operations));
}

Value GraphDocument::view() const {
    Value v = parsed(cg_doc_view(doc_.get()));
    if (const Value* const preview = state()->file["editor"].find("preview"); preview && v.find("preview")) v.set("preview", *preview);
    return v;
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
    // Settled, it is what it was: no step.
    if (const auto s = state(); !settled_.empty() && character == s->character && clips == s->clips) return;
    edit("preview setup", {}, {operation("editor", {{"key", "preview"}, {"value", kept_preview(character, clips)}})});
}

Value GraphDocument::kept_preview(const std::string& character, const std::map<std::string, std::string>& clips) {
    Object slots, preview;
    for (const auto& [slot, clip] : clips) slots.emplace_back(slot, clip.starts_with(kInFile) ? std::string(kInFile) + kept(clip.substr(kInFile.size())) : clip);
    if (!character.empty()) preview.emplace_back("character", kept(character));
    preview.emplace_back("slots", std::move(slots));
    return preview;
}

void GraphDocument::set_character(const std::string& path) { set_preview(path, state()->clips); }

void GraphDocument::set_clip(const std::string& slot, const std::string& source) {
    auto clips = state()->clips;
    if (source.empty()) clips.erase(slot);
    else clips[slot] = source;
    set_preview(state()->character, clips);
}

// --- The files of the preview ---

void GraphDocument::set_project(const fs::path& folder) { project_ = folder.empty() ? fs::path() : normalized(folder); }

fs::path GraphDocument::file_of(const std::string& reference) const {
    const fs::path named = from_utf8(reference);
    if (named.is_absolute()) return named;
    std::error_code ec;
    if (const fs::path beside = folder_ / named; !folder_.empty() && fs::exists(beside, ec)) return beside;
    return project_.empty() ? named : project_ / named;
}

std::string GraphDocument::reference_to(const fs::path& file) const {
    const fs::path whole = normalized(file);
    if (folder_.empty()) return to_utf8(whole);
    const bool in_project = !project_.empty() && is_inside(whole, project_);
    if (in_project) {
        // What lies beside the graph is found first: another file there may have the same path.
        std::string named = with_slashes(whole.lexically_relative(project_));
        if (same_file(file_of(named), whole)) return named;
    }
    const fs::path relative = whole.lexically_relative(folder_);
    const bool together = in_project && is_inside(folder_, project_);  // however far apart, they move with the project
    if (relative.empty() || (!together && std::ranges::count(relative, fs::path("..")) > kMostFoldersUp)) return to_utf8(whole);
    return with_slashes(relative);
}

const std::string& GraphDocument::written(const std::string& path) const {
    const auto it = settled_.find(path);
    return it == settled_.end() ? path : it->second;
}

std::string GraphDocument::kept(const std::string& path) {
    if (path.empty()) return path;
    std::string name = path;
    // Taken by a path from another folder: a longer name for the same.
    while (written(name) != path) {
        name.insert(0, "./");
        if (!paths_.contains(name)) settled_[name] = path;
    }
    paths_.insert(name);
    return name;
}

void GraphDocument::settle(const fs::path& folder) {
    const fs::path from = std::exchange(folder_, folder);
    if (from == folder) return;
    std::error_code ec;
    for (const std::string& path : paths_) {
        std::string now = written(path);
        if (from_utf8(now).is_absolute()) {
            if (from.empty()) now = reference_to(from_utf8(now));
        } else {
            folder_ = from;
            const fs::path was = file_of(now);
            folder_ = folder;
            if (was.is_absolute() && fs::exists(was, ec) && !same_file(file_of(now), was)) now = reference_to(was);
        }
        if (now == path) settled_.erase(path);
        else settled_[path] = now;
    }
}

std::string GraphDocument::text() const {
    std::string now = cg_doc_json(doc_.get());
    if (settled_.empty()) return now;
    const Value file = parsed(now.c_str());
    const Value& before = file["editor"]["preview"];
    Value preview = before;
    const auto [character, clips] = preview_of(file);
    if (!character.empty()) preview.set("character", written(character));
    if (!clips.empty()) {
        Value slots = before["slots"];
        for (const auto& [slot, clip] : clips) {
            if (clip.starts_with(kInFile)) slots.set(slot, std::string(kInFile) + written(clip.substr(kInFile.size())));
        }
        preview.set("slots", std::move(slots));
    }
    if (preview == before) return now;
    const Handle<cg_doc, cg_doc_destroy> copy(cg_doc_read(now.data(), static_cast<std::int64_t>(now.size()), nullptr));
    if (!copy) throw std::runtime_error(cg_last_error());
    editor::apply(copy.get(), {}, {}, {operation("editor", {{"key", "preview"}, {"value", std::move(preview)}})});
    return cg_doc_json(copy.get());
}

SaveResult GraphDocument::save_as(const fs::path& file, std::string* error) {
    const fs::path folder = folder_;
    const std::map<std::string, std::string> settled = settled_;
    settle(normalized(file).parent_path());
    const SaveResult r = Document::save_as(file, error);
    if (r != SaveResult::saved) folder_ = folder, settled_ = settled;
    else if (settled_ != settled) state_.reset();
    return r;
}

Handle<cg_graph, cg_graph_destroy> GraphDocument::compile() const { return Handle<cg_graph, cg_graph_destroy>(cg_doc_compile(doc_.get())); }

std::string GraphDocument::title() const {
    const std::string name = path().empty() ? state()->file["name"].as_string() : "";
    return name.empty() ? Document::title() : name;
}

std::string GraphDocument::bytes() const {
    std::string now = text();
    return !read_as_.empty() && now == read_as_ ? read_ : now;
}

}  // namespace mason::editor
