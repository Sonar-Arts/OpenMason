// openmason: the editor. --help lists what it takes.

#include "app/agent/agents.hpp"
#include "app/editor.hpp"
#include "app/ui.hpp"
#include "app/window.hpp"
#include "core/log.hpp"
#include "script/headless.hpp"
#include "uidoc/archive_commands.hpp"
#include "view/gl.hpp"
#include "view/viewport.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <iostream>
#include <stdexcept>

using namespace mason::editor;

namespace {

constexpr const char* kHelp = R"(openmason [file]            an .omp project or a model to open

  --config <folder>         settings, instead of ~/.openmason
  --data <folder>           projects, plugins and their settings, instead of ~/.local/share/OpenMason
  --variant <name>  --state <name>  --time <seconds>
                            what to show of the model
  --screenshot <file.png>   draws the window for some frames, writes a picture of it and quits
  --frames <n>              how many (30)

  --with <file>             opens this too, a document of the project or a game's asset say; may be there several times
  --export <file type>      shows the export of the model that is open into this type of file, by its id
  --tab <title>             shows this tab of the asset or the export
  --select <key>[,<key>]    chooses these elements of the UI document in front
  --preview                 and runs it
  --sprites <sheet>  --timeline <clip>[@<seconds>]
                            shows this in the panel
  --pop-out                 the UI workspace in a window of its own

  --mcp-port <n>            where agents reach the tools: http://127.0.0.1:<n>/mcp (7878); 0 for nowhere
  --mcp-tools <groups>      what each of them lists from the start: groups, profiles or "all" (the core ones)

  --render <file.png>       writes a picture of the model alone and quits; needs no desktop
  --size <width>x<height>   its size (800x600)
  --camera <distance>,<pitch>,<yaw>,<fov>
  --target <x>,<y>,<z>      the point it looks at
  --no-grid  --unrendered  --edges

  --script <file.lua|file.json> --out <model.omo>  [--validate] [--timeout <seconds>] [--trace] [--json]
                            runs a script on an empty model and writes that; needs no desktop

  validate | pack | unpack | upgrade | export | import
                            UI documents (.omui) and exports (.sbui) as files; needs no desktop. One alone says what it takes

Environment: OPENMASON_PLUGINS_DIR (folders to read plugins from),
OPENMASON_WINDOW_SYSTEM (auto, any, x11, wayland, headless)
)";

struct Options {
    fs::path file, screenshot, render, config, data;
    std::vector<fs::path> with;
    std::string variant, state, select, sprites, timeline, exported, tab, mcp_tools;
    bool viewed() const { return !variant.empty() || !state.empty() || time >= 0 || !camera.empty() || !target.empty() || edges; }  // it says how to show a model
    float time = -1;
    int frames = 30, width = 800, height = 600, mcp_port = agent::kMcpPort;
    std::vector<float> camera, target;
    bool grid = true, unrendered = false, edges = false, preview = false, pop_out = false;
};

std::vector<float> numbers(std::string_view s, char separator, std::size_t count) {
    std::vector<float> out;
    const char *at = s.data(), *end = s.data() + s.size();
    while (at < end) {
        float v = 0;
        const auto r = std::from_chars(at, end, v);
        if (r.ec != std::errc{} || (r.ptr != end && *r.ptr != separator)) break;
        out.push_back(v);
        at = r.ptr == end ? end : r.ptr + 1;
    }
    if (out.size() != count || at != end) throw std::invalid_argument("not " + std::to_string(count) + " numbers: " + std::string(s));
    return out;
}

