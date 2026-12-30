#include "app/asset/form_ui.hpp"

#include "app/asset/tab_widgets.hpp"
#include "app/cards.hpp"
#include "app/panel_rows.hpp"
#include "app/ui.hpp"
#include "asset/container.hpp"
#include "core/log.hpp"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <climits>
#include <map>
#include <stdexcept>

namespace mason::editor::assetui {

namespace {

// The arguments of one call from a script, by position.
class Arguments {
public:
    Arguments(std::string_view call, const std::vector<Value>& values) : call_(call), values_(values) {}

    const Value& at(std::size_t i) const {
        static const Value none;
        return i < values_.size() ? values_[i] : none;
    }
    bool has(std::size_t i) const { return !at(i).is_null(); }
    std::string text(std::size_t i) const {
        if (at(i).is_number()) return at(i).is_integer() ? std::to_string(at(i).as_integer(0)) : asset::shown(static_cast<float>(at(i).as_number(0)));
        if (!at(i).string()) bad(i, "a text");
        return *at(i).string();
    }
    std::string text(std::size_t i, const char* usual) const { return has(i) ? text(i) : usual; }
    float number(std::size_t i) const {
        if (!at(i).is_number()) bad(i, "a number");
        return static_cast<float>(at(i).as_number(0));
    }
    float number(std::size_t i, float usual) const { return has(i) ? number(i) : usual; }
    int integer(std::size_t i) const {
        if (!at(i).is_number()) bad(i, "a number");
        return static_cast<int>(std::clamp<std::int64_t>(at(i).as_integer(0), INT_MIN, INT_MAX));
    }
    Argb color(std::size_t i) const {
        if (!at(i).is_number()) bad(i, "a colour");
        return static_cast<Argb>(at(i).as_integer(0));
    }
    bool flag(std::size_t i, bool usual = false) const { return at(i).as_bool(usual); }
    std::string format(std::size_t i, const char* usual) const {
        const std::string f = text(i, usual);
        // It goes to printf with one float.
        const std::size_t percent = f.find('%');
        std::size_t end = percent == std::string::npos ? percent : f.find_first_not_of("0123456789.+- ", percent + 1);
        if (end == std::string::npos || !std::string_view("feg").contains(f[end])) bad(i, "a format for a number, as \"%.2f\"");
        for (++end; end < f.size(); ++end) {
            if (f[end] != '%') continue;
            if (end + 1 == f.size() || f[++end] != '%') bad(i, "a format for one number");
        }
        return f;
    }
    [[noreturn]] void bad(std::size_t i, std::string_view what) const {
        throw std::invalid_argument(std::string(call_) + ": argument " + std::to_string(i + 1) + " must be " + std::string(what));
    }
    template <typename T>
    T word(std::size_t i, std::initializer_list<std::pair<std::string_view, T>> words) const {
        const std::string* const s = at(i).string();
        for (const auto& [word, value] : words) {
            if (s && *s == word) return value;
        }
        std::string all;
        for (const auto& [word, value] : words) all += (all.empty() ? "\"" : ", \"") + std::string(word) + "\"";
        bad(i, "one of " + all);
    }

private:
    std::string_view call_;
    const std::vector<Value>& values_;
};

void toned_line(ImVec4 color, const std::string& text) {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    line(text);
    ImGui::PopStyleColor();
}

ImVec4 color_of(Argb c) {
    const auto part = [&](int shift) { return static_cast<float>(c >> shift & 0xFF) / 255.f; };
    return {part(16), part(8), part(0), part(24)};
}

ImGuiKey key_of(const Arguments& a) {
    return a.word<ImGuiKey>(0, {{"C", ImGuiKey_C}, {"V", ImGuiKey_V}, {"Delete", ImGuiKey_Delete}, {"Backspace", ImGuiKey_Backspace}});
}

Value input(const Arguments& a) {
    std::string text = a.text(1);
    const std::string before = text;
    const bool on_enter = a.flag(3);
    const bool said = ImGui::InputTextWithHint(a.text(0).c_str(), a.text(2, "").c_str(), &text, on_enter ? ImGuiInputTextFlags_EnterReturnsTrue : 0);
    const Value now = text != before ? Value(text) : Value();
    if (!on_enter) return said ? now : Value();
    return Object{{"text", now}, {"entered", said}};
}

Value integer(const Arguments& a) {
    int v = a.integer(1);
    return ImGui::InputInt(a.text(0).c_str(), &v) ? Value(v) : Value();
}

Value number(const Arguments& a) {
    float v = a.number(1);
    if (!ImGui::InputFloat(a.text(0).c_str(), &v, a.number(2, 0), a.number(3, 0), a.format(4, "%.3f").c_str())) return {};
    return asset::as_written(v);
}

Value number3(const Arguments& a) {
    const Array* const list = a.at(1).array();
    if (!list || list->size() != 3) a.bad(1, "three numbers");
    float v[3]{};
    for (std::size_t i = 0; i < 3; ++i) v[i] = static_cast<float>((*list)[i].as_number(0));
    if (!ImGui::InputFloat3(a.text(0).c_str(), v, a.format(2, "%.3f").c_str())) return {};
    return Array{asset::as_written(v[0]), asset::as_written(v[1]), asset::as_written(v[2])};
}

Value slide_integer(const Arguments& a) {
    int v = a.integer(1);
    return ImGui::SliderInt(a.text(0).c_str(), &v, a.integer(2), a.integer(3)) ? Value(v) : Value();
}

Value slide(const Arguments& a) {
    float v = a.number(1);
    if (!ImGui::SliderFloat(a.text(0).c_str(), &v, a.number(2), a.number(3), a.format(4, "%.3f").c_str())) return {};
    return asset::as_written(v);
}

Value begin_table(const Arguments& a) {
    ImGuiTableFlags flags = 0;
    if (const Array* list = a.at(1)["flags"].array()) {
        constexpr std::pair<std::string_view, ImGuiTableFlags> kFlags[] = {{"borders", ImGuiTableFlags_Borders}, {"inner_h", ImGuiTableFlags_BordersInnerH},
                                                                           {"row_bg", ImGuiTableFlags_RowBg}, {"fit", ImGuiTableFlags_SizingFixedFit},
                                                                           {"stretch", ImGuiTableFlags_SizingStretchProp}, {"scroll_x", ImGuiTableFlags_ScrollX}};
        for (const Value& f : *list) {
            const auto it = std::ranges::find(kFlags, f.as_string(), &std::pair<std::string_view, ImGuiTableFlags>::first);
            if (it == std::end(kFlags)) a.bad(1, "a table's flags; there is no \"" + f.as_string() + "\"");
            flags |= it->second;
        }
    }
    const Array* const columns = a.at(1)["columns"].array();
    if (!columns || columns->empty()) a.bad(1, "{columns = {..}}");
    if (!ImGui::BeginTable(a.text(0).c_str(), static_cast<int>(columns->size()), flags)) return false;
    for (const Value& c : *columns) ImGui::TableSetupColumn(c.as_string().c_str());
    ImGui::TableHeadersRow();
    return true;
}

using Call = Value (*)(const Arguments& a);

// Everything but what needs the rest of the editor.
const std::map<std::string_view, Call>& calls() {
    static const std::map<std::string_view, Call> kCalls{
        {"text", [](const Arguments& a) { return line(a.text(0)), Value(); }},
        {"dim", [](const Arguments& a) { return dim(a.text(0)), Value(); }},
        {"wrapped", [](const Arguments& a) { return ImGui::TextWrapped("%s", a.text(0).c_str()), Value(); }},
        {"colored", [](const Arguments& a) { return toned_line(color_of(a.color(1)), a.text(0)), Value(); }},
        {"tone", [](const Arguments& a) {
             return toned_line(tone(a.word<Tone>(0, {{"error", Tone::error}, {"warning", Tone::warning}, {"success", Tone::success}})), a.text(1)), Value();
         }},
        {"error", [](const Arguments& a) { return error_line(a.text(0)), Value(); }},
        {"heading", [](const Arguments& a) { return group_heading(a.text(0)), Value(); }},
        {"separator", [](const Arguments&) { return ImGui::Separator(), Value(); }},
        {"spacing", [](const Arguments&) { return ImGui::Spacing(), Value(); }},
        {"gap", [](const Arguments& a) { return gap(a.number(0)), Value(); }},
        {"same_line", [](const Arguments& a) { return ImGui::SameLine(points(a.number(0, 0))), Value(); }},
        {"indent", [](const Arguments& a) { return ImGui::Indent(points(a.number(0, 0))), Value(); }},
        {"unindent", [](const Arguments& a) { return ImGui::Unindent(points(a.number(0, 0))), Value(); }},
        {"width", [](const Arguments& a) { return ImGui::SetNextItemWidth(points(a.number(0))), Value(); }},
        {"available", [](const Arguments&) { return Value(Strip::available()); }},

        {"button", [](const Arguments& a) { return Value(ImGui::Button(a.text(0).c_str(), {points(a.number(1, 0)), points(a.number(2, 0))})); }},
        {"small_button", [](const Arguments& a) { return Value(ImGui::SmallButton(a.text(0).c_str())); }},
        {"soft_danger", [](const Arguments& a) { return Value(soft_danger_button(a.text(0).c_str(), {points(a.number(1, 0)), 0})); }},
        {"checkbox", [](const Arguments& a) {
             bool on = a.flag(1);
             return ImGui::Checkbox(a.text(0).c_str(), &on) ? Value(on) : Value();
         }},
        {"input", input},
        {"int", integer},
        {"number", number},
        {"number3", number3},
        {"slide_int", slide_integer},
        {"slide", slide},
        {"selectable", [](const Arguments& a) { return Value(ImGui::Selectable(a.text(0).c_str(), a.flag(1))); }},
        {"menu_item", [](const Arguments& a) {
             const std::string keys = a.text(1, "");
             return Value(ImGui::MenuItem(a.text(0).c_str(), keys.empty() ? nullptr : keys.c_str(), false, a.flag(2, true)));
         }},

        {"begin_combo", [](const Arguments& a) { return Value(ImGui::BeginCombo(a.text(0).c_str(), a.text(1, "").c_str())); }},
        {"end_combo", [](const Arguments&) { return ImGui::EndCombo(), Value(); }},
        {"open_popup", [](const Arguments& a) { return ImGui::OpenPopup(a.text(0).c_str()), Value(); }},
        {"begin_popup", [](const Arguments& a) { return Value(ImGui::BeginPopup(a.text(0).c_str())); }},
        {"end_popup", [](const Arguments&) { return ImGui::EndPopup(), Value(); }},
        {"begin_table", begin_table},
        {"end_table", [](const Arguments&) { return ImGui::EndTable(), Value(); }},
        {"row", [](const Arguments&) { return ImGui::TableNextRow(), Value(); }},
        {"cell", [](const Arguments&) { return Value(ImGui::TableNextColumn()); }},
        {"begin_group", [](const Arguments&) { return ImGui::BeginGroup(), Value(); }},
        {"end_group", [](const Arguments&) { return ImGui::EndGroup(), Value(); }},
        {"begin_scope", [](const Arguments& a) { return ImGui::PushID(a.text(0).c_str()), Value(); }},
        {"end_scope", [](const Arguments&) { return ImGui::PopID(), Value(); }},
        {"begin_rounding", [](const Arguments& a) { return ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, points(a.number(0))), Value(); }},
        {"end_rounding", [](const Arguments&) { return ImGui::PopStyleVar(), Value(); }},

        {"hovered", [](const Arguments&) { return Value(ImGui::IsItemHovered()); }},
        {"right_clicked", [](const Arguments&) { return Value(ImGui::IsItemClicked(ImGuiMouseButton_Right)); }},
        {"help", [](const Arguments& a) { return tip(a.text(0)), Value(); }},
        {"shift", [](const Arguments&) { return Value(ImGui::GetIO().KeyShift); }},
        {"ctrl", [](const Arguments&) { return Value(ImGui::GetIO().KeyCtrl); }},
        // A key belongs to the window that has the focus, wherever the mouse is.
        {"pressed", [](const Arguments& a) { return Value(ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(key_of(a))); }},
    };
    return kCalls;
}

Value number_of(Argb c) { return static_cast<std::int64_t>(c); }

Object theme_of(const StripTheme& t) {
    return {{"surface", number_of(t.surface)}, {"hover", number_of(t.hover)}, {"accent", number_of(t.accent)}, {"accent_hover", number_of(t.accent_hover)},
            {"on_accent", number_of(t.on_accent)}, {"text", number_of(t.text)}, {"dim", number_of(t.dim)}, {"faint", number_of(t.faint)}, {"border", number_of(t.border)},
            {"strong", number_of(t.strong)}, {"separator", number_of(t.separator)}, {"badge", number_of(t.badge)}, {"error", number_of(t.error)}, {"danger", number_of(t.danger)}};
}

Weight weight_of(const Arguments& a, std::size_t i) { return a.word<Weight>(i, {{"regular", Weight::regular}, {"medium", Weight::medium}, {"bold", Weight::bold}}); }

// Around what a script draws: whatever it leaves open is closed.
class Guarded {
public:
    Guarded() {
        ImGuiIO& io = ImGui::GetIO();
        assert_ = std::exchange(io.ConfigErrorRecoveryEnableAssert, false);
        log_ = std::exchange(io.ConfigErrorRecoveryEnableDebugLog, false);
        tooltip_ = std::exchange(io.ConfigErrorRecoveryEnableTooltip, false);
        ImGui::ErrorRecoveryStoreState(&state_);
    }
    ~Guarded() {
        ImGui::ErrorRecoveryTryToRecoverState(&state_);
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigErrorRecoveryEnableAssert = assert_;
        io.ConfigErrorRecoveryEnableDebugLog = log_;
        io.ConfigErrorRecoveryEnableTooltip = tooltip_;
    }
    Guarded(const Guarded&) = delete;
    Guarded& operator=(const Guarded&) = delete;

private:
    ImGuiErrorRecoveryState state_;
    bool assert_, log_, tooltip_;
};

}  // namespace

