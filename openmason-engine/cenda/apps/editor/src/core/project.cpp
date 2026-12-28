#include "core/project.hpp"

#include "core/log.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <random>
#include <set>

namespace mason::editor {

namespace {

// The order the Java editor writes them in.
constexpr std::string_view kSections[] = {"version", "projectName", "createdAt", "lastSavedAt", "target", "camera", "viewport",
                                          "scene",   "uiEditor",    "transform", "model",       "ui",     "parts"};

bool older(std::string_view version, std::string_view than) {
    const auto next = [](std::string_view& s) {
        int n = 0;
        const auto r = std::from_chars(s.data(), s.data() + s.size(), n);
        const bool ok = r.ec == std::errc{} || s.empty();
        s.remove_prefix(static_cast<std::size_t>(r.ptr - s.data()));
        if (s.starts_with('.')) s.remove_prefix(1);
        return ok ? n : -1;
    };
    while (!version.empty() || !than.empty()) {
        const int a = next(version), b = next(than);
        if (a < 0 || b < 0) return false;
        if (a != b) return a < b;
    }
    return false;
}

float number(const Value& v, float fallback) { return static_cast<float>(v.as_number(static_cast<double>(fallback))); }

// The shortest decimal of the float ("0.1", not 0.10000000149), as the Java editor writes floats.
Value decimal(float f) {
    char buf[32];
    const auto end = std::to_chars(buf, buf + sizeof buf, f).ptr;
    double d = 0;
    std::from_chars(buf, end, d);
    return d;
}

std::string format_time(std::chrono::system_clock::time_point t) {
    const auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(t);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &seconds);
#else
    localtime_r(&seconds, &local);
#endif
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%S", &local);
    return std::format("{}.{:09}", buf, nanos % 1'000'000'000);
}

std::string modified(const fs::path& file) {
    std::error_code ec;
    const auto t = fs::last_write_time(file, ec);
    if (ec) return "1970-01-01T00:00:00";
    // The file clock's epoch is its own; the distance to now is not.
    const auto age = std::chrono::duration_cast<std::chrono::system_clock::duration>(fs::file_time_type::clock::now() - t);
    return format_time(std::chrono::system_clock::now() - age);
}

std::string random_id() {
    std::random_device random;
    std::string id;
    for (int i = 0; i < 4; ++i) id += std::format("{:08x}", random());
    for (const std::size_t at : {20u, 16u, 12u, 8u}) id.insert(at, "-");
    id[14] = '4';
    return id;
}

bool is_project(const fs::path& p) { return lower(to_utf8(p.extension())) == kProjectExtension; }

}  // namespace

std::optional<ProjectFile> ProjectFile::parse(std::string_view text, std::string* error) {
    auto json = parse_json(text, error);
    if (!json) return std::nullopt;
    if (!json->object() || json->object()->empty()) {
        if (error) *error = "not a project file";
        return std::nullopt;
    }
    ProjectFile f;
    f.json_ = std::move(*json);
    return f;
}

ProjectFile ProjectFile::create(std::string_view name, std::string_view target, std::string_view now) {
    ProjectFile f;
    f.json_.set("version", kVersion);
    f.set_name(name);
    f.json_.set("createdAt", now);
    f.json_.set("lastSavedAt", now);
    f.set_target(target);
    f.set_camera({"ARCBALL", 15, 25, -45, 45});  // the viewer's own start
    f.set_viewport({});
    Value transform;
    for (const char* key : {"positionX", "positionY", "positionZ", "rotationX", "rotationY", "rotationZ"}) transform.set(key, 0.0);
    for (const char* key : {"scaleX", "scaleY", "scaleZ"}) transform.set(key, 1.0);
    transform.set("gizmoEnabled", false);
    f.json_.set("transform", std::move(transform));
    f.set_model({}, {});
    f.json_.set("ui", Object{{"showModelBrowser", true}, {"showPropertyPanel", true}, {"showToolbar", true}});
    return f;
}

std::string ProjectFile::text() const {
    Value ordered{Object{}};
    for (const std::string_view key : kSections) {
        if (const Value* v = json_.find(key)) ordered.set(key, *v);
    }
    for (const auto& [key, v] : *json_.object()) {
        if (std::ranges::find(kSections, key) == std::end(kSections)) ordered.set(key, v);
    }
    return write_json(ordered);
}

std::string ProjectFile::target(std::string_view legacy) const {
    if (const Value* v = json_.find("target")) return v->as_string();
    return older(version(), "1.5") ? std::string(legacy) : std::string();
}

void ProjectFile::set_target(std::string_view id) {
    if (id.empty()) json_.erase("target");
    else json_.set("target", id);
}

CameraState ProjectFile::camera() const {
    const Value& c = json_["camera"];
    const CameraState d;
    return {c["mode"].as_string(d.mode), number(c["distance"], d.distance), number(c["pitch"], d.pitch), number(c["yaw"], d.yaw),
            number(c["fov"], d.fov)};
}

void ProjectFile::set_camera(const CameraState& c) {
    Value v = json_["camera"];
    v.set("mode", c.mode);
    v.set("distance", decimal(c.distance));
    v.set("pitch", decimal(c.pitch));
    v.set("yaw", decimal(c.yaw));
    v.set("fov", decimal(c.fov));
    json_.set("camera", std::move(v));
}

ViewportState ProjectFile::viewport() const {
    const Value& v = json_["viewport"];
    return {v["gridVisible"].as_bool(true), v["axesVisible"].as_bool(true), v["unrenderedMode"].as_bool(false)};
}

void ProjectFile::set_viewport(const ViewportState& s) {
    Value v = json_["viewport"];
    if (v.is_null()) v.set("viewModeIndex", 0), v.set("renderModeIndex", 0);
    v.set("gridVisible", s.grid);
    v.set("axesVisible", s.axes);
    v.set("unrenderedMode", s.unrendered);
    if (!v.find("showVertices")) {
        v.set("showVertices", false);
        v.set("showGizmo", true);
        v.set("gridSnappingEnabled", false);
        v.set("gridSnappingIncrement", 0.5);
    }
    json_.set("viewport", std::move(v));
}

std::string ProjectFile::model() const { return json_["model"]["modelFilePath"].as_string(); }

void ProjectFile::set_model(std::string_view stored_path, std::string_view model_name) {
    Value m = json_["model"];
    m.set("renderingMode", "BLOCK_MODEL");
    if (model_name.empty()) m.erase("modelName");
    else m.set("modelName", model_name);
    m.set("modelSource", stored_path.empty() ? "NONE" : "OMO_FILE");
    if (stored_path.empty()) m.erase("modelFilePath");
    else m.set("modelFilePath", stored_path);
    json_.set("model", std::move(m));
}

std::string timestamp_now() { return format_time(std::chrono::system_clock::now()); }

bool ProjectSession::open(const fs::path& file, std::string_view legacy_target, std::string* error) {
    const auto text = read_file(file);
    if (!text) {
        if (error) *error = "cannot read " + to_utf8(file);
        return false;
    }
    auto parsed = ProjectFile::parse(*text, error);
    if (!parsed) return false;
    path_ = normalized(file);
    file_ = std::move(*parsed);
    target_ = file_.target(legacy_target);
    dirty_ = false;
    return true;
}

bool ProjectSession::save(std::string* error) {
    file_.set_target(target_);
    file_.stamp(timestamp_now());
    if (!write_file(path_, file_.text(), error)) return false;
    dirty_ = false;
    return true;
}

bool ProjectSession::save_as(const fs::path& file, std::string_view name, std::string* error) {
    ProjectSession copy = *this;
    copy.path_ = normalized(file);
    if (!is_project(copy.path_)) copy.path_ += kProjectExtension;
    if (!is_open()) copy.file_ = ProjectFile::create(name, target_, timestamp_now());
    copy.file_.set_name(name);
    // A model stored relative to the old folder.
    if (const std::string model = file_.model(); is_open() && !model.empty()) {
        copy.file_.set_model(copy.relative(resolve(model)), file_.json()["model"]["modelName"].as_string());
    }
    if (!copy.save(error)) return false;
    *this = std::move(copy);
    return true;
}

void ProjectSession::set_target(std::string_view id) {
    if (id == target_) return;
    target_ = id;
    mark_dirty();
}

std::string ProjectSession::relative(const fs::path& file) const {
    const fs::path r = normalized(file).lexically_relative(root());
    return to_utf8(r.empty() ? normalized(file) : r);  // empty: another drive
}

fs::path ProjectSession::resolve(std::string_view stored) const {
    return stored.empty() ? fs::path{} : normalized(root() / from_utf8(stored));
}

const std::vector<ProjectEntry>& ProjectList::entries() {
    if (cached_) return *cached_;
    std::vector<ProjectEntry> out;
    std::set<fs::path> seen;
    const Array recent = recents();
    const auto recent_of = [&](const fs::path& p) -> const Value* {
        for (const Value& r : recent) {
            if (normalized(from_utf8(r["path"].as_string())) == p) return &r;
        }
        return nullptr;
    };
    const auto entry = [&](const Value& r, const fs::path& p) {
        std::error_code ec;
        out.push_back({r["name"].as_string("Untitled"), p, r["lastOpened"].as_string(), r["description"].as_string(),
                       !is_inside(p, base_), !fs::exists(p, ec)});
    };
    const auto found = [&](const fs::path& file) {
        const fs::path p = normalized(file);
        if (!is_project(p) || !seen.insert(p).second) return;
        if (const Value* r = recent_of(p)) entry(*r, p);
        else out.push_back({to_utf8(p.stem()), p, modified(p), {}, false, false});
    };
    const auto files_in = [&](const fs::path& folder, const auto& each) {
        std::error_code ec;
        for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
             it.increment(ec)) {
            each(*it);
        }
    };
    files_in(base_, [&](const fs::directory_entry& e) {
        std::error_code ec;
        if (e.is_directory(ec)) {
            files_in(e.path(), [&](const fs::directory_entry& f) {
                if (f.is_regular_file(ec)) found(f.path());
            });
        } else {
            found(e.path());
        }
    });
    for (const Value& r : recent) {
        const std::string path = r["path"].as_string();
        if (path.empty()) continue;
        const fs::path p = normalized(from_utf8(path));
        if (seen.insert(p).second) entry(r, p);
    }
    std::ranges::stable_sort(out, std::ranges::greater{}, &ProjectEntry::last_opened);
    return cached_.emplace(std::move(out));
}

