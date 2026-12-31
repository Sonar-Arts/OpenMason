// The host's side of the data contract (docs/ui-program/ui-data-binding.md): the data and actions a game offers its
// documents. A document connects through data_host() and hears of a change the moment it is made.
//
// UI thread only, but for the posts: the thread that drains is the UI thread, and changing a source of the host on
// another one throws from the first drain on. Before it nothing is checked.
#pragma once

#include "data.hpp"

#include <atomic>
#include <deque>
#include <mutex>
#include <span>
#include <variant>

namespace mason::ui {

using Versions = std::map<std::string, int, std::less<>>;  // contract or provider id -> newest version

class HostData;
struct HostDocument;

// One root's data: a cell (a typed value, replaced as a whole) or a collection (a list whose items have an identity,
// edited item by item).
class HostSource : public std::enable_shared_from_this<HostSource> {
public:
    using Bytes = std::span<const uint8_t>;  // an encoded DataState; of a collection, a ready list

    // `type` as DataType::read takes it. Without an initial state a collection, which starts empty.
    HostSource(Value type, std::optional<DataState> initial);
    HostSource(const HostSource&) = delete;
    HostSource& operator=(const HostSource&) = delete;

    const Value& type() const { return type_value_; }
    const DataState& state() const { return state_; }
    const Array& items() const { return items_; }  // of a collection; while it is failed the last good ones
    std::size_t observers() const { return observers_.size(); }  // documents that watch it, once for each root it is

    // Replaces the state; the items of a collection are compared with those it has. What does not fit the type throws
    // std::invalid_argument. The bytes of the last time again cost a comparison.
    void set(Bytes state);
    // Any thread: `set` at the next drain. Only the last one of a frame counts, and a later change on the UI thread
    // supersedes it. What does not fit turns the source failed: whoever posts never hears of it.
    void post(Bytes state);

    // Of a collection.
    void insert(std::optional<int> index, const Value& item);  // none: at the end
    void update(const Value& item);  // the one with its identity
    bool remove(std::string_view identity);  // false: there is none
    void move(int from, int to);

private:
    friend class HostData;
    friend struct HostDocument;
    struct Observer {
        std::weak_ptr<HostDocument> document;
        std::string root;
    };
    struct Round {  // one change on its way to the documents that watched when it was made
        DataState state;
        ListChanges changes;  // that led to it; empty: it was replaced
        std::vector<std::shared_ptr<const Observer>> observers;
        std::size_t next = 0;
        bool told_all() const { return next == observers.size(); }
    };

    std::shared_ptr<HostData> host() const;
    void check_owner() const;
    void supersede_post();
    void edit();  // before every change of a collection
    void deliver();  // the post
    std::string problem(const DataState& state) const;
    bool same(Bytes state) const;
    void replace(DataState state, Bytes bytes);
    void changed(const ListChanges& changes);
    void changed(ListChange change);
    void fire(const ListChanges& changes);
    void tell(const std::shared_ptr<const Observer>& observer, const Round& round);
    std::string item_key(const Value& item) const;  // throws std::invalid_argument for an unfit item
    std::optional<std::size_t> index_of(const std::string& key) const;

    const Value type_value_;
    const DataType type_;
    const bool collection_;
    DataState state_;
    Array items_;  // of a collection, also while it is failed
    std::vector<uint8_t> bytes_;  // that led to the state; empty: something else did
    std::vector<std::shared_ptr<const Observer>> observers_;
    std::deque<std::shared_ptr<Round>> rounds_;  // under way, the oldest first

    mutable std::mutex mutex_;  // guards what is below
    std::weak_ptr<HostData> host_;
    std::optional<std::vector<uint8_t>> posted_;
};

class HostData : public std::enable_shared_from_this<HostData> {
public:
    static constexpr int kUiApi = 1;  // the newest Lua `ui` API of this runtime
    static constexpr std::string_view kLayoutSemantics[] = {"flex-1"};
    // Follow-up work one drain runs. A task that keeps posting itself goes on next frame instead of holding this one.
    static constexpr int kDrainRounds = 8;