// False: the help was asked for.
bool parse(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        const auto next = [&]() -> std::string_view {
            if (i + 1 >= argc) throw std::invalid_argument(std::string(a) + " needs a value");
            return argv[++i];
        };
        if (a == "--help" || a == "-h") return false;
        if (a == "--config") o.config = from_utf8(next());
        else if (a == "--data") o.data = from_utf8(next());
        else if (a == "--screenshot") o.screenshot = from_utf8(next());
        else if (a == "--render") o.render = from_utf8(next());
        else if (a == "--variant") o.variant = next();
        else if (a == "--state") o.state = next();
        else if (a == "--with") o.with.push_back(from_utf8(next()));
        else if (a == "--select") o.select = next();
        else if (a == "--export") o.exported = next();
        else if (a == "--tab") o.tab = next();
        else if (a == "--sprites") o.sprites = next();
        else if (a == "--timeline") o.timeline = next();
        else if (a == "--preview") o.preview = true;
        else if (a == "--pop-out") o.pop_out = true;
        else if (a == "--time") o.time = numbers(next(), ',', 1)[0];
        else if (a == "--frames") o.frames = std::max(1, static_cast<int>(numbers(next(), ',', 1)[0]));
        else if (a == "--mcp-port") o.mcp_port = static_cast<int>(numbers(next(), ',', 1)[0]);
        else if (a == "--mcp-tools") o.mcp_tools = next();
        else if (a == "--size") {
            const auto s = numbers(next(), 'x', 2);
            o.width = std::clamp(static_cast<int>(s[0]), 1, 8192);
            o.height = std::clamp(static_cast<int>(s[1]), 1, 8192);
        } else if (a == "--camera") o.camera = numbers(next(), ',', 4);
        else if (a == "--target") o.target = numbers(next(), ',', 3);
        else if (a == "--no-grid") o.grid = false;
        else if (a == "--unrendered") o.unrendered = true;
        else if (a == "--edges") o.edges = true;
        else if (a.starts_with("-")) throw std::invalid_argument("unknown option " + std::string(a));
        else o.file = from_utf8(a);
    }
    return true;
}

void show(Editor& editor, const Options& o) {
    Viewer& v = editor.viewer();
    if (!o.variant.empty() && !v.show_variant(o.variant)) throw std::runtime_error("no variant " + o.variant);
    if (!o.state.empty() && !v.show_state(o.state)) throw std::runtime_error("no state " + o.state);
    if (o.time >= 0) {
        v.set_time(o.time);
        v.toggle_play();
    }
    if (!o.camera.empty()) v.camera().set(o.camera[0], o.camera[1], o.camera[2], o.camera[3]);
    if (!o.target.empty()) v.camera().set_target({o.target[0], o.target[1], o.target[2]});
    if (o.edges) v.options().wireframe = true;
}

void show_ui(Editor& editor, const Options& o) {
    UiWorkspace& ui = editor.ui_documents();
    if (o.pop_out) editor.workspaces().detach(UiWorkspace::kId);
    uiwork::Shared& shared = ui.shared();
    if (!shared.doc()) return;
    std::vector<std::string> keys;
    for (std::size_t at = 0; at < o.select.size();) {
        const std::size_t end = std::min(o.select.find(',', at), o.select.size());
        keys.push_back(o.select.substr(at, end - at));
        at = end + 1;
    }
    if (!keys.empty()) shared.doc()->select(keys);
    shared.edit_sheet = o.sprites;
    shared.timeline = o.timeline;
    if (o.preview) ui.toggle_preview();
}

void show_assets(Editor& editor, const Options& o) {
    AssetEditors& assets = editor.assets();
    if (!o.exported.empty()) {
        assets.show_export(o.exported, true);
        if (!assets.exporting(o.exported)) throw std::runtime_error("no export into " + o.exported + ": " + editor.status());
    }
    if (o.tab.empty()) return;
    for (const AssetContainer* const c : editor.known().asset_containers.all()) {
        if (o.exported.empty() || c->id == o.exported) assets.show_tab(c->id, o.tab);
    }
}

void save_png(const fs::path& file, int width, int height, const unsigned char* rgb) {
    std::string error;
    if (!write_file(file, encode_png(width, height, 3, rgb), &error)) throw std::runtime_error(error);
    log_info("Wrote {}", to_utf8(file));
}

void render(Editor& editor, const Options& o) {
    // Not by its workspace: a bare model would open to be edited.
    if (o.file.empty() || !editor.viewer().open(o.file)) throw std::runtime_error("nothing to draw");
    show(editor, o);
    ViewOptions& options = editor.viewer().options();
    options.grid = o.grid;
    options.unrendered = o.unrendered;
    const Viewport& v = editor.viewer().render(o.width, o.height);
    save_png(o.render, o.width, o.height, v.pixels().data());
}

