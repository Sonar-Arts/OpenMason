// What a document sees of its host (docs/ui-program/ui-data-binding.md): data roots, drafts of its edits, action calls.
//
// The host owns the data and the actions. A Scope mirrors the roots its document watches and the host pushes what
// changed; nothing is read back per cell. The order the document sees:
//  - `changed` takes the changes in the order they were made and finishes each one, watchers included, before the
//    next. Watchers run in registration order, only when their value differs from the last one they saw; one that was
//    dropped by an earlier one in the same round is not called.
//  - The host pushes a change the moment it is made (host_data.hpp), also from inside `start` or `cancel`. A change made
//    while a document hears of an earlier one of the same source comes after it for every document.
//  - `advance_epoch` cancels the pending calls first; the host resets its data after it.
#pragma once

#include "style.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace mason::ui {

// --- Paths, types, states -------------------------------------------------------------------------------------

// "session.players[1].name", or relative to a data source: ".name", ".".
struct DataPath {
    struct Segment {
        std::string name;
        int index = -1;  // of a list item; -1: a field
        friend bool operator==(const Segment&, const Segment&) = default;
    };
    bool relative = true;
    std::vector<Segment> segments;

    static DataPath parse(std::string_view text);  // throws std::invalid_argument
    const std::string& root() const;               // throws std::invalid_argument when relative
    std::size_t first() const { return relative ? 0 : 1; }  // the first segment below the root (or source)
    bool is_source() const { return segments.size() == first(); }  // the root or source itself
    DataPath resolve(const DataPath& below) const;
    bool contains(const DataPath& other) const;  // this path, or one below it
    const Value* evaluate(const Value& source) const;  // null (the pointer) when absent
    // `source` with this member replaced; throws std::invalid_argument for a list item that is not there.
    Value with(const Value& source, const Value& replacement) const;
    std::string text() const;
    friend bool operator==(const DataPath&, const DataPath&) = default;
};

// The schema of a value the host exposes.
// Encoded as "any", "int", "int?" (accepts null), {fields: {name: type}, nullable} or {item: type, identity, nullable}.
struct DataType {
    std::optional<ValueType> kind;  // none: anything goes
    bool nullable = true;
    std::vector<std::string> names;  // an object's fields
    std::vector<DataType> members;   // their types; a list's one item type
    std::string identity;            // the field that identifies a list's items; empty: none

    static DataType read(const Value& value);
    // Why `value` does not fit, naming the member; empty when it does.
    std::string problem(const Value& value, const std::string& at = {}) const;
    std::string describe() const;
    const DataType* child(const DataPath::Segment& segment) const;
    const DataType* at(const DataPath& path) const;  // null: the schema has no such member

private:
    struct Place;
    std::string problem(const Value& value, const Place& at) const;
};

// What a source offers now. Encoded as "loading", "missing", {ready: value} or {failed: message}.
struct DataState {
    enum class Kind { kReady, kLoading, kMissing, kFailed } kind = Kind::kMissing;
    Value value;          // when ready; a ready null says "nothing"
    std::string message;  // when failed

    static DataState read(const Value& value);
    Value wire() const;
    static DataState ready(Value value) { return {Kind::kReady, std::move(value), {}}; }
    static DataState failed(std::string message) { return {Kind::kFailed, {}, std::move(message)}; }
    bool is_ready() const { return kind == Kind::kReady; }
    DataState at(const DataPath& path) const;
    friend bool operator==(const DataState&, const DataState&) = default;
};

// --- Lists -----------------------------------------------------------------------------------------------------

// One edit of a list; indices are those just before it.
// Encoded as ["insert", index, item], ["remove", index], ["update", index, item], ["move", from, to].
struct ListChange {
    enum class Kind { kInsert, kRemove, kUpdate, kMove } kind = Kind::kInsert;
    int index = 0, to = 0;
    Value item;

    static ListChange read(const Value& value);
    friend bool operator==(const ListChange&, const ListChange&) = default;
};
using ListChanges = std::vector<ListChange>;

// An item's identity as text; none when it lacks a scalar one.
std::optional<std::string> identity_of(const Value& item, std::string_view field);
// Changes that turn `before` into `after`, matching items by identity (empty: by position); none when an item has no
// unique identity.
std::optional<ListChanges> diff_lists(const Array& before, const Array& after, const std::string& identity);
// False, with `items` half changed, when the changes do not fit.
bool apply_changes(Array& items, const ListChanges& changes);

// --- The host --------------------------------------------------------------------------------------------------

