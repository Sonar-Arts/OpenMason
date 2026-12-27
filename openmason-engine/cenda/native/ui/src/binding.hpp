// Connects a document to its scope: every declarative binding of every element, kept up to date from what the host
// pushes (docs/ui-program/ui-data-binding.md section 3), and lists of rows built from a template (section 5).
#pragma once

#include "data.hpp"
#include "instance.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace mason::ui {

// A pure function a binding names. It may throw: what() is the failure as reported; none means it returned nothing.
struct Converter {
    using Function = std::function<std::optional<Value>(const Value&)>;
    DataType result;
    Function to;
    Function back;  // empty: one-way
};
using Converters = std::function<std::shared_ptr<const Converter>(const std::string& name)>;  // null when unknown

struct BindingStatus {
    // Anything but active: the target shows its authored or default value.
    enum class State { kActive, kNull, kLoading, kMissing, kFailed, kInvalid, kWriteOnly } state = State::kLoading;
    std::string detail;
};

// Data the binder sets itself: a row's item, a component's live parameters.
struct Cell {
    DataState state;
    std::vector<WatchPtr> watches;

    void set(DataState next);
};

// The data an element inherits, or a member of it: host data under an absolute path, else a path below a cell.
struct Feed {
    std::shared_ptr<Cell> cell;
    DataPath path;

    bool is_host() const { return !path.relative; }
    Feed below(const DataPath& member) const { return {cell, path.resolve(member)}; }
};

class Binder;

// One binding on one element: source, converter, type check, the element's binding layer; and the way back.
class TargetBinding : public std::enable_shared_from_this<TargetBinding> {
public:
    // `param`: the target is a parameter of a component, its values go to `params` instead of the element.
    TargetBinding(Binder& binder, Element& element, const Binding& definition, Feed feed, std::shared_ptr<Cell> params);

    const Binding& def;
    BindingStatus status;

    void start();
    void stop();
    void write_back(const Value& edited);  // stages a local edit into the scope's draft
    void revert();                         // drops the local edit
    bool writes_back() const { return def.mode == BindingMode::kTwoWay || def.mode == BindingMode::kToSource; }

private:
    void apply(const DataState& state);
    void apply(const Value& value);
    void put(const Value* value);  // null: the authored value shows again
    void fail(const char* code, bool clear, std::string message);
    void report(Diagnostic::Severity severity, const char* code, std::string message);

    Binder& binder_;
    const ElementPtr el_;  // outlives a callback that removes the element
    const Feed feed_;
    const std::string_view kind_, name_;  // of the target
    const std::shared_ptr<Cell> params_;
    std::shared_ptr<const Converter> converter_;
    WatchPtr watch_;
    bool applied_ = false;
};

// A ListView bound to a collection. Rows follow their items by identity; with an itemHeight only the visible rows
// exist and scrolling gives them other items.
class ListBinding : public std::enable_shared_from_this<ListBinding> {
public:
    ListBinding(Binder& binder, Element& view, Feed feed);

    BindingStatus status;

    Element& view() const { return *view_; }
    const Array& items() const { return items_; }
    std::vector<Element*> rows() const;  // in order; virtualized: the window only
    const Value* item_of(const Element& row) const;
    bool virtualized() const { return item_height() > 0; }
    int columns() const;
    std::int64_t first_index() const { return virtualized() ? first_ : 0; }  // of the first item a row shows
    const Value* selected() const;
    void select(std::int64_t index);  // out of range: nothing

private:
    friend class Binder;
    struct Row {
        ElementPtr el;
        std::shared_ptr<Cell> item;
        std::optional<std::string> id = {};
    };

    void start();
    void stop();
    void changed(const DataState& state, const ListChanges& changes);
    void show_items(const std::optional<ListChanges>& changes, const Array& next);  // none: rebuild
    void replay(const ListChanges& changes);
    void rebuild(const Array& next);
    Row new_row(std::size_t position, const Value& item);
    std::optional<std::string> show(Row& row, std::size_t index);  // the identity it showed, when it was recycled
    void drop_rows();
    bool any_row_gone() const;
    void refresh_window(bool force);
    void ensure_spacers();
    Element* row_showing(const std::optional<std::string>& id) const;
    void apply_grid();
    void retain_selection();
    void refresh_checked();
    void clicked(const Element& row);
    double item_height() const;
    std::optional<std::string> id_of(std::size_t index) const;
    std::optional<std::size_t> index_of(const std::optional<std::string>& id) const;

