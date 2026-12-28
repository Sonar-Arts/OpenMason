// Elements written and read by their node-id path, and animations asked of the host's sampler. Writes go through the
// same checks as those of a code-behind.
#include "graph_kinds.hpp"
#include "graph_lua.hpp"

namespace mason::ui::author {

namespace {

using enum PortType;

PropSpec style_property(std::string_view doc) { return required("property", PropKind::kStyleProperty, doc); }
PropSpec widget_property() { return required("property", PropKind::kWidgetProperty, "widget property"); }
PropSpec class_name() { return required("class", PropKind::kIdent, "class name"); }
PropSpec clip() { return required("clip", PropKind::kClip, "clip id"); }
PropSpec machine() { return required("machine", PropKind::kStateMachine, "state machine id"); }
PropSpec wait(bool fallback, std::string_view doc) { return optional("wait", PropKind::kBool, fallback, doc); }
PropSpec composite() {
    return choice("composite", "replace", {"replace", "add"}, "replace takes the property over; add stacks the values as deltas on what is shown (a shake over a slide)");
}

// ", name = value" of an option; nothing at its default, so that older graphs compile to the same Lua.
std::string option(const Emit& e, std::string_view name) {
    return e.is_default(name) ? std::string() : ", " + std::string(name) + " = " + lua_quote(e.prop(name));
}

void write_tween(Emit& e) { e.request(e.fill("ui.tween(@target, { ['property'] = $value }, $duration, 'easing', { delay = $delay") + option(e, "composite") + " })"); }

void write_play(Emit& e) {
    const std::string blend = e.in("blend");
    e.request(e.fill("ui.play('clip', { speed = $speed") + option(e, "loop") + (e.prop("clock").empty() ? std::string() : option(e, "clock")) + option(e, "fill")
              + (blend == "0" ? std::string() : ", blend = " + blend) + option(e, "composite") + " })");
}

}  // namespace

std::vector<NodeKind> element_kinds() {
    return {
        {.id = "ui:element.set-text", .title = "Set Text", .category = "Elements", .doc = "Sets the text property.", .props = {target()},
         .ports = statement_ports({input("text", kString, "", "the new text")}), .lua = "@target:setText($text)"},
        {.id = "ui:element.set-visible", .title = "Set Visible", .category = "Elements", .doc = "Shows (display flex) or hides (display none) the element.", .props = {target()},
         .ports = statement_ports({input("visible", kBool, true)}), .lua = "@target:style(\"display\", $visible and \"flex\" or \"none\")"},
        {.id = "ui:element.set-enabled", .title = "Set Enabled", .category = "Elements", .doc = "Enables or disables the element and its subtree.", .props = {target()},
         .ports = statement_ports({input("enabled", kBool, true)}), .lua = "@target:setEnabled($enabled)"},
        {.id = "ui:element.set-class", .title = "Set Class", .category = "Elements", .doc = "Adds (on) or removes (off) a class.", .props = {target(), class_name()},
         .ports = statement_ports({input("on", kBool, true)}), .lua = "@target:toggleClass('class', $on)"},
        {.id = "ui:element.set-style", .title = "Set Style", .category = "Elements", .doc = "Sets an inline style property; an empty value clears it.",
         .props = {target(), style_property("style property (opacity, color, ...)")}, .ports = statement_ports({optional_input("value", kAny, "the value; nil clears")}),
         .lua = "@target:style('property', $value)"},
        {.id = "ui:element.set-prop", .title = "Set Property", .category = "Elements", .doc = "Sets a widget property (checked against the widget); an empty value clears it.",
         .props = {target(), widget_property()}, .ports = statement_ports({optional_input("value", kAny, "the value; nil clears")}), .lua = "@target:set('property', $value)"},
        {.id = "ui:element.focus", .title = "Focus", .category = "Navigation", .doc = "Moves keyboard and controller focus to the element.", .props = {target()},
         .ports = statement_ports(), .lua = "ui.focus(@target)"},
        {.id = "ui:element.get-prop", .title = "Get Property", .category = "Elements", .props = {target(), widget_property()}, .ports = {{}, {data("value", kAny)}},
         .lua = "local ^value = @target:prop('property')"},
        {.id = "ui:element.has-class", .title = "Has Class", .category = "Elements", .props = {target(), class_name()}, .ports = {{}, {data("result", kBool)}},
         .lua = "local ^result = @target:hasClass('class')"},
        {.id = "ui:anim.tween", .title = "Tween", .category = "Animation",
         .doc = "Animates one style property to a value through the host sampler. With 'wait' the chain continues when the tween completes.",
         .props = {target(), style_property("style property (opacity, translate-y, color, ...)"),
                   choice("easing", "linear", {"linear", "ease-in", "ease-out", "ease-in-out", "step"}, "easing curve"), wait(true, "continue after it completes"), composite()},
         .ports = statement_ports({optional_input("value", kAny, "target value"), input("duration", kNumber, 0.25, "seconds"), input("delay", kNumber, 0, "seconds")}), .write = write_tween},
        {.id = "ui:anim.play", .title = "Play Clip", .category = "Animation",
         .doc = "Plays a timeline clip of this document. With 'wait' the chain continues when it ends. Blend cross-fades from what is shown; clock 'game' freezes with gameplay.",
         .props = {clip(), choice("loop", "clip", {"clip", "once", "loop", "ping-pong"}, "clip = the clip's own mode"), wait(false, "continue after it ends"),
                   optional("clock", PropKind::kIdent, "ui", "ui, game or a host clock"), choice("fill", "hold", {"hold", "release"}, "what the end leaves: hold the values or release them"),
                   composite()},
         .ports = statement_ports({input("speed", kNumber, 1, "playback speed"), input("blend", kNumber, 0, "seconds to cross-fade from what is shown")}), .write = write_play},
        {.id = "ui:anim.stop", .title = "Stop Clip", .category = "Animation", .doc = "Stops this script's playbacks of a clip: hold what is shown, jump to the end, or release to the cascade.",
         .props = {clip(), choice("how", "hold", {"hold", "end", "release"}, "what stopping leaves")}, .ports = statement_ports(), .lua = "ui.stop('clip', 'how')"},
        {.id = "ui:anim.set-speed", .title = "Set Clip Speed", .category = "Animation", .doc = "Changes the playback rate of a clip's playbacks from now on; 0 pauses.", .props = {clip()},
         .ports = statement_ports({input("speed", kNumber, 1, "playback rate")}), .lua = "ui.speed('clip', $speed)"},
        {.id = "ui:anim.seek", .title = "Seek Clip", .category = "Animation", .doc = "Moves a clip's playbacks to a time; events in between do not fire.", .props = {clip()},
         .ports = statement_ports({input("time", kNumber, 0, "seconds")}), .lua = "ui.seek('clip', $time)"},
        {.id = "ui:anim.set-state", .title = "Set UI State", .category = "Animation",
         .doc = "Moves a UI state machine of this document to a state; its transition and state clips play. With 'wait' the chain continues once the state is reached.",
         .props = {machine(), required("state", PropKind::kMachineState, "target state"), wait(false, "continue once it is reached")}, .ports = statement_ports(),
         .lua = "ui.setState('machine', 'state')"},
        {.id = "ui:anim.machine-state", .title = "UI State", .category = "Animation", .doc = "The current state of a UI state machine of this document.", .props = {machine()},
         .ports = {{}, {data("state", kString)}}, .lua = "local ^state = ui.machineState('machine')"},
        {.id = "ui:anim.release", .title = "Release Animation", .category = "Animation", .doc = "Hands an animated style property back to the cascade, through its declared transition.",
         .props = {target(), style_property("style property")}, .ports = statement_ports(), .lua = "ui.release(@target, 'property')"},
    };
}

}  // namespace mason::ui::author
