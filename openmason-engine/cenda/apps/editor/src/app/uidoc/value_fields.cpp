#include "app/uidoc/value_fields.hpp"

#include "json.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <map>

namespace mason::editor::fields {

namespace {

const std::string* text_of(const Maybe& v) { return v ? v->string() : nullptr; }
const double* number_of(const Maybe& v) { return v ? v->number() : nullptr; }

const Maybe& shown_of(const Authored& authored, const Maybe& effective) { return authored.value ? authored.value : effective; }

// "50%", "-1.5%": the number.
std::optional<float> percent(std::string_view s) {
    if (s.size() < 2 || s.back() != '%') return std::nullopt;
    s.remove_suffix(1);
    if (!(s.back() >= '0' && s.back() <= '9') || s.find_first_not_of("-.0123456789") != std::string_view::npos) return std::nullopt;
    float n = 0;
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), n);
    return error == std::errc() && end == s.data() + s.size() && s.find('.') != 0 && !s.starts_with("-.") ? std::optional(n) : std::nullopt;
}

const char* unit_of(const Maybe& v) {
    const std::string* const s = text_of(v);
    return s == nullptr ? "px" : *s == "auto" ? "auto" : percent(*s) ? "%" : "px";
}

bool whole(float v) { return v == std::rint(v); }
// Halves go up, as Java rounds.
double rounded(float v) { return std::floor(static_cast<double>(v) + 0.5); }
std::string short_number(float v) { return whole(v) ? std::to_string(static_cast<int>(v)) : ui::java_text(v); }

// Letters in the dim colour while nothing is set.
class Dim {
public:
    explicit Dim(bool on) : on_(on) {
        if (on_) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    }
    ~Dim() {
        if (on_) ImGui::PopStyleColor();
    }
    Dim(const Dim&) = delete;
    Dim& operator=(const Dim&) = delete;

private:
    bool on_;
};

struct Typed {
    std::string buffer, source;
};
std::map<std::string, Typed> g_typed;  // by the field's id
std::string g_active;                  // the field that is typed into

void help(const char* text) {
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text);
}

Maybe parse_length(const std::string& text) {
    const std::string t = trimmed(text);
    if (t.empty()) return std::nullopt;
    const std::optional<double> n = parse_number(t);
    return n ? ui::Value(*n) : ui::Value(t);
}

std::optional<std::string> pick_unit(const std::string& id, std::string_view unit, bool allow_auto, float width) {
    std::optional<std::string> picked;
    if (ImGui::Button((std::string(unit) + "##unit" + id).c_str(), {width, 0})) ImGui::OpenPopup(("##units" + id).c_str());
    if (ImGui::BeginPopup(("##units" + id).c_str())) {
        for (const char* u : {"px", "%", "auto"}) {
            if (std::string_view(u) == "auto" && !allow_auto) continue;
            if (ImGui::Selectable(u, unit == u)) picked = u;
        }
        ImGui::EndPopup();
    }
    return picked;
}

}  // namespace

std::string trimmed(std::string_view s) {
    const auto blank = [](char c) { return static_cast<unsigned char>(c) <= ' '; };
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    return std::string(s);
}

std::optional<double> parse_number(std::string_view text) {
    if (text.starts_with('+')) text.remove_prefix(1);
    double n = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), n);
    if (text.empty() || error != std::errc() || end != text.data() + text.size() || !std::isfinite(n)) return std::nullopt;
    return n;
}

float number_in(const Maybe& v) {
    if (const double* const n = number_of(v)) return static_cast<float>(*n);
    const std::string* const s = text_of(v);
    return s == nullptr ? 0 : percent(*s).value_or(0.f);
}

Result length(const std::string& id, const Authored& authored, const Maybe& effective, bool allow_auto, float width) {
    const Maybe& shown = shown_of(authored, effective);
    const std::string unit = unit_of(shown);
    if (const std::string* const s = text_of(shown); s != nullptr && s->starts_with("var(")) {
        return text(id, authored.set() ? std::optional(*s) : std::nullopt, "", width, parse_length);
    }
    const float unit_width = std::max(ImGui::GetFrameHeight() * 1.6f, ImGui::CalcTextSize("auto").x + ImGui::GetStyle().FramePadding.x * 2 + 2);
    const float field_width = std::max(30.f, width - unit_width - 2);
    Result out;
    if (unit == "auto") {
        {
            const Dim dim(true);
            ImGui::Button(("auto##" + id).c_str(), {field_width, 0});
        }
        help("Sized by layout. Pick px or % to set a length.");
    } else {
        float n = number_in(shown);
        bool changed = false;
        {
            const Dim dim(!authored.value);
            ImGui::SetNextItemWidth(field_width);
            changed = ImGui::DragFloat(("##" + id).c_str(), &n, unit == "%" ? 0.25f : 1.f, -100000, 100000, authored.mixed ? "--" : whole(n) ? "%.0f" : "%.2f");
        }
        const bool ended = ImGui::IsItemDeactivated();
        if (changed) {
            const float v = static_cast<float>(rounded(n * 100)) / 100;
            out = {true, unit == "%" ? ui::Value(short_number(v) + "%") : ui::Value(static_cast<double>(v)), ended};
        } else {
            out.ended = ended;
        }
    }
    ImGui::SameLine(0, 2);
    const std::optional<std::string> next = pick_unit(id, unit, allow_auto, unit_width);
    if (!next || *next == unit) return out;
    const float n = number_in(shown);
    if (*next == "auto") return {true, ui::Value("auto"), true};
    if (*next == "%") return {true, ui::Value(short_number(n == 0 ? 100 : n) + "%"), true};
    return {true, ui::Value(rounded(n)), true};
}

