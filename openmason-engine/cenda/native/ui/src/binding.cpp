#include "binding.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mason::ui {

namespace {

constexpr auto kError = Diagnostic::Severity::kError;
constexpr auto kWarning = Diagnostic::Severity::kWarning;
constexpr std::int64_t kUnlaidWindow = 16;  // lines built before the first layout says how many are in view

// "prop:text" -> {"prop", "text"}
std::pair<std::string_view, std::string_view> split_target(std::string_view target) {
    const std::size_t colon = target.find(':');
    if (colon == std::string_view::npos) return {{}, target};
    return {target.substr(0, colon), target.substr(colon + 1)};
}

// Writes `target` on a layer; null clears it.
void put_target(Element& e, Layer layer, std::string_view target, const Value* value) {
    const auto [kind, name] = split_target(target);
    if (kind == "prop") e.set_prop(layer, std::string(name), value);
    else if (kind == "style") e.set_style(layer, std::string(name), value);
    else if (kind == "class") e.set_class(layer, std::string(name), value == nullptr ? std::nullopt : std::optional(value->is_true()));
}

// Drops local writes and edits in progress of a row that shows another item; the list's own sizing of it stays.
void clear_local(Element& e, bool is_row) {
    for (const std::string& target : e.local_targets()) {
        if (is_row && (target == "style:height" || target == "style:width" || target == "style:flex-shrink")) continue;
        put_target(e, Layer::kLocal, target, nullptr);
    }
    e.set_state("invalid", false);
    for (const ElementPtr& c : e.children) clear_local(*c, false);
}

// Out of range and NaN as Java casts them.
std::int64_t to_int(double v) {
    if (std::isnan(v)) return 0;
    return static_cast<std::int64_t>(std::clamp(v, static_cast<double>(std::numeric_limits<int>::min()), static_cast<double>(std::numeric_limits<int>::max())));
}

}  // namespace

void Cell::set(DataState next) {
    if (next == state) return;
    state = std::move(next);
    const std::vector<WatchPtr> round = watches;
    for (const WatchPtr& w : round) {
        if (!w->live) continue;
        DataState now = state.at(w->path);
        if (now == w->last) continue;
        w->last = now;
        w->changed(now, {});
    }
}

// --- One target ---------------------------------------------------------------------------------------------------

TargetBinding::TargetBinding(Binder& binder, Element& element, const Binding& definition, Feed feed, std::shared_ptr<Cell> params)
    : def(definition), binder_(binder), el_(element.shared_from_this()), feed_(std::move(feed)),
      kind_(split_target(def.target).first), name_(split_target(def.target).second), params_(std::move(params)) {}

void TargetBinding::report(Diagnostic::Severity severity, const char* code, std::string message) {
    binder_.report(severity, code, *el_, std::move(message));
}

void TargetBinding::start() {
    if (!def.converter.empty()) {
        converter_ = binder_.converters_ ? binder_.converters_(def.converter) : nullptr;
        if (converter_ == nullptr) return fail("MISSING_CONVERTER", false, "converter '" + def.converter + "' is not defined by the code-behind");
    }
    if (params_ == nullptr && kind_ == "prop" && !el_->widget.properties.contains(name_)) {
        return fail("UNKNOWN_PROPERTY", true, el_->node->type + " has no property " + std::string(name_));
    }
    if (def.mode == BindingMode::kToSource) {
        status = {BindingStatus::State::kWriteOnly, {}};
        return;
    }
    apply(binder_.current(feed_));
    if (def.mode == BindingMode::kOnce && applied_) return;
    watch_ = binder_.watch(feed_, [self = weak_from_this()](const DataState& s, const ListChanges&) {
        if (const auto t = self.lock()) t->apply(s);
    });
}

void TargetBinding::stop() { binder_.unwatch(feed_, std::exchange(watch_, nullptr)); }

void TargetBinding::apply(const DataState& s) {
    using enum BindingStatus::State;
    if (def.mode == BindingMode::kOnce && applied_) return;
    if (s.is_ready() && !s.value.is_null()) return apply(s.value);
    status = {s.is_ready() ? kNull : s.kind == DataState::Kind::kLoading ? kLoading : s.kind == DataState::Kind::kMissing ? kMissing : kFailed, s.message};
    put(nullptr);
    if (status.state == kFailed) report(kWarning, "BINDING_SOURCE_FAILED", def.target + " <- " + def.path + ": " + s.message);
}

