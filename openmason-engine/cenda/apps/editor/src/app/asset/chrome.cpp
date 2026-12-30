#include "app/asset/chrome.hpp"

#include "app/cards.hpp"

#include <algorithm>
#include <charconv>

namespace mason::editor::assetui {

namespace {

constexpr float kButton = 26, kGap = 6, kTab = 26, kAroundLine = 5;

float pill_width(std::string_view text) { return static_cast<float>(text.size()) * kLetter + 26; }

struct Pill {
    std::string text;
    bool enabled = true, primary = false;
    float radius = 6, letters = kControl;
};

void paint_pill(Painter& g, float x, float y, float w, float h, const Strip::Ease& s, const Pill& p) {
    const StripTheme& t = g.theme;
    const float hover = p.enabled ? s.hover : 0, press = p.enabled ? s.press : 0;
    x += press, y += press, w -= press * 2, h -= press * 2;
    if (p.primary) {
        g.round(x, y, w, h, p.radius, shade(mix(t.accent, t.accent_hover, hover), -0.10f * press));
        return g.text(p.text, x + w / 2, y + h / 2, Align::center, Weight::medium, p.letters, t.on_accent);
    }
    g.round(x, y, w, h, p.radius, p.enabled ? shade(mix(t.surface, t.hover, hover), -0.05f * press) : alpha(t.surface, 0.45f));
    g.outline(x, y, w, h, p.radius, 1, p.enabled ? mix(t.border, t.strong, hover * 0.6f) : alpha(t.border, 0.5f));
    g.text(p.text, x + w / 2, y + h / 2, Align::center, Weight::medium, p.letters, p.enabled ? mix(t.dim, t.text, hover) : t.faint);
}

void paint_tab(Painter& g, float x, float y, float w, float h, const Strip::Ease& s, const std::string& text) {
    const StripTheme& t = g.theme;
    g.round(x, y, w, h, h / 2, mix(mix(alpha(t.surface, 0.55f), t.hover, s.hover), t.accent, s.selected));
    if (s.selected < 0.5f) g.outline(x, y, w, h, h / 2, 1, t.border);
    const Argb letters = mix(mix(t.dim, t.on_accent, s.selected), t.text, std::max(0.f, s.hover - s.selected));
    g.text(text, x + w / 2, y + h / 2, Align::center, Weight::medium, kControl, letters);
}

// The file at the right end, with a dot before it while it is unsaved.
void paint_file(Painter& g, float x, float y, float w, float h, const std::string& text, bool dot) {
    const float right = x + w - 4, begin = std::max(x, right - g.measure(text, Weight::regular, kLabel)), middle = y + h / 2;
    g.fit(text, begin, middle, w - 16, Weight::regular, kLabel, g.theme.dim);
    if (dot) g.round(begin - 11, middle - 3, 6, 6, 3, g.theme.accent);
}

struct Button {
    const char* id;
    float width;
    Pill pill;
};

// The buttons, the text at their right, and the tabs below a line.
Strip::Use draw(const char* id, const std::vector<Button>& buttons, const std::string& text, bool dot, std::span<const std::string> tabs, std::size_t& selected) {
    const float width = std::max(1.f, Strip::available()), line = kButton + kAroundLine + 1, tab_top = line + kAroundLine + 1;
    Strip strip;
    float x = 0;
    for (const Button& b : buttons) {
        strip.add(b.id, x, 1, b.width, kButton, [pill = b.pill](Painter& g, float px, float py, float w, float h, const Strip::Ease& s) { paint_pill(g, px, py, w, h, s, pill); });
        x += b.width + kGap;
    }
    if (!text.empty() && x < width - 40) {
        strip.add("deco.status", x, 0, width - x, kButton, [text, dot](Painter& g, float px, float py, float w, float h, const Strip::Ease&) { paint_file(g, px, py, w, h, text, dot); });
    }
    if (!tabs.empty()) {
        strip.add("deco.line", 0, line, width, 1, [](Painter& g, float px, float py, float w, float, const Strip::Ease&) { g.fill(px, py, w, 1, g.theme.separator); });
        x = 0;
        for (std::size_t i = 0; i < tabs.size(); ++i) {
            const float w = pill_width(tabs[i]);
            strip.add("tab." + std::to_string(i), x, tab_top, w, kTab,
                      [name = tabs[i]](Painter& g, float px, float py, float pw, float h, const Strip::Ease& s) { paint_tab(g, px, py, pw, h, s, name); }, i == selected);
            x += w + kGap;
        }
    }
    const Strip::Use use = strip.draw(id, width, tabs.empty() ? kButton + 2 : tab_top + kTab + 1);
    if (constexpr std::string_view kTabs = "tab."; use.clicked.starts_with(kTabs)) {
        std::from_chars(use.clicked.data() + kTabs.size(), use.clicked.data() + use.clicked.size(), selected);
    }
    if (selected >= tabs.size()) selected = 0;
    return use;
}

}  // namespace

BarUse draw_bar(const EditorBar& bar, std::span<const std::string> tabs, std::size_t& selected) {
    const bool save = bar.loaded && bar.unsaved;
    const std::vector<Button> buttons{{"act.save", 56, {"Save", save, save}}, {"act.saveAs", 84, {"Save As...", bar.loaded}}, {"act.open", pill_width(bar.open_text), {bar.open_text}}};
    const auto use = draw("##bar", buttons, bar.file, bar.unsaved, tabs, selected);
    if (use.hovered == "act.save") ImGui::SetTooltip("%s", save ? "Write changes back to the opened file" : bar.loaded ? "All changes saved" : "Nothing loaded");
    if (use.hovered == "act.saveAs" && !bar.loaded) ImGui::SetTooltip("Nothing loaded");
    if (use.clicked == "act.save" && save) return BarUse::save;
    if (use.clicked == "act.saveAs" && bar.loaded) return BarUse::save_as;
    return use.clicked == "act.open" ? BarUse::open : BarUse::none;
}

BarUse draw_bar(const ExportBar& bar, std::span<const std::string> tabs, std::size_t& selected) {
    const std::string text = "Export...";
    const auto use = draw("##bar", {{"act.export", pill_width(text), {text, bar.possible, bar.possible}}, {"act.cancel", 64, {"Cancel"}}}, bar.source, false, tabs, selected);
    if (use.hovered == "act.export") ImGui::SetTooltip("%s", bar.possible ? "Choose where to write the file, then open it in the editor" : bar.why_not.c_str());
    if (use.clicked == "act.export" && bar.possible) return BarUse::write;
    return use.clicked == "act.cancel" ? BarUse::cancel : BarUse::none;
}

void paint_card(Painter& g, float x, float y, float w, float h, const Strip::Ease&) {
    g.round(x, y, w, h, 8, alpha(g.theme.surface, 0.65f));
    g.outline(x, y, w, h, 8, 1, g.theme.border);
}

void paint_remove(Painter& g, float x, float y, float w, float h, const Strip::Ease& s) {
    if (s.hover > 0.02f) g.round(x, y, w, h, 6, alpha(g.theme.danger, 0.30f * s.hover));
    g.text("×", x + w / 2, y + h / 2, Align::center, Weight::medium, 13, mix(g.theme.dim, g.theme.error, s.hover));
}

void paint_title(Painter& g, float x, float y, float w, float h, float badge_width, const std::string& title, const std::string& detail) {
    const float middle = y + h / 2, end = x + w;
    x += badge_width + 8;
    const std::string shown = title.empty() ? "(unnamed)" : title;
    g.text(shown, x, middle, Align::left, Weight::medium, kControl, title.empty() ? g.theme.faint : g.theme.text);
    x += g.measure(shown, Weight::medium, kControl) + 10;
    if (!detail.empty() && end - x > 30) g.fit(detail, x, middle, end - x, Weight::regular, kCaption, g.theme.faint);
}

std::string head_id(std::size_t row) { return "##head" + std::to_string(row); }

Strip::Use draw_head(std::size_t row, const RowHead& head) {
    const float width = std::max(1.f, Strip::available()), top = (kHeadHeight - kPillHeight) / 2;
    constexpr float kBetween = 8;
    Strip strip;
    strip.add("bg", 0, 0, width, kHeadHeight, paint_card);
    float x = width - kRemoveWidth - 4;  // from the right edge inwards
    strip.add("remove", x, top, kRemoveWidth, kPillHeight, paint_remove);
    for (auto a = head.actions.rbegin(); a != head.actions.rend(); ++a) {
        const Pill pill{a->text, a->enabled, false, kPillHeight / 2, kLabel};
        const float w = static_cast<float>(pill.text.size()) * kLetter + 22;
        x -= kBetween + w;
        strip.add(a->id, x, top, w, kPillHeight, [pill](Painter& g, float px, float py, float pw, float h, const Strip::Ease& s) { paint_pill(g, px, py, pw, h, s, pill); });
    }
    strip.add("deco.title", 10, 0, std::max(20.f, x - kBetween - 10), kHeadHeight, [&head](Painter& g, float px, float py, float w, float h, const Strip::Ease&) {
        const float middle = py + h / 2;
        float badge = 0;
        if (head.special) {
            badge = g.measure(head.badge, Weight::medium, kCaption) + 16;
            g.round(px, middle - 9, badge, 18, 9, alpha(g.theme.accent, 0.90f));
            g.text(head.badge, px + 8, middle, Align::left, Weight::medium, kCaption, g.theme.on_accent);
        } else {
            badge = g.badge(px, middle, head.badge);
        }
        paint_title(g, px, py, w, h, badge, head.title, head.detail);
    });
    return strip.draw(head_id(row).c_str(), width, kHeadHeight);
}

}  // namespace mason::editor::assetui