// The strip between its beginning and its end.
struct ImGuiForm::Painting {
    Strip strip;
    Strip::Open open;
    ~Painting() { Strip::close(open); }
};

ImGuiForm::ImGuiForm(std::string file_type, ObjectPicker& picker, IdPopups& ids, ObjectIcons& icons)
    : file_type_(std::move(file_type)), picker_(picker), ids_(ids), icons_(icons) {}
ImGuiForm::~ImGuiForm() = default;

void ImGuiForm::end() {
    painting_.reset();
    open_.clear();
}

// Begins and ends have to match: ImGui does not survive an end too many.
Value ImGuiForm::nested(std::string_view what, const std::function<Value()>& run) {
    constexpr std::string_view kBegin = "begin_", kEnd = "end_";
    if (what.starts_with(kEnd)) {
        if (open_.empty() || open_.back() != what.substr(kEnd.size())) throw std::runtime_error("ui." + std::string(what) + " ends nothing that is open");
        open_.pop_back();
    }
    Value out = run();
    if (what.starts_with(kBegin) && out.as_bool(true)) open_.emplace_back(what.substr(kBegin.size()));
    return out;
}

Value ImGuiForm::call(std::string_view what, const std::vector<Value>& arguments) {
    const Arguments a(what, arguments);
    if (what.starts_with("g.")) return paint(what.substr(2), arguments);
    if (what == "end_strip") return painting_.reset(), Value();
    if (painting_) throw std::runtime_error("ui." + std::string(what) + " cannot be used while a strip is painted");
    if (const auto it = calls().find(what); it != calls().end()) return nested(what, [&] { return it->second(a); });
    if (what == "begin_strip") return begin_strip(arguments);
    if (what == "tile") {
        const std::string id = "###" + a.text(0);
        const float size = a.number(2);
        const ImTextureID picture = a.has(1) ? icons_.of(a.text(1)) : 0;
        return picture ? sharp_button(id.c_str(), picture, size - 8) : ImGui::Button((a.text(3, "") + id).c_str(), {points(size), points(size)});
    }
    if (what == "picture") {
        const ImTextureID picture = icons_.of(a.text(0));
        if (picture) sharp_image(picture, a.number(1));
        return picture != 0;
    }
    if (what == "pick") return picker_.open(a.text(0), a.text(1, "Pick Object")), Value();
    if (what == "picked") {
        const auto picked = picker_.picked(a.text(0));
        return picked ? Value(*picked) : Value();
    }
    if (what == "taken_ids") return ids_.show_taken(file_type_, a.text(0)), Value();
    throw std::invalid_argument("ui has no " + std::string(what));
}