void TargetBinding::apply(const Value& raw) {
    Value v = raw;
    if (converter_ != nullptr) {
        std::string problem;
        try {
            const std::optional<Value> converted = converter_->to(raw);
            problem = converted ? converter_->result.problem(*converted) : "returned nothing";
            if (converted) v = *converted;
        } catch (const std::exception& e) {
            return fail("CONVERTER_FAILED", true, "converter '" + def.converter + "' failed: " + e.what());
        }
        if (!problem.empty()) return fail("CONVERTER_FAILED", true, "converter '" + def.converter + "' result: " + problem);
    }
    if (params_ == nullptr) {  // parameters are checked by their declared types, style values by the cascade
        std::string problem;
        if (kind_ == "class" && v.boolean() == nullptr) problem = "a class binding needs a bool, got " + std::string(v.type_name());
        else if (kind_ == "prop") problem = el_->widget.problem(std::string(name_), v);
        if (!problem.empty()) return fail("BINDING_TYPE", true, def.target + " <- " + def.path + ": " + problem);
    }
    put(&v);
    status = {BindingStatus::State::kActive, {}};
    applied_ = true;
    if (def.mode == BindingMode::kOnce) stop();
}

void TargetBinding::put(const Value* value) {
    if (params_ == nullptr) return put_target(*el_, Layer::kBinding, def.target, value);
    const Value* authored = el_->component_params.field(name_);
    if (authored == nullptr) return;  // no such parameter: the builder reported it
    const Object* now = params_->state.value.object();
    Object next = now == nullptr ? Object() : *now;
    const auto it = std::ranges::find(next, name_, &Field::first);
    const Value& v = value == nullptr ? *authored : *value;
    if (it == next.end()) next.emplace_back(name_, v);
    else it->second = v;
    params_->set(DataState::ready(std::move(next)));
}

void TargetBinding::fail(const char* code, bool clear, std::string message) {
    status = {BindingStatus::State::kInvalid, message};
    if (clear) put(nullptr);
    report(kError, code, std::move(message));
}

void TargetBinding::write_back(const Value& edited) {
    if (!feed_.is_host()) return report(kError, "BINDING_NOT_WRITABLE", def.target + " -> " + def.path + ": only host data can be edited");
    std::optional<Value> v = edited;
    if (converter_ != nullptr) {
        const std::string name = "converter '" + def.converter + "' ";
        if (!converter_->back) return report(kError, "BINDING_NOT_WRITABLE", name + "has no way back for " + (def.mode == BindingMode::kTwoWay ? "two-way" : "to-source"));
        std::string problem = "returned nothing converting back";
        try {
            v = converter_->back(edited);
        } catch (const std::exception& e) {
            v.reset();
            problem = std::string("failed converting back: ") + e.what();
        }
        if (!v) {
            el_->set_state("invalid", true);  // the user's input stays visible to be fixed
            return report(kError, "CONVERTER_FAILED", name + problem);
        }
    }
    const bool accepted = !binder_.scope_.stage(feed_.path, *v, {el_->key, CallSite::Origin::kBinding});
    el_->set_state("invalid", !accepted);
    if (accepted && def.mode == BindingMode::kTwoWay) put_target(*el_, Layer::kLocal, def.target, nullptr);  // the draft shows through now
}

void TargetBinding::revert() {
    put_target(*el_, Layer::kLocal, def.target, nullptr);
    el_->set_state("invalid", false);
}

// --- Lists -----------------------------------------------------------------------------------------------------------

ListBinding::ListBinding(Binder& binder, Element& view, Feed feed)
    : binder_(binder), view_(view.shared_from_this()), feed_(std::move(feed)) {
    const NodeList& authored = view.node->children;
    if (!authored.empty()) template_ = authored.front();
    if (authored.empty()) binder.report(kWarning, "LIST_TEMPLATE", view, "ListView has no row template; items are not shown");
    else if (authored.size() > 1) binder.report(kWarning, "LIST_TEMPLATE", view, "ListView has " + std::to_string(authored.size()) + " children; only the first is the row template");
}

