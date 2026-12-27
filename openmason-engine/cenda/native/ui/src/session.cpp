#include "session.hpp"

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
    ui.hooks.removing = [this](Element& e) { input.removing(e); };
}

void Session::frame(double seconds) {
    input.tick(seconds);
    motion.advance(seconds);
    if (motion.clocks.now("ui") >= sprite_change_.first) {
        ui.repaint(sprite_change_.second);
        sprite_change_.first = std::numeric_limits<double>::infinity();
    }
}

void Session::layout(const Metrics& metrics) {
    if (l10n.revision() != text_revision_) {
        text_revision_ = l10n.revision();
        ui.remeasure_all();
    }
    ui.set_metrics(metrics);
    ui.set_pointer(input.pointer_x(), input.pointer_y());
    ui.update();
    input.sync();
    if (ui.needs_update()) ui.update();
}

ReloadReport Session::reload(std::shared_ptr<const Document> document) {
    input.removing(ui.root());  // held elements let go at the next sync
    return ui.reload(std::move(document));
}

}  // namespace mason::ui