// What a scope asks of its host. Unknown names answer null.
struct DataHost {
    // {type, contract, commit?}; `commit` is the action that applies edits, absent for a read-only root.
    // Asked until it exists, then never again.
    std::function<Value(const std::string& root)> root;
    // {contract, since, params, result, reentrancy: "reject" | "cancel" | "parallel", cancellable}. Same.
    std::function<Value(const std::string& id)> action;
    // The root's DataState now; with `observe` its changes are pushed from here on.
    std::function<Value(const std::string& root, bool observe)> state;
    std::function<void(const std::string& root)> unobserve;
    // {root, path, value, draft: the root with the edit applied} -> the problem, or null.
    std::function<Value(const Value& edit)> validate;
    // {token, action, args, element, origin, generation} -> how the handler returned: null while it still runs
    // (`complete` follows), {ok: result}, {failed: text, message}, or {threw: text, message} when it never started.
    std::function<Value(const Value& call)> start;
    // Tells a cancellable handler, which may be on the stack; answers with the texts of its hooks' failures.
    std::function<Value(std::int64_t token)> cancel;
};

// Where a read, edit or call came from.
struct CallSite {
    enum class Origin { kBinding, kScript, kGraph, kHost };
    std::string element;
    Origin origin = Origin::kHost;
};

// A call that does not fit the host contract. `code` is a UiActionException.Code by name.
struct ActionError : std::runtime_error {
    ActionError(std::string error_code, const std::string& message) : std::runtime_error(message), code(std::move(error_code)) {}
    std::string code;
};

// Something noticed at run time; never thrown into the frame.
struct Problem {
    enum class Kind { kActionFailed, kResultMismatch, kCallbackFailed, kCancelHookFailed, kStaleCompletion, kInvalidEdit } kind;
    CallSite site;
    std::string message;

    Diagnostic diagnostic() const;
};

// --- Calls and watches ------------------------------------------------------------------------------------------

struct ActionSpec {
    enum class Reentrancy { kReject, kCancelPrevious, kParallel };
    std::string id, contract;
    int since = 1;
    DataType params, result;
    Reentrancy reentrancy = Reentrancy::kReject;
    bool cancellable = false;
};

// One invocation: pending, then exactly one final state.
struct ActionCall {
    enum class State { kPending, kSucceeded, kFailed, kCancelled, kRejected } state = State::kPending;
    std::shared_ptr<const ActionSpec> spec;
    CallSite site;
    std::int64_t token = 0;  // the host's name for it; 0: never started
    std::int64_t generation = 0, epoch = 0;
    Value result;
    std::string error;  // why it did not succeed
    std::vector<std::function<void(const ActionCall&)>> callbacks;

    bool pending() const { return state == State::kPending; }
};
using CallPtr = std::shared_ptr<ActionCall>;

struct Watch {
    // The changes are those that led to the state; empty when it was replaced, or `path` is not a whole root.
    using Changed = std::function<void(const DataState&, const ListChanges&)>;
    DataPath path;
    Changed changed;
    DataState last;
    bool live = true;
};
using WatchPtr = std::shared_ptr<Watch>;  // null: nothing to watch

// The staged members of one root, laid over whatever the source holds now.
class Draft {
public:
    struct Staged {
        DataPath path;
        Value value;
        std::optional<Value> base;  // what the source held when it was staged
        std::int64_t serial;
    };

    void stage(const DataPath& path, const Value& value, const Value& committed);
    bool drop(const DataPath& path);  // with everything below it
    void drop(const std::vector<Staged>& applied);  // unless staged again since
    // The drafted root; none when it equals the source.
    const std::optional<Value>& over(const Value& committed);
    void source_changed() { memo_.reset(); }
    std::vector<DataPath> conflicts(const Value& committed) const;
    const std::vector<Staged>& staged() const { return staged_; }

private:
    std::vector<Staged> staged_;
    std::optional<std::optional<Value>> memo_;
    std::int64_t serials_ = 0;
};

// --- The scope ----------------------------------------------------------------------------------------------------

// Everything one open document holds on its host. Bindings, scripts and graphs all go through it.
class Scope {
public:
    // `contracts`: contract id -> version the document declares; none: unchecked.
    Scope(std::string document_id, std::optional<std::map<std::string, int, std::less<>>> contracts, DataHost host,
          std::function<void(const Problem&)> report);
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