void screenshot(const Window& window, const fs::path& file) {
    int width = 0, height = 0;
    glfwGetFramebufferSize(window.handle(), &width, &height);
    const auto row = static_cast<std::size_t>(width) * 3;
    std::vector<unsigned char> up(row * static_cast<std::size_t>(height)), down;
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, up.data());
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    for (std::size_t y = static_cast<std::size_t>(height); y-- > 0;) {
        down.insert(down.end(), up.begin() + static_cast<std::ptrdiff_t>(y * row), up.begin() + static_cast<std::ptrdiff_t>((y + 1) * row));
    }
    save_png(file, width, height, down.data());
}

int run(const Options& o) {
    AppPaths paths = AppPaths::of_system();
    if (!o.config.empty()) paths.config = normalized(o.config);
    if (!o.data.empty()) paths.data = normalized(o.data);
    const auto plugins = PluginHost::plugin_folders(paths.plugins());

    Window::Options w;
    {
        const Preferences p(paths.config / "config.properties");
        // The first time, as large as the Java editor was.
        w.width = std::max(640, p.integer(pref::kWindowWidth, p.integer("ui.last.window.width", w.width)));
        w.height = std::max(480, p.integer(pref::kWindowHeight, p.integer("ui.last.window.height", w.height)));
        w.maximized = p.flag(pref::kWindowMaximized, p.flag("ui.last.window.maximized", false));
        w.vsync = p.flag(pref::kVsync, true);
        w.display_scale = p.flag(pref::kDisplayScale, false);
    }
    if (!o.render.empty()) w.headless = true, w.visible = false, w.vsync = false, w.maximized = false;
    Window window(w);
    if (!o.render.empty()) {
        Editor editor(paths, plugins, nullptr);
        render(editor, o);
        return 0;
    }

    Ui ui(window.handle(), paths.config / "shell-layout.ini");
    Editor editor(paths, plugins, &window);
    editor.start();
    static Editor* dropped_on;
    dropped_on = &editor;
    glfwSetDropCallback(window.handle(), [](GLFWwindow*, int count, const char** files) {
        std::vector<fs::path> all;
        for (int i = 0; i < count; ++i) all.push_back(from_utf8(files[i]));
        dropped_on->drop(all);
    });
    if (!o.file.empty()) {
        o.viewed() ? editor.look_at(o.file) : editor.open_path(o.file);
        show(editor, o);
    }
    for (const fs::path& f : o.with) editor.open_path(f);
    show_ui(editor, o);
    show_assets(editor, o);
    if (o.mcp_port > 0 && o.screenshot.empty()) editor.agents().serve(o.mcp_port, o.mcp_tools);

    double last = glfwGetTime();
    for (int frame = 0; !editor.wants_to_quit(); ++frame) {
        window.poll();
        const double now = glfwGetTime();
        ui.begin_frame();
        editor.draw(static_cast<float>(std::min(now - last, 0.1)));
        last = now;
        ui.end_frame();
        if (!o.screenshot.empty() && frame + 1 >= o.frames) {
            screenshot(window, o.screenshot);
            break;
        }
        glfwSwapBuffers(window.handle());
        if (window.should_close()) {
            window.set_should_close(false);
            editor.ask_to_quit();
        }
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> given(argv + 1, argv + argc);
    if (uidoc::wants_archives(given)) {
        const AppPaths paths = AppPaths::of_system();
        return uidoc::run_archives(given, {PluginHost::plugin_folders(paths.plugins()), paths.plugin_settings()}, std::cout, std::cerr);
    }
    if (script::wants_headless(given)) return script::run_headless(given, std::cout, std::cerr);
    Options options;
    try {
        if (!parse(argc, argv, options)) {
            std::fputs(kHelp, stdout);
            return 0;
        }
        return run(options);
    } catch (const std::invalid_argument& e) {
        std::fprintf(stderr, "%s\nopenmason --help lists the options.\n", e.what());
        return 2;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Open Mason: %s\n", e.what());
        return 1;
    }
}
