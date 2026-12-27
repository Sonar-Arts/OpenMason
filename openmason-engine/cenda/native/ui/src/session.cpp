#include "session.hpp"

#include <stdexcept>

namespace mason::ui {

Session::Session(std::shared_ptr<const Document> document, Context context, InputHost input_host)
    : ui(std::move(document), std::move(context)), motion(ui), input(ui, [&] {
          if (!input_host.tooltip) input_host.tooltip = [this](const Element& e) { return tooltip_text(e, l10n); };
          return std::move(input_host);
      }()) {
    ui.hooks.base_changed = [this](Element& e, const ComputedStyle& before, const ComputedStyle& after) {
        motion.animator.base_changed(e, before, after);
    };
    ui.hooks.forgotten = [this](const std::string& key) {
        motion.animator.forget(key);
        input.forgotten(key);
    };
    ui.hooks.removing = [this](Element& e) {
        if (binder) binder->removing(e);
        input.removing(e);
    };
}

void Session::bind(DataHost host, std::optional<std::map<std::string, int, std::less<>>> contracts, Converters converters) {
    if (scope) throw std::logic_error("bindings of " + ui.document()->id + " are already claimed");
    scope = std::make_unique<Scope>(ui.document()->id, std::move(contracts), std::move(host), [this](const Problem& p) { ui.report(p.diagnostic()); });
    binder = std::make_unique<Binder>(ui, *scope, std::move(converters));
    binder->row_recycled = [this](Element& row) {
        const std::vector<std::string> instances = motion.recycled(row);
        if (!instances.empty() && scopes_recycled) scopes_recycled(instances);
    };
    binder->rows_recycled = [this](std::span<const std::pair<Element*, Element*>> rows) { input.focus.recycled(rows); };
    ui.hooks.inserted = [this](Element& e) { binder->inserted(e); };
    ui.hooks.scrolled = [this](Element& e) { binder->scrolled(e); };
    ui.hooks.bound_write = [this](Element& e, const std::string& target, const Value& value) { binder->written(e, target, value); };
    input.events.first = [this](Event& e, Element& at) {
        if (e.type == EventType::kClick) binder->clicked(at);
        else if (e.type == EventType::kCommit) binder->committed(at, e.text);
    };
    binder->bind();
}

void Session::close() {
    input.cancel_interactions(CancelReason::kScreenClosed);
    if (binder) binder->close();
    if (scope) scope->close();
}

void Session::advance(double seconds) {
    motion.advance(seconds);
    if (motion.clocks.now("ui") >= sprite_change_.first) {
        ui.repaint(sprite_change_.second);
        sprite_change_.first = std::numeric_limits<double>::infinity();
    }
}

UpdateStats Session::update() {
    if (l10n.revision() != text_revision_) {
        text_revision_ = l10n.revision();
        ui.remeasure_all();
    }
    return ui.update();
}

UpdateStats Session::layout(const Metrics& metrics) {
    ui.set_metrics(metrics);
    ui.set_pointer(input.pointer_x(), input.pointer_y());
    UpdateStats stats = update();
    input.sync();
    if (binder) binder->sync();  // virtualized lists follow the laid-out viewport
    if (ui.needs_update()) {
        const UpdateStats more = ui.update();
        stats = {stats.styles + more.styles, stats.records + more.records, stats.remeasured + more.remeasured, stats.rects + more.rects, stats.laid_out || more.laid_out};
    }
    return stats;
}

ReloadReport Session::reload(std::shared_ptr<const Document> document) {
    input.removing(ui.root());  // held elements let go at the next sync
    ReloadReport report = ui.reload(std::move(document));
    if (binder) binder->reloaded();
    return report;
}

}  // namespace mason::ui