    Binder& binder_;
    const ElementPtr view_;
    const Feed feed_;
    std::shared_ptr<const Node> template_;  // null: nothing to build rows from
    std::vector<Row> rows_;
    Array items_;
    std::string identity_;  // empty: items are told apart by position
    std::optional<std::string> selected_;
    ElementPtr top_, bottom_;  // spacers that keep the scroll extent
    WatchPtr watch_;
    std::int64_t first_ = 0;
    int row_serial_ = 0;
    bool grid_applied_ = false, live_ = true;
};

class Binder {
public:
    Binder(Instance& instance, Scope& scope, Converters converters);
    Binder(const Binder&) = delete;
    Binder& operator=(const Binder&) = delete;

    // Unset ones are skipped.
    std::function<void(Element& row)> row_recycled;  // it shows another item: its animations and scripts start over
    // One window refresh: rows that got another item or were dropped, each with the row now showing its old item (or
    // null), all as before the refresh. Focus follows its item; apply the batch at once.
    std::function<void(std::span<const std::pair<Element*, Element*>>)> rows_recycled;
    std::function<void(const ListBinding&)> selection_changed;

    void bind();   // binds every element; set the callbacks and the instance's hooks first
    void close();  // releases everything it holds; the scope is the caller's
    void sync();   // after layout: list windows follow the laid-out viewport

    // From the instance's hooks.
    void inserted(Element& subtree) { if (!closed_) bind_tree(subtree); }
    void removing(Element& subtree) { unbind_tree(subtree); }
    void scrolled(Element& container);
    void written(Element& element, const std::string& target, const Value& value);
    void reloaded();  // after Instance::reload

    // From input, when an event reaches `element` and before scripts hear it there.
    void clicked(Element& element);
    void committed(Element& field, const std::string& text);

    void revert_edits();  // drops the draft and every edit in progress

    const BindingStatus* status(const Element& element, std::string_view target) const;  // null: not bound
    ListBinding* list(const Element& view) const;  // null: no list
    std::size_t bound_elements() const { return bound_.size(); }
    std::size_t cell_watches() const;

private:
    friend class TargetBinding;
    friend class ListBinding;
    struct Bound {
        std::vector<std::shared_ptr<TargetBinding>> targets;
        std::shared_ptr<ListBinding> list;
        std::weak_ptr<ListBinding> row_of;  // set on a list's row
    };

    void bind_tree(Element& e);
    void bind_element(Element& e);
    void unbind_tree(Element& e);
    void release_all();
    Feed host_feed(const Element& e, DataPath path);
    const Feed& context_of(Element& e);
    const std::shared_ptr<Cell>& params_of(const Element& instance);
    DataState current(const Feed& feed);
    WatchPtr watch(const Feed& feed, Watch::Changed changed);
    void unwatch(const Feed& feed, const WatchPtr& watch);
    void report(Diagnostic::Severity severity, const char* code, const Element& e, std::string message);

    ElementPtr build_row(ListBinding& list, int index, const std::shared_ptr<const Node>& definition, const std::string& key, const std::shared_ptr<Cell>& item);
    ElementPtr build_spacer(Element& view, int index, const std::string& key);
    void drop_row(Element& row);
    void recycle(Element& row);

    Instance& ui_;
    Scope& scope_;
    const Converters converters_;
    std::unordered_map<const Element*, Bound> bound_;
    std::unordered_map<const Element*, Feed> contexts_;
    std::unordered_map<const Element*, std::shared_ptr<Cell>> params_, row_items_;
    std::unordered_set<const Element*> spacers_;
    std::vector<std::weak_ptr<ListBinding>> lists_;
    bool closed_ = false;
};

}  // namespace mason::ui