std::vector<ProjectEntry> ProjectList::search(std::string_view text) {
    std::vector<ProjectEntry> out = entries();
    const std::string wanted = lower(text);
    std::erase_if(out, [&](const ProjectEntry& e) {
        return !lower(e.name).contains(wanted) && !lower(e.description).contains(wanted);
    });
    return out;
}

Array ProjectList::recents() const {
    const auto text = read_file(recents_file_);
    if (!text) return {};
    std::string error;
    const auto json = parse_json(*text, &error);
    if (!json || !json->array()) {
        log_warning("Recent projects not read: {}", error.empty() ? "not a list" : error);
        return {};
    }
    return *json->array();
}

void ProjectList::save_recents(Array list) {
    constexpr std::size_t kMax = 20;
    if (list.size() > kMax) list.resize(kMax);
    std::string error;
    if (!write_file(recents_file_, write_json(list), &error)) log_error("Recent projects not saved: {}", error);
    refresh();
}

void ProjectList::opened(const fs::path& project, std::string_view name) {
    const fs::path p = normalized(project);
    Array list = recents();
    Value entry;
    for (const Value& r : list) {
        if (normalized(from_utf8(r["path"].as_string())) == p) entry = r;
    }
    if (entry.is_null()) entry.set("id", random_id());
    entry.set("name", name);
    entry.set("path", to_utf8(p));
    entry.set("lastOpened", timestamp_now());
    if (!entry.find("description")) entry.set("description", "");
    if (!entry.find("sourceTemplate")) entry.set("sourceTemplate", "Default");
    std::erase_if(list, [&](const Value& r) { return normalized(from_utf8(r["path"].as_string())) == p; });
    list.insert(list.begin(), std::move(entry));
    save_recents(std::move(list));
}

