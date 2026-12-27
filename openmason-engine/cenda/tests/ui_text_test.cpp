// Localization and accessibility against traces of the Java runtime (fixtures/ui/text): what the last Java version
// answered for every number locale, every plural language, generated patterns, fallback chains and semantic trees.
#include "access.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

using namespace mason::ui;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

void same(const std::string& what, const std::string& expected, const std::string& actual) {
    if (expected == actual) return;
    if (++failures <= 20) std::fprintf(stderr, "FAIL %s\n  java   %s\n  native %s\n", what.c_str(), expected.c_str(), actual.c_str());
}

struct Hash {  // FNV-1a, a zero byte after every text
    uint32_t h = 0x811c9dc5u;
    void add(const std::string& s) {
        for (const char c : s) step(static_cast<unsigned char>(c));
        step(0);
    }
    void step(uint32_t b) { h = (h ^ b) * 0x01000193u; }
    std::string text() const { return std::to_string(h); }
};

Value load(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    const std::vector<char> bytes{std::istreambuf_iterator<char>(in), {}};
    if (bytes.empty()) throw std::runtime_error("cannot read " + file.string());
    std::size_t at = 0;
    return decode({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()}, at, kDocumentDepth);
}

const Value& at(const Value& v, std::size_t i) { return v.array()->at(i); }
const std::string& str(const Value& v) { return *v.string(); }
std::string count(const Value& v) { return std::to_string(static_cast<int64_t>(*v.number())); }
// An empty array and an empty object encode alike.
const Array& items(const Value& v) {
    static const Array kEmpty;
    return v.array() == nullptr ? kEmpty : *v.array();
}

std::map<std::string, std::string> strings(const Value& v) {
    std::map<std::string, std::string> out;
    if (v.object() != nullptr) for (const auto& [k, text] : *v.object()) out[k] = str(text);
    return out;
}

// One pattern as the only message of its locale; "! <why>" when it does not parse.
std::string render(const std::string& locale, const std::string& pattern, const Value& args) {
    Localizer l(locale);
    try {
        l.set_catalog(locale, {{"m", pattern}});
    } catch (const std::invalid_argument& e) {
        return std::string("! ") + e.what();
    }
    return l.text("m", args);
}

void numbers(const Value& trace) {
    for (const Value& row : items(at(trace, 2))) {
        Hash h;
        h.add(render(str(at(row, 0)), str(at(trace, 0)), at(trace, 1)));
        same("numbers in " + str(at(row, 0)), count(at(row, 1)), h.text());
    }
}

void plurals(const Value& trace) {
    for (const Value& row : items(at(trace, 1))) {
        const std::string& locale = str(at(row, 0));
        Localizer l(locale);
        l.set_catalog(locale, {{"m", str(at(trace, 0))}});
        const auto category = [&](const Value& n) { return l.text("m", Object{{"n", n}}); };
        const auto digit = [](int i) { return std::to_string(i % 10); };
        std::string first;
        for (int i = 0; i <= 120; i++) first += category(i);
        same("plurals of " + locale, str(at(row, 1)), first);
        Hash h;
        for (int i = 0; i <= 1000; i++) h.add(category(i));
        for (int i = 0; i <= 1000; i++) h.add(category(i * 100003.0));
        for (int i = 0; i <= 3300; i++) h.add(category(std::to_string(i / 10) + "." + digit(i)));
        for (int i = 0; i <= 3300; i++) h.add(category(std::to_string(i / 100) + "." + digit(i / 10) + digit(i)));
        for (int i = 0; i <= 3300; i++) h.add(category("-" + std::to_string(i / 100) + "." + digit(i / 10) + digit(i) + "0"));
        for (const char* s : {"4611686018427387903", "4611686018427387904", "4611686018427387912", "46116860184273879021", "1.4611686018427387904",
                 "1.4611686018427387911", "100000000000000000000", "1e3", "1e-2", "0e5", "2E20", "12e1"}) h.add(category(s));
        same("all plurals of " + locale, count(at(row, 2)), h.text());
    }
}

// Every character of the basic plane after an argument's name, and the digits as a selector.
void characters(const Value& trace) {
    const std::string& digits = str(at(trace, 0));
    Hash h;
    for (unsigned c = 1; c < 0xFFFF; c++) {
        if ((c >= 0xD800 && c < 0xE000) || c == '{' || c == '}') continue;
        std::string s;
        if (c < 0x80) s = {static_cast<char>(c)};
        else if (c < 0x800) s = {static_cast<char>(0xC0 | c >> 6), static_cast<char>(0x80 | (c & 0x3F))};
        else s = {static_cast<char>(0xE0 | c >> 12), static_cast<char>(0x80 | (c >> 6 & 0x3F)), static_cast<char>(0x80 | (c & 0x3F))};
        h.add(render("en", "{n" + s + "}", {}));
        if (digits.find(s) != std::string::npos || c % 97 == 0) h.add(render("en", "{n, plural, =" + s + " {x} =7 {y} other {z}}", Object{{"n", 7}}));
    }
    same("characters", count(at(trace, 1)), h.text());
}

void messages(const Value& trace) {
    const Array &locales = items(at(trace, 0)), &args = items(at(trace, 1));
    for (const Value& m : items(at(trace, 2))) {
        const std::string& pattern = str(at(m, 0));
        const auto set = static_cast<std::size_t>(*at(m, 1).number()), shown = static_cast<std::size_t>(*at(m, 2).number());
        same(pattern, str(at(m, 3)), render(str(locales[shown]), pattern, args[set]));
        Hash h;
        for (std::size_t k = 0; k < locales.size(); k++) h.add(render(str(locales[k]), pattern, args[(set + k) % args.size()]));
        same("every locale: " + pattern, count(at(m, 4)), h.text());
    }
}

