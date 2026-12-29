#include "uidoc/override_commands.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

OverrideTarget require_target(const std::string& key) {
    std::optional<OverrideTarget> t = override_target(key);
    if (!t) throw Refused(key + " is not inside a component instance");
    return *std::move(t);
}

const ui::ComponentUse& require_instance(const Edit& e, const std::string& id) {
    const ui::Node& n = e.require(id);
    if (!n.instance) throw Refused(id + " is not a component instance");
    return *n.instance;
}

Command edit_override(const std::string& key, std::string label, std::string merge, std::function<void(ui::Override&)> what) {
    return {std::move(label), [key, what = std::move(what)](Edit& e) {
                const OverrideTarget t = require_target(key);
                const ui::Override* now = override_of(require_instance(e, t.instance), t.target);
                ui::Override next = now != nullptr ? *now : ui::Override{t.target, {}, {}, {}, {}};
                what(next);
                e.change(t.instance, [&](ui::Node& n) { put_override(*n.instance, std::move(next)); });
            }, std::move(merge)};
}

}  // namespace

std::optional<OverrideTarget> override_target(std::string_view key) {
    if (!is_inner(key)) return std::nullopt;
    const std::string_view head = head_of(key);
    return OverrideTarget{std::string(head), std::string(key.substr(head.size() + 1))};
}

Command set_param(const std::string& instance, const std::string& param, const std::optional<ui::Value>& value) {
    return {(value ? "Set " : "Reset ") + param, [=](Edit& e) {
                require_instance(e, instance);
                e.change(instance, [&](ui::Node& n) { put(n.instance->params, param, value); });
            }, "param:" + instance + ":" + param};
}

Command override_prop(const std::string& key, const std::string& prop, const std::optional<ui::Value>& value) {
    return edit_override(key, (value ? "Override " : "Reset ") + prop, "oprop:" + key + ":" + prop, [=](ui::Override& o) { put(o.props, prop, value); });
}

Command override_style(const std::string& key, const Declarations& declarations, std::string label) {
    return edit_override(key, std::move(label), "ostyle:" + key + ":" + merge_key(declarations), [=](ui::Override& o) { declare(o.style, declarations); });
}

Command override_classes(const std::string& key, const std::vector<std::string>& add, const std::vector<std::string>& remove) {
    return edit_override(key, "Override classes", "", [=](ui::Override& o) {
        o.add_classes = ui::sorted_unique(add);
        o.remove_classes = ui::sorted_unique(remove);
    });
}

Command reset_override(const std::string& key) {
    return {"Reset " + key + " to source", [=](Edit& e) {
                const OverrideTarget t = require_target(key);
                require_instance(e, t.instance);
                e.change(t.instance, [&](ui::Node& n) { std::erase_if(n.instance->overrides, [&](const ui::Override& o) { return o.target == t.target; }); });
            }};
}

std::vector<ui::Override> overrides_under(const ui::ComponentUse& use, std::string_view prefix) {
    std::vector<ui::Override> out;
    std::ranges::copy_if(use.overrides, std::back_inserter(out), [&](const ui::Override& o) {
        return prefix.empty() || o.target == prefix || o.target.starts_with(std::string(prefix) + "/");
    });
    return out;
}

}  // namespace mason::editor::uidoc