void ProjectList::forget(const fs::path& project) {
    Array list = recents();
    if (std::erase_if(list, [&](const Value& r) { return normalized(from_utf8(r["path"].as_string())) == normalized(project); })) {
        save_recents(std::move(list));
    }
    refresh();
}

std::optional<fs::path> ProjectList::rename(const fs::path& project, std::string_view name, std::string* error) {
    const auto text = read_file(project);
    auto file = text ? ProjectFile::parse(*text, error) : std::nullopt;
    if (!file) {
        if (error && error->empty()) *error = "cannot read " + to_utf8(project);
        return std::nullopt;
    }
    fs::path target = project.parent_path() / from_utf8(safe_file_name(name) + std::string(kProjectExtension));
    std::error_code ec;
    if (target != project && fs::exists(target, ec) && !fs::equivalent(target, project, ec)) {
        if (error) *error = to_utf8(target.filename()) + " already exists";
        return std::nullopt;
    }
    file->set_name(name);
    if (!write_file(project, file->text(), error)) return std::nullopt;
    fs::rename(project, target, ec);
    if (ec) {
        if (error) *error = ec.message();
        return std::nullopt;
    }
    Array list = recents();
    for (Value& r : list) {
        if (normalized(from_utf8(r["path"].as_string())) != normalized(project)) continue;
        r.set("name", name);
        r.set("path", to_utf8(target));
    }
    save_recents(std::move(list));
    return target;
}

bool ProjectList::remove(const fs::path& project, std::string* error) {
    std::error_code ec;
    if (!is_project(project) || !fs::is_regular_file(project, ec) || !fs::remove(project, ec)) {
        if (error) *error = ec ? ec.message() : "not a project file";
        return false;
    }
    forget(project);
    return true;
}

std::string safe_file_name(std::string_view name) {
    std::string out(name);
    for (char& c : out) {
        if (std::string_view("\\/:*?\"<>|").contains(c) || static_cast<unsigned char>(c) < 32) c = '_';
    }
    const std::size_t first = out.find_first_not_of(' ');
    return first == std::string::npos ? "Untitled" : out.substr(first, out.find_last_not_of(' ') - first + 1);
}

}  // namespace mason::editor
