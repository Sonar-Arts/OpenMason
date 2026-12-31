// What is drawn of particles, up to GL: which show, in what order, their records and textures (mason/particles.h, Batch and
// SpriteLayout), and the kernels generated for the GPU, by their hashes. First written for the Java that bound it (OpenMason #97, #100).

#include "particle_stage.hpp"

#include "mason/sha256.hpp"
#include "particles/batch.hpp"
#include "particles/gpu_source.hpp"

#include <fstream>
#include <limits>
#include <set>

using namespace stage;

namespace {

// A camera at the origin that looks down -z, 90 degrees wide, 0.1 to 200.
mfx_frame camera() {
    mfx_frame f{};
    for (const size_t i : {0U, 5U, 10U, 15U}) f.view[i] = 1.F;
    f.projection[0] = f.projection[5] = 1.F;
    f.projection[10] = -(200.F + 0.1F) / (200.F - 0.1F);
    f.projection[11] = -1.F;
    f.projection[14] = -2.F * 200.F * 0.1F / (200.F - 0.1F);
    f.max_distance = std::numeric_limits<float>::infinity();
    return f;
}

float half(uint16_t h) {
    const int exponent = (h >> 10) & 31, fraction = h & 1023;
    const float v = exponent == 0 ? std::ldexp(static_cast<float>(fraction), -24) : std::ldexp(static_cast<float>(1024 + fraction), exponent - 25);
    return (h & 0x8000) != 0 ? -v : v;
}

struct Record {
    float at[3];
    uint8_t color[4];
    uint16_t size, rotation, frame, flags;
    uint16_t axis[3], softness;
};
static_assert(sizeof(Record) == MFX_RECORD_SIZE);

struct Drawn {
    Batch batch;
    std::vector<Record> records;
    int32_t of(const Stage& s, const mfx_frame& f = camera()) {
        records.resize(static_cast<size_t>(batch.prepare(s.system, f)));
        batch.pack(records.data());
        return static_cast<int32_t>(records.size());
    }
    const Record& operator[](size_t i) const { return records.at(i); }
};

omfx::Effect sized(omfx::Effect e, float start, float end) {
    e.start_size = {start, start};
    e.end_size = {end, end};
    return e;
}

void what_is_out_of_sight_is_left_out() {
    Stage s(10);
    const omfx::Effect e = still("e");
    for (const Point at : {Point{0, 0, -5}, Point{0, 0, 5}, Point{50, 0, -5}, Point{0, 0, -150}}) s.burst(e, at, 1);
    mfx_frame f = camera();
    f.max_distance = 100.F;
    Drawn d;
    CHECK(d.of(s, f) == 1 && d[0].at[2] == -5.F);
    Stage edge(4);  // its middle is out of view, its edge is not
    edge.burst(sized(still("big"), 1.F, 1.F), {5.3, 0, -5}, 1);
    CHECK(d.of(edge) == 1);
    Stage none(4);
    none.burst(sized(still("vanish"), 0.F, 0.F), {0, 0, -2}, 1);
    CHECK(d.of(none) == 0);
    // The head of a trail is out of view, the trail is not.
    const omfx::Effect dot = launched(sized(still("dot"), 0.05F, 0.05F), 20.F, {1.F, 0.F, 0.F});
    Stage streak(4), head(4);
    streak.burst(with(dot, [](auto& x) { x.orientation = omfx::Orientation::velocity, x.stretch = 0.1F; }), {5.6, 0, -5}, 1);
    head.burst(dot, {5.6, 0, -5}, 1);
    CHECK(d.of(streak) == 1 && d.of(head) == 0);
}

void what_covers_is_drawn_back_to_front() {
    Stage s(64);
    for (const double z : {-3., -40., -7., -1., -22., -15., -2., -9.}) s.burst(still("alpha"), {0, 0, z}, 1);
    Drawn d;
    CHECK(d.of(s) == 8 && d.batch.sorted());
    for (size_t k = 1; k < 8; k++) CHECK(d[k - 1].at[2] <= d[k].at[2]);
    Stage many(20'000, 7);
    for (int z = 1; z <= 20; z++) many.burst(with(still("cloud"), [](auto& x) { x.shape = omfx::Shape::box, x.half = {30.F, 30.F, 0.F}; }), {0, 0, -3.0 * z}, 1000);
    const auto n = static_cast<size_t>(d.of(many));
    CHECK(n > 5000);
    for (size_t k = 1; k < n; k++) {
        CHECK(d[k - 1].at[2] < d[k].at[2] || (d[k - 1].at[2] == d[k].at[2] && d.batch.order()[k - 1] < d.batch.order()[k]));
    }
    Stage glow(16);  // light only adds: no order
    const omfx::Effect e = with(still("glow"), [](auto& x) { x.additive = 1.F; });
    glow.burst(e, {0, 0, -3}, 1);
    glow.burst(e, {0, 0, -9}, 1);
    CHECK(d.of(glow) == 2 && !d.batch.sorted());
    glow.burst(still("smoke"), {0, 0, -5}, 1);
    CHECK(d.of(glow) == 3 && d.batch.sorted());
}

void a_plane_splits_them() {
    Stage s(64);
    const double spots[6][2] = {{-2, -3}, {0, -6}, {-2, -9}, {0, -2}, {-2, -5}, {0, -10}};
    for (const auto& p : spots) s.burst(still("p"), {0, p[0], p[1]}, 1);
    mfx_frame f = camera();
    f.splits = 1;
    f.split[1] = 1.F;
    f.split[3] = 1.F;  // y = -1
    Drawn d;
    CHECK(d.of(s, f) == 6 && d.batch.behind() == 3);
    for (size_t k = 0; k < 6; k++) CHECK(d[k].at[1] == (k < 3 ? -2.F : 0.F) && (k % 3 == 0 || d[k - 1].at[2] < d[k].at[2]));
    f.splits = 0;
    CHECK(d.of(s, f) == 6 && d.batch.behind() == 0);
}

void records_say_what_a_particle_looks_like() {
    Stage s(8);
    const omfx::Effect e = with(sized(still("rec"), 2.F, 4.F), [](auto& x) {
        x.color_start = 0xFF804080U, x.color_end = 0, x.additive = 0.5F, x.emissive = true, x.rotation = {90.F, 90.F}, x.sprite = omfx::Sprite::square;
    });
    s.burst(e, {1.5, 2.5, -3.5}, 1);
    Drawn d;
    d.of(s);
    CHECK(d[0].at[0] == 1.5F && d[0].at[2] == -3.5F && half(d[0].size) == 2.F && near_to(half(d[0].rotation), 1.5707963, 2e-3));
    CHECK(near_to(d[0].color[0], 128, 1) && near_to(d[0].color[1], 64, 1) && near_to(d[0].color[2], 32, 1) && near_to(d[0].color[3], 64, 1));
    CHECK(d[0].frame == MFX_FRAME_SQUARE && d[0].flags == MFX_FLAG_EMISSIVE);
    s.system.columns[kAge][0] = 5.F;
    d.of(s);
    CHECK(half(d[0].size) == 3.F && near_to(d[0].color[0], 32, 1));
    s.system.columns[kRot][0] = static_cast<float>(3.14159265358979 * 2 * 1000 + 0.5);
    d.of(s);
    CHECK(near_to(half(d[0].rotation), 0.5, 0.01));  // turned back to what a half float holds

    Stage streak(4);
    streak.burst(with(launched(still("streak"), 10.F, {1.F, 0.F, 0.F}), [](auto& x) { x.orientation = omfx::Orientation::velocity, x.stretch = 0.05F, x.softness = 0.5F; }), {0, 0, -3}, 1);
    d.of(streak);
    CHECK(near_to(half(d[0].axis[0]), 0.5, 1e-3) && half(d[0].axis[1]) == 0.F && half(d[0].softness) == 0.5F);
    CHECK(d[0].flags >> MFX_ORIENTATION_SHIFT == static_cast<int>(omfx::Orientation::velocity));

    Stage far_away(4);
    far_away.system.set_anchor({5'000'000, 0, 5'000'000});
    far_away.burst(still("far"), {5'000'000.125, 1.5, 4'999'996.875}, 1);
    mfx_frame f = camera();
    f.origin[0] = f.origin[2] = 5'000'000;
    CHECK(d.of(far_away, f) == 1 && near_to(d[0].at[0], 0.125, 1e-6) && near_to(d[0].at[2], -3.125, 1e-6));
}

// The first record of one particle at an age.
const Record& aged(Drawn& d, Stage& s, float age) {
    s.system.columns[kAge][0] = age;
    d.of(s);
    return d[0];
}

void looks_follow_their_curves() {
    Drawn d;
    Stage fade(4);
    fade.burst(with(still("fade", 1.F), [](auto& x) { x.fade_in = 0.2F, x.fade_out = 0.5F; }), {0, 0, -2}, 1);
    for (const auto& [age, alpha] : {std::pair(0.1F, 0.5), {0.3F, 1.}, {0.5F, 1.}, {0.75F, 0.5}, {0.95F, 0.1}}) CHECK(near_to(aged(d, fade, age).color[3], alpha * 255, 1.5));
    Stage colors(4);
    colors.burst(with(still("grad", 1.F), [](auto& x) { x.color_keys = {{0.F, 0xFF0000FFU}, {0.5F, 0x00FF00FFU}, {1.F, 0x0000FFFFU}}; }), {0, 0, -2}, 1);
    const float wanted[5][4] = {{0.F, 255, 0, 0}, {0.25F, 128, 128, 0}, {0.5F, 0, 255, 0}, {0.75F, 0, 128, 128}, {0.999F, 0, 0, 255}};
    for (const auto& w : wanted) {
        const Record& r = aged(d, colors, w[0]);
        for (size_t c = 0; c < 3; c++) CHECK(near_to(r.color[c], static_cast<double>(w[c + 1]), 3));
    }
    Stage sizes(4);
    sizes.burst(with(sized(still("grow", 1.F), 2.F, 2.F), [](auto& x) { x.size_keys = {{0.F, 0.F}, {0.2F, 1.5F}, {1.F, 0.5F}}; }), {0, 0, -3}, 1);
    for (const auto& [age, size] : {std::pair(0.1F, 1.5), {0.2F, 3.}, {0.6F, 2.}, {0.9999F, 1.}}) CHECK(near_to(half(aged(d, sizes, age).size), size, 0.03));
    sizes.system.columns[kAge][0] = 0.F;
    CHECK(d.of(sizes) == 0);
}

// ---- textures ------------------------------------------------------------------------------------

std::shared_ptr<SpriteLayout> layers(std::initializer_list<const char*> names) {
    auto out = std::make_shared<SpriteLayout>(1);
    for (const char* name : names) out->add(name, 1, 1, &kWhite);
    return out;
}
omfx::Effect showing(omfx::Effect e, std::vector<std::string> textures, bool animate) {
    e.sprite = omfx::Sprite::texture;
    e.textures = std::move(textures);
    e.animate = animate;
    return e;
}

void textures_become_layers() {
    Drawn d;
    Stage s(400, 3);
    s.system.set_sprites(layers({"0", "1", "2", "3", "x", "y", "z", "7", "a", "b", "c", "d"}));
    s.burst(showing(still("anim", 1.F), {"a", "b", "c", "d"}, true), {0, 0, -2}, 1);
    for (const auto& [age, frame] : {std::pair(0.F, 8), {0.24F, 8}, {0.26F, 9}, {0.6F, 10}, {0.99F, 11}}) CHECK(aged(d, s, age).frame == frame);
    s.system.clear_particles();
    s.burst(showing(still("pick"), {"x", "y", "z"}, false), {0, 0, -2}, 300);
    int seen[16] = {};
    for (int32_t k = 0, n = d.of(s); k < n; k++) seen[d[static_cast<size_t>(k)].frame & 15]++;
    CHECK(seen[4] > 50 && seen[5] > 50 && seen[6] > 50 && seen[4] + seen[5] + seen[6] == 300);

    Stage flip(16);
    const omfx::Effect e = showing(still("flip", 1.F), {"one", "two", "gone"}, true);
    flip.burst(e, {0, 0, -2}, 1);
    CHECK(aged(d, flip, 0.1F).frame == MFX_FRAME_MISSING);
    flip.system.set_sprites(layers({"0", "1", "2", "one", "4", "5", "6", "two"}));
    CHECK(aged(d, flip, 0.1F).frame == 3 && aged(d, flip, 0.5F).frame == 7 && aged(d, flip, 0.9F).frame == MFX_FRAME_MISSING);
    flip.system.replace(flip.id(e), showing(e, {"two"}, true), {});
    CHECK(aged(d, flip, 0.9F).frame == 7);

    Stage plain(16);
    plain.system.set_sprites(layers({"kept"}));
    plain.burst(still("disc"), {0, 0, -2}, 1);
    plain.burst(with(showing(still("square"), {"kept"}, false), [](auto& x) { x.sprite = omfx::Sprite::square; }), {0, 0, -2}, 1);
    d.of(plain);
    CHECK((std::set<int>{d[0].frame, d[1].frame} == std::set<int>{MFX_FRAME_SOFT_DISC, MFX_FRAME_SQUARE}));
}

void pictures_are_scaled_to_their_cell() {
    const auto texel = [](const SpriteLayout& l, int x, int y) {
        const uint8_t* p = &l.pixels()[static_cast<size_t>((y * l.cell() + x) * 4)];
        return std::array<int, 4>{p[0], p[1], p[2], p[3]};
    };
    const auto alike = [](const std::array<int, 4>& a, const std::array<int, 4>& b) {
        for (size_t c = 0; c < 4; c++) {
            if (std::abs(a[c] - b[c]) > 1) return false;
        }
        return true;
    };
    SpriteLayout pixel_art(8), edge(1), premultiplied(4);
    const uint32_t four[4] = {0xFF0000FFU, 0x00FF00FFU, 0x0000FFFFU, 0xFFFFFFFFU};
    CHECK(pixel_art.add("q", 2, 2, four) == 0 && pixel_art.add("q", 1, 1, four) == 0 && pixel_art.layer_count() == 1);
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            const uint32_t w = four[y / 4 * 2 + x / 4];
            CHECK((texel(pixel_art, x, y) == std::array<int, 4>{static_cast<int>(w >> 24U), static_cast<int>(w >> 16U & 255U), static_cast<int>(w >> 8U & 255U), 255}));
        }
    }
    const uint32_t pair[2] = {0xFF000000U, 0xFFFFFFFFU};  // the red nobody sees does not leak into the white
    edge.add("edge", 2, 1, pair);
    CHECK(alike(texel(edge, 0, 0), {128, 128, 128, 128}));
    const std::vector<uint32_t> half_red(16, 0xFF804080U);
    premultiplied.add("half", 4, 4, half_red.data());
    CHECK(alike(texel(premultiplied, 1, 1), {128, 64, 32, 128}));
    for (const auto& [w, h] : {std::pair(3, 5), {100, 7}, {1, 1}, {64, 64}, {130, 130}}) {
        SpriteLayout l(16);
        const std::vector<uint32_t> solid(static_cast<size_t>(w * h), 0x336699FFU);
        l.add("s", w, h, solid.data());
        for (const int at : {0, 7, 15}) CHECK(alike(texel(l, at, 15 - at), {0x33, 0x66, 0x99, 0xFF}));
    }
    CHECK(mfx_sprites_create(0) == nullptr && mfx_sprites_create(MFX_MAX_CELL + 1) == nullptr);
}

