// Every UI screen a game ships (test-fixtures/stonebreak), opened by the editor and run for a second on the game's fixture, against what the Java host
// made of them: fixtures/editor/uidoc/game_screens.txt, recorded from Java (GameScreensGen.java, in git before #10 ended). The same pixels, elements in the same
// places, the same calls and findings.
//
//   editor_uidoc_game [folder]   puts all of it there, as the generator does, to be compared with diff

#ifndef MASON_EDITOR_PAINT
int main() { return 0; }  // nothing can be painted here
#else

#include "mason/paint.h"
#include "sbui.hpp"
#include "uidoc/picture.hpp"

#include <algorithm>
#include <cstdio>
#include <sstream>

using namespace mason::editor;
using namespace mason::editor::uidoc;

namespace {

// Glyphs and curves are the same only where the recording was made: FreeType, and Skia's x86 rasterizer.
#if defined(__linux__) && defined(__x86_64__)
constexpr bool kCompare = true;
#else
constexpr bool kCompare = false;
#endif

const fs::path kGame = fs::path(MASON_GAME_FIXTURES) / "ui";
constexpr ui::Metrics kFrame{1280, 720, 1.25f, 1};

// --- What the game has of its own: plain boxes in place of its looks ----------------------------------------------

constexpr std::string_view kSurfaces[] = {"container", "hud", "folder-tab", "folder-tab-active", "input-well", "search-field", "search-field-active", "hotbar", "panel-deep", "tab", "tab-hover",
                                          "tab-active", "tab-dim", "tab-disabled", "mini-button", "mini-button-hover", "mini-button-disabled", "dirt", "tip-strip", "filter-bar", "slot"};
constexpr std::string_view kSymbols[] = {"crafting-arrow", "smiley", "heart", "nav-left", "nav-right"};

void box(mp_surface& s, const ui::Rect& r, std::uint32_t color) {
    mp_paint paint{};
    paint.argb = color;
    paint.alpha = static_cast<float>(color >> 24) / 255.f;
    paint.flags = MP_PAINT_AA;
    mp_draw_rect(&s, r.x, r.y, r.right(), r.bottom(), &paint);
}

bool draw(const HostDrawing& d) {
    using Kind = HostDrawing::Kind;
    std::string_view name = d.name;
    if (name.starts_with("stonebreak:")) name.remove_prefix(11);
    if (d.kind == Kind::surface) {
        const auto at = std::ranges::find(kSurfaces, name);
        if (at == std::end(kSurfaces)) return false;
        box(d.surface, d.rect, 0xC0203040U + 0x050907U * static_cast<std::uint32_t>(at - std::begin(kSurfaces)));
    } else if (d.kind == Kind::symbol) {
        if (std::ranges::find(kSymbols, name) == std::end(kSymbols)) return false;
        const ui::Rect half{d.rect.x, d.rect.y, d.rect.width, d.rect.height / 2};
        if (d.shadow != 0) box(d.surface, {half.x + 1, half.y + 1, half.width, half.height}, d.shadow);
        box(d.surface, half, d.color);
    } else if (d.kind == Kind::widget && name == "ItemSlot") {
        box(d.surface, d.rect, 0xFF305070);
        d.draw_provider();
    } else {
        return false;
    }
    return true;
}

void add_widget() {
    Widget slot;
    slot.type = "stonebreak:ItemSlot";
    slot.role = "cell";
    using enum ui::ValueType;
    const std::pair<const char*, ui::ValueType> properties[] = {{"provider", kString}, {"slot", kInt}, {"item", kString}, {"count", kInt}, {"state", kString}, {"durability", kNumber}, {"stack", kObject}, {"params", kObject}};
    for (const auto& [name, type] : properties) {
        WidgetProperty p;
        p.name = name;
        p.type = type;
        slot.properties.push_back(std::move(p));
    }
    set_game_widgets({slot}, {{"ItemSlot", slot.type}});
}

// --- One screen ----------------------------------------------------------------------------------------------------------

struct Seen {
    std::string pixels, text;
};

Seen see(const fs::path& file, bool runs, const ScreenOptions& from) {
    author::SbuiOptions reading;
    reading.reject_stale = false;
    const auto exported = std::make_shared<const author::SbuiArchive>(author::read_sbui(read_file(file).value(), reading).archive);
    ScreenOptions o = from;
    if (runs) {
        o.fixtures = Fixtures::parse(read_file(kGame / "fixtures/game-host.fixture.json").value(), "game", exported->source.manifest);
        o.script_limits = script_limits(exported->source);
        o.script_limits->deadline_ms = 5000;  // on a busy machine, too
        o.script_limits->random_hash_seed = false;
    }
    Screen s(exported, std::move(o));
    std::ostringstream text;
    if (runs) {
        for (const ui::Finding& f : s.fixtures()->activation(*s.document(), s.assets())) text << "activation " << f.code << ' ' << f.entry << ' ' << f.pointer << ' ' << f.message << '\n';
        for (int i = 0; i < 20; ++i) {
            s.fixtures()->drain();
            s.tick(0.05);
            s.frame(0.05);
            s.layout(kFrame);
        }
        for (const ScriptDiagnostic& d : s.script_diagnostics()) text << "script " << d.text() << '\n';
        for (const ui::ConsoleEntry& e : s.console()) text << "console " << e.source << ' ' << e.message << '\n';
        for (const Fixtures::Call& c : s.fixtures()->calls()) text << "call " << c.action << ' ' << c.site.element << '\n';
    }

    const RasterSurface surface(1280, 720);
    clear(surface.get(), kBackdrop);
    s.layout(kFrame);
    s.paint(surface.get());
    Seen out;
    for (int y = 0; y < surface.height(); ++y) {
        for (int x = 0; x < surface.width(); ++x) {
            const std::uint32_t c = surface.color(x, y);
            for (const int shift : {0, 8, 16, 24}) out.pixels.push_back(static_cast<char>(c >> shift));
        }
    }
    for (const Element& e : s.elements()) {
        const ui::Rect r = e.rect();
        text << e.key() << ' ' << e.type();
        for (const float v : {r.x, r.y, r.width, r.height}) text << ' ' << static_cast<int>(v * 100);
        text << '\n';
    }
    constexpr const char* kSeverities[] = {"ERROR", "WARNING", "INFO"};
    for (const ui::Diagnostic& d : s.diagnostics()) text << "diagnostic " << kSeverities[static_cast<int>(d.severity)] << ' ' << d.code << ' ' << d.element << ' ' << d.message << '\n';
    for (const ui::Finding& f : s.assets().findings()) text << "asset " << f.code << ' ' << f.message << '\n';
    out.text = text.str();
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    if (!paint_problem().empty()) {
        std::printf("skipped: %s\n", paint_problem().c_str());
        return 0;
    }
    int failures = 0, screens = 0;
    try {
        add_widget();
        TextureContainer sbt;
        sbt.extension = ".sbt";
        ScreenOptions o;
        o.textures = {sbt};
        o.sources = {author::mounted_source(std::nullopt, "", {{".sbt"}}, [](const std::string& path) -> std::optional<author::Bytes> {
            std::error_code ec;
            if (!fs::is_regular_file(kGame / "shared" / path, ec)) return std::nullopt;
            return author::Bytes(read_file(kGame / "shared" / path).value());
        })};
        o.look = {typeface_from(read_file(kGame.parent_path() / "fonts/Minecraft.ttf").value()), {"stonebreak:ItemSlot"}, draw};

        std::istringstream recorded(read_file(fs::path(MASON_EDITOR_FIXTURES) / "uidoc/game_screens.txt").value());
        for (std::string name, pixels, text; recorded >> name >> pixels >> text; ++screens) {
            const bool runs = name.ends_with(".run");
            const std::string file = (runs ? name.substr(0, name.size() - 4) : name) + ".sbui";
            const Seen now = see(kGame / "documents" / file, runs, o);
            const bool same_pixels = author::Bytes(now.pixels).sha256() == pixels, same_text = author::Bytes(now.text).sha256() == text;
            if (kCompare && !(same_pixels && same_text)) {
                std::fprintf(stderr, "%s:%s%s\n", name.c_str(), same_pixels ? "" : " other pixels", same_text ? "" : " says something else");
                ++failures;
            }
            if (argc > 1) {
                write_file(fs::path(argv[1]) / (name + ".argb"), now.pixels);
                write_file(fs::path(argv[1]) / (name + ".txt"), now.text);
            }
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
    std::printf("%d screens, %d differ\n", screens, failures);
    return screens == 54 && failures == 0 ? 0 : 1;
}

#endif
