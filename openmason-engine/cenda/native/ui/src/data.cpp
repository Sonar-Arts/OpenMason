#include "data.hpp"

#include <algorithm>
#include <charconv>
#include <set>

namespace mason::ui {

namespace {

std::string text(const Value& v, std::string_view key) {
    const Value* f = v.field(key);
    const std::string* s = f == nullptr ? nullptr : f->string();
    return s == nullptr ? std::string() : *s;
}

bool flag(const Value& v, std::string_view key) {
    const Value* f = v.field(key);
    return f != nullptr && f->is_true();
}

const Value& member(const Value& v, std::string_view key) {
    static const Value kNull;
    const Value* f = v.field(key);
    return f == nullptr ? kNull : *f;
}

std::string named(const std::string& at) { return at.empty() ? at : at + ": "; }
std::string joined(const std::string& at, const std::string& field) { return at.empty() ? field : at + "." + field; }

constexpr std::string_view kOrigins[] = {"binding", "script", "graph", "host"};
std::string_view origin_name(const CallSite& site) { return kOrigins[static_cast<std::size_t>(site.origin)]; }

}  // namespace

// --- Paths --------------------------------------------------------------------------------------------------------

DataPath DataPath::parse(std::string_view s) {
    const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    DataPath out;
    if (s == ".") return out;
    out.relative = s.starts_with('.');
    std::size_t i = out.relative ? 1 : 0;
    bool valid = s.size() <= 512 && i < s.size() && letter(s[i]);
    while (valid && i < s.size()) {
        if (!out.segments.empty() && s[i] == '[') {
            const std::size_t end = std::min(s.find(']', i), s.size());
            const std::string_view number = s.substr(i + 1, end - i - 1);
            int index = 0;
            valid = end < s.size() && !number.empty() && number.size() <= 9 && std::ranges::all_of(number, digit) && (number.size() == 1 || number[0] != '0');
            if (valid) std::from_chars(number.data(), number.data() + number.size(), index);
            out.segments.push_back({{}, index});
            i = end + 1;
            continue;
        }
        if (!out.segments.empty() && s[i++] != '.') valid = false;
        const std::size_t start = i;
        while (i < s.size() && (letter(s[i]) || (i > start && digit(s[i])))) i++;
        valid = valid && i > start;
        out.segments.push_back({std::string(s.substr(start, i - start))});
    }
    if (!valid) throw std::invalid_argument("not a data path: '" + std::string(s) + "'");
    return out;
}

const std::string& DataPath::root() const {
    if (relative) throw std::invalid_argument("relative path " + text() + " has no root");
    return segments.front().name;
}

DataPath DataPath::resolve(const DataPath& below) const {
    if (!below.relative) return below;
    DataPath out = *this;
    out.segments.insert(out.segments.end(), below.segments.begin(), below.segments.end());
    return out;
}

bool DataPath::contains(const DataPath& other) const {
    return relative == other.relative && other.segments.size() >= segments.size()
        && std::equal(segments.begin(), segments.end(), other.segments.begin());
}

const Value* DataPath::evaluate(const Value& source) const {
    const Value* cur = &source;
    for (std::size_t i = first(); i < segments.size() && cur != nullptr; i++) {
        const Segment& s = segments[i];
        if (s.index < 0) {
            cur = cur->field(s.name);
        } else {
            const Array* a = cur->array();
            cur = a != nullptr && static_cast<std::size_t>(s.index) < a->size() ? &(*a)[static_cast<std::size_t>(s.index)] : nullptr;
        }
    }
    return cur;
}

Value DataPath::with(const Value& source, const Value& replacement) const {
    const auto put = [&](const auto& self, const Value& value, std::size_t i) -> Value {
        if (i == segments.size()) return replacement;
        const Segment& s = segments[i];
        if (s.index >= 0) {
            const auto index = static_cast<std::size_t>(s.index);
            if (value.array() == nullptr || index >= value.array()->size()) throw std::invalid_argument("no item " + std::to_string(s.index) + " at " + text());
            Array items = *value.array();
            items[index] = self(self, items[index], i + 1);
            return items;
        }
        Object fields = value.object() == nullptr ? Object() : *value.object();
        const auto it = std::ranges::find(fields, s.name, &Field::first);
        if (it == fields.end()) fields.emplace_back(s.name, self(self, Value(), i + 1));
        else it->second = self(self, it->second, i + 1);
        return fields;
    };
    return put(put, source, first());
}

std::string DataPath::text() const {
    if (relative && segments.empty()) return ".";
    std::string out;
    for (std::size_t i = 0; i < segments.size(); i++) {
        const Segment& s = segments[i];
        if (s.index >= 0) out += "[" + std::to_string(s.index) + "]";
        else out += (i > 0 || relative ? "." : "") + s.name;
    }
    return out;
}

// --- Types and states ------------------------------------------------------------------------------------------------

DataType DataType::read(const Value& v) {
    DataType out;
    if (const std::string* s = v.string()) {
        if (*s == "any") return out;
        out.nullable = s->ends_with('?');
        out.kind = from_word<ValueType>(std::string_view(*s).substr(0, s->size() - (out.nullable ? 1 : 0)));
        if (!out.kind) throw std::invalid_argument("unknown data type " + *s);
        return out;
    }
    out.nullable = flag(v, "nullable");
    if (const Value* item = v.field("item")) {
        out.kind = ValueType::kList;
        out.members.push_back(read(*item));
        out.identity = mason::ui::text(v, "identity");
    } else if (const Object* fields = member(v, "fields").object()) {
        out.kind = ValueType::kObject;
        for (const Field& f : *fields) {
            out.names.push_back(f.first);
            out.members.push_back(read(f.second));
        }
    } else {
        throw std::invalid_argument("not a data type");
    }
    return out;
}

std::string DataType::describe() const {
    if (!kind) return "any";
    std::string out(word(*kind));
    if (kind == ValueType::kList) {
        out = "list<" + members[0].describe() + (identity.empty() ? "" : " by " + identity) + ">";
    } else if (kind == ValueType::kObject) {
        out = "{";
        for (std::size_t i = 0; i < names.size(); i++) out += (i > 0 ? ", " : "") + names[i] + ": " + members[i].describe();
        out += "}";
    }
    return nullable ? out + "?" : out;
}

// Where a value is, written out only for a problem: every value a host sets is checked.
struct DataType::Place {
    const Place* above = nullptr;
    std::string_view name;  // of a field, or what the caller calls the whole value
    int index = -1;         // of an item instead

