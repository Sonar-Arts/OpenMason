#include "uidoc/graph_session.hpp"

#include "vocabulary.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

const std::string& checked_id(const std::string& id) {
    if (!author::is_part_id(id)) throw std::invalid_argument("'" + id + "' is not a part id (lowercase, digits, _ - /)");
    return id;
}

ArchivePtr with_empty(const ArchivePtr& document, const std::string& graph) {
    if (document->graphs.contains(graph)) return document;
    auto out = std::make_shared<author::Archive>(*document);
    out->graphs[graph].id = graph;
    return out;
}

bool same(const author::Graph& a, const author::Graph& b) { return author::write_graph(a, ui::Form::kFull) == author::write_graph(b, ui::Form::kFull); }

}  // namespace

GraphSession::GraphSession(ArchivePtr document, std::string graph, author::DocumentSource source)
    : id_(checked_id(graph)), begun_(document->graphs.contains(id_) ? "" : id_), source_(std::move(source)), now_(with_empty(document, id_)), saved_(now_) {}

ArchivePtr GraphSession::edited() const {
    const auto g = begun_.empty() ? now_->graphs.end() : now_->graphs.find(begun_);
    if (g == now_->graphs.end() || now_->editor.contains(author::layout_entry(begun_))) return now_;
    author::Graph empty;
    empty.id = begun_;
    if (!same(g->second, empty)) return now_;
    auto out = std::make_shared<author::Archive>(*now_);
    out->graphs.erase(begun_);
    return out;
}

void GraphSession::mark_saved() {
    saved_ = now_;
    if (edited() == now_) begun_.clear();  // from here on it is the document's, also when it is emptied
}

// --- The graph --------------------------------------------------------------------------------------------

const author::GraphEnvironment& GraphSession::environment() const {
    if (env_of_ == now_) return *env_;
    // Edits here change nothing else that graphs see.
    if (!env_ || env_of_->scripts != now_->scripts) env_ = author::graph_environment(*now_, source_);
    env_->document = now_.get();
    env_of_ = now_;
    return *env_;
}

const GraphSession::Editor& GraphSession::ask() const {
    environment();
    if (!editor_ || editor_of_ != now_ || editor_graph_ != id_) {
        const auto layout = now_->editor.find(author::layout_entry(id_));
        editor_.emplace(graph(), layout == now_->editor.end() ? author::GraphLayout() : author::read_layout(layout->second.text()), &*env_);
        editor_of_ = now_;
        editor_graph_ = id_;
    }
    return *editor_;
}

bool GraphSession::has_body(std::string_view body) const { return body.empty() || std::ranges::find(graph().functions, body, &author::GraphFunction::id) != graph().functions.end(); }

namespace {
const author::GraphFunction& function_of(const author::Graph& g, std::string_view body) {
    const auto f = std::ranges::find(g.functions, body, &author::GraphFunction::id);
    if (f == g.functions.end()) throw std::invalid_argument("graph " + g.id + " has no function " + std::string(body));
    return *f;
}
}  // namespace

const std::vector<author::GraphNode>& GraphSession::nodes(std::string_view body) const { return body.empty() ? graph().nodes : function_of(graph(), body).nodes; }
const std::vector<author::GraphEdge>& GraphSession::edges(std::string_view body) const { return body.empty() ? graph().edges : function_of(graph(), body).edges; }

const author::GraphNode* GraphSession::node(std::string_view body, std::string_view id) const {
    const std::vector<author::GraphNode>& all = nodes(body);
    const auto n = std::ranges::find(all, id, &author::GraphNode::id);
    return n == all.end() ? nullptr : &*n;
}

std::vector<author::GraphGroup> GraphSession::groups_of(std::string_view body, std::string_view node) const {
    std::vector<author::GraphGroup> out;
    for (const author::GraphGroup& g : layout().groups) {
        if (g.function == body && std::ranges::find(g.nodes, node) != g.nodes.end()) out.push_back(g);
    }
    return out;
}

author::Ports GraphSession::ports_of(std::string_view body, const author::PaletteEntry& entry) const {
    const author::NodeKind* const kind = author::node_kind(entry.kind);
    if (kind == nullptr) return {};
    author::GraphNode n;
    n.id = "probe";
    n.kind = entry.kind;
    n.kind_version = kind->version;
    n.props = entry.props;
    try {
        return kind->ports_of({environment(), graph(), body.empty() ? nullptr : &function_of(graph(), body)}, n);
    } catch (const std::invalid_argument&) {
        return {};
    }
}

