// .omfx files and the JSON in them (omformat/omfx.hpp): what is read, what is refused and why, and that what is not known stays.
// First written for the Java that bound it (OpenMason #97, #101). fixtures/particles/kitchen.omfx, which uses all of the format, was
// written by that Java.

#include "particle_stage.hpp"

#include "omformat/omfx_wire.hpp"
#include "omformat/zip_archive.hpp"

#include <cstring>
#include <fstream>

using namespace stage;
using cenda::omformat::ZipEntry;

namespace {

std::span<const std::byte> view(const std::string& s) { return std::as_bytes(std::span(s)); }
omfx::Bytes bytes_of(const std::string& s) { return {view(s).begin(), view(s).end()}; }
std::string text_of(const omfx::Bytes& b) { return {reinterpret_cast<const char*>(b.data()), b.size()}; }

const std::string& kitchen() {
    static const std::string file = [] {
        std::ifstream in(MASON_PARTICLE_FIXTURES "/kitchen.omfx", std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    }();
    return file;
}

// The kitchen file with one entry changed.
template <class F>
omfx::Bytes changed(const std::string& entry, const F& change) {
    std::vector<ZipEntry> files = cenda::omformat::read_zip(view(kitchen()));
    bool found = false;
    for (ZipEntry& f : files) {
        if (f.name != entry) continue;
        std::string text = text_of(f.data);
        change(text);
        f.data = bytes_of(text);
        found = true;
    }
    CHECK(found);
    return cenda::omformat::write_zip(files);
}
omfx::Bytes replaced(const std::string& entry, const std::string& from, const std::string& to) {
    return changed(entry, [&](std::string& text) {
        const size_t at = text.find(from);
        CHECK(at != std::string::npos);
        if (at != std::string::npos) text.replace(at, from.size(), to);
    });
}
omfx::Bytes without(const std::string& entry) {
    std::vector<ZipEntry> files = cenda::omformat::read_zip(view(kitchen()));
    CHECK(std::erase_if(files, [&](const ZipEntry& f) { return f.name == entry; }) == 1);
    return cenda::omformat::write_zip(files);
}
omfx::Bytes and_also(const std::string& entry, const std::string& content) {
    std::vector<ZipEntry> files = cenda::omformat::read_zip(view(kitchen()));
    files.push_back({entry, bytes_of(content), false});
    return cenda::omformat::write_zip(files);
}
// An entry whose name no writer of ours would give it.
omfx::Bytes and_also_called(const std::string& name) {
    std::string harmless(name.size(), 'q'), file = text_of(and_also(harmless, "x"));
    for (size_t at = file.find(harmless); at != std::string::npos; at = file.find(harmless, at)) file.replace(at, name.size(), name);
    return bytes_of(file);
}
bool says(const std::string& why, const char* part) {
    if (why.find(part) != std::string::npos) return true;
    std::fprintf(stderr, "expected \"%s\" in \"%s\"\n", part, why.c_str());
    return false;
}

// ---- archives ------------------------------------------------------------------------------------

void a_file_that_uses_everything() {
    const omfx::Document d = omfx::read(view(kitchen()));
    CHECK(d.author == "Sonar Arts" && d.system.name == "kitchen" && d.system.emitters.size() == 4 && d.system.bindings.size() == 6);
    CHECK(d.effects.size() == 4 && d.effects[0].name == "swirl" && d.effects[0].graph && d.effects[1].name == "dust" && d.effects[2].name == "omt");
    const omfx::Emitter& aimed = d.system.emitters[1];
    CHECK((aimed.offset == std::array{1.F, 2.F, 3.F}) && aimed.loops == 3 && aimed.tint == 0x80FF40C0U && aimed.direction && (*aimed.direction)[2] == 1.F);
    CHECK(d.system.emitters[0].duration == omfx::kForever && !d.system.emitters[0].direction && d.system.light && d.system.light->keys.size() == 3);
    CHECK(d.system.sounds.size() == 2 && d.system.cues.size() == 3 && d.system.handlers.size() == 3 && text_of(d.sounds.at("sounds/whoosh.wav")) == "WAVE");
    CHECK(text_of(d.extra.at("stonebreak/notes.txt")) == "hello" && d.extensions.size() == 1);
    // Written again it has the very bytes the Java writer gave each file.
    const auto theirs = cenda::omformat::read_zip(view(kitchen())), ours = cenda::omformat::read_zip(omfx::write(d));
    CHECK(theirs.size() == 7 && ours.size() == theirs.size());
    for (size_t i = 0; i < std::min(ours.size(), theirs.size()); i++) CHECK(ours[i].name == theirs[i].name && ours[i].data == theirs[i].data);
    CHECK(omfx::write(omfx::read(omfx::write(d))) == omfx::write(d));

    const auto red = omfx::decode_sprite(d.sprites.at(0)), layered = omfx::decode_sprite(d.sprites.at(1));
    const unsigned char first[4] = {255, 0, 0, 255}, last[4] = {0, 255, 0, 128}, two[8] = {0, 255, 0, 255, 0, 0, 255, 255};
    CHECK(red.width == 2 && red.height == 2 && std::memcmp(red.pixels.data(), first, 4) == 0 && std::memcmp(&red.pixels[12], last, 4) == 0);
    CHECK(layered.width == 2 && layered.height == 1 && std::memcmp(layered.pixels.data(), two, 8) == 0);  // the upper layer where it covers
}

void what_is_not_known_stays_and_what_nobody_needs_goes() {
    const std::string quirky = "{\"tier\":  3, \"tags\" : [ \"a\",\"b\" ] }";
    const omfx::Document d = omfx::read(changed("manifest.json", [&](std::string& text) {
        text = R"({ "format": "openmason.fx", "version": 2, "id": "kitchen", "legacyThing":   [1,2 ,3], "extensions": { "game:rules": )" + quirky + " } }";
    }));
    const std::string manifest = text_of(cenda::omformat::read_zip(omfx::write(d))[0].data);
    CHECK(says(manifest, quirky.c_str()) && says(manifest, "[1,2 ,3]") && omfx::read(omfx::write(d)) == d);
    const omfx::Document orphans = omfx::read(and_also("textures/orphan.png", "x")), more = omfx::read(and_also("mygame/data.bin", "987"));
    CHECK(orphans.extra.size() == 1 && more.extra.size() == 2 && text_of(omfx::read(omfx::write(more)).extra.at("mygame/data.bin")) == "987");
}

void names_become_files_nobody_else_has() {
    const omfx::EmbeddedSprite picture = omfx::read(view(kitchen())).sprites.at(0);
    omfx::Effect weird;
    weird.name = "a/b c";
    weird.sprite = omfx::Sprite::texture;
    weird.textures = {"x/y", "x_y", "X_Y"};
    weird.graph = omfx::Graph{omfx::kGraphVersion, {}, {stack_with(omfx::Stage::particle_update, attractor(0.F, 1.F, 0.F, 2.F), "move")}};
    omfx::Document d = omfx::playing(weird, 1, {});
    for (const std::string& t : weird.textures) d.sprites.push_back({t, picture.bytes});
    std::vector<std::string> names;
    for (const ZipEntry& e : cenda::omformat::read_zip(omfx::write(d))) names.push_back(e.name);
    CHECK((names == std::vector<std::string>{"manifest.json", "system.json", "graphs/a_b_c.json", "textures/x_y.png", "textures/x_y-2.png", "textures/X_Y-3.png"}));
    CHECK(omfx::read(omfx::write(d)) == d);
}

void damaged_files_say_what_is_wrong() {
    const auto refusal = [](const omfx::Bytes& file) { return refused([&] { omfx::read(file); }); };
    CHECK(says(refusal(bytes_of("{ \"effects\": [] }")), "not an .omfx v2 archive"));
    CHECK(says(refusal(without("manifest.json")), "manifest.json is missing") && says(refusal(without("system.json")), "system.json is missing"));
    CHECK(says(refusal(replaced("manifest.json", "openmason.fx", "openmason.particles")), "format must be 'openmason.fx'"));
    CHECK(says(refusal(replaced("manifest.json", "\"version\" : 2", "\"version\" : 3")), "newer than supported 2"));
    CHECK(says(refusal(replaced("manifest.json", "\"version\" : 2", "\"version\" : \"2\"")), "'version' must be an integer"));
    CHECK(says(refusal(replaced("manifest.json", "\"kitchen\"", "\" \"")), "'id' must be a non-blank string"));
    CHECK(says(refusal(replaced("manifest.json", "{", "{ nope")), "manifest.json: not valid JSON") && says(refusal(replaced("system.json", "{", "[1, 2")), "system.json: not valid JSON"));
    CHECK(says(refusal(replaced("system.json", "\"effect\" : \"swirl\"", "\"effect\" : \"ghost\"")), "plays effect 'ghost', which is not in 'effects'"));
    CHECK(says(refusal(replaced("system.json", "\"target\" : \"rate\"", "\"target\" : \"warp\"")), "unknown Target 'warp'"));
    CHECK(says(refusal(replaced("system.json", "\"duration\" : \"forever\"", "\"duration\" : \"always\"")), "'duration' must be a number or \"forever\""));
    CHECK(says(refusal(replaced("system.json", "\"parameter\" : \"intensity\"", "\"parameter\" : \"nope\"")), "binding names unknown parameter 'nope'"));
    CHECK(says(refusal(without("graphs/swirl.json")), "graph 'graphs/swirl.json' is missing"));
    CHECK(says(refusal(replaced("graphs/swirl.json", "\"particle_update\"", "\"warp\"")), "invalid FX graph"));
    CHECK(says(refusal(without("textures/puff.png")), "file 'textures/puff.png' is missing"));
    CHECK(says(refusal(changed("textures/omt-smoke.omt", [](std::string& t) { t = "junk"; })), "sprite 'omt-smoke' is neither a PNG nor an OMT"));
    CHECK(says(refusal(replaced("sounds/whoosh.wav", "WAVE", "WAVX")), "does not match its checksum") && says(refusal(without("sounds/whoosh.wav")), "file 'sounds/whoosh.wav' is missing"));
    CHECK(says(refusal(replaced("system.json", "\"effect\" : \"dust\"", "\"effect\" : \"omt\"")), "sub-emitter cycle"));
    CHECK(says(refusal(and_also_called("/etc/passwd")), "is not a relative '/'-separated path") && says(refusal(and_also_called("textures/../../evil.png")), "has an empty, '.' or '..' segment"));
    const omfx::Bytes cut(view(kitchen()).begin(), view(kitchen()).begin() + static_cast<std::ptrdiff_t>(kitchen().size() / 2));
    CHECK(!refusal(cut).empty());
}

// ---- the text of a system ------------------------------------------------------------------------

void a_system_is_edited_as_text() {
    const omfx::Document d = omfx::read(view(kitchen()));
    std::string json = omfx::system_json(d);
    CHECK(omfx::with_system_json(d, json) == d && json.find("\"sprites\"") == std::string::npos);
    const auto edited = [&](const std::string& from, const std::string& to) {
        std::string text = json;
        const size_t at = text.find(from);
        CHECK(at != std::string::npos);
        return text.replace(at, from.size(), to);
    };
    const omfx::Document e = omfx::with_system_json(d, edited("\"delay\" : 0.5", "\"delay\" : 2.5"));
    CHECK(e.system.emitters[1].delay == 2.5F && e.sprites == d.sprites && e.extensions == d.extensions && e.extra == d.extra && e.system.handlers == d.system.handlers);
    CHECK(says(refused([&] { omfx::with_system_json(d, edited("\"effect\" : \"swirl\"", "\"effect\" : \"ghost\"")); }), "plays effect 'ghost'"));
    CHECK(says(refused([&] { omfx::with_system_json(d, edited("sounds/whoosh.wav", "sounds/new.wav")); }), "'sounds/new.wav' is missing"));

    const omfx::Document tiny = omfx::read_text(R"({"format": "openmason.fx", "version": 2, "id": "tiny", "system": {
        "effects": [{"name": "puff", "rate": 4}], "emitters": [{"name": "main", "effect": "puff"}],
        "parameters": [{"name": "k", "type": "float"}, {"name": "c", "type": "color"}]}})");
    CHECK(tiny.author.empty() && tiny.effects[0].rate == 4.F && tiny.system.emitters[0] == plays("main", tiny.effects[0]) && !tiny.system.light);
    CHECK((tiny.system.parameters[0].value == std::array<float, 4>{}) && (tiny.system.parameters[1].value == std::array{1.F, 1.F, 1.F, 1.F}));
}