    // Data, drafted edits included.
    DataState read(const DataPath& path);
    const DataType* type_of(const DataPath& path);  // null when nothing declares it, or the document may not see it
    bool has_root(const std::string& name) { return find_root(name) != nullptr; }
    std::string list_identity(const DataPath& path);  // of a list the host declares, visible or not
    // Why the document may not observe the path's root; empty when it may, or there is no such root.
    std::string undeclared(const DataPath& path);
    void require_declared(const DataPath& path, const CallSite& site);  // throws ActionError
    WatchPtr watch(DataPath path, Watch::Changed changed);
    void unwatch(const WatchPtr& watch);
    std::size_t watch_count() const;

    // Edits. `stage` answers with the problem, or nothing when it was accepted.
    std::optional<std::string> stage(const DataPath& path, const Value& value, const CallSite& site);
    CallPtr apply(const std::string& root, const CallSite& site);  // null when there is nothing to apply
    std::vector<CallPtr> apply_all(const CallSite& site);
    void cancel_edits();
    void cancel_edits(const std::string& root);
    void cancel_edits(const std::string& root, const DataPath& path);
    std::vector<std::string> dirty_roots();
    std::vector<DataPath> staged_paths(const std::string& root);
    std::vector<DataPath> conflicts(const std::string& root);
    const std::string* last_error(const std::string& root) const;  // why its last apply failed

    // Actions. `invoke` throws ActionError for a call that does not fit the contract.
    CallPtr invoke(const std::string& action, const Value& args, const CallSite& site);
    void cancel(const CallPtr& call, const std::string& why = "cancelled by caller");
    void when_settled(const CallPtr& call, std::function<void(const ActionCall&)> callback);  // now, when it already is
    const std::vector<CallPtr>& pending_calls() const { return pending_; }
    bool is_pending(std::string_view action) const;

    // The host's pushes.
    void changed(const std::string& root, DataState state);
    void changed(const std::string& root, const ListChanges& edits);
    void changed(const Value& batch);  // [{root, state} | {root, changes: [ListChange]}]
    void complete(std::int64_t token, const Value& outcome);  // as DataHost::start answers
    void advance_epoch(const std::string& reason);  // the world was left

    // Reload: pending calls are cancelled and what they still deliver is stale.
    void renew(const std::string& reason);
    void close();  // idempotent; nothing reaches the document afterwards
    bool closed() const { return closed_; }
    std::int64_t generation() const { return generation_; }
    std::int64_t epoch() const { return epoch_; }
    const std::string& document_id() const { return document_id_; }

private:
    struct Root {
        std::string name, contract;
        DataType type;
        std::optional<std::string> commit;
        DataState state;  // kept up to date while there are watches
        std::vector<WatchPtr> watches;
    };

    Root* find_root(const std::string& name);
    Root* watched(std::string_view name);
    std::shared_ptr<const ActionSpec> find_action(const std::string& id);
    std::string undeclared(const Root& root) const;
    DataState source(Root& root);
    Draft* draft_of(std::string_view root);
    std::optional<Value> drafted(Root& root);
    std::size_t drop_draft(std::string_view root) { return std::erase_if(drafts_, [&](const auto& d) { return d.first == root; }); }
    void refresh(const std::string& root);
    void fire(Root& root, const ListChanges& changes);
    std::string describe(const CallSite& site) const;
    ActionError error(const char* code, const std::string& subject, const CallSite& site, const std::string& detail) const;
    void settle(const CallPtr& call, ActionCall::State state, Value result, std::string error);
    void settle(const CallPtr& call, const Value& outcome);
    void call_back(const ActionCall& call, const std::function<void(const ActionCall&)>& callback);
    void cancel_pending(const std::string& why);
    const char* stale_reason(const ActionCall& call) const;  // null: still current

    const std::string document_id_;
    const std::optional<std::map<std::string, int, std::less<>>> contracts_;
    const DataHost host_;
    const std::function<void(const Problem&)> report_;
    std::map<std::string, Root, std::less<>> roots_;
    std::map<std::string, std::shared_ptr<const ActionSpec>, std::less<>> actions_;
    std::vector<std::pair<std::string, Draft>> drafts_;  // in the order the roots were first edited
    std::map<std::string, std::string, std::less<>> errors_;
    std::vector<CallPtr> pending_, running_;  // running: the handler is on the stack
    std::map<std::int64_t, CallPtr> unfinished_;  // the host still owes a completion
    std::int64_t generation_ = 1, epoch_ = 1, tokens_ = 0;
    bool closed_ = false;
};

}  // namespace mason::ui