std::vector<Element*> ListBinding::rows() const {
    std::vector<Element*> out;
    for (const Row& r : rows_) out.push_back(r.el.get());
    return out;
}

const Value* ListBinding::item_of(const Element& row) const {
    const auto it = std::ranges::find(rows_, &row, [](const Row& r) { return r.el.get(); });
    return it == rows_.end() ? nullptr : &it->item->state.value;
}

int ListBinding::columns() const {
    const double* n = view_->prop("columns").number();
    return n != nullptr && *n >= 1 ? static_cast<int>(to_int(*n)) : 1;
}

double ListBinding::item_height() const {
    const double* n = view_->prop("itemHeight").number();
    return n == nullptr ? 0 : *n;
}

std::optional<std::string> ListBinding::id_of(std::size_t index) const {
    return identity_.empty() ? "#" + std::to_string(index) : identity_of(items_[index], identity_);
}

std::optional<std::size_t> ListBinding::index_of(const std::optional<std::string>& id) const {
    if (id) for (std::size_t i = 0; i < items_.size(); i++) if (id == id_of(i)) return i;
    return std::nullopt;
}

const Value* ListBinding::selected() const {
    const auto i = index_of(selected_);
    return i ? &items_[*i] : nullptr;
}

void ListBinding::select(std::int64_t index) {
    const auto id = index < 0 || index >= std::ssize(items_) ? std::nullopt : id_of(static_cast<std::size_t>(index));
    if (id == selected_) return;
    selected_ = id;
    refresh_checked();
    if (binder_.selection_changed) binder_.selection_changed(*this);
}

void ListBinding::clicked(const Element& row) {
    if (view_->text("selectionMode") == "none") return;
    const auto it = std::ranges::find(rows_, &row, [](const Row& r) { return r.el.get(); });
    if (it == rows_.end()) return;
    const auto index = index_of(it->id);
    select(index ? static_cast<std::int64_t>(*index) : -1);
}

void ListBinding::start() {
    if (feed_.is_host()) identity_ = binder_.scope_.list_identity(feed_.path);
    if (identity_.empty()) identity_ = view_->text("itemKey");
    watch_ = binder_.watch(feed_, [self = weak_from_this()](const DataState& s, const ListChanges& changes) {
        if (const auto l = self.lock()) l->changed(s, changes);
    });
    changed(binder_.current(feed_), {});
}

void ListBinding::stop() {
    live_ = false;
    binder_.unwatch(feed_, std::exchange(watch_, nullptr));
    drop_rows();
    top_ = bottom_ = nullptr;  // they go with the view
}

void ListBinding::drop_rows() {
    for (const Row& r : std::exchange(rows_, {})) binder_.drop_row(*r.el);
}

void ListBinding::changed(const DataState& s, const ListChanges& changes) {
    using enum BindingStatus::State;
    const Array* next = s.is_ready() ? s.value.array() : nullptr;
    if (next == nullptr) {
        if (s.is_ready()) status = s.value.is_null() ? BindingStatus{kNull, {}} : BindingStatus{kInvalid, "prop:items needs a list"};
        else status = {s.kind == DataState::Kind::kLoading ? kLoading : s.kind == DataState::Kind::kFailed ? kFailed : kMissing, s.message};
        return show_items(diff_lists(items_, {}, identity_), {});
    }
    status = {kActive, {}};
    // The host's own changes, when they start from the items shown here.
    Array replayed = items_;
    const bool incremental = !changes.empty() && apply_changes(replayed, changes) && replayed == *next;
    show_items(incremental ? changes : diff_lists(items_, *next, identity_), *next);
}

void ListBinding::show_items(const std::optional<ListChanges>& changes, const Array& next) {
    if (template_ == nullptr) {
        items_ = next;
        return;
    }
    apply_grid();
    if (virtualized()) {
        items_ = next;
        retain_selection();
        return refresh_window(true);
    }
    if (!changes || any_row_gone()) {
        rebuild(next);
    } else {
        try {
            replay(*changes);
        } catch (const std::exception& e) {
            binder_.report(kWarning, "LIST_TEMPLATE", *view_, std::string("list rows out of step (") + e.what() + "); rebuilt");
            rebuild(next);
        }
    }
    retain_selection();
    refresh_checked();
}

