// Everything behind one mui_instance: the document and the parts of the runtime that work on it, wired together and
// driven in one order. The parts do not know each other; what one needs from another is set up here.
#pragma once

#include "access.hpp"
#include "animation.hpp"
#include "binding.hpp"
#include "input.hpp"
#include "instance.hpp"
#include "l10n.hpp"

#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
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

    // Null until bind(): a static document.
    std::unique_ptr<Scope> scope;
    std::unique_ptr<Binder> binder;
    // These component instances (keys) are inside a list row that now shows another item: their scripts start over.
    std::function<void(const std::vector<std::string>& instances)> scopes_recycled;

    // Connects the document to its host's data and actions, once. `contracts`: contract id -> version it declares.
    void bind(DataHost host, std::optional<std::map<std::string, int, std::less<>>> contracts, Converters converters);
    // Ends every interaction, then releases the host's data and cancels pending calls. Idempotent; scripts close before.
    void close();

    // One host frame, in this order: input (with its tick), advance, layout, then painting.
    // UI time passes: state machines and animations. The host has moved its own clocks (motion.clocks) before.
    void advance(double seconds);
    // Styles, layout and placement at these metrics, and everything that follows the new geometry: hover under a still
    // pointer, focus on what disappeared, open scopes. One update normally, a second when that changed something.
    UpdateStats update();  // styles, layout and placement of what changed
    UpdateStats layout(const Metrics& metrics);  // of all its updates together
    // Swaps in a new revision; elements whose key survives keep their state, handlers and animations.
    ReloadReport reload(std::shared_ptr<const Document> document);
    // An animated sprite painted now shows another picture at this ui clock reading.
    void repaint_at(double clock, const Rect& area) { sprite_change_ = {clock, area}; }
    bool sprite_changes() const { return sprite_change_.first != std::numeric_limits<double>::infinity(); }

private:
    int text_revision_ = 0;
    std::pair<double, Rect> sprite_change_{std::numeric_limits<double>::infinity(), {}};
};

}  // namespace mason::ui
