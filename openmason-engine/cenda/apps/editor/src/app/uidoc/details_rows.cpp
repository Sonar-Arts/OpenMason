#include "app/uidoc/details_rows.hpp"

#include "app/uidoc/glyphs.hpp"

#include <algorithm>

namespace mason::editor::uiwork {

namespace {

std::string small(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

}  // namespace

DetailRows::DetailRows(Shared& shared, const DetailsTarget& target, ImageField& images, std::string_view search)
    : s_(shared), t_(target), images_(images), search_(small(fields::trimmed(search))) {}

bool DetailRows::visible(std::string_view label, std::string_view property) const { return small(label).contains(search_) || small(property).contains(search_); }

float DetailRows::label_width() { return std::clamp(ImGui::GetContentRegionAvail().x * 0.38f, 84.f, 150.f); }

float DetailRows::begin(const std::string& label, const std::string& tooltip, bool authored, bool bound) {
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetFrameHeight(), start = ImGui::GetCursorPosX();
    if (authored) dl->AddRectFilled({at.x - 6, at.y + 3}, {at.x - 4, at.y + h - 3}, t_.internal() ? glyphs::type_color(kInstance, 1) : widgets::accent(1), 1);
    ImGui::AlignTextToFramePadding();
    if (authored) ImGui::TextUnformatted(label.c_str());
    else widgets::dim_text(label);
    widgets::tip(tooltip);
    if (bound) {
        ImGui::SameLine(0, 4);
        glyphs::link(dl, ImGui::GetCursorScreenPos().x, at.y + h * 0.2f, h * 0.6f, glyphs::rgba(0.40f, 0.72f, 0.95f, 1));
        ImGui::Dummy({h * 0.6f, h});
        widgets::tip("Bound: the binding's value wins at runtime; the authored value is the fallback.");
    }
    ImGui::SameLine();
    ImGui::SetCursorPosX(start + label_width());
    return std::max(40.f, ImGui::GetContentRegionAvail().x - h - 2);
}

bool DetailRows::end(bool authored, const std::string& what) {
    const float h = ImGui::GetFrameHeight();
    ImGui::SameLine(0, 2);
    if (!authored) {
        ImGui::Dummy({h, h});
        return false;
    }
    const std::string tip = "Reset " + what + (t_.internal() ? " to the component's value" : " to default");
    return widgets::icon_button(("##reset_" + what).c_str(), h, [](ImDrawList* dl, float x, float y, float s, ImU32) { glyphs::reset(dl, x, y, s, glyphs::rgba(0.96f, 0.76f, 0.24f, 1)); }, tip.c_str());
}

void DetailRows::apply(const fields::Result& r, const std::function<Command(const fields::Maybe&)>& command) {
    if (r.changed) s_.run(command(r.value));
    if (r.ended) s_.end_interaction();
}

void DetailRows::style_row(const char* label, const char* property, const Draw& draw) {
    if (!visible(label, property)) return;
    const std::string name = property;
    const fields::Authored authored = t_.style(name);
    const fields::Maybe effective = t_.effective(name);
    const float w = begin(label, name + "\nEffective: " + fields::display(effective) + "\nFrom: " + t_.origin(name), authored.set(), t_.bound("style:" + name));
    apply(draw("st_" + name, authored, effective, w), [&](const fields::Maybe& v) { return t_.set_style(name, v); });
    if (end(authored.set(), name)) s_.run(t_.set_style(name, std::nullopt));
}

void DetailRows::length(const char* label, const char* property, bool allow_auto) {
    style_row(label, property, [&](const auto& id, const auto& a, const auto& e, float w) { return fields::length(id, a, e ? e : ui::Value("auto"), allow_auto, w); });
}

void DetailRows::number(const char* label, const char* property, float speed, float min, float max, bool integer) {
    style_row(label, property, [&](const auto& id, const auto& a, const auto& e, float w) { return fields::number(id, a, e, speed, min, max, integer, w); });
}

void DetailRows::unit(const char* label, const char* property) {
    style_row(label, property, [](const auto& id, const auto& a, const auto& e, float w) { return fields::unit(id, a, e ? e : ui::Value(1), w); });
}

void DetailRows::color(const char* label, const char* property) {
    style_row(label, property, [&](const auto& id, const auto& a, const auto& e, float w) { return fields::color(id, a, e, tokens(), w); });
}

void DetailRows::keyword(const char* label, const char* property) {
    style_row(label, property, [&](const auto& id, const auto& a, const auto& e, float w) {
        const std::vector<std::string_view> words = ui::property_words(property);
        return fields::keyword(id, a, e, {words.begin(), words.end()}, w);
    });
}

void DetailRows::asset(const char* label, const char* property, std::initializer_list<ui::DependencyKind> kinds) {
    style_row(label, property, [&](const auto& id, const auto& a, const auto& e, float w) { return fields::asset(id, a, e, asset_ids(kinds), w); });
}

void DetailRows::image(const char* label, const char* property) {
    style_row(label, property, [&](const auto& id, const auto& a, const auto& e, float w) {
        ImGui::BeginGroup();
        const fields::Result r = images_.draw(id, a, e, w);
        ImGui::EndGroup();
        return r;
    });
}

void DetailRows::segmented(const char* label, const char* property, std::initializer_list<const char*> words, std::initializer_list<widgets::Glyph> glyphs,
                           std::initializer_list<const char*> tips) {
    style_row(label, property, [&](const auto&, const fields::Authored& a, const auto&, float w) {
        const std::string now = t_.keyword(property, "");
        const auto it = std::find(words.begin(), words.end(), now);
        const int chosen = it == words.end() ? -1 : static_cast<int>(it - words.begin());
        const float cells = static_cast<float>(words.size()), cell = std::min(ImGui::GetFrameHeight() + 4, w / cells);
        const int clicked = widgets::segmented((std::string("seg_") + property).c_str(), a.set() ? chosen : -1, cell, glyphs, tips);
        if (!a.set() && chosen >= 0) {  // what is in effect has a faint outline
            const ImVec2 last = ImGui::GetItemRectMin();
            const float x = last.x - cell * cells + static_cast<float>(chosen) * cell;
            ImGui::GetWindowDrawList()->AddRect({x + 1, last.y + 1}, {x + cell - 1, last.y + cell - 1}, widgets::dim(0.8f), 3.f, 0, 1.f);
        }
        return clicked < 0 ? fields::Result{} : fields::Result{true, ui::Value(*(words.begin() + clicked)), true};
    });
}

std::vector<std::string> DetailRows::tokens() const {
    Names out;
    for (const auto& [id, sheet] : t_.doc.archive().styles) {
        for (const auto& [name, value] : sheet.variables) out.insert(name);
    }
    for (const auto& [name, value] : t_.shown.customs) out.insert(name);
    return {out.begin(), out.end()};
}

std::vector<std::string> DetailRows::asset_ids(std::initializer_list<ui::DependencyKind> kinds) const {
    std::vector<std::string> out;
    for (const author::Dependency& d : t_.doc.archive().dependencies.rows) {
        if (kinds.size() == 0 || std::ranges::find(kinds, d.kind) != kinds.end()) out.push_back(d.id);
    }
    return out;
}

}  // namespace mason::editor::uiwork
