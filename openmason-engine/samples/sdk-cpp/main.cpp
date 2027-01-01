// A program that has only Open Mason's SDK: it keeps settings, loads the engine's shaders through the asset registry and draws the
// engine's sky with them. No Java, no OpenGL library of its own.
//
//   sdk_consumer <resources>... [--picture sky.ppm] [--system x11|wayland|headless] [--no-window]
//
// Ends with 0 when everything was as it should be, and with 77 when there is no display to draw on.

#include "cenda/kernels.h"
#include "cenda/render.h"
#include "mason/atmosphere.h"
#include "mason/host/assets.hpp"
#include "mason/host/settings.hpp"
#include "mason/paint.h"
#include "mason/platform.h"
#include "mason/program.h"
#include "mason/sky.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

using mason::host::Asset;
using mason::host::Assets;
using mason::host::Error;
using mason::host::Load;

void expect(bool good, const std::string& what) {
    if (!good) throw Error(what);
}

// A shader with its includes in place. Every file it is made of is one the asset is reloaded for.
std::string shader(Load& load) {
    const std::unique_ptr<mpr_source, void (*)(mpr_source*)> source(mpr_source_create(load.id().c_str()), mpr_source_destroy);
    while (const char* wanted = mpr_source_wants(source.get())) {
        const std::string path = wanted;
        const std::string text = load.read(path);
        mpr_source_give(source.get(), path.c_str(), text.data(), static_cast<int64_t>(text.size()));
    }
    const char* text = mpr_source_text(source.get(), nullptr, nullptr);
    if (text == nullptr) throw Error(mpr_last_error());
    return text;
}

void versions() {
    expect(mpr_abi_version() == MPR_ABI_VERSION && msk_abi_version() == MSK_ABI_VERSION && mpl_abi_version() == MPL_ABI_VERSION
               && mp_abi_version() == MP_ABI_VERSION,
           "the libraries do not belong to the headers");
}

void settings() {
    mason::host::Settings store([](const std::string&) {});  // what it says about 9000 is not for the user
    auto& width = store.add<int32_t>("width", 256, {.min = 64, .max = 4096});
    int32_t heard = 0;
    width.on_change([&](const int32_t& now) { heard = now; });
    store.load_json(R"({"width": 9000})");
    expect(width.get() == 4096 && heard == 4096, "the settings store");
}

// Every shader of the SDK finds what it includes there. Returns how many there are.
int all_shaders(Assets& assets, const mason::host::AssetType<std::string>& shaders) {
    const auto folders = assets.type<std::vector<std::string>>("folder", [](Load& load) {
        std::vector<std::string> all;
        for (const char* suffix : {".vert", ".frag"}) {
            for (std::string& path : load.list(load.id(), suffix)) all.push_back(std::move(path));
        }
        return all;
    });
    int count = 0;
    for (const char* folder : {"debug", "model", "particles", "postfx", "sky", "sky/atmosphere", "viewer", "volume", "voxel", "water"}) {
        const auto paths = assets.acquire(folders, std::string("/shaders/") + folder);
        expect(!paths.get()->empty(), std::string("no shaders in ") + folder);
        for (const std::string& path : *paths.get()) {
            const auto one = assets.acquire(shaders, path);
            // One may have to be completed by its host, with a file of its own: that is no fault of the SDK.
            try {
                one.get();
                count++;
            } catch (const Error& e) {
                if (std::strstr(e.what(), "no file /shaders/") == nullptr) throw;
                std::printf("left to its host: %s\n", e.what());
            }
        }
    }
    return count;
}

using Clear = void (*)(unsigned);
using ReadPixels = void (*)(int, int, int, int, unsigned, unsigned, void*);

struct Picture {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgb;

    // The mean colour of a row, 0 at the bottom.
    std::array<double, 3> row(int y) const {
        std::array<double, 3> sum{};
        for (int x = 0; x < width; x++) {
            for (size_t c = 0; c < 3; c++) sum[c] += rgb[static_cast<size_t>(y * width + x) * 3 + c];
        }
        for (double& s : sum) s /= width;
        return sum;
    }
};