// A script removed a row or spacer behind the list's back.
bool ListBinding::any_row_gone() const {
    return std::ranges::any_of(rows_, [](const Row& r) { return r.el->removed; }) || (top_ != nullptr && (top_->removed || bottom_->removed));
}

void ListBinding::replay(const ListChanges& changes) {
    // The rows can be fewer than the items after an itemHeight came or went.
    const auto row_at = [this](int index) {
        if (index >= std::ssize(rows_)) throw std::out_of_range("Index " + std::to_string(index) + " out of bounds for length " + std::to_string(rows_.size()));
        return rows_.begin() + index;
    };
    const auto insert_row = [this](int index, Row row) {
        if (index > std::ssize(rows_)) throw std::out_of_range("Index: " + std::to_string(index) + ", Size: " + std::to_string(rows_.size()));
        rows_.insert(rows_.begin() + index, std::move(row));
    };
    for (const ListChange& c : changes) {
        apply_changes(items_, {c});
        const auto index = static_cast<std::size_t>(c.index);
        switch (c.kind) {
            case ListChange::Kind::kInsert:
                insert_row(c.index, new_row(index, c.item));
                rows_[index].id = id_of(index);
                break;
            case ListChange::Kind::kRemove: {
                const auto it = row_at(c.index);
                const ElementPtr el = it->el;
                rows_.erase(it);
                binder_.drop_row(*el);
                break;
            }
            case ListChange::Kind::kUpdate: show(*row_at(c.index), index); break;
            case ListChange::Kind::kMove: {
                const auto it = row_at(c.index);
                Row row = std::move(*it);
                rows_.erase(it);
                const ElementPtr el = row.el;
                insert_row(c.to, std::move(row));
                binder_.ui_.move(*el, c.to);
                break;
            }
        }
    }
}

void ListBinding::rebuild(const Array& next) {
    drop_rows();
    items_.clear();
    for (std::size_t i = 0; i < next.size(); i++) {
        items_.push_back(next[i]);
        rows_.push_back(new_row(i, next[i]));
        rows_.back().id = id_of(i);
    }
}

ListBinding::Row ListBinding::new_row(std::size_t position, const Value& item) {
    const std::string key = view_->key + "/" + (virtualized() ? "v" : "r") + std::to_string(row_serial_++);
    const auto cell = std::make_shared<Cell>(Cell{DataState::ready(item), {}});
    const int at = static_cast<int>(position) + (top_ == nullptr ? 0 : 1);
    const ElementPtr el = binder_.build_row(*this, at, template_, key, cell);
    if (virtualized()) {
        el->write_style("height", item_height());  // the window's arithmetic needs it exact
        el->write_style("flex-shrink", 0);
    }
    if (const std::int64_t n = columns(); n > 1) {
        const std::int64_t millionths = (200'000'000 + n) / (2 * n);  // of a percent, half up
        const std::string fraction = std::to_string(1'000'000 + millionths % 1'000'000);
        el->write_style("width", std::to_string(millionths / 1'000'000) + "." + fraction.substr(1) + "%");
        el->write_style("flex-shrink", 0);
    }
    return {el, cell};
}

std::optional<std::string> ListBinding::show(Row& row, std::size_t index) {
    const ElementPtr el = row.el;
    const auto before = std::exchange(row.id, id_of(index));
    const bool recycled = before && before != row.id;
    row.item->set(DataState::ready(items_[index]));
    if (!recycled) return std::nullopt;
    binder_.recycle(*el);
    return before;
}

void ListBinding::apply_grid() {
    if (columns() <= 1 || grid_applied_) return;
    grid_applied_ = true;
    view_->write_style("flex-direction", "row");
    view_->write_style("flex-wrap", "wrap");
    view_->write_style("align-content", "flex-start");
}