Value ImGuiForm::begin_strip(const std::vector<Value>& arguments) {
    const Arguments a("strip", arguments);
    auto painting = std::make_unique<Painting>();
    if (const Array* parts = a.at(3).array()) {
        const auto measure = [&](const Value& p, const char* key) {
            if (!p[key].is_number()) a.bad(3, std::string("parts with ") + key);
            return static_cast<float>(p[key].as_number(0));
        };
        for (const Value& p : *parts) painting->strip.add(p["id"].as_string(), measure(p, "x"), measure(p, "y"), measure(p, "w"), measure(p, "h"), {}, p["selected"].as_bool(false));
    }
    painting->open = painting->strip.open(a.text(0).c_str(), a.number(1), a.number(2));
    const Strip::Open& open = painting->open;
    Object out;
    const auto say = [&](const char* key, const std::string& id) {
        if (!id.empty()) out.emplace_back(key, id);
    };
    say("hovered", open.use.hovered);
    say("clicked", open.use.clicked);
    say("right", open.use.right);
    if (open.painter) {
        Array states;
        for (const Strip::Ease& e : open.eases) states.push_back(Object{{"hover", e.hover}, {"press", e.press}, {"selected", e.selected}});
        out.emplace_back("states", std::move(states));
        out.emplace_back("theme", theme_of(open.painter->theme));
        painting_ = std::move(painting);
    }
    return out;
}