void systems_are_checked() {
    const omfx::Effect e = still("e");
    omfx::System good;
    good.name = "x";
    good.emitters = {plays("a", e)};
    const auto bad = [&](const auto& change) {
        omfx::System s = good;
        change(s);
        return !refused([&] { omfx::validate(s); }).empty();
    };
    using omfx::Target;
    const omfx::Parameter color{"c", omfx::ParameterType::color, {}}, scalar{"f", omfx::ParameterType::scalar, {}};
    CHECK(!bad([](auto&) {}) && bad([](auto& s) { s.emitters.clear(); }) && bad([](auto& s) { s.emitters.push_back(s.emitters[0]); }));
    CHECK(bad([](auto& s) { s.bindings = {{"missing", Target::rate, {}, 1.F, 0.F}}; }));
    CHECK(bad([&](auto& s) { s.parameters = {color}, s.bindings = {{"c", Target::rate, {}, 1.F, 0.F}}; }));
    CHECK(bad([&](auto& s) { s.parameters = {scalar}, s.bindings = {{"f", Target::light_intensity, {}, 1.F, 0.F}}; }));
    CHECK(bad([&](auto& s) { s.parameters = {scalar}, s.bindings = {{"f", Target::volume, "a", 1.F, 0.F}}; }));
    CHECK(bad([](auto& s) { s.handlers = {{omfx::EventTrigger::death, "a", "ghost", 1, 0.F, 1.F, {}, {}}}; }));
    CHECK(bad([](auto& s) { s.handlers = {{omfx::EventTrigger::collision, "ghost", {}, 0, 0.F, 1.F, "e", {}}}; }));
    CHECK(bad([](auto& s) { s.handlers = {{omfx::EventTrigger::death, "a", {}, 1, 0.F, 1.F, {}, {}}}; }));
    CHECK(bad([](auto& s) { s.cues = {{omfx::CueTrigger::emitter_start, "ghost", "s", 1.F}}; }));
    CHECK(bad([](auto& s) { s.sounds = {{"known", {}, {}, "/s.wav", 1.F, 1.F, 1.F, false}}, s.cues = {{omfx::CueTrigger::play, {}, "typo", 1.F}}; }));
    CHECK(bad([](auto& s) { s.emitters[0].duration = 0.F, s.emitters[0].loops = 0; }));
}