void ListBinding::refresh_window(bool force) {
    if (!live_ || !virtualized() || template_ == nullptr) return;
    if (any_row_gone()) {
        drop_rows();
        for (const ElementPtr& spacer : {std::exchange(top_, nullptr), std::exchange(bottom_, nullptr)}) if (spacer != nullptr) binder_.drop_row(*spacer);
        force = true;
    }
    const std::int64_t cols = columns(), n = std::ssize(items_), lines = (n + cols - 1) / cols;
    const float line_px = static_cast<float>(item_height()) * binder_.ui_.metrics().scale();
    const float view_px = view_->rect.height;
    // A line of overscan on each side: focus steps onto it, which scrolls it into view.
    const std::int64_t visible = view_px > 0 ? to_int(std::ceil(static_cast<double>(view_px / line_px))) + 2 : kUnlaidWindow;
    const std::int64_t line = std::clamp<std::int64_t>(to_int(std::floor(static_cast<double>(view_->scroll_y / line_px))) - 1, 0, std::max<std::int64_t>(0, lines - visible));
    const std::int64_t first = line * cols;
    const auto slots = static_cast<std::size_t>(std::min(visible * cols, n - first));
    if (!force && first == first_ && slots == rows_.size()) return;
    first_ = first;
    ensure_spacers();
    const auto item_at = [&](std::size_t row) { return static_cast<std::size_t>(first) + row; };
    while (rows_.size() < slots) rows_.push_back(new_row(rows_.size(), items_[item_at(rows_.size())]));
    std::vector<Element*> recycled;
    std::vector<std::optional<std::string>> previous;
    for (std::size_t i = 0; i < slots; i++) {
        if (auto before = show(rows_[i], item_at(i))) {
            recycled.push_back(rows_[i].el.get());
            previous.push_back(std::move(before));
        }
    }
    std::vector<Row> gone;
    while (rows_.size() > slots) {
        gone.push_back(std::move(rows_.back()));
        rows_.pop_back();
        recycled.push_back(gone.back().el.get());
        previous.push_back(gone.back().id);
    }
    if (!recycled.empty() && binder_.rows_recycled) {
        std::vector<std::pair<Element*, Element*>> moves;
        for (std::size_t i = 0; i < recycled.size(); i++) moves.emplace_back(recycled[i], row_showing(previous[i]));
        binder_.rows_recycled(moves);
    }
    for (const Row& r : gone) binder_.drop_row(*r.el);
    if (top_ == nullptr) return;  // a listener closed the list
    const std::int64_t shown = (static_cast<std::int64_t>(slots) + cols - 1) / cols;
    top_->write_style("height", static_cast<double>(line) * item_height());
    bottom_->write_style("height", static_cast<double>(std::max<std::int64_t>(0, lines - line - shown)) * item_height());
    refresh_checked();
}

Element* ListBinding::row_showing(const std::optional<std::string>& id) const {
    const auto it = id ? std::ranges::find(rows_, id, &Row::id) : rows_.end();
    return it == rows_.end() ? nullptr : it->el.get();
}

void ListBinding::ensure_spacers() {
    if (top_ != nullptr) return;
    top_ = binder_.build_spacer(*view_, 0, view_->key + "/~top");
    bottom_ = binder_.build_spacer(*view_, -1, view_->key + "/~bottom");
    if (columns() <= 1) return;
    top_->write_style("width", "100%");  // a whole line of the grid
    bottom_->write_style("width", "100%");
}

void ListBinding::retain_selection() {
    if (!selected_ || index_of(selected_)) return;
    selected_.reset();
    if (binder_.selection_changed) binder_.selection_changed(*this);
}

void ListBinding::refresh_checked() {
    for (const Row& r : rows_) r.el->set_state("checked", selected_ && selected_ == r.id);
}

// --- The binder ----------------------------------------------------------------------------------------------------------

Binder::Binder(Instance& instance, Scope& scope, Converters converters) : ui_(instance), scope_(scope), converters_(std::move(converters)) {}

void Binder::report(Diagnostic::Severity severity, const char* code, const Element& e, std::string message) {
    ui_.report({severity, code, e.key, std::move(message)});
}

void Binder::bind() { bind_tree(ui_.root()); }

void Binder::close() {
    if (std::exchange(closed_, true)) return;
    release_all();
}

