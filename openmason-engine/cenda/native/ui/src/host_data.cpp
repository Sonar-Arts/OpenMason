#include "host_data.hpp"

#include <algorithm>
#include <stdexcept>

namespace mason::ui {

// One open document on its host.
struct HostDocument {
    const std::shared_ptr<HostData> host;
    const std::unique_ptr<Scope>& scope;  // null until the session has made it
    std::vector<std::pair<std::string, std::shared_ptr<HostSource>>> observed;

    ~HostDocument() {
        for (const auto& [root, source] : observed) forget(root, *source);
        std::erase_if(host->documents_, [](const auto& d) { return d.expired(); });
    }

    void observe(const std::shared_ptr<HostDocument>& self, const std::string& root, const std::shared_ptr<HostSource>& source) {
        observed.emplace_back(root, source);
        source->observers_.push_back(std::make_shared<const HostSource::Observer>(HostSource::Observer{self, root}));
    }

    void unobserve(const std::string& root) {
        const auto it = std::ranges::find(observed, root, [](const auto& o) -> const std::string& { return o.first; });
        if (it == observed.end()) return;
        const std::shared_ptr<HostSource> source = it->second;
        observed.erase(it);
        forget(root, *source);
    }

private:
    void forget(const std::string& root, HostSource& source) const {
        std::erase_if(source.observers_, [&](const auto& o) {
            const auto d = o->document.lock();
            return d == nullptr || (d.get() == this && o->root == root);
        });
    }
};

namespace {

using Severity = Diagnostic::Severity;

// Never the same for two threads. (A std::thread::id may come again when its thread has ended.)
std::uint64_t this_thread() {
    static std::atomic<std::uint64_t> last = 0;
    thread_local const std::uint64_t mine = ++last;
    return mine;
}

// An item's identity as a host names it: the text of the field.
std::string plain_id(const Value& item, const std::string& identity) {
    const Value* v = item.field(identity);
    if (v == nullptr) return "null";
    if (const std::string* s = v->string()) return *s;
    if (const double* n = v->number()) return is_integral(*n) ? std::to_string(static_cast<std::int64_t>(*n)) : java_text(*n);
    return java_text(*v);
}

DataState decoded(HostSource::Bytes state) {
    std::size_t at = 0;
    return DataState::read(decode(state, at, kDocumentDepth));
}

}  // namespace

// --- Sources ----------------------------------------------------------------------------------------------------

HostSource::HostSource(Value type, std::optional<DataState> initial)
    : type_value_(std::move(type)), type_(DataType::read(type_value_)), collection_(!initial), state_(initial ? std::move(*initial) : DataState::ready(Array())) {
    if (collection_ && type_.identity.empty()) throw std::invalid_argument("a collection needs an identity field");
    if (const std::string p = problem(state_); !p.empty()) throw std::invalid_argument(p);
}

std::shared_ptr<HostData> HostSource::host() const {
    const std::lock_guard lock(mutex_);
    return host_.lock();
}

void HostSource::check_owner() const {
    if (const auto h = host()) h->check_owner(collection_ ? "DataCollection edit" : "DataCell.set");
}

void HostSource::supersede_post() {
    const std::lock_guard lock(mutex_);
    posted_.reset();
}

// Why the state does not fit; empty when it does.
std::string HostSource::problem(const DataState& state) const {
    if (collection_ && !state.is_ready()) return "a collection holds a list";
    const std::string p = state.is_ready() ? type_.problem(state.value) : std::string();
    return p.empty() ? p : (collection_ ? "collection of type " : "data cell of type ") + type_.describe() + ": " + p;
}

bool HostSource::same(Bytes state) const { return !bytes_.empty() && std::ranges::equal(state, bytes_); }

void HostSource::set(Bytes bytes) {
    check_owner();
    if (collection_) supersede_post();  // even by a list that does not fit
    if (same(bytes)) return supersede_post();
    DataState next = decoded(bytes);
    if (const std::string p = problem(next); !p.empty()) throw std::invalid_argument(p);
    supersede_post();
    replace(std::move(next), bytes);
}

void HostSource::post(Bytes state) {
    std::shared_ptr<HostData> to;
    {
        const std::lock_guard lock(mutex_);
        to = host_.lock();
        if (to == nullptr) throw std::logic_error(std::string("post() needs a ") + (collection_ ? "collection" : "cell") + " registered with a UiHost");
        const bool waits = posted_.has_value();
        posted_.emplace(state.begin(), state.end());
        if (waits) return;
    }
    to->enqueue(shared_from_this());
}

void HostSource::deliver() {
    std::optional<std::vector<uint8_t>> bytes;
    {
        const std::lock_guard lock(mutex_);
        bytes.swap(posted_);
    }
    if (!bytes || same(*bytes)) return;  // superseded, or nothing new
    DataState next = decoded(*bytes);
    const std::string p = problem(next);
    if (p.empty()) return replace(std::move(next), *bytes);
    host()->callbacks_.log(Severity::kError, (collection_ ? "posted collection rejected: " : "posted value rejected: ") + p);
    next = DataState::failed((collection_ ? "host posted an invalid list: " : "host posted an invalid value: ") + p);
    if (!collection_) return replace(std::move(next), {});
    bytes_.clear();
    state_ = std::move(next);
    fire({});
}

void HostSource::replace(DataState next, Bytes bytes) {
    bytes_.assign(bytes.begin(), bytes.end());
    if (!collection_) {
        if (next == state_) return;
        state_ = std::move(next);
        return fire({});
    }
    const ListChanges changes = diff_lists(items_, *next.value.array(), type_.identity).value_or(ListChanges());
    items_ = *next.value.array();
    if (!changes.empty() || !state_.is_ready()) changed(changes);
}

// The items were edited. A list that was not there before reaches the documents whole.
void HostSource::changed(const ListChanges& changes) {
    const bool was_ready = state_.is_ready();
    state_ = DataState::ready(items_);
    fire(was_ready ? changes : ListChanges());
}

void HostSource::changed(ListChange change) {
    ListChanges one;
    one.push_back(std::move(change));
    changed(one);
}

// A document that reacts may change this source again. It sees its own change at once, but not before every document has
// heard the ones made before it: each call delivers from the oldest change on until its own has reached everybody.
void HostSource::fire(const ListChanges& changes) {
    if (observers_.empty()) return;
    const auto alive = shared_from_this();
    const auto mine = std::make_shared<Round>(Round{state_, changes, observers_});
    rounds_.push_back(mine);
    while (true) {
        while (!rounds_.empty() && rounds_.front()->told_all()) rounds_.pop_front();
        if (mine->told_all()) return;
        const std::shared_ptr<Round> oldest = rounds_.front();
        tell(oldest->observers[oldest->next++], *oldest);
    }
}

void HostSource::tell(const std::shared_ptr<const Observer>& observer, const Round& round) {
    if (std::ranges::find(observers_, observer) == observers_.end()) return;  // it left meanwhile
    const auto document = observer->document.lock();
    if (document == nullptr || document->scope == nullptr) return;
    try {
        if (round.changes.empty()) document->scope->changed(observer->root, round.state);
        else document->scope->changed(observer->root, round.changes);
    } catch (const std::exception& e) {
        document->host->callbacks_.log(Severity::kError, std::string("UI data listener failed: ") + e.what());
    }
}

// --- Editing a collection ---------------------------------------------------------------------------------------

void HostSource::edit() {
    if (!collection_) throw std::logic_error("a cell has no items");
    check_owner();
    supersede_post();
    bytes_.clear();
}

std::string HostSource::item_key(const Value& item) const {
    std::string p = type_.members[0].problem(item);
    std::optional<std::string> key = p.empty() ? identity_of(item, type_.identity) : std::nullopt;
    if (p.empty() && !key) p = "item has no identity field '" + type_.identity + "'";
    if (!p.empty()) throw std::invalid_argument("collection item: " + p);
    return std::move(*key);
}

std::optional<std::size_t> HostSource::index_of(const std::string& key) const {
    const auto it = std::ranges::find_if(items_, [&](const Value& v) { return identity_of(v, type_.identity) == key; });
    return it == items_.end() ? std::nullopt : std::optional(static_cast<std::size_t>(it - items_.begin()));
}

void HostSource::insert(std::optional<int> index, const Value& item) {
    edit();
    if (index_of(item_key(item))) throw std::invalid_argument("identity " + plain_id(item, type_.identity) + " is already in the collection");
    const int size = static_cast<int>(items_.size()), at = index.value_or(size);
    if (at < 0 || at > size) throw std::out_of_range("Index: " + std::to_string(at) + ", Size: " + std::to_string(size));
    items_.insert(items_.begin() + at, item);
    changed(ListChange{ListChange::Kind::kInsert, at, 0, item});
}

void HostSource::update(const Value& item) {
    edit();
    const auto at = index_of(item_key(item));
    if (!at) throw std::invalid_argument("no item with identity " + plain_id(item, type_.identity));
    if (items_[*at] == item) return;
    items_[*at] = item;
    changed(ListChange{ListChange::Kind::kUpdate, static_cast<int>(*at), 0, item});
}

bool HostSource::remove(std::string_view identity) {
    edit();
    const auto it = std::ranges::find_if(items_, [&](const Value& v) { return plain_id(v, type_.identity) == identity; });
    if (it == items_.end()) return false;
    const int at = static_cast<int>(it - items_.begin());
    items_.erase(it);
    changed(ListChange{ListChange::Kind::kRemove, at, 0, {}});
    return true;
}

void HostSource::move(int from, int to) {
    edit();
    if (from == to) return;
    const int size = static_cast<int>(items_.size());
    for (const int i : {from, to}) if (i < 0 || i >= size) throw std::out_of_range("Index " + std::to_string(i) + " out of bounds for length " + std::to_string(size));
    Value item = std::move(items_[static_cast<std::size_t>(from)]);
    items_.erase(items_.begin() + from);
    items_.insert(items_.begin() + to, std::move(item));
    changed(ListChange{ListChange::Kind::kMove, from, to, {}});
}

// --- What a host offers -----------------------------------------------------------------------------------------

Value HostData::Root::description() const {
    Object out{{"contract", contract}, {"type", source->type()}};
    if (commit) out.emplace_back("commit", *commit);
    return out;
}

void HostData::add_root(const std::string& name, const std::shared_ptr<HostSource>& source, const std::string& contract, int version, std::optional<std::string> commit) {
    const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
    if (name.empty() || !letter(name[0]) || !std::ranges::all_of(name, [&](char c) { return letter(c) || (c >= '0' && c <= '9'); })) {
        throw std::invalid_argument("data root must be an identifier: " + name);
    }
    if (!roots_.emplace(name, Root{source, contract, version, std::move(commit)}).second) throw std::invalid_argument("data root " + name + " is already registered");
    {
        const std::lock_guard lock(source->mutex_);
        source->host_ = weak_from_this();
    }
    revision_++;
}

void HostData::add_action(const std::string& id, int version, Value description) {
    if (!actions_.emplace(id, Action{version, std::move(description)}).second) throw std::invalid_argument("action " + id + " is already registered");
    revision_++;
}

namespace {

void newest(Versions& versions, const std::string& id, int version) {
    int& v = versions[id];
    v = std::max(v, version);
}

Value value_of(const Versions& versions) {
    Object out;
    for (const auto& [id, version] : versions) out.emplace_back(id, version);
    return out;
}

}  // namespace

void HostData::offer(const std::string& contract, int version) {
    newest(offered_, contract, version);
    revision_++;
}

void HostData::offer_provider(const std::string& id, int version) {
    newest(providers_, id, version);
    revision_++;
}

Versions HostData::contracts() const {
    Versions out = offered_;
    for (const auto& [name, root] : roots_) newest(out, root.contract, root.version);
    for (const auto& [id, action] : actions_) {
        if (const std::string* contract = action.description.field("contract")->string()) newest(out, *contract, action.version);
    }
    return out;
}

const std::string* HostData::contract_of(std::string_view root) const {
    const auto it = roots_.find(root);
    return it == roots_.end() ? nullptr : &it->second.contract;
}

Value HostData::describe() const {
    Object roots, actions;
    for (const auto& [name, root] : roots_) roots.emplace_back(name, root.description());
    for (const auto& [id, action] : actions_) actions.emplace_back(id, action.description);
    Array semantics;
    for (const std::string_view s : kLayoutSemantics) semantics.emplace_back(s);
    return Object{{"uiApi", kUiApi}, {"layoutSemantics", std::move(semantics)}, {"hostApis", value_of(contracts())}, {"providers", value_of(providers_)},
        {"roots", std::move(roots)}, {"actions", std::move(actions)}};
}

// --- The UI thread ----------------------------------------------------------------------------------------------

void HostData::enqueue(Task task) {
    const std::lock_guard lock(mutex_);
    tasks_.push_back(std::move(task));
}

void HostData::post(std::int64_t task) { enqueue(task); }

std::optional<HostData::Task> HostData::next_task() {
    const std::lock_guard lock(mutex_);
    if (tasks_.empty()) return std::nullopt;
    Task t = std::move(tasks_.front());
    tasks_.pop_front();
    return t;
}

std::size_t HostData::waiting() const {
    const std::lock_guard lock(mutex_);
    return tasks_.size();
}

int HostData::drain() {
    if (owner_ != this_thread()) {
        std::string name = callbacks_.thread_name();
        const std::lock_guard lock(mutex_);
        owner_name_ = std::move(name);
        owner_ = this_thread();
    }
    int count = 0;
    for (int round = 0; round < kDrainRounds; round++) {
        const std::size_t batch = waiting();  // what these post is for the next round
        if (batch == 0) return count;
        for (std::size_t i = 0; i < batch; i++) {
            const std::optional<Task> task = next_task();
            if (!task) break;  // one of them drained as well
            count++;
            if (const std::int64_t* own = std::get_if<std::int64_t>(&*task)) {
                callbacks_.run(*own);
                continue;
            }
            try {
                std::get<std::shared_ptr<HostSource>>(*task)->deliver();
            } catch (const std::exception& e) {
                callbacks_.log(Severity::kError, std::string("UI task failed: ") + e.what());
            }
        }
    }
    if (waiting() > 0 && !warned_) {
        warned_ = true;
        callbacks_.log(Severity::kWarning, "UI tasks still re-posting after " + std::to_string(kDrainRounds) + " rounds in one drain; the rest runs next frame");
    }
    return count;
}

void HostData::check_owner(std::string_view what) const {
    const std::uint64_t owner = owner_;
    if (owner == 0 || owner == this_thread()) return;
    const std::string here = callbacks_.thread_name();
    const std::lock_guard lock(mutex_);
    throw std::logic_error(std::string(what) + " on thread " + here + "; UI data is confined to " + owner_name_ + " (post() from other threads)");
}

// --- Documents --------------------------------------------------------------------------------------------------

Value HostData::start(const std::shared_ptr<HostDocument>& document, const Value& call) {
    const std::int64_t number = ++last_call_;
    Object asked{{"call", static_cast<double>(number)}, {"document", document->scope->document_id()}};
    for (const Field& f : *call.object()) if (f.first != "token") asked.push_back(f);
    calls_.push_back({number, static_cast<std::int64_t>(*call.field("token")->number()), document});
    Value outcome = callbacks_.start(asked);
    if (!outcome.is_null()) std::erase_if(calls_, [&](const Call& c) { return c.number == number; });
    return outcome;
}

Value HostData::cancel(const HostDocument& document, std::int64_t token) {
    const auto it = std::ranges::find_if(calls_, [&](const Call& c) { return c.token == token && c.document.lock().get() == &document; });
    return it == calls_.end() ? Value() : callbacks_.cancel(it->number);
}

void HostData::complete(std::int64_t call, const Value& outcome) {
    const auto it = std::ranges::find(calls_, call, &Call::number);
    if (it == calls_.end()) return;
    const std::int64_t token = it->token;
    const std::shared_ptr<HostDocument> document = it->document.lock();
    calls_.erase(it);
    if (document != nullptr) document->scope->complete(token, outcome);
}

void HostData::advance_epoch(const std::string& reason) {
    const auto open = documents_;
    for (const auto& d : open) {
        const auto document = d.lock();
        if (document != nullptr && document->scope != nullptr) document->scope->advance_epoch(reason);
    }
}

DataHost data_host(const std::shared_ptr<HostData>& host, const std::unique_ptr<Scope>& scope) {
    const auto d = std::make_shared<HostDocument>(host, scope);
    host->documents_.push_back(d);
    const auto source_of = [d](const std::string& root) -> const std::shared_ptr<HostSource>& { return d->host->roots_.find(root)->second.source; };
    DataHost out;
    out.root = [d](const std::string& name) {
        const auto it = d->host->roots_.find(name);
        return it == d->host->roots_.end() ? Value() : it->second.description();
    };
    out.action = [d](const std::string& id) {
        const auto it = d->host->actions_.find(id);
        return it == d->host->actions_.end() ? Value() : it->second.description;
    };
    out.state = [d, source_of](const std::string& root, bool observe) {
        const std::shared_ptr<HostSource>& source = source_of(root);
        if (observe) d->observe(d, root, source);
        return source->state().wire();
    };
    out.unobserve = [d](const std::string& root) { d->unobserve(root); };
    out.validate = [d](const Value& edit) { return d->host->callbacks_.validate(edit); };
    out.start = [d](const Value& call) { return d->host->start(d, call); };
    out.cancel = [d](std::int64_t token) { return d->host->cancel(*d, token); };
    return out;
}

}  // namespace mason::ui
