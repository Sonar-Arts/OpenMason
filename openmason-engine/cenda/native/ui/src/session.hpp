// Everything behind one mui_instance: the document and the parts of the runtime that work on it, wired together and
// driven in one order. The parts do not know each other; what one needs from another is set up here.
#pragma once

#include "access.hpp"
#include "animation.hpp"
#include "input.hpp"
#include "instance.hpp"
#include "l10n.hpp"

#include "mason/ui.h"

#include <memory>
#include <stdexcept>
#include <vector>

namespace mason::ui {

class Session {
public:
    // `input` may leave `tooltip` unset: the element's localized one is shown.
    Session(std::shared_ptr<const Document> document, Context context, InputHost input_host);
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    Localizer l10n;
    Instance ui;
    Motion motion;
    Input input;

    // One host frame, in this order: frame, layout, then painting.
    // Time passes: input timers, then animation. The host has moved its own clocks (motion.clocks) before.
    void frame(double seconds);
    // Styles, layout and placement at these metrics, and everything that follows the new geometry: hover under a still
    // pointer, focus on what disappeared, open scopes. One update normally, a second when that changed something.
    void layout(const Metrics& metrics);
    // Swaps in a new revision; elements whose key survives keep their state, handlers and animations.
    ReloadReport reload(std::shared_ptr<const Document> document);
    // An animated sprite painted now shows another picture at this ui clock reading.
    void repaint_at(double clock, const Rect& area) { sprite_change_ = {clock, area}; }

private:
    int text_revision_ = 0;
    std::pair<double, Rect> sprite_change_{std::numeric_limits<double>::infinity(), {}};
};

// Asks the host (MUI_HOST_*); null for no answer.
Value ask(const mui_host& host, int32_t op, const Value& question);

// The arguments of a call: an array, read by position. Throws std::invalid_argument for what does not fit.
struct Args {
    const Value& value;

    const Value& at(std::size_t i) const;
    double number(std::size_t i) const;
    float real(std::size_t i) const { return static_cast<float>(number(i)); }
    const std::string& text(std::size_t i) const;
    Element& element(Instance& ui, std::size_t i) const;
};

}  // namespace mason::ui