// --- Steps ------------------------------------------------------------------------------------------------

void GraphSession::take(Editor& e, const std::string& merge) {
    if (e.label.empty()) return;
    const std::string entry = author::layout_entry(id_);
    std::optional<author::Bytes> annotations;
    if (const auto at = now_->editor.find(entry); at != now_->editor.end()) annotations = at->second;
    const std::optional<author::Bytes> before = annotations;
    if (e.annotated) annotations = e.layout.empty() ? std::nullopt : std::optional(author::Bytes(author::write_layout(e.layout)));
    if (annotations == before && same(e.graph, graph())) return;
    auto next = std::make_shared<author::Archive>(*now_);
    next->graphs.insert_or_assign(id_, std::move(e.graph));
    if (annotations) next->editor.insert_or_assign(entry, *annotations);
    else next->editor.erase(entry);
    push(std::move(e.label), std::move(next), merge, id_);
}

void GraphSession::push(std::string label, ArchivePtr next, const std::string& merge, const std::string& graph_after) {
    if (!merge.empty() && !undo_.empty() && undo_.back().merge == merge && undo_.back().graph_after == id_) {
        undo_.back().label = std::move(label);
        undo_.back().after = next;
    } else {
        undo_.push_back({std::move(label), now_, next, merge, id_, graph_after});
        if (undo_.size() > kMost) undo_.pop_front();
    }
    redo_.clear();
    now_ = std::move(next);
}

void GraphSession::end_drag() {
    if (!undo_.empty()) undo_.back().merge.clear();
}

void GraphSession::switch_graph(const std::string& id) {
    checked_id(id);
    end_drag();
    if (!now_->graphs.contains(id)) push("New graph " + id, with_empty(now_, id), "", id);
    id_ = id;
}

bool GraphSession::undo() {
    if (undo_.empty()) return false;
    Step s = std::move(undo_.back());
    undo_.pop_back();
    now_ = s.before;
    if (now_->graphs.contains(s.graph_before)) id_ = s.graph_before;
    redo_.push_back(std::move(s));
    return true;
}

bool GraphSession::redo() {
    if (redo_.empty()) return false;
    Step s = std::move(redo_.back());
    redo_.pop_back();
    now_ = s.after;
    if (now_->graphs.contains(s.graph_after)) id_ = s.graph_after;
    undo_.push_back(std::move(s));
    return true;
}

// --- Checks and code --------------------------------------------------------------------------------------

const std::vector<author::GraphDiagnostic>& GraphSession::diagnostics() const {
    if (checked_ != now_ || checked_graph_ != id_) {
        diagnostics_ = author::validate_graph(graph(), environment());
        author::errors_first(diagnostics_);
        checked_ = now_;
        checked_graph_ = id_;
    }
    return diagnostics_;
}

author::CompiledGraph GraphSession::compile(bool debug) const { return author::compile_graph(graph(), environment(), debug); }

std::vector<author::GraphDiagnostic> GraphSession::convert_to_script(const std::string& module) {
    if (!author::is_part_id(module)) throw std::invalid_argument("'" + module + "' is not a part id");
    if (now_->scripts.contains(module)) throw std::invalid_argument("scripts/" + module + ".lua exists");
    author::CompiledGraph c = compile(false);
    if (!c.lua) {
        std::erase_if(c.diagnostics, [](const author::GraphDiagnostic& d) { return !d.is_error(); });
        return c.diagnostics;
    }
    auto next = std::make_shared<author::Archive>(*now_);
    next->scripts.emplace(module, author::graph_script(c));
    push("Convert " + id_ + " to script", std::move(next), "", id_);
    return {};
}

std::string_view severity_name(const author::GraphDiagnostic& d) {
    constexpr std::string_view kNames[] = {"ERROR", "WARNING", "INFO"};
    return kNames[static_cast<int>(d.severity)];
}

std::string to_text(const author::GraphDiagnostic& d, std::string_view graph) {
    return std::string(severity_name(d)) + " " + std::string(d.code) + " " + author::location(graph, d) + ": " + d.message;
}

}  // namespace mason::editor::uidoc