// ---- libraries of version 1 ----------------------------------------------------------------------

std::vector<omfx::Effect> library(const std::string& effects) { return omfx::read_effects("{ \"effects\": [ " + effects + " ] }"); }

void libraries_are_read_with_their_defaults() {
    const omfx::Effect puff = library(R"({"name": "puff", "lifetime": 2, "colorStart": "#FF8000", "shape": {"type": "sphere", "radius": 0.5}})").at(0), plain;
    CHECK((puff.lifetime == omfx::Range{2.F, 2.F}) && puff.color_start == 0xFF8000FFU && puff.color_end == 0xFF8000FFU && puff.shape == omfx::Shape::sphere && puff.radius == 0.5F);
    CHECK(puff.sprite == omfx::Sprite::soft_disc && puff.textures.empty() && puff.rate == plain.rate && puff.speed == plain.speed && !puff.collides);
    const omfx::Effect smoke = library(R"({"name": "smoke", "sprite": "texture", "textures": ["s0", "s1"], "animate": true})").at(0);
    CHECK(smoke.sprite == omfx::Sprite::texture && smoke.textures.size() == 2 && smoke.animate);
    CHECK(library(R"({"name": "old", "sprite": "square", "frames": {"start": 0, "count": 1, "animate": true}})").at(0).animate);
    const omfx::Effect rock = library(R"({"name": "rock", "collision": {"bounce": 0.5}})").at(0);
    CHECK(rock.collides && rock.bounce == 0.5F);
    CHECK(says(omfx::write_effect(with(plain, [](auto& x) { x.name = "g", x.simulation = omfx::Simulation::gpu; })), "\"simulation\" : \"gpu\""));
    CHECK(omfx::write_effect(with(plain, [](auto& x) { x.name = "c"; })).find("simulation") == std::string::npos);

    const auto two = omfx::read_effects(R"({ "effects": [ { "name": "rocket", "subEmitters": [ { "effect": "pop", "trigger": "death", "count": 40, "inherit": 0.25 }, { "effect": "smoke", "trigger": "trail", "rate": 12 } ] },
        { "name": "pop", "orientation": "velocity", "stretch": 0.05, "priority": "critical", "maxLive": 300, "colorKeys": [[0, "#FFFFFF"], [0.3, "#FF8000FF"], [1, "#FF000000"]], "sizeKeys": [[0, 1], [1, 0]] } ] })",
                                        [](const std::string& name) { return name == "smoke"; });
    CHECK(two.size() == 2 && two[0].sub_emitters[1].trigger == omfx::Trigger::trail && two[0].sub_emitters[1].rate == 12.F && two[0].sub_emitters[0].inherit == 0.25F);
    CHECK(two[1].priority == omfx::Priority::critical && two[1].max_live == 300 && two[1].color_keys.size() == 3 && two[1].color_keys[0].rgba == kWhite && two[1].size_keys.size() == 2);
    CHECK(omfx::parse_color("#11223344") == 0x11223344U && omfx::parse_color("aabbcc") == 0xAABBCCFFU && omfx::format_color(0xDEADBEEFU) == "#DEADBEEF");
}