void Binder::reloaded() {
    if (closed_) return;
    scope_.renew(ui_.document()->id);
    release_all();
    bind_tree(ui_.root());
}

void Binder::sync() {
    std::erase_if(lists_, [](const auto& l) { return l.expired(); });
    const auto lists = lists_;
    for (const auto& l : lists) if (const auto list = l.lock()) list->refresh_window(false);
}

void Binder::scrolled(Element& container) {
    if (ListBinding* l = list(container)) l->shared_from_this()->refresh_window(false);
}

void Binder::written(Element& e, const std::string& target, const Value& value) {
    const auto it = bound_.find(&e);
    if (it == bound_.end() || (e.is("TextField") && target == "prop:text")) return;  // a text field stages on commit
    const auto targets = it->second.targets;
    for (const auto& t : targets) if (t->def.target == target) t->write_back(value);
}

void Binder::committed(Element& field, const std::string& text) {
    const auto it = bound_.find(&field);
    if (it == bound_.end() || !field.is("TextField")) return;
    const auto targets = it->second.targets;
    for (const auto& t : targets) if (t->def.target == "prop:text" && t->writes_back()) t->write_back(text);
}

void Binder::clicked(Element& e) {
    const auto it = bound_.find(&e);
    if (it == bound_.end()) return;
    if (const auto list = it->second.row_of.lock()) list->clicked(e);
}

void Binder::revert_edits() {
    scope_.cancel_edits();
    for (const auto& [e, b] : bound_) for (const auto& t : b.targets) if (t->writes_back()) t->revert();
}

const BindingStatus* Binder::status(const Element& e, std::string_view target) const {
    const auto it = bound_.find(&e);
    if (it == bound_.end()) return nullptr;
    for (const auto& t : it->second.targets) if (t->def.target == target) return &t->status;
    return it->second.list != nullptr && target == "prop:items" ? &it->second.list->status : nullptr;
}

ListBinding* Binder::list(const Element& view) const {
    const auto it = bound_.find(&view);
    return it == bound_.end() ? nullptr : it->second.list.get();
}

std::size_t Binder::cell_watches() const {
    std::size_t n = 0;
    for (const auto* cells : {&params_, &row_items_}) for (const auto& [e, cell] : *cells) n += cell->watches.size();
    return n;
}

void Binder::bind_tree(Element& e) {
    bind_element(e);
    const auto children = e.children;
    for (const ElementPtr& c : children) if (!row_items_.contains(c.get()) && !spacers_.contains(c.get())) bind_tree(*c);
}

void Binder::bind_element(Element& e) {
    if (e.node->bindings.empty()) return;
    Bound& bound = bound_[&e];
    const Feed& context = context_of(e);
    for (const Binding& def : e.node->bindings) {
        DataPath path;
        try {
            path = DataPath::parse(def.path);
        } catch (const std::invalid_argument& problem) {
            report(kError, "UNKNOWN_DATA_SOURCE", e, problem.what());
            continue;
        }
        Feed feed = path.relative ? context.below(path) : host_feed(e, std::move(path));
        if (e.is("ListView") && def.target == "prop:items") {
            bound.list = std::make_shared<ListBinding>(*this, e, std::move(feed));
            lists_.push_back(bound.list);
            bound.list->start();
            continue;
        }
        const bool param = !e.component_params.is_null() && def.target.starts_with("prop:");
        bound.targets.push_back(std::make_shared<TargetBinding>(*this, e, def, std::move(feed), param ? params_of(e) : nullptr));
        bound.targets.back()->start();
    }
}

Feed Binder::host_feed(const Element& e, DataPath path) {
    if (!scope_.has_root(path.root())) {
        report(kError, "UNKNOWN_DATA_SOURCE", e, "the host has no data root '" + path.root() + "' (" + path.text() + ")");
    } else if (const std::string undeclared = scope_.undeclared(path); !undeclared.empty()) {
        report(kError, "CAPABILITY_MISSING", e, path.text() + ": " + undeclared);
    }
    return {nullptr, std::move(path)};
}