// A clear noon, looking level to the north.
Picture draw_sky(Assets& assets, const mason::host::AssetType<std::string>& shaders, const mason::host::AssetType<std::string>& files) {
    mpl_window_desc desc{};
    desc.title = "Open Mason SDK";
    desc.width = 320;
    desc.height = 240;
    desc.gl_major = 3;
    desc.gl_minor = 3;
    desc.flags = MPL_WINDOW_HIDDEN | MPL_WINDOW_FIXED;
    mpl_window* window = mpl_window_create(&desc);
    expect(window != nullptr, std::string("no window: ") + mpl_last_error());
    // The engine takes its OpenGL functions from where the host has them.
    expect(cx_gl_load([](const char* name) { return reinterpret_cast<cx_gl_proc>(mpl_gl_function(name)); }) == CX_OK, cx_last_error());

    std::vector<Asset<std::string>> held;
    const auto text = [&](const char* path) {
        held.push_back(assets.acquire(shaders, path));
        return held.back().get();
    };
    const auto vertex = text("/shaders/sky/sky.vert");
    const auto fragment = text("/shaders/sky/sky.frag");
    const auto fullscreen = text("/shaders/postfx/fullscreen.vert");
    const auto transmittance = text("/shaders/sky/atmosphere/transmittance_lut.frag");
    const auto multi_scatter = text("/shaders/sky/atmosphere/multiscatter_lut.frag");
    const auto sky_view = text("/shaders/sky/atmosphere/skyview_lut.frag");
    const Asset<std::string> moon_file = assets.acquire(files, "/textures/sky/moon.png");
    const auto moon = moon_file.get();
    const msk_sources sources{vertex->c_str(), fragment->c_str(), fullscreen->c_str(), transmittance->c_str(), multi_scatter->c_str(),
                              sky_view->c_str(), reinterpret_cast<const uint8_t*>(moon->data()), static_cast<int64_t>(moon->size())};
    msk_sky* sky = msk_create(&sources);
    expect(sky != nullptr, msk_last_error());

    matm_celestial_settings celestial{};
    matm_celestial_settings_default(&celestial);
    msk_frame frame{};
    // The eighth of the day in which the sun is highest.
    for (int64_t tick = 0; tick < celestial.ticks_per_day; tick += celestial.ticks_per_day / 8) {
        matm_celestial_state at{};
        expect(matm_celestial_at(&celestial, tick, &at) == MATM_OK, matm_last_error());
        if (tick == 0 || at.sun_direction[1] > frame.celestial.sun_direction[1]) frame.celestial = at;
    }
    frame.sky.daylight = 1;
    frame.sky.exposure = 1;
    frame.sky.aerosol = 1;
    for (size_t i = 0; i < 3; i++) {
        frame.sky.sun_direction[i] = frame.celestial.sun_direction[i];
        frame.sky.moon_direction[i] = frame.celestial.moon_direction[i];
        frame.sky.sun_color[i] = 1;
        frame.sky.sun_light[i] = 1;
    }
    // The atmosphere gives the sky its colours, the game how bright it is overhead.
    frame.sky.clear_zenith[0] = frame.sky.zenith[0] = 0.12f;
    frame.sky.clear_zenith[1] = frame.sky.zenith[1] = 0.22f;
    frame.sky.clear_zenith[2] = frame.sky.zenith[2] = 0.4f;
    const float focal = 1.0f / std::tan(0.6f);
    frame.projection[0] = focal * 240 / 320;
    frame.projection[5] = focal;
    frame.projection[10] = -1.0002f;
    frame.projection[11] = -1;
    frame.projection[14] = -0.2f;
    for (size_t i = 0; i < 4; i++) frame.view[i * 5] = 1;
    frame.view_altitude = 0.1f;
    reinterpret_cast<Clear>(mpl_gl_function("glClear"))(0x4100);  // GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT: the sky goes where depth is 1
    expect(msk_draw(sky, &frame) == MSK_OK, msk_last_error());

    Picture picture;
    const mpl_window_state* state = mpl_window_get_state(window);
    picture.width = state->width;
    picture.height = state->height;
    std::vector<uint8_t> rgba(static_cast<size_t>(picture.width) * static_cast<size_t>(picture.height) * 4);
    const auto read = reinterpret_cast<ReadPixels>(mpl_gl_function("glReadPixels"));
    read(0, 0, picture.width, picture.height, 0x1908 /* GL_RGBA */, 0x1401 /* GL_UNSIGNED_BYTE */, rgba.data());
    for (size_t i = 0; i < rgba.size(); i++) {
        if (i % 4 != 3) picture.rgb.push_back(rgba[i]);
    }
    msk_destroy(sky);
    mpl_window_destroy(window);
    return picture;
}

void save(const Picture& picture, const char* path) {
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << picture.width << ' ' << picture.height << "\n255\n";
    const size_t line = static_cast<size_t>(picture.width) * 3;
    for (int y = picture.height - 1; y >= 0; y--) {
        out.write(reinterpret_cast<const char*>(picture.rgb.data()) + static_cast<size_t>(y) * line, static_cast<std::streamsize>(line));
    }
}

int run(int count, char** arguments) {
    expect(count >= 2, "sdk_consumer <resources>... [--picture <file.ppm>] [--system x11|wayland|headless] [--no-window]");
    const char* path = nullptr;
    const char* system = nullptr;
    bool draw = true;
    std::vector<std::filesystem::path> roots;
    for (int i = 1; i < count; i++) {
        const std::string word = arguments[i];
        if (word == "--no-window") draw = false;
        else if (word == "--picture" && i + 1 < count) path = arguments[++i];
        else if (word == "--system" && i + 1 < count) system = arguments[++i];
        else roots.emplace_back(word);
    }

    versions();
    settings();
    Assets assets(mason::host::folders(roots), 2);
    const auto shaders = assets.type<std::string>("shader", shader);
    const auto files = assets.type<std::string>("file", [](Load& load) { return load.read(load.id()); });
    const int ready = all_shaders(assets, shaders);
    expect(ready > 25, "too few shaders: " + std::to_string(ready));
    std::printf("%d shaders complete\n", ready);
    if (!draw) return 0;

    if (mpl_start(MPL_POLICY_WAYLAND, system, 0) == 0) {
        std::printf("no display: %s\n", mpl_last_error());
        return 77;
    }
    const std::string drawn_on = mpl_system_name();
    const Picture picture = draw_sky(assets, shaders, files);
    mpl_stop();
    if (path != nullptr) save(picture, path);
    const auto top = picture.row(picture.height - 1);
    const auto horizon = picture.row(picture.height / 2 + 2);
    std::printf("sky %dx%d on %s: above %.0f %.0f %.0f, at the horizon %.0f %.0f %.0f\n", picture.width, picture.height, drawn_on.c_str(), top[0], top[1],
                top[2], horizon[0], horizon[1], horizon[2]);
    expect(top[2] > top[0] + 20 && top[2] > 40, "the sky overhead is not blue");
    expect(horizon[0] > top[0] + 10, "the sky is not lighter at the horizon");
    return 0;
}

}  // namespace

int main(int count, char** arguments) {
    try {
        return run(count, arguments);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "sdk_consumer: %s\n", e.what());
        return 1;
    }
}