    std::string text() const {
        if (above == nullptr) return std::string(name);
        return index < 0 ? joined(above->text(), std::string(name)) : above->text() + "[" + std::to_string(index) + "]";
    }
};

std::string DataType::problem(const Value& v, const std::string& at) const { return problem(v, Place{nullptr, at}); }

std::string DataType::problem(const Value& v, const Place& at) const {
    if (!kind || (v.is_null() && nullable)) return {};
    if (v.is_null() || !accepts(*kind, v)) return named(at.text()) + "expects " + describe() + ", got " + std::string(v.type_name());
    if (const Object* o = v.object()) {
        std::size_t in_place = 0;  // fields where the type has them: mostly all
        for (std::size_t i = 0; i < names.size(); i++) {
            const bool here = i < o->size() && (*o)[i].first == names[i];
            in_place += here;
            if (std::string p = members[i].problem(here ? (*o)[i].second : member(v, names[i]), Place{&at, names[i]}); !p.empty()) return p;
        }
        if (in_place == o->size()) return {};
        for (const Field& f : *o) {
            if (std::ranges::find(names, f.first) == names.end()) return named(joined(at.text(), f.first)) + "is not a field of " + describe();
        }
    } else if (const Array* a = v.array()) {
        std::set<std::string> seen;
        for (std::size_t i = 0; i < a->size(); i++) {
            const Place here{&at, {}, static_cast<int>(i)};
            if (std::string p = members[0].problem((*a)[i], here); !p.empty()) return p;
            if (identity.empty()) continue;
            const auto id = identity_of((*a)[i], identity);
            if (!id) return here.text() + ": has no identity field '" + identity + "'";
            if (!seen.insert(*id).second) return here.text() + ": repeats identity " + *id;
        }
    }
    return {};
}

const DataType* DataType::child(const DataPath::Segment& s) const {
    if (!kind) return this;
    if (s.index >= 0) return kind == ValueType::kList ? &members[0] : nullptr;
    const auto it = std::ranges::find(names, s.name);
    return it == names.end() ? nullptr : &members[static_cast<std::size_t>(it - names.begin())];
}

const DataType* DataType::at(const DataPath& path) const {
    const DataType* cur = this;
    for (std::size_t i = path.first(); i < path.segments.size() && cur != nullptr; i++) cur = cur->child(path.segments[i]);
    return cur;
}

DataState DataState::read(const Value& v) {
    if (const Value* value = v.field("ready")) return ready(*value);
    if (const Value* message = v.field("failed")) return failed(message->string() == nullptr ? std::string() : *message->string());
    return {v == Value("loading") ? Kind::kLoading : Kind::kMissing, {}, {}};
}

Value DataState::wire() const {
    if (is_ready()) return Object{{"ready", value}};
    return kind == Kind::kFailed ? Value(Object{{"failed", message}}) : kind == Kind::kLoading ? "loading" : "missing";
}

DataState DataState::at(const DataPath& path) const {
    if (!is_ready() || path.is_source()) return *this;
    const Value* v = path.evaluate(value);
    return v == nullptr ? DataState() : ready(*v);
}

// --- Lists --------------------------------------------------------------------------------------------------------------

ListChange ListChange::read(const Value& v) {
    const auto at = [&](std::size_t i) -> const Value& {
        if (v.array() == nullptr || i >= v.array()->size()) throw std::invalid_argument("not a list change");
        return (*v.array())[i];
    };
    const auto index = [&](std::size_t i) { return at(i).number() == nullptr ? -1 : static_cast<int>(*at(i).number()); };
    const std::string kind = at(0).string() == nullptr ? std::string() : *at(0).string();
    if (kind == "insert") return {Kind::kInsert, index(1), 0, at(2)};
    if (kind == "remove") return {Kind::kRemove, index(1), 0, {}};
    if (kind == "update") return {Kind::kUpdate, index(1), 0, at(2)};
    if (kind == "move") return {Kind::kMove, index(1), index(2), {}};
    throw std::invalid_argument("unknown list change " + kind);
}

std::optional<std::string> identity_of(const Value& item, std::string_view field) {
    const Value* v = item.field(field);
    if (v == nullptr) return std::nullopt;
    if (const std::string* s = v->string()) return "s:" + *s;
    if (const double* n = v->number()) return "n:" + java_text(*n);
    if (const bool* b = v->boolean()) return *b ? "b:true" : "b:false";
    return std::nullopt;
}

namespace {

std::optional<std::vector<std::string>> unique_ids(const Array& items, const std::string& identity) {
    std::vector<std::string> out;
    std::set<std::string> seen;
    for (const Value& v : items) {
        auto id = identity_of(v, identity);
        if (!id || !seen.insert(*id).second) return std::nullopt;
        out.push_back(std::move(*id));
    }
    return out;
}

template <typename T>
void move_item(std::vector<T>& items, std::size_t from, std::size_t to) {
    const auto at = [&](std::size_t i) { return items.begin() + static_cast<std::ptrdiff_t>(i); };
    if (from < to) std::rotate(at(from), at(from + 1), at(to + 1));
    else std::rotate(at(to), at(from), at(from + 1));
}

}  // namespace

std::optional<ListChanges> diff_lists(const Array& before, const Array& after, const std::string& identity) {
    using enum ListChange::Kind;
    ListChanges out;
    const auto add = [&](ListChange::Kind kind, std::size_t index, std::size_t to, const Value& item) {
        out.push_back({kind, static_cast<int>(index), static_cast<int>(to), item});
    };
    if (identity.empty()) {
        const std::size_t common = std::min(before.size(), after.size());
        for (std::size_t i = before.size(); i-- > common;) add(kRemove, i, 0, {});
        for (std::size_t i = 0; i < common; i++) if (!(before[i] == after[i])) add(kUpdate, i, 0, after[i]);
        for (std::size_t i = common; i < after.size(); i++) add(kInsert, i, 0, after[i]);
        return out;
    }
    auto current = unique_ids(before, identity);
    const auto target = unique_ids(after, identity);
    if (!current || !target) return std::nullopt;
    const std::set<std::string> keep(target->begin(), target->end());
    Array items = before;
    for (std::size_t i = current->size(); i-- > 0;) {
        if (keep.contains((*current)[i])) continue;
        add(kRemove, i, 0, {});
        current->erase(current->begin() + static_cast<std::ptrdiff_t>(i));
        items.erase(items.begin() + static_cast<std::ptrdiff_t>(i));
    }
    for (std::size_t i = 0; i < target->size(); i++) {  // everything before i is in place
        const auto found = std::find(current->begin() + static_cast<std::ptrdiff_t>(i), current->end(), (*target)[i]);
        if (found == current->end()) {
            add(kInsert, i, 0, after[i]);
            current->insert(current->begin() + static_cast<std::ptrdiff_t>(i), (*target)[i]);
            items.insert(items.begin() + static_cast<std::ptrdiff_t>(i), after[i]);
            continue;
        }
        const auto from = static_cast<std::size_t>(found - current->begin());
        if (from != i) {
            add(kMove, from, i, {});
            move_item(*current, from, i);
            move_item(items, from, i);
        }
        if (!(items[i] == after[i])) {
            add(kUpdate, i, 0, after[i]);
            items[i] = after[i];
        }
    }
    return out;
}

bool apply_changes(Array& items, const ListChanges& changes) {
    for (const ListChange& c : changes) {
        const auto size = std::ssize(items);
        const bool insert = c.kind == ListChange::Kind::kInsert;
        if (c.index < 0 || c.index >= size + (insert ? 1 : 0) || c.to < 0 || (c.to > 0 && c.to >= size)) return false;
        const auto at = items.begin() + c.index;
        switch (c.kind) {
            case ListChange::Kind::kInsert: items.insert(at, c.item); break;
            case ListChange::Kind::kRemove: items.erase(at); break;
            case ListChange::Kind::kUpdate: *at = c.item; break;
            case ListChange::Kind::kMove: move_item(items, static_cast<std::size_t>(c.index), static_cast<std::size_t>(c.to)); break;
        }
    }
    return true;
}

Diagnostic Problem::diagnostic() const {
    using enum Diagnostic::Severity;
    switch (kind) {
        case Kind::kActionFailed: return {kWarning, "ACTION_FAILED", site.element, message};
        case Kind::kResultMismatch: return {kError, "ACTION_RESULT_MISMATCH", site.element, message};
        case Kind::kCallbackFailed:
        case Kind::kCancelHookFailed: return {kError, "ACTION_CALLBACK_FAILED", site.element, message};
        case Kind::kStaleCompletion: return {kInfo, "STALE_COMPLETION", site.element, message};
        case Kind::kInvalidEdit: break;
    }
    return {kWarning, "INVALID_EDIT", site.element, message};
}

// --- Drafts --------------------------------------------------------------------------------------------------------------

void Draft::stage(const DataPath& path, const Value& value, const Value& committed) {
    drop(path);
    const Value* base = path.evaluate(committed);
    staged_.push_back({path, value, base == nullptr ? std::nullopt : std::optional(*base), ++serials_});
    // A member that only restates the source is no edit, unless it is carved out of a staged ancestor.
    for (std::size_t i = 0; i < staged_.size();) {
        const Staged& s = staged_[i];
        const bool under_ancestor = std::ranges::any_of(staged_, [&](const Staged& o) { return &o != &s && o.path.contains(s.path); });
        const Value* now = s.path.evaluate(committed);
        if (!under_ancestor && now != nullptr && s.value == *now) staged_.erase(staged_.begin() + static_cast<std::ptrdiff_t>(i));
        else i++;
    }
}

bool Draft::drop(const DataPath& path) {
    memo_.reset();
    return std::erase_if(staged_, [&](const Staged& s) { return path.contains(s.path); }) > 0;
}

void Draft::drop(const std::vector<Staged>& applied) {
    memo_.reset();
    std::erase_if(staged_, [&](const Staged& s) { return std::ranges::find(applied, s.serial, &Staged::serial) != applied.end(); });
}

const std::optional<Value>& Draft::over(const Value& committed) {
    if (!memo_) {
        Value v = committed;
        for (const Staged& s : staged_) {
            try {
                v = s.path.with(v, s.value);
            } catch (const std::invalid_argument&) {
                // The list item is gone from the source: nothing to lay over.
            }
        }
        memo_.emplace(v == committed ? std::nullopt : std::optional(v));
    }
    return *memo_;
}

std::vector<DataPath> Draft::conflicts(const Value& committed) const {
    std::vector<DataPath> out;
    for (const Staged& s : staged_) {
        const Value* now = s.path.evaluate(committed);
        const bool as_staged = now == nullptr ? !s.base : s.base && *s.base == *now;
        if (!as_staged && (now == nullptr || !(s.value == *now))) out.push_back(s.path);
    }
    return out;
}

// --- The scope: data --------------------------------------------------------------------------------------------------------

Scope::Scope(std::string document_id, std::optional<std::map<std::string, int, std::less<>>> contracts, DataHost host,
             std::function<void(const Problem&)> report)
    : document_id_(std::move(document_id)), contracts_(std::move(contracts)), host_(std::move(host)), report_(std::move(report)) {}

Scope::Root* Scope::find_root(const std::string& name) {
    const auto it = roots_.find(name);
    if (it != roots_.end()) return &it->second;
    const Value v = host_.root(name);
    if (v.is_null()) return nullptr;
    const Value* commit = v.field("commit");
    return &roots_.emplace(name, Root{name, text(v, "contract"), DataType::read(member(v, "type")),
        commit == nullptr || commit->string() == nullptr ? std::nullopt : std::optional(*commit->string()), {}, {}}).first->second;
}

std::string Scope::undeclared(const Root& root) const {
    if (!contracts_ || contracts_->contains(root.contract)) return {};
    return "data root '" + root.name + "' belongs to host contract " + root.contract + ", which the document does not declare in hostApis";
}

std::string Scope::undeclared(const DataPath& path) {
    const Root* root = find_root(path.root());
    return root == nullptr ? std::string() : undeclared(*root);
}

void Scope::require_declared(const DataPath& path, const CallSite& site) {
    if (const std::string problem = undeclared(path); !problem.empty()) throw error("CAPABILITY_MISSING", path.text(), site, problem);
}

DataState Scope::source(Root& root) { return root.watches.empty() ? DataState::read(host_.state(root.name, false)) : root.state; }

Draft* Scope::draft_of(std::string_view root) {
    const auto it = std::ranges::find(drafts_, root, [](const auto& d) -> std::string_view { return d.first; });
    return it == drafts_.end() ? nullptr : &it->second;
}

std::optional<Value> Scope::drafted(Root& root) {
    Draft* d = draft_of(root.name);
    if (d == nullptr) return std::nullopt;
    const DataState s = source(root);
    if (!s.is_ready()) return std::nullopt;
    if (root.watches.empty()) d->source_changed();  // nobody would have told
    return d->over(s.value);
}

DataState Scope::read(const DataPath& path) {
    Root* root = find_root(path.root());
    if (root == nullptr) return {};
    if (const std::string problem = undeclared(*root); !problem.empty()) return DataState::failed("CAPABILITY_MISSING: " + problem);
    const auto draft = drafted(*root);
    return (draft ? DataState::ready(*draft) : source(*root)).at(path);
}

const DataType* Scope::type_of(const DataPath& path) {
    const Root* root = find_root(path.root());
    return root == nullptr || !undeclared(*root).empty() ? nullptr : root->type.at(path);
}

std::string Scope::list_identity(const DataPath& path) {
    const Root* root = find_root(path.root());
    const DataType* type = root == nullptr ? nullptr : root->type.at(path);
    return type == nullptr ? std::string() : type->identity;
}

WatchPtr Scope::watch(DataPath path, Watch::Changed on_change) {
    if (path.relative) throw std::invalid_argument("watch needs an absolute path, got " + path.text());
    if (closed_) return nullptr;
    Root* root = find_root(path.root());
    if (root == nullptr || !undeclared(*root).empty()) return nullptr;
    if (root->watches.empty()) {
        root->state = DataState::read(host_.state(root->name, true));
        if (Draft* d = draft_of(root->name)) d->source_changed();
    }
    const auto w = std::make_shared<Watch>(Watch{std::move(path), std::move(on_change), {}, true});
    root->watches.push_back(w);
    w->last = read(w->path);
    return w;
}

void Scope::unwatch(const WatchPtr& w) {
    if (w == nullptr || !w->live) return;
    w->live = false;
    Root& root = roots_.find(w->path.root())->second;
    std::erase(root.watches, w);
    if (root.watches.empty()) host_.unobserve(root.name);
}

std::size_t Scope::watch_count() const {
    std::size_t n = 0;
    for (const auto& [name, root] : roots_) n += root.watches.size();
    return n;
}

void Scope::fire(Root& root, const ListChanges& changes) {
    const std::vector<WatchPtr> round = root.watches;
    for (const WatchPtr& w : round) {
        if (!w->live) continue;
        DataState now = read(w->path);
        const bool incremental = !changes.empty() && w->path.is_source() && !drafted(root);
        if (now == w->last && !incremental) continue;
        w->last = now;
        w->changed(now, incremental ? changes : ListChanges());
    }
}

void Scope::refresh(const std::string& root) {
    const auto it = roots_.find(root);
    if (it != roots_.end()) fire(it->second, {});
}

Scope::Root* Scope::watched(std::string_view name) {
    const auto it = roots_.find(name);
    return it == roots_.end() || it->second.watches.empty() ? nullptr : &it->second;
}

void Scope::changed(const std::string& name, DataState state) {
    Root* root = watched(name);
    if (root == nullptr) return;
    root->state = std::move(state);
    if (Draft* d = draft_of(name)) d->source_changed();
    fire(*root, {});
}

void Scope::changed(const std::string& name, const ListChanges& edits) {
    Root* root = watched(name);
    if (root == nullptr) return;
    Array items = root->state.value.array() == nullptr ? Array() : *root->state.value.array();
    if (!apply_changes(items, edits)) throw std::invalid_argument("changes of " + name + " do not fit its items");
    root->state = DataState::ready(std::move(items));
    if (Draft* d = draft_of(name)) d->source_changed();
    fire(*root, edits);
}

void Scope::changed(const Value& batch) {
    if (batch.array() == nullptr) throw std::invalid_argument("changes come as a list");
    for (const Value& change : *batch.array()) {
        const std::string root = text(change, "root");
        if (const Value* state = change.field("state")) {
            changed(root, DataState::read(*state));
        } else {
            ListChanges edits;
            if (const Array* list = member(change, "changes").array()) for (const Value& c : *list) edits.push_back(ListChange::read(c));
            changed(root, edits);
        }
    }
}

// --- The scope: edits ---------------------------------------------------------------------------------------------------------

std::optional<std::string> Scope::stage(const DataPath& path, const Value& value, const CallSite& site) {
    if (closed_) return "screen closed";
    const auto reject = [&](std::string problem) {
        report_({Problem::Kind::kInvalidEdit, site, problem});
        return std::optional(std::move(problem));
    };
    Root* root = find_root(path.root());
    if (root == nullptr) return reject("no data root '" + path.root() + "'");
    if (const std::string problem = undeclared(*root); !problem.empty()) return reject("CAPABILITY_MISSING: " + problem);
    if (!root->commit) return reject(root->name + " is read-only");
    const DataType* type = root->type.at(path);
    if (type == nullptr) return reject(path.text() + " is not in the schema of " + root->name);
    if (std::string problem = type->problem(value, path.text()); !problem.empty()) return reject(std::move(problem));
    const DataState committed = source(*root);
    if (!committed.is_ready()) return reject(root->name + " is not loaded");
    const Value next = path.with(drafted(*root).value_or(committed.value), value);
    const Value problem = host_.validate(Object{{"root", root->name}, {"path", path.text()}, {"value", value}, {"draft", next}});
    if (problem.string() != nullptr) return reject(*problem.string());
    if (draft_of(root->name) == nullptr) drafts_.emplace_back(root->name, Draft());
    Draft& draft = *draft_of(root->name);
    draft.stage(path, value, committed.value);
    if (draft.staged().empty()) drop_draft(root->name);
    errors_.erase(root->name);
    refresh(root->name);
    return std::nullopt;
}

std::vector<std::string> Scope::dirty_roots() {
    std::vector<std::string> out;
    for (const auto& [name, draft] : drafts_) if (drafted(*find_root(name))) out.push_back(name);
    return out;
}

std::vector<DataPath> Scope::staged_paths(const std::string& root) {
    std::vector<DataPath> out;
    if (const Draft* d = draft_of(root)) for (const Draft::Staged& s : d->staged()) out.push_back(s.path);
    return out;
}

std::vector<DataPath> Scope::conflicts(const std::string& root) {
    const Draft* d = draft_of(root);
    if (d == nullptr) return {};
    const DataState committed = source(*find_root(root));
    return committed.is_ready() ? d->conflicts(committed.value) : std::vector<DataPath>();
}

const std::string* Scope::last_error(const std::string& root) const {
    const auto it = errors_.find(root);
    return it == errors_.end() ? nullptr : &it->second;
}

CallPtr Scope::apply(const std::string& name, const CallSite& site) {
    const Draft* draft = draft_of(name);
    if (draft == nullptr) return nullptr;
    Root& root = *find_root(name);
    const auto value = drafted(root);
    if (!value) return nullptr;
    const std::vector<Draft::Staged> applied = draft->staged();
    Object args{{"value", *value}};
    const auto action = find_action(*root.commit);
    if (action != nullptr && action->params.child({"changed"}) != nullptr) {
        Array changed;
        for (const Draft::Staged& s : applied) changed.emplace_back(s.path.text());
        args.emplace_back("changed", std::move(changed));
    }
    CallPtr call = invoke(*root.commit, args, site);
    when_settled(call, [this, name, applied](const ActionCall& c) {
        if (c.state == ActionCall::State::kFailed) errors_[name] = c.error;
        if (c.state != ActionCall::State::kSucceeded) return;
        if (Draft* now = draft_of(name)) {
            now->drop(applied);  // what was staged while the commit ran stays
            if (now->staged().empty()) drop_draft(name);
        }
        errors_.erase(name);
        refresh(name);
    });
    return call;
}

std::vector<CallPtr> Scope::apply_all(const CallSite& site) {
    std::vector<CallPtr> out;
    for (const std::string& root : dirty_roots()) if (CallPtr c = apply(root, site)) out.push_back(std::move(c));
    return out;
}

void Scope::cancel_edits() {
    const auto dropped = std::exchange(drafts_, {});
    errors_.clear();
    for (const auto& [root, draft] : dropped) refresh(root);
}

void Scope::cancel_edits(const std::string& root) {
    errors_.erase(root);
    if (drop_draft(root) > 0) refresh(root);
}

void Scope::cancel_edits(const std::string& root, const DataPath& path) {
    Draft* d = draft_of(root);
    if (d == nullptr || !d->drop(path)) return;
    if (d->staged().empty()) drop_draft(root);
    refresh(root);
}

// --- The scope: actions ----------------------------------------------------------------------------------------------------------

std::string Scope::describe(const CallSite& site) const {
    return "document " + (document_id_.empty() ? "?" : document_id_) + (site.element.empty() ? "" : ", node " + site.element)
        + " (" + std::string(origin_name(site)) + ")";
}

ActionError Scope::error(const char* code, const std::string& subject, const CallSite& site, const std::string& detail) const {
    return {code, std::string(code) + " " + subject + " at " + describe(site) + ": " + detail};
}

std::shared_ptr<const ActionSpec> Scope::find_action(const std::string& id) {
    const auto it = actions_.find(id);
    if (it != actions_.end()) return it->second;
    const Value v = host_.action(id);
    if (v.is_null()) return nullptr;
    const double* since = member(v, "since").number();
    const std::string reentrancy = text(v, "reentrancy");
    return actions_[id] = std::make_shared<const ActionSpec>(ActionSpec{id, text(v, "contract"), since == nullptr ? 1 : static_cast<int>(*since),
        DataType::read(member(v, "params")), DataType::read(member(v, "result")),
        reentrancy == "parallel" ? ActionSpec::Reentrancy::kParallel : reentrancy == "cancel" ? ActionSpec::Reentrancy::kCancelPrevious : ActionSpec::Reentrancy::kReject,
        flag(v, "cancellable")});
}

CallPtr Scope::invoke(const std::string& action, const Value& args, const CallSite& site) {
    const auto spec = find_action(action);
    if (spec == nullptr) throw error("UNKNOWN_ACTION", action, site, "the host has no such action");
    if (contracts_) {
        const auto declared = contracts_->find(spec->contract);
        if (declared == contracts_->end()) {
            throw error("CAPABILITY_MISSING", action, site, "belongs to host contract " + spec->contract + ", which the document does not declare in hostApis");
        }
        if (spec->since > declared->second) {
            throw error("CAPABILITY_MISSING", action, site, "was added in version " + std::to_string(spec->since) + " of host contract " + spec->contract
                + "; the document declares version " + std::to_string(declared->second) + " in hostApis");
        }
    }
    const Value given = args.is_null() ? Value(Object()) : args;
    if (const std::string problem = spec->params.problem(given); !problem.empty()) {
        throw error("PARAM_MISMATCH", action, site, "parameters " + spec->params.describe() + ": " + problem);
    }
    const auto call = std::make_shared<ActionCall>();
    call->spec = spec;
    call->site = site;
    const auto rejected = [&](const char* why) {
        call->state = ActionCall::State::kRejected;
        call->error = why;
        return call;
    };
    if (closed_) return rejected("scope closed");
    if (spec->reentrancy != ActionSpec::Reentrancy::kParallel) {
        const std::vector<CallPtr> before = pending_;
        for (const CallPtr& p : before) {
            if (p->spec->id != action) continue;
            if (spec->reentrancy == ActionSpec::Reentrancy::kReject) return rejected("already pending");
            cancel(p, "superseded");
        }
    }
    call->token = ++tokens_;
    call->generation = generation_;
    call->epoch = epoch_;
    pending_.push_back(call);
    running_.push_back(call);
    const Value outcome = host_.start(Object{{"token", static_cast<double>(call->token)}, {"action", action}, {"args", given}, {"element", site.element},
        {"origin", origin_name(site)}, {"generation", static_cast<double>(generation_)}});
    std::erase(running_, call);
    if (outcome.is_null()) {
        unfinished_.emplace(call->token, call);
        if (const char* stale = stale_reason(*call)) cancel(call, stale);  // the handler closed its screen and went on
    } else {
        settle(call, outcome);  // delivered even when the handler itself closed the screen or left the world
    }
    return call;
}

const char* Scope::stale_reason(const ActionCall& call) const {
    return closed_ ? "screen closed" : call.generation != generation_ ? "document reloaded" : call.epoch != epoch_ ? "world or session changed" : nullptr;
}

void Scope::complete(std::int64_t token, const Value& outcome) {
    const auto node = unfinished_.extract(token);
    if (node.empty()) return;
    const CallPtr& call = node.mapped();
    const char* stale = stale_reason(*call);
    if (call->pending() && stale == nullptr) return settle(call, outcome);
    cancel(call, "stale");
    report_({Problem::Kind::kStaleCompletion, call->site, call->spec->id + " completed after its " + (stale == nullptr ? "call was cancelled" : stale) + "; result dropped"});
}

void Scope::settle(const CallPtr& call, const Value& outcome) {
    const std::string& id = call->spec->id;
    const Value* threw = outcome.field("threw");  // reported even when the call was cancelled meanwhile
    if (!call->pending() && threw == nullptr) return;
    if (const Value* failure = threw != nullptr ? threw : outcome.field("failed")) {
        report_({Problem::Kind::kActionFailed, call->site, id + ": " + (failure->string() == nullptr ? "" : *failure->string())});
        return settle(call, ActionCall::State::kFailed, {}, text(outcome, "message"));
    }
    const Value& result = member(outcome, "ok");
    if (const std::string problem = call->spec->result.problem(result); !problem.empty()) {
        const std::string message = error("RESULT_MISMATCH", id, call->site, "result " + call->spec->result.describe() + ": " + problem).what();
        report_({Problem::Kind::kResultMismatch, call->site, message});
        return settle(call, ActionCall::State::kFailed, {}, message);
    }
    settle(call, ActionCall::State::kSucceeded, result, {});
}

void Scope::settle(const CallPtr& call, ActionCall::State state, Value result, std::string why) {
    if (!call->pending()) return;
    call->state = state;
    call->result = std::move(result);
    call->error = std::move(why);
    std::erase(pending_, call);
    for (const auto& callback : std::exchange(call->callbacks, {})) call_back(*call, callback);
}

void Scope::call_back(const ActionCall& call, const std::function<void(const ActionCall&)>& callback) {
    try {
        callback(call);
    } catch (const std::exception& e) {
        report_({Problem::Kind::kCallbackFailed, call.site, call.spec->id + " callback: " + e.what()});
    }
}

void Scope::when_settled(const CallPtr& call, std::function<void(const ActionCall&)> callback) {
    if (call->pending()) call->callbacks.push_back(std::move(callback));
    else call_back(*call, callback);
}

void Scope::cancel(const CallPtr& call, const std::string& why) {
    if (!call->pending()) return;
    if (call->spec->cancellable) {
        const Value failures = host_.cancel(call->token);
        if (const Array* list = failures.array()) {
            for (const Value& f : *list) report_({Problem::Kind::kCancelHookFailed, call->site, call->spec->id + ": " + (f.string() == nullptr ? "" : *f.string())});
        }
    }
    settle(call, ActionCall::State::kCancelled, {}, why);
}

bool Scope::is_pending(std::string_view action) const {
    return std::ranges::any_of(pending_, [&](const CallPtr& c) { return c->spec->id == action; });
}

// --- The scope: lifetime ------------------------------------------------------------------------------------------------------------

// A call whose handler is on the stack caused this and is spared: it still answers whoever awaits it.
void Scope::cancel_pending(const std::string& why) {
    const std::vector<CallPtr> calls = pending_;
    for (const CallPtr& c : calls) if (std::ranges::find(running_, c) == running_.end()) cancel(c, why);
}

void Scope::advance_epoch(const std::string& reason) {
    epoch_++;
    cancel_pending("epoch change: " + reason);
}

void Scope::renew(const std::string& reason) {
    cancel_pending("reload: " + reason);
    generation_++;
}

void Scope::close() {
    if (closed_) return;
    cancel_pending("screen closed");
    closed_ = true;
    for (auto& [name, root] : roots_) {
        if (root.watches.empty()) continue;
        for (const WatchPtr& w : std::exchange(root.watches, {})) w->live = false;
        host_.unobserve(name);
    }
    drafts_.clear();
    errors_.clear();
}

}  // namespace mason::ui