    // What it asks whoever implements the host.
    struct Callbacks {
        // {call: its number, document, action, args, element, origin, generation} -> as DataHost::start; when null,
        // `complete` follows.
        std::function<Value(const Value& call)> start;
        std::function<Value(std::int64_t call)> cancel;     // as DataHost::cancel
        std::function<Value(const Value& edit)> validate;   // as DataHost::validate
        std::function<void(std::int64_t task)> run;         // a posted task's turn
        std::function<void(Diagnostic::Severity, const std::string&)> log;
        std::function<std::string()> thread_name;           // of the calling thread
    };

    explicit HostData(Callbacks callbacks) : callbacks_(std::move(callbacks)) {}
    HostData(const HostData&) = delete;
    HostData& operator=(const HostData&) = delete;

    // What it offers. A name that is taken or malformed throws std::invalid_argument.
    // `commit`: the action that applies edits of the root; none: it is read-only.
    void add_root(const std::string& name, const std::shared_ptr<HostSource>& source, const std::string& contract, int version, std::optional<std::string> commit);
    void add_action(const std::string& id, int version, Value description);  // as DataHost::action answers
    void offer(const std::string& contract, int version);  // that something else implements
    void offer_provider(const std::string& id, int version);

    Versions contracts() const;  // of the roots and the actions too
    const Versions& providers() const { return providers_; }
    const std::string* contract_of(std::string_view root) const;  // null: no such root
    // {uiApi, layoutSemantics: [id], hostApis: {id: version}, providers: {id: version}, roots: {name: {contract, type,
    // commit?}}, actions: {id: description}}: what an editor needs to know of it.
    Value describe() const;
    int revision() const { return revision_; }  // goes up with everything it offers

    // Any thread: `run` is asked for this task at the next drain.
    void post(std::int64_t task);
    // Runs what was posted, tasks and data in one order, once a frame. Returns how many that were.
    int drain();
    void check_owner(std::string_view what) const;  // throws std::logic_error on any other thread than the UI's

    void complete(std::int64_t call, const Value& outcome);
    // The world was left: every pending call of every document is cancelled.
    void advance_epoch(const std::string& reason);

private:
    friend class HostSource;
    friend struct HostDocument;
    friend DataHost data_host(const std::shared_ptr<HostData>& host, const std::unique_ptr<Scope>& scope);
    using Task = std::variant<std::int64_t, std::shared_ptr<HostSource>>;
    struct Root {
        std::shared_ptr<HostSource> source;
        std::string contract;
        int version;
        std::optional<std::string> commit;
        Value description() const;
    };
    struct Action {
        int version;
        Value description;
    };
    struct Call {
        std::int64_t number, token;  // the scope's name for it
        std::weak_ptr<HostDocument> document;
    };

    void enqueue(Task task);
    std::optional<Task> next_task();
    std::size_t waiting() const;
    Value start(const std::shared_ptr<HostDocument>& document, const Value& call);
    Value cancel(const HostDocument& document, std::int64_t token);

    const Callbacks callbacks_;
    std::map<std::string, Root, std::less<>> roots_;
    std::map<std::string, Action, std::less<>> actions_;
    Versions offered_, providers_;
    int revision_ = 0;
    std::vector<std::weak_ptr<HostDocument>> documents_;  // in the order they were opened
    std::vector<Call> calls_;  // whose handler runs or still owes a result
    std::int64_t last_call_ = 0;
    bool warned_ = false;  // of tasks without an end
    std::atomic<std::uint64_t> owner_ = 0;  // the UI thread; 0 before the first drain

    mutable std::mutex mutex_;  // guards what is below
    std::deque<Task> tasks_;
    std::string owner_name_;
};

// Connects a document, until the scope that holds the answer is gone. `scope`: where its session keeps that scope.
DataHost data_host(const std::shared_ptr<HostData>& host, const std::unique_ptr<Scope>& scope);

}  // namespace mason::ui