void libraries_are_checked() {
    const auto refusal = [](const std::string& json) { return refused([&] { omfx::read_effects(json); }); };
    const auto effect = [](const std::string& json) { return refused([&] { library(json); }); };
    CHECK(says(refusal(R"({ "format": "something.else", "effects": [] })"), "something.else"));
    for (const char* bad : {R"({ "version": 99, "effects": [] })", "{ }", "[]"}) CHECK(!refusal(bad).empty());
    CHECK(says(effect(R"({"name": "x", "additive": 3})"), "additive") && says(effect(R"({"name": "x", "sprite": "texture"})"), "at least one texture"));
    CHECK(says(effect(R"({"name": "old", "sprite": "atlas", "frames": {"start": 2, "count": 4}})"), "textures"));
    CHECK(says(effect(R"({"name": "a", "subEmitters": [{"effect": "b"}]}, {"name": "b", "subEmitters": [{"effect": "a"}]})"), "cycle"));
    CHECK(says(effect(R"({"name": "a", "subEmitters": [{"effect": "nowhere"}]})"), "nowhere"));
    for (const char* bad : {R"({"name": "x", "textures": "smoke"})", R"({"name": "x", "sprite": "texture", "textures": [" "]})", R"({"name": "x", "sprite": "star"})", R"({"name": "x", "colorStart": "#12"})",
                            R"({"lifetime": 1})", R"({"name": "a"}, {"name": "a"})", R"({"name": "a", "colorKeys": [[0.5, "#FFFFFF"], [0.2, "#000000"]]})", R"({"name": "x", "lifetime": [0, 1]})",
                            R"({"name": "x", "spread": 200})", R"({"name": "x", "speed": [2, 1]})", R"({"name": " "})"}) {
        CHECK(!effect(bad).empty());
    }
    omfx::Effect many = still("x");
    many.sprite = omfx::Sprite::texture;
    for (size_t i = 0; i <= omfx::kMaxTextures; i++) many.textures.push_back("f" + std::to_string(i));
    CHECK(!refused([&] { omfx::validate(many); }).empty());
}

}  // namespace

int main() {
    a_file_that_uses_everything();
    what_is_not_known_stays_and_what_nobody_needs_goes();
    names_become_files_nobody_else_has();
    damaged_files_say_what_is_wrong();
    a_system_is_edited_as_text();
    systems_are_checked();
    libraries_are_read_with_their_defaults();
    libraries_are_checked();
    return finish("omfx");
}