Result number(const std::string& id, const Authored& authored, const Maybe& effective, float speed, float min, float max, bool integer, float width) {
    const double* const shown = number_of(shown_of(authored, effective));
    float n = shown == nullptr ? 0 : static_cast<float>(*shown);
    bool changed = false;
    {
        const Dim dim(!authored.value);
        ImGui::SetNextItemWidth(width);
        changed = ImGui::DragFloat(("##" + id).c_str(), &n, speed, min, max, authored.mixed ? "--" : integer || whole(n) ? "%.0f" : "%.2f");
    }
    const bool ended = ImGui::IsItemDeactivated();
    if (!changed) return {.ended = ended};
    return {true, ui::Value(integer ? rounded(n) : rounded(n * 1000) / 1000), ended};
}

Result unit(const std::string& id, const Authored& authored, const Maybe& effective, float width) {
    const double* const shown = number_of(shown_of(authored, effective));
    float n = shown == nullptr ? 1 : static_cast<float>(*shown);
    bool changed = false;
    {
        const Dim dim(!authored.value);
        ImGui::SetNextItemWidth(width);
        changed = ImGui::SliderFloat(("##" + id).c_str(), &n, 0, 1, authored.mixed ? "--" : "%.2f");
    }
    const bool ended = ImGui::IsItemDeactivated();
    if (!changed) return {.ended = ended};
    return {true, ui::Value(rounded(n * 100) / 100), ended};
}

Result boolean(const std::string& id, const Authored& authored, const Maybe& effective) {
    const Maybe& shown = shown_of(authored, effective);
    bool on = shown && shown->is_true();
    if (!ImGui::Checkbox(("##" + id).c_str(), &on)) return {};
    return {true, ui::Value(on), true};
}

Result color(const std::string& id, const Authored& authored, const Maybe& effective, const std::vector<std::string>& tokens, float width) {
    const std::string* const shown = text_of(shown_of(authored, effective));
    const std::string hex = shown == nullptr ? "" : *shown;
    Rgba c = parse_hex(hex);
    const float h = ImGui::GetFrameHeight();
    Result out;
    if (ImGui::ColorButton(("##sw" + id).c_str(), {c.r, c.g, c.b, c.a}, ImGuiColorEditFlags_AlphaPreviewHalf | ImGuiColorEditFlags_NoTooltip, {h * 1.4f, h})) {
        ImGui::OpenPopup(("##pick" + id).c_str());
    }
    if (ImGui::BeginPopup(("##pick" + id).c_str())) {
        if (ImGui::ColorPicker4(("##picker" + id).c_str(), &c.r, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf | ImGuiColorEditFlags_DisplayHex)) {
            out = {true, ui::Value(to_hex(c)), false};
        }
        if (ImGui::IsItemDeactivated()) out.ended = true;
        ImGui::EndPopup();
    }
    ImGui::SameLine(0, 4);
    const Result typed = text(id, !authored.set() ? std::nullopt : std::optional(authored.mixed ? "" : hex), hex, width - h * 1.4f - 4 - (tokens.empty() ? 0 : h + 2),
                              [](const std::string& v) -> Maybe {
                                  const std::string t = trimmed(v);
                                  if (t.empty()) return std::nullopt;
                                  return ui::Value(t.starts_with('#') || v.starts_with("var(") ? t : "#" + t);
                              });
    if (typed.changed || typed.ended) out = typed;
    if (tokens.empty()) return out;
    ImGui::SameLine(0, 2);
    if (ImGui::Button(("$##tok" + id).c_str(), {h, 0})) ImGui::OpenPopup(("##tokens" + id).c_str());
    help("Use a design token (var)");
    if (ImGui::BeginPopup(("##tokens" + id).c_str())) {
        for (const std::string& t : tokens) {
            if (ImGui::Selectable(t.c_str())) out = {true, ui::Value("var(" + t + ")"), true};
        }
        ImGui::EndPopup();
    }
    return out;
}

Rgba parse_hex(std::string_view hex) {
    if ((hex.size() != 7 && hex.size() != 9) || hex[0] != '#' || hex.substr(1).find_first_not_of("0123456789abcdefABCDEF") != std::string_view::npos) return {};
    const auto channel = [&](std::size_t at) {
        int v = 0;
        std::from_chars(hex.data() + at, hex.data() + at + 2, v, 16);
        return static_cast<float>(v) / 255;
    };
    return {channel(1), channel(3), channel(5), hex.size() == 9 ? channel(7) : 1};
}