Value ImGuiForm::paint(std::string_view what, const std::vector<Value>& arguments) {
    const Arguments a("g." + std::string(what), arguments);
    if (what == "mix") return number_of(mix(a.color(0), a.color(1), a.number(2)));
    if (what == "shade") return number_of(shade(a.color(0), a.number(1)));
    if (what == "alpha") return number_of(alpha(a.color(0), a.number(1)));
    if (!painting_ || !painting_->open.painter) throw std::runtime_error("g." + std::string(what) + " is only there while a strip is painted");
    Painter& g = *painting_->open.painter;
    const auto n = [&](std::size_t i) { return a.number(i); };
    if (what == "fill") return g.fill(n(0), n(1), n(2), n(3), a.color(4)), Value();
    if (what == "round") return g.round(n(0), n(1), n(2), n(3), n(4), a.color(5)), Value();
    if (what == "outline") return g.outline(n(0), n(1), n(2), n(3), n(4), n(5), a.color(6)), Value();
    if (what == "text") {
        const Align align = a.word<Align>(3, {{"left", Align::left}, {"center", Align::center}, {"right", Align::right}});
        return g.text(a.text(0), n(1), n(2), align, weight_of(a, 4), n(5), a.color(6)), Value();
    }
    if (what == "fit") return g.fit(a.text(0), n(1), n(2), n(3), weight_of(a, 4), n(5), a.color(6)), Value();
    if (what == "measure") return Value(g.measure(a.text(0), weight_of(a, 1), n(2)));
    if (what == "badge") return Value(g.badge(n(0), n(1), a.text(2)));
    if (what == "badge_width") return Value(g.badge_width(a.text(0)));
    if (what == "picture") {
        const ImTextureID picture = icons_.of(a.text(0));
        if (picture) g.image(picture, n(1), n(2), n(3), n(4));
        return picture != 0;
    }
    throw std::invalid_argument("g has no " + std::string(what));
}

bool draw_section(asset::Forms& forms, const AssetContainer& c, const AssetSection& section, asset::AssetDocument* document, asset::AssetState& s, ImGuiForm& ui, bool exporting) {
    std::optional<asset::Forms::Edit> edit;
    bool failed = false;
    ImGui::PushID(section.id.c_str());
    {
        const Guarded guarded;
        try {
            edit = forms.draw(c, section, document ? document->state() : s, ui, exporting);
        } catch (const std::exception&) {
            failed = true;  // Forms has logged why
        }
        ui.end();
    }
    ImGui::PopID();
    if (failed) error_line("This section failed to draw (see the log).");
    // What is done while one widget is held is one step.
    const ImGuiID held = ImGui::GetActiveID();
    if (document && held == 0) document->seal();
    if (!edit) return false;
    if (!document) {
        s.forms[section.id] = std::move(edit->form);
        return true;
    }
    document->edit(edit->label.empty() ? "Edit " + section.title : edit->label, held == 0 ? "" : section.id + "/" + std::to_string(held),
                   [&](asset::AssetState& state) { state.forms[section.id] = std::move(edit->form); });
    return true;
}

}  // namespace mason::editor::assetui
