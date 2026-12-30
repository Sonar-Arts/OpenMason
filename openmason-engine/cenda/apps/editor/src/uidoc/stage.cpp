#include "uidoc/stage.hpp"

#include "core/log.hpp"
#include "uidoc/picture.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>

namespace mason::editor::uidoc {

namespace {

constexpr std::size_t kRequests = 30;

// Dependency rows and embedded assets decide what ids lead to: another table needs another screen.
bool same_resolution(const author::Archive& a, const author::Archive& b) {
    return a.assets == b.assets && author::write_dependencies(a.dependencies) == author::write_dependencies(b.dependencies);
}

bool is_file(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

}  // namespace

Stage::Stage(const UiDocument& document, const ProjectContext& project, StageGame game, Clipboard clipboard)
    : doc_(document), project_(project), game_(std::move(game)), clipboard_(std::move(clipboard)) {}
Stage::~Stage() = default;

void Stage::set_mode(Mode mode) {
    if (mode == mode_) return;
    mode_ = mode;
    held_ = false;
    dispose();
    error_.clear();
    built_revision_.reset();
    requests_.clear();
    sync();
}

// --- Following the document ---------------------------------------------------------------------------------------

void Stage::sync() {
    // Up to date; or it cannot be shown as it is now, which only another edit or mode changes.
    if (built_revision_ == doc_.revision() && (screen_ || !error_.empty())) return;
    const ArchivePtr now = doc_.shared_archive();
    if (screen_ && built_from_ && !assets_stale_ && same_resolution(*built_from_, *now)) {
        try {
            screen_->reload(now);
            built_revision_ = doc_.revision();
            built_from_ = now;
            error_.clear();
            painted_.reset();
            return;
        } catch (const std::exception& e) {
            log_info("Showing a UI document anew: {}", reason(e));
        }
    }
    rebuild(now);
}

void Stage::rebuild(ArchivePtr now) {
    assets_stale_ = false;
    const std::vector<TexturePtr> kept = screen_ ? screen_->assets().textures() : std::vector<TexturePtr>();  // not decoded again
    dispose();
    try {
        ScreenOptions options{.sources = project_.sources(), .textures = project_.game().textures, .look = game_.look ? game_.look() : HostLook(), .clipboard = clipboard_};
        if (mode_ == Mode::preview) {
            options.fixtures = make_fixtures(*now);
            options.graph_debug = true;
            options.request = [this](const std::string& what) { request(what); };
        }
        const std::shared_ptr<Fixtures> fixtures = options.fixtures;
        screen_ = std::make_unique<Screen>(now, std::move(options));
        if (fixtures) activation_ = fixtures->activation(*now, screen_->assets());
        error_.clear();
    } catch (const std::exception& e) {
        error_ = reason(e);
        log_warning("UI editor cannot run {}: {}", doc_.title(), error_);
        dispose();
    }
    built_revision_ = doc_.revision();
    built_from_ = std::move(now);
    painted_.reset();
}

void Stage::dispose() {
    screen_.reset();
    activation_.clear();
    painted_.reset();
}

// The document's "<file>.fixture.json", else the one in it, else that of the game it is written against.
std::shared_ptr<Fixtures> Stage::make_fixtures(const author::Archive& a) const {
    if (!doc_.path().empty()) {
        fs::path beside = doc_.path();
        beside += ".fixture.json";
        if (const auto json = is_file(beside) ? read_file(beside) : std::nullopt) return Fixtures::parse(*json, to_utf8(beside.filename()), a.manifest);
    }
    if (!a.editor.contains(kFixtureEntry) && game_.fixture) {
        if (const auto of_game = game_.fixture(a)) return Fixtures::parse(of_game->json, of_game->name, a.manifest);
    }
    return Fixtures::of(a);
}

void Stage::request(const std::string& what) {
    requests_.push_back(what);
    if (requests_.size() > kRequests) requests_.erase(requests_.begin());
}

// --- Files of the project ---------------------------------------------------------------------------------------------

void Stage::assets_changed() {
    watched_.clear();
    painted_.reset();
    if (!screen_) return;
    const bool other = !screen_->assets().refresh().empty();
    const bool appeared = std::ranges::any_of(unresolved_, is_file);
    unresolved_.clear();
    if (other || appeared) {
        assets_stale_ = true;
        built_revision_.reset();
    }
}

void Stage::game_changed() {
    dispose();
    error_.clear();
    built_revision_.reset();
    watched_.clear();
    unresolved_.clear();
}

void Stage::watch_files(double seconds) {
    since_watch_ += seconds;
    const fs::path root = project_.root();
    if (since_watch_ < 1 || !screen_ || root.empty()) return;
    since_watch_ = 0;
    std::vector<fs::path> changed;
    Names found;
    for (const author::Asset& a : screen_->assets().found()) {
        found.insert(a.id);
        if (a.origin == ui::AssetOrigin::kProject) watch(root / author::path_from(a.location), changed);
    }
    // What is nowhere yet is watched where the project would find it, so that a file that appears shows.
    if (const auto project = project_.project()) {
        for (const author::Dependency& row : doc_.archive().dependencies.rows) {
            if (row.embedded() || found.contains(row.id)) continue;
            std::vector<std::string> places;
            if (row.source_hint) places.push_back(*row.source_hint);
            for (std::string& p : project->candidates(row.id, row.kind)) places.push_back(std::move(p));
            for (const std::string& p : places) {
                const fs::path file = (root / author::path_from(p)).lexically_normal();
                const fs::path inside = file.lexically_relative(root.lexically_normal());
                if (inside.empty() || *inside.begin() == "..") continue;
                unresolved_.insert(file);
                watch(file, changed);
            }
        }
    }
    if (!changed.empty() && on_files_changed) on_files_changed(changed);
}

void Stage::watch(const fs::path& file, std::vector<fs::path>& changed) {
    std::error_code ec;
    const auto written = fs::last_write_time(file, ec);
    const auto size = ec ? 0 : fs::file_size(file, ec);
    std::string stamp = ec ? "missing" : std::to_string(written.time_since_epoch().count()) + ":" + std::to_string(size);
    const auto [it, added] = watched_.try_emplace(file, stamp);
    if (added || it->second == stamp) return;
    it->second = std::move(stamp);
    changed.push_back(file);
}

// --- Only in the designer -----------------------------------------------------------------------------------------------

Names Stage::forced_states(std::string_view key) const {
    const auto it = forced_.find(key);
    return it == forced_.end() ? Names() : it->second;
}

void Stage::force_state(const std::string& key, const std::string& state, bool on) {
    Names& states = forced_[key];
    if (on) {
        states.insert(state);
    } else {
        states.erase(state);
        if (const Element e = screen_ ? screen_->find(key) : Element()) e.set_state(state, false);
    }
    if (states.empty()) forced_.erase(key);
    painted_.reset();
}

void Stage::clear_forced_states() {
    const auto all = forced_;
    for (const auto& [key, states] : all) for (const std::string& s : states) force_state(key, s, false);
}

void Stage::hide(Names keys) {
    if (hidden_ == keys) return;
    if (screen_) {
        for (const std::string& key : hidden_) {
            if (keys.contains(key)) continue;
            if (const Element e = screen_->find(key)) e.clear_style("visibility");
        }
    }
    hidden_ = std::move(keys);
    painted_.reset();
}

void Stage::apply_forced() {
    if (!screen_ || mode_ != Mode::design) return;
    for (const std::string& key : hidden_) {
        const Element e = screen_->find(key);
        if (e && e.layer_style("local", "visibility").is_null()) e.write_style("visibility", "hidden");
    }
    for (const auto& [key, states] : forced_) {
        const Element e = screen_->find(key);
        if (e) for (const std::string& s : states) e.set_state(s, true);
    }
}

// --- Frames ---------------------------------------------------------------------------------------------------------------

void Stage::step(double seconds) {
    sync();
    if (!screen_) return;
    if (mode_ == Mode::design) return screen_->advance_clock(seconds);  // sprites play there, too
    screen_->fixtures()->drain();
    screen_->tick(seconds);
    screen_->frame(seconds);
}

bool Stage::paint(int width, int height, float ui_scale, float pixel_ratio, double seconds, bool force, const Target& target) {
    sync();
    if (!screen_ || width < 1 || height < 1) return false;
    since_paint_ += seconds;
    if (!held_ || mode_ == Mode::design) step(seconds);
    watch_files(seconds);
    apply_forced();
    const Painted now{doc_.revision(), width, height, ui_scale, pixel_ratio};
    // Half a second shows what nobody reported. In between what the runtime marks, a picture that moves, and what it has yet to lay out: a clip the
    // Timeline poses. A pose that stays the same is no change.
    const bool dirty = mode_ == Mode::preview || force || painted_ != now || since_paint_ > 0.5 || !screen_->take_dirty_region().empty() || screen_->needs_update();
    if (!dirty) return true;
    painted_ = now;
    since_paint_ = 0;
    target(width, height, [&](mp_surface& surface) {
        clear(surface, kBackdrop);
        screen_->layout({static_cast<float>(width), static_cast<float>(height), ui_scale, pixel_ratio});
        screen_->paint(surface);
    });
    return true;
}

// --- Input of a preview ------------------------------------------------------------------------------------------------------

bool PreviewInput::pointer_move(float at_x, float at_y, bool over) const {
    if (over || screen.captured() || screen.dragging()) return screen.pointer_move(to_x(at_x), to_y(at_y));
    screen.pointer_leave();
    return false;
}

bool PreviewInput::pointer_button(float at_x, float at_y, bool over, int button, bool down, int mods) const {
    if (down) return over && screen.pointer_down(to_x(at_x), to_y(at_y), button, mods);
    return screen.pointer_up(to_x(at_x), to_y(at_y), button, mods);
}

bool PreviewInput::wheel(float at_x, float at_y, bool over, float dx, float dy, int mods) const {
    return over && screen.wheel(to_x(at_x), to_y(at_y), dx, dy, mods);
}

bool PreviewInput::wants_keyboard() const { return screen.focused() || screen.active_modal(); }

int layout_key(int glfw_key, const char* name) {
    if (name == nullptr || name[0] == '\0' || name[1] != '\0') return glfw_key;
    const int letter = std::toupper(static_cast<unsigned char>(name[0]));
    return letter >= 'A' && letter <= 'Z' ? letter : glfw_key;  // GLFW's codes of letters are those of ASCII
}

}  // namespace mason::editor::uidoc
