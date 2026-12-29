#include "uidoc/fixtures.hpp"

#include "json.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <stdexcept>

namespace mason::editor::uidoc {

namespace {

const ui::Value& member(const ui::Value& v, std::string_view key) {
    static const ui::Value kNone;
    const ui::Value* f = v.field(key);
    return f == nullptr ? kNone : *f;
}
std::string text(const ui::Value& v) { return v.string() == nullptr ? std::string() : *v.string(); }
double number(const ui::Value& v) { return v.number() == nullptr ? 0 : *v.number(); }

ui::Value wire(const ui::DataState& s) {
    using Kind = ui::DataState::Kind;
    switch (s.kind) {
        case Kind::kReady: return ui::Object{{"ready", s.value}};
        case Kind::kFailed: return ui::Object{{"failed", s.message}};
        case Kind::kLoading: return "loading";
        default: return "missing";
    }
}

ui::Value wire(const ui::ListChange& c) {
    using Kind = ui::ListChange::Kind;
    switch (c.kind) {
        case Kind::kInsert: return ui::Array{"insert", c.index, c.item};
        case Kind::kRemove: return ui::Array{"remove", c.index};
        case Kind::kUpdate: return ui::Array{"update", c.index, c.item};
        default: return ui::Array{"move", c.index, c.to};
    }
}

ui::Value failure(const char* how, const std::string& message) { return ui::Object{{how, message}, {"message", message}}; }

}  // namespace

Fixtures::Fixtures(const ui::Value& fixture, const author::Requirements& needs) : needs_(needs) {
    ui::Findings findings;
    author::Fixture f = author::read_fixture(fixture, needs, "", findings);
    if (findings.has_errors()) {
        std::string all;
        for (const ui::Finding& e : findings.list) all += (all.empty() ? "" : "; ") + e.message;
        throw std::invalid_argument(all);
    }
    for (author::Fixture::Root& r : f.roots) {
        const ui::Value value = r.value;
        roots_.push_back({std::move(r), ui::DataState::ready(value)});
    }
    actions_ = std::move(f.actions);
}

std::shared_ptr<Fixtures> Fixtures::parse(std::string_view json, std::string_view entry, const author::Requirements& needs) {
    ui::Findings findings;
    const auto v = author::parse_json(json, entry, findings);
    if (!v) throw std::invalid_argument("fixture " + std::string(entry) + ": " + (findings.list.empty() ? "" : findings.list.front().message));
    return std::make_shared<Fixtures>(*v, needs);
}

std::shared_ptr<Fixtures> Fixtures::of(const author::Archive& document) {
    const auto own = document.editor.find(kFixtureEntry);
    if (own == document.editor.end()) return std::make_shared<Fixtures>(ui::Object(), document.manifest);
    return parse(own->second.text(), kFixtureEntry, document.manifest);
}

// --- Data -------------------------------------------------------------------------------------------------------

Fixtures::Root* Fixtures::find(std::string_view root) {
    const auto it = std::ranges::find(roots_, root, [](const Root& r) -> std::string_view { return r.def.name; });
    return it == roots_.end() ? nullptr : &*it;
}

std::optional<ui::DataState> Fixtures::state(std::string_view root) const {
    const Root* r = const_cast<Fixtures*>(this)->find(root);
    return r == nullptr ? std::nullopt : std::optional(r->state);
}

bool Fixtures::set(std::string_view root, ui::DataState next) {
    Root* r = find(root);
    if (r == nullptr) return false;
    if (next.is_ready()) {
        if (const std::string problem = r->def.type.problem(next.value); !problem.empty()) {
            throw std::invalid_argument((r->def.collection ? "collection of type " : "data cell of type ") + r->def.type.describe() + ": " + problem);
        }
    }
    if (next == r->state) return true;
    const ui::DataState before = std::exchange(r->state, std::move(next));
    if (!r->observed || !listener_.changed) return true;
    // The rows of a list stay who they are.
    if (r->def.collection && before.is_ready() && r->state.is_ready()) {
        if (const auto changes = ui::diff_lists(*before.value.array(), *r->state.value.array(), r->def.type.identity)) {
            ui::Array edits;
            for (const ui::ListChange& c : *changes) edits.push_back(wire(c));
            listener_.changed(ui::Array{ui::Object{{"root", r->def.name}, {"changes", std::move(edits)}}});
            return true;
        }
    }
    listener_.changed(ui::Array{ui::Object{{"root", r->def.name}, {"state", wire(r->state)}}});
    return true;
}

// --- Actions ------------------------------------------------------------------------------------------------------

ui::Value Fixtures::start(const ui::Value& call) {
    const std::string id = text(member(call, "action"));
    const auto a = std::ranges::find(actions_, id, [](const author::Fixture::Action& known) { return known.spec.id; });
    if (a == actions_.end()) return failure("threw", "the fixture has no action " + id);
    const std::string origin = text(member(call, "origin"));
    using Origin = ui::CallSite::Origin;
    calls_.push_back({id, member(call, "args"), {text(member(call, "element")), origin == "binding" ? Origin::kBinding : origin == "script" ? Origin::kScript : origin == "graph" ? Origin::kGraph : Origin::kHost}});
    if (!a->commits.empty()) {
        try {
            set(a->commits, member(member(call, "args"), "value"));
        } catch (const std::invalid_argument& e) {
            return failure("threw", e.what());
        }
    }
    if (a->error) return failure("failed", *a->error);
    if (!a->pending) return ui::Object{{"ok", a->result.value_or(ui::Value())}};
    held_.push_back({id, static_cast<std::int64_t>(number(member(call, "token")))});
    return {};
}

bool Fixtures::settle(std::string_view action, ui::Value outcome) {
    const auto it = std::ranges::find(held_, action, [](const Held& h) -> std::string_view { return h.action; });
    if (it == held_.end()) return false;
    done_.emplace_back(it->token, std::move(outcome));
    held_.erase(it);
    return true;
}
bool Fixtures::release(std::string_view action, ui::Value result) { return settle(action, ui::Object{{"ok", std::move(result)}}); }
bool Fixtures::release_failure(std::string_view action, const std::string& message) { return settle(action, failure("failed", message)); }
std::size_t Fixtures::held(std::string_view action) const {
    return static_cast<std::size_t>(std::ranges::count(held_, action, [](const Held& h) -> std::string_view { return h.action; }));
}

int Fixtures::drain() {
    const auto done = std::exchange(done_, {});
    for (const auto& [token, outcome] : done) if (listener_.complete) listener_.complete(token, outcome);
    return static_cast<int>(done.size());
}

// --- What it offers -------------------------------------------------------------------------------------------------

author::HostProfile Fixtures::profile() const {
    author::HostProfile p{1, {"flex-1"}, {}, {}};
    const auto offer = [](author::Versions& all, const std::string& id, int version) { all[id] = std::max(all[id], version); };
    for (const author::HostRequirement& h : needs_.host_apis) offer(p.host_apis, h.id, h.version);
    for (const author::HostRequirement& h : needs_.providers) offer(p.providers, h.id, h.version);
    for (const Root& r : roots_) offer(p.host_apis, r.def.contract, r.def.version);
    for (const author::Fixture::Action& a : actions_) offer(p.host_apis, a.spec.contract, a.version);
    return p;
}

std::vector<ui::Finding> Fixtures::activation(const author::Archive& document, AssetsInUse& assets) const {
    ui::Findings d = author::check_host(document.manifest, profile());
    const auto declared = [&](const std::string& contract) { return std::ranges::find(document.manifest.host_apis, contract, &author::HostRequirement::id) != document.manifest.host_apis.end(); };
    const auto path = [&](const std::string& raw, const std::string& pointer, const std::string& entry) {
        ui::DataPath p;
        try {
            p = ui::DataPath::parse(raw);
        } catch (const std::invalid_argument&) {
            return;  // the format's own check says so
        }
        if (p.relative) return;
        const auto root = std::ranges::find(roots_, p.root(), [](const Root& r) { return r.def.name; });
        if (root == roots_.end()) {
            d.error("UNKNOWN_DATA_SOURCE", entry, pointer, "data root '" + p.root() + "' (" + raw + ") is not provided by this host");
        } else if (!declared(root->def.contract)) {
            d.error("UNDECLARED_HOST_API", entry, pointer, "'" + p.root() + "' belongs to host contract " + root->def.contract
                    + ", which the manifest does not list in hostApis; the document may not observe it");
        }
    };
    std::vector<std::string> inside;  // components that contain themselves are reported by the runtime
    const auto walk = [&](const auto& self, const author::Archive& a, const std::string& entry) -> void {
        if (std::ranges::find(inside, a.manifest.document_id) != inside.end()) return;
        inside.push_back(a.manifest.document_id);
        const auto visit = [&](const auto& again, const ui::Node& n, const std::string& at) -> void {
            if (!n.data_source.empty()) path(n.data_source, at + "/dataSource", entry);
            for (std::size_t i = 0; i < n.bindings.size(); ++i) path(n.bindings[i].path, at + "/bindings/" + std::to_string(i) + "/path", entry);
            for (std::size_t i = 0; i < n.children.size(); ++i) again(again, *n.children[i], at + "/children/" + std::to_string(i));
            if (!n.instance) return;
            for (const auto& [slot, list] : n.instance->slots) {
                for (std::size_t i = 0; i < list.size(); ++i) again(again, *list[i], at + "/instance/slots/" + slot + "/" + std::to_string(i));
            }
            const std::string& component = n.instance->component;
            if (const ArchivePtr c = assets.component(component)) self(self, *c, "component " + component + " " + std::string(author::kDocument));
        };
        visit(visit, *a.document.root, "/root");
        inside.pop_back();
    };
    walk(walk, document, std::string(author::kDocument));
    return std::move(d.list);
}

// --- For the document that runs on it ---------------------------------------------------------------------------------

bool Fixtures::answers(std::string_view question) {
    for (const char* known : {"root", "action", "state", "unobserve", "validate", "start", "cancel"}) if (question == known) return true;
    return false;
}

ui::Value Fixtures::answer(std::string_view question, const ui::Value& about) {
    if (question == "start") return start(about);
    if (question == "cancel") {
        std::erase_if(held_, [token = static_cast<std::int64_t>(number(about))](const Held& h) { return h.token == token; });
        return ui::Array();
    }
    if (question == "action") {
        const auto a = std::ranges::find(actions_, text(about), [](const author::Fixture::Action& known) { return known.spec.id; });
        if (a == actions_.end()) return {};
        static constexpr const char* kReentrancy[] = {"reject", "cancel", "parallel"};
        const ui::ActionSpec& s = a->spec;
        return ui::Object{{"contract", s.contract}, {"since", s.since}, {"params", author::value_of(s.params)}, {"result", author::value_of(s.result)},
                          {"reentrancy", kReentrancy[static_cast<int>(s.reentrancy)]}, {"cancellable", s.cancellable}};
    }
    if (question == "state") {
        const ui::Array* of = about.array();
        Root* r = of == nullptr || of->empty() ? nullptr : find(text(of->front()));
        if (r == nullptr) return "missing";
        r->observed = r->observed || of->back().is_true();
        return wire(r->state);
    }
    Root* r = find(text(about));
    if (r == nullptr) return {};  // and no edit of a fixture is refused
    if (question == "unobserve") {
        r->observed = false;
        return {};
    }
    ui::Object out{{"contract", r->def.contract}, {"type", author::value_of(r->def.type)}};
    if (!r->def.commit.empty()) out.emplace_back("commit", r->def.commit);
    return out;
}

}  // namespace mason::editor::uidoc