// ---- kernels -------------------------------------------------------------------------------------

omfx::Effect hot() {
    omfx::Graph g;
    g.attributes = {{"heat", omfx::ValueType::scalar, {0.F}}};
    g.stages = {{omfx::Stage::particle_spawn, {builtin("initialize"), module("init heat", {node("r", Op::random), number("half", {0.5F}), node("hr", Op::mul, {"r", "half"}),
                                                                                         node("h", Op::add, {"hr", "half"}), writes("w", "heat", "h")})}},
                stack_with(omfx::Stage::particle_update, module("cool", {reads("h", "heat"), node("dt", Op::dt), number("rate", {0.5F}), node("drop", Op::mul, {"rate", "dt"}),
                                                                         node("h2", Op::sub, {"h", "drop"}), writes("w", "heat", "h2"), writes("size", "startSize", "h2")}))};
    omfx::Effect e;
    e.name = "hot";
    e.rate = 0.F;
    e.graph = g;
    return e;
}
omfx::Effect curl() {
    omfx::Effect e;
    e.name = "curl";
    e.rate = 50.F;
    e.graph = omfx::Graph{};
    e.graph->stages = {stack_with(omfx::Stage::particle_update, curl_noise(6.F, 0.7F, 0.3F), "forces"), stack_with(omfx::Stage::emitter_update, pulsing_rate(2.F))};
    return colliding(e, 0.3F, 0.6F);
}