const std::shared_ptr<Cell>& Binder::params_of(const Element& instance) {
    auto& cell = params_[&instance];
    if (cell == nullptr) cell = std::make_shared<Cell>(Cell{DataState::ready(instance.component_params), {}});
    return cell;
}

const Feed& Binder::context_of(Element& e) {
    if (const auto it = contexts_.find(&e); it != contexts_.end()) return it->second;
    Feed base;
    Element* parent = e.parent_element();
    if (const auto item = row_items_.find(&e); item != row_items_.end()) {
        base.cell = item->second;
    } else if (parent != nullptr && !parent->component_params.is_null() && e.component_depth > parent->component_depth) {
        base.cell = params_of(*parent);  // the component's root
    } else if (parent != nullptr) {
        // Slot content reads the source of the document that authored it: its nearest ancestor from there.
        Element* author = parent;
        if (e.component_depth < parent->component_depth) {
            while (author->parent != nullptr && author->component_depth != e.component_depth) author = author->parent_element();
        }
        base = context_of(*author);
    }
    if (!e.node->data_source.empty()) {
        try {
            DataPath path = DataPath::parse(e.node->data_source);
            base = path.relative ? base.below(path) : host_feed(e, std::move(path));
        } catch (const std::invalid_argument& problem) {
            report(kError, "UNKNOWN_DATA_SOURCE", e, problem.what());
        }
    }
    return contexts_.emplace(&e, std::move(base)).first->second;
}

DataState Binder::current(const Feed& feed) {
    return feed.is_host() ? scope_.read(feed.path) : feed.cell == nullptr ? DataState() : feed.cell->state.at(feed.path);
}

WatchPtr Binder::watch(const Feed& feed, Watch::Changed changed) {
    if (feed.is_host()) return scope_.watch(feed.path, std::move(changed));
    if (feed.cell == nullptr) return nullptr;
    auto w = std::make_shared<Watch>(Watch{feed.path, std::move(changed), current(feed), true});
    feed.cell->watches.push_back(w);
    return w;
}

void Binder::unwatch(const Feed& feed, const WatchPtr& w) {
    if (w == nullptr) return;
    if (feed.is_host()) return scope_.unwatch(w);
    w->live = false;
    std::erase(feed.cell->watches, w);
}

ElementPtr Binder::build_row(ListBinding& list, int index, const std::shared_ptr<const Node>& definition, const std::string& key, const std::shared_ptr<Cell>& item) {
    Element& row = ui_.insert(list.view(), index, definition, key);
    row_items_.emplace(&row, item);
    bind_tree(row);
    bound_[&row].row_of = list.weak_from_this();
    return row.shared_from_this();
}

ElementPtr Binder::build_spacer(Element& view, int index, const std::string& key) {
    static const auto kSpacer = [] {
        auto n = std::make_shared<Node>();
        n->id = "spacer";
        n->type = "Box";
        n->style = {{"flex-shrink", 0}};
        return std::shared_ptr<const Node>(std::move(n));
    }();
    Element& spacer = ui_.insert(view, index, kSpacer, key);
    spacers_.insert(&spacer);
    return spacer.shared_from_this();
}

void Binder::recycle(Element& row) {
    clear_local(row, true);
    if (row_recycled) row_recycled(row);
}

void Binder::drop_row(Element& row) {
    unbind_tree(row);
    if (!row.removed) ui_.remove(row);
}

void Binder::unbind_tree(Element& e) {
    const auto children = e.children;
    for (const ElementPtr& c : children) unbind_tree(*c);
    if (const auto node = bound_.extract(&e); !node.empty()) {
        for (const auto& t : node.mapped().targets) t->stop();
        if (node.mapped().list != nullptr) node.mapped().list->stop();
    }
    contexts_.erase(&e);
    params_.erase(&e);
    row_items_.erase(&e);
    spacers_.erase(&e);
}

void Binder::release_all() {
    std::vector<Bound> all;
    for (const auto& [e, b] : bound_) all.push_back(b);
    for (const Bound& b : all) {
        for (const auto& t : b.targets) t->stop();
        if (b.list != nullptr) b.list->stop();
    }
    bound_.clear();
    contexts_.clear();
    params_.clear();
    row_items_.clear();
    spacers_.clear();
}

}  // namespace mason::ui