std::string to_hex(const Rgba& c) {
    const auto byte = [](float v) { return static_cast<int>(rounded(v * 255)); };
    const std::string rgb = std::format("#{:02X}{:02X}{:02X}", byte(c.r), byte(c.g), byte(c.b));
    return byte(c.a) == 255 ? rgb : rgb + std::format("{:02X}", byte(c.a));
}

Result keyword(const std::string& id, const Authored& authored, const Maybe& effective, const std::vector<std::string>& options, float width) {
    const std::string *const now = text_of(authored.value), *const in_effect = text_of(effective);
    const std::string preview = authored.mixed ? "--" : now != nullptr ? *now : in_effect != nullptr ? *in_effect : "";
    bool open = false;
    {
        const Dim dim(now == nullptr);
        ImGui::SetNextItemWidth(width);
        open = ImGui::BeginCombo(("##" + id).c_str(), preview.c_str(), ImGuiComboFlags_HeightLarge);
    }
    if (!open) return {};
    Result out;
    if (ImGui::Selectable("(unset)", now == nullptr)) out = {true, std::nullopt, true};
    for (const std::string& o : options) {
        if (ImGui::Selectable(o.c_str(), now != nullptr && o == *now)) out = {true, ui::Value(o), true};
    }
    ImGui::EndCombo();
    return out;
}

Result asset(const std::string& id, const Authored& authored, const Maybe& effective, const std::vector<std::string>& ids, float width) {
    const std::string *const now = text_of(authored.value), *const in_effect = text_of(effective);
    const float h = ImGui::GetFrameHeight();
    Result out = text(id, now == nullptr ? std::nullopt : std::optional(*now), now != nullptr ? *now : in_effect != nullptr ? *in_effect : "", width - h - 2,
                      [](const std::string& v) -> Maybe {
                          const std::string t = trimmed(v);
                          return t.empty() ? Maybe() : ui::Value(t);
                      });
    ImGui::SameLine(0, 2);
    if (ImGui::Button(("...##a" + id).c_str(), {h, 0})) ImGui::OpenPopup(("##assets" + id).c_str());
    if (ImGui::BeginPopup(("##assets" + id).c_str())) {
        if (ids.empty()) ImGui::TextDisabled("No dependencies of this kind; add one in UI Assets");
        if (ImGui::Selectable("none")) out = {true, ui::Value("none"), true};
        for (const std::string& a : ids) {
            if (ImGui::Selectable(a.c_str(), now != nullptr && a == *now)) out = {true, ui::Value(a), true};
        }
        ImGui::EndPopup();
    }
    return out;
}

Result text(const std::string& id, const std::optional<std::string>& authored, const std::string& placeholder, float width,
            const std::function<Maybe(const std::string&)>& parse) {
    Typed& t = g_typed[id];
    const std::string source = authored.value_or("");
    if (id != g_active && source != t.source) t.buffer = t.source = source;
    ImGui::SetNextItemWidth(width);
    ImGui::InputTextWithHint(("##" + id).c_str(), placeholder.c_str(), &t.buffer, ImGuiInputTextFlags_AutoSelectAll);
    if (ImGui::IsItemActivated()) g_active = id;
    if (!ImGui::IsItemDeactivated()) return {};
    if (g_active == id) g_active.clear();
    if (!ImGui::IsItemDeactivatedAfterEdit()) return {.ended = true};
    t.source = t.buffer;
    return {true, parse(t.buffer), true};
}

Result json(const std::string& id, const Authored& authored, float width) {
    bool unread = false;
    Result r = text(id, !authored.set() ? std::nullopt : std::optional(authored.value ? ui::author::write_json(*authored.value) : ""), "JSON", width,
                    [&](const std::string& v) -> Maybe {
                        if (trimmed(v).empty()) return std::nullopt;
                        ui::Findings findings;
                        const Maybe parsed = ui::author::parse_json(v, "inspector", findings);
                        unread = !parsed;
                        return parsed ? parsed : authored.value;
                    });
    if (unread && authored.mixed) r.changed = false;  // each keeps its own
    return r;
}

std::string display(const Maybe& v) {
    if (!v) return "";
    if (const double* const n = v->number()) return ui::is_integral(*n) ? std::to_string(static_cast<long long>(*n)) : ui::java_text(*n);
    if (const std::string* const s = v->string()) return *s;
    if (const bool* const b = v->boolean()) return *b ? "true" : "false";
    return v->is_null() ? "null" : ui::author::write_json(*v);
}

Maybe parse_loose(const std::string& text) {
    const std::string t = trimmed(text);
    if (t.empty()) return std::nullopt;
    if (t == "true" || t == "false") return ui::Value(t == "true");
    const std::optional<double> n = parse_number(t);
    return n ? ui::Value(*n) : ui::Value(t);
}

}  // namespace mason::editor::fields