// An intended change: run with MASON_KERNELS=<file>, which is written, once the GL tests of the particles have passed on a GPU.
void kernels_are_the_frozen_ones() {
    Stage s(1024);
    s.system.start_gpu();
    std::vector<omfx::Effect> effects = effect_presets();
    effects.push_back(hot());
    effects.push_back(curl());
    std::string now;
    const auto put = [&](const std::string& name, const std::string& glsl) { now += mason::sha256(glsl) + "  " + name + "\n"; };
    for (omfx::Effect e : effects) {
        e.simulation = omfx::Simulation::gpu;
        const Compiled& c = s.system.effect(s.add(e));
        std::string sources;
        for (const char* kernel : {"reset", "prep_sim", "simulate", "spawn", "prep_sub", "subspawn", "prep_pack", "pack", "prep_draw"}) {
            const std::string glsl = kernel_source(c, kernel);
            put(e.name + "." + kernel, glsl);
            sources += glsl;
        }
        CHECK(e.sub_emitters.empty() || sources.find("sub0[si") != std::string::npos);
    }
    for (const char* kernel : {"merged_begin", "cpu_keys", "sort_pad", "sort_local", "sort_global", "gather", "merged_draw"}) put(std::string("merged.") + kernel, merged_source(kernel));
    if (const char* to = std::getenv("MASON_KERNELS")) std::ofstream(to, std::ios::binary) << now;
    std::ifstream in(MASON_PARTICLE_FIXTURES "/kernels.sha256", std::ios::binary);
    CHECK(now == std::string(std::istreambuf_iterator<char>(in), {}));

    const Compiled &h = s.system.effect(s.ids.at("hot")), &c = s.system.effect(s.ids.at("curl"));
    CHECK(kernel_source(h, "simulate").find("float c0;") != std::string::npos && kernel_source(h, "spawn").find("u01(prng)") != std::string::npos);
    const std::string update = kernel_source(c, "simulate");
    for (const char* part : {"curl3(vec3(", "volume[", "heights["}) CHECK(update.find(part) != std::string::npos);
    CHECK(c.programs.emitter.has_value());  // how much spawns stays the CPU's
    CHECK(refused([&] { kernel_source(c, "nope"); }).find("curl: no kernel 'nope'") != std::string::npos);
    CHECK(!refused([] { merged_source("nope"); }).empty());
}

}  // namespace

int main() {
    what_is_out_of_sight_is_left_out();
    what_covers_is_drawn_back_to_front();
    a_plane_splits_them();
    records_say_what_a_particle_looks_like();
    looks_follow_their_curves();
    textures_become_layers();
    pictures_are_scaled_to_their_cell();
    kernels_are_the_frozen_ones();
    return finish("particles_draw");
}