void scenarios(const Value& trace, const Array& args) {
    for (const Value& run : items(trace)) {
        Localizer l(str(at(run, 0)));
        for (const Value& op : items(at(run, 1))) {
            const std::string& kind = str(at(op, 0));
            const Value& what = at(op, 1);
            if (kind == "catalog") {
                std::string error;
                try { l.set_catalog(str(what), strings(at(op, 2))); } catch (const std::invalid_argument& e) { error = e.what(); }
                same("catalog", str(at(op, 3)), error);
                same("revision", count(at(op, 4)), std::to_string(l.revision()));
            } else if (kind == "locale") {
                l.set_locale(str(what));
                same("locale", str(at(op, 2)), l.locale());
                same("revision", count(at(op, 3)), std::to_string(l.revision()));
            } else if (kind == "pseudo") {
                l.set_pseudo(what.is_true());
                same("revision", count(at(op, 2)), std::to_string(l.revision()));
            } else {
                same("text " + str(what), str(at(op, 4)), l.text(str(what), args[static_cast<std::size_t>(*at(op, 2).number())], str(at(op, 3))));
                CHECK(l.has(str(what)) == at(op, 5).is_true());
            }
        }
    }
}

void lines(const AccessibleNode& n, int depth, std::string& out) {
    const auto joined = [](const std::vector<std::string>& list) {
        std::string s;
        for (const std::string& item : list) s += (s.empty() ? "" : ",") + item;
        return s;
    };
    out += std::to_string(depth) + "|" + n.key + "|" + n.role + "|" + n.name + "|" + n.description + "|" + n.value + "|" + joined(n.states) + "|" + joined(n.hints)
        + "|" + java_text(n.bounds.x) + "," + java_text(n.bounds.y) + "," + java_text(n.bounds.width) + "," + java_text(n.bounds.height) + "\n";
    for (const AccessibleNode& c : n.children) lines(c, depth + 1, out);
}

void trees(const Value& trace) {
    Context context;
    context.widgets = WidgetTable::read(*trace.field("widgets"));
    const auto component = read_document(*trace.field("component"));
    context.component = [&](const std::string& id) { return id == component->id ? component : nullptr; };
    context.sheet = [](const std::string&) { return nullptr; };
    context.sprite_pivot = [](const std::string&) { return std::nullopt; };
    context.measure = [](const Element&, float, MeasureMode, float, MeasureMode, float scale) { return Size{40 * scale, 16 * scale}; };
    for (const Value& c : items(*trace.field("cases"))) {
        Localizer l10n;
        for (const auto& [locale, catalog] : *trace.field("catalogs")->object()) l10n.set_catalog(locale, strings(catalog));
        Instance ui(read_document(at(c, 1)), context);
        int step = 0;
        for (const Value& s : items(at(c, 2))) {
            for (const Value& change : items(at(s, 0))) ui.find(str(at(change, 0)))->set_state(str(at(change, 1)), at(change, 2).is_true());
            l10n.set_locale(str(at(s, 2)));
            l10n.set_pseudo(at(s, 3).is_true());
            ui.set_metrics({400, 300, 1, 1});
            ui.update();
            const std::size_t device = at(s, 4).is_true() ? 1 : 0;
            const auto glyph = [&](std::string_view action) -> std::optional<std::string> {
                const Value* keys = trace.field("glyphs")->field(action);
                return keys == nullptr ? std::nullopt : std::optional(str(at(*keys, device)));
            };
            std::string tree, missing, expected;
            lines(accessibility_tree(ui, l10n, ui.find(str(at(s, 1))), glyph), 0, tree);
            const std::string name = str(at(c, 0)) + " step " + std::to_string(step++);
            same(name, str(at(s, 5)), tree);
            for (const Diagnostic& d : ui.diagnostics()) if (d.code == "MISSING_TEXT_KEY") missing += "WARNING|" + d.element + "|" + d.message + "\n";
            for (const Value& m : items(at(s, 6))) expected += str(m) + "\n";
            same(name + " findings", expected, missing);
        }
    }
}
}  // namespace

int main(int argc, char** argv) try {
    const std::filesystem::path folder = argc > 1 ? argv[1] : std::filesystem::path(__FILE__).parent_path() / "fixtures" / "ui" / "text";
    const Value l10n = load(folder / "l10n.bin");
    numbers(*l10n.field("numbers"));
    plurals(*l10n.field("plurals"));
    characters(*l10n.field("characters"));
    messages(*l10n.field("messages"));
    scenarios(*l10n.field("scenarios"), items(at(*l10n.field("messages"), 1)));
    trees(load(folder / "access.bin"));

    // Where native differs from Java on purpose: input that would exhaust Java's stack or memory.
    std::string deep;
    for (int i = 0; i < 100000; i++) deep += "{n, select, other {";
    CHECK(render("en", deep, {}).find("nested too deep") != std::string::npos);
    CHECK(render("en", "{n, number}", Object{{"n", "1e999999999"}}) == "1e999999999");

    // A broken catalog changes nothing.
    Localizer l;
    l.set_catalog("en", {{"a", "A"}});
    try { l.set_catalog("en", {{"a", "B"}, {"b", "{"}}); } catch (const std::invalid_argument&) {}
    CHECK(l.text("a") == "A" && l.text("b") == "b" && l.revision() == 1);

    if (failures == 0) std::puts("ui_text: ok");
    return failures == 0 ? 0 : 1;
} catch (const std::exception& e) {
    std::fprintf(stderr, "FAIL %s\n", e.what());
    return 1;
}
