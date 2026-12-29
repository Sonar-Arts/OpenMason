#include "app/uidoc/timeline_keys.hpp"

#include "style.hpp"

#include <algorithm>

namespace mason::editor::uiwork {

namespace {

constexpr std::string_view kStyle = "style:", kProp = "prop:";
constexpr float kFar = 100000;

std::vector<std::string> asset_ids(const author::Archive& doc) {
    std::vector<std::string> out;
    for (const author::Dependency& d : doc.dependencies.rows) out.push_back(d.id);
    return out;
}

fields::Result text(const std::string& id, const ui::Value& value, float width) {
    const std::string* const s = value.string();
    return fields::text(id, s != nullptr ? std::optional(*s) : std::nullopt, "", width, [](const std::string& v) { return ui::Value(v); });
}

}  // namespace

fields::Result key_field(const Shared& s, const std::string& id, std::string_view target, const ui::Value& value, const Widget* widget, const author::Archive& doc, float width) {
    const fields::Authored authored{fields::Maybe(value)};
    if (target.starts_with(kStyle)) {
        using Kind = ui::PropertyKind;
        const std::string_view name = target.substr(kStyle.size());
        const std::optional<Kind> kind = ui::property_kind(name);
        if (!kind) return fields::json(id, authored, width);
        switch (*kind) {
            case Kind::kLength:
            case Kind::kLengthNoAuto: return fields::length(id, authored, {}, *kind == Kind::kLength, width);
            case Kind::kNumber: return fields::number(id, authored, {}, 0.05f, -kFar, kFar, false, width);
            case Kind::kUnit: return fields::unit(id, authored, {}, width);
            case Kind::kColor: return fields::color(id, authored, {}, {}, width);
            case Kind::kKeyword: {
                const std::vector<std::string_view> words = ui::property_words(name);
                return fields::keyword(id, authored, {}, {words.begin(), words.end()}, width);
            }
            case Kind::kName: return fields::keyword(id, authored, {}, s.theme_names(name), width);
            case Kind::kString: return fields::asset(id, authored, {}, asset_ids(doc), width);  // all of these are references
        }
    }
    const WidgetProperty* const p = widget != nullptr ? widget->property(target.substr(std::min(target.size(), kProp.size()))) : nullptr;
    if (p == nullptr) return fields::json(id, authored, width);
    switch (p->type) {
        case ui::ValueType::kNumber: return fields::number(id, authored, {}, 0.05f, -kFar, kFar, false, width);
        case ui::ValueType::kInt: return fields::number(id, authored, {}, 0.2f, -kFar, kFar, true, width);
        case ui::ValueType::kBool: return fields::boolean(id, authored, {});
        case ui::ValueType::kColor: return fields::color(id, authored, {}, {}, width);
        case ui::ValueType::kAsset: return fields::asset(id, authored, {}, asset_ids(doc), width);
        case ui::ValueType::kString: return text(id, value, width);
        case ui::ValueType::kList:
        case ui::ValueType::kObject: break;
    }
    return fields::json(id, authored, width);
}

std::vector<std::string> animatable(const Widget* widget) {
    std::vector<std::string> out, own;
    for (const std::string_view p : ui::property_names()) {
        if (ui::property_kind(p)) out.push_back(std::string(kStyle).append(p));
    }
    if (widget != nullptr) {
        for (const WidgetProperty& p : widget->properties) own.push_back(std::string(kProp) + p.name);
    }
    std::ranges::sort(own);
    out.insert(out.end(), own.begin(), own.end());
    return out;
}

}  // namespace mason::editor::uiwork
