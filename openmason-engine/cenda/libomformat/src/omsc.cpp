#include "omformat/omsc.hpp"

#include "json_util.hpp"
#include "mason/sha256.hpp"
#include "omo_json.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <limits>
#include <set>

namespace cenda::omformat::omsc {

namespace {

constexpr std::string_view kManifest = "manifest.json", kModels = "models/", kModel = "model.omo";
constexpr std::size_t kIdLength = 16;  // of the checksum

[[noreturn]] void fail(const std::string& message) { throw format_error(".omsc: " + message); }

bool blank(std::string_view s) { return s.find_first_not_of(" \t\r\n\f\v") == std::string_view::npos; }

std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// ---- What a member says. The Java editor's reader (Jackson) took a number for a text and a text for a number, and so does this one. ----

yyjson_val* member(yyjson_val* object, const char* name) {
    yyjson_val* const v = yyjson_obj_get(object, name);
    return v && !yyjson_is_null(v) ? v : nullptr;
}

std::optional<std::string> text(yyjson_val* object, const char* name) {
    yyjson_val* const v = member(object, name);
    if (!v) return std::nullopt;
    if (yyjson_is_str(v)) return std::string(yyjson_get_str(v), yyjson_get_len(v));
    if (yyjson_is_ctn(v)) return std::string();
    jackson::Writer w(false);
    w.value(v);
    return w.take();
}

double number(yyjson_val* object, const char* name, double otherwise) {
    yyjson_val* const v = member(object, name);
    if (!v) return otherwise;
    if (yyjson_is_num(v)) return yyjson_get_num(v);
    double out = 0;
    if (yyjson_is_str(v)) {
        const std::string_view s(yyjson_get_str(v), yyjson_get_len(v));
        if (s == "NaN") return std::numeric_limits<double>::quiet_NaN();
        if (s == "Infinity") return std::numeric_limits<double>::infinity();
        if (s == "-Infinity") return -std::numeric_limits<double>::infinity();
        std::from_chars(s.data(), s.data() + s.size(), out);
    }
    return out;
}

float real(yyjson_val* object, const char* name, float otherwise) { return static_cast<float>(number(object, name, otherwise)); }

std::int64_t whole(yyjson_val* object, const char* name, std::int64_t otherwise) {
    const double v = number(object, name, static_cast<double>(otherwise));
    return v >= -9e15 && v <= 9e15 ? static_cast<std::int64_t>(v) : otherwise;
}

std::int32_t small(yyjson_val* object, const char* name) {
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(whole(object, name, 0), std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max()));
}

bool flag(yyjson_val* object, const char* name, bool otherwise) {
    yyjson_val* const v = member(object, name);
    if (!v) return otherwise;
    if (yyjson_is_num(v)) return yyjson_get_num(v) != 0;
    return yyjson_is_true(v) || (yyjson_is_str(v) && yyjson_equals_str(v, "true"));
}

Transform transform(yyjson_val* v) {
    Transform t;
    if (!v) return t;
    t.position = {real(v, "posX", 0), real(v, "posY", 0), real(v, "posZ", 0)};
    t.rotation = {real(v, "rotX", 0), real(v, "rotY", 0), real(v, "rotZ", 0)};
    t.scale = {real(v, "scaleX", 1), real(v, "scaleY", 1), real(v, "scaleZ", 1)};
    return t;
}

void check(const Document& d) {
    std::set<std::string_view> models, instances;
    for (const ModelRef& m : d.models) {
        if (blank(m.id)) fail("a model has no id");
        if (!models.insert(m.id).second) fail("two models have the id " + m.id);
    }
    for (const Instance& i : d.instances) {
        if (blank(i.id)) fail("an instance has no id");
        if (!instances.insert(i.id).second) fail("two instances have the id " + i.id);
        if (!models.contains(i.model)) fail("instance " + i.id + " is of a model that is not listed: " + i.model);
    }
}

constexpr std::string_view kKnown[] = {"version", "sceneName", "author", "description", "createdAt", "lastSavedAt", "models", "instances", "camera", "viewport"};

// ---- And writing it, in the order the Java editor did. ----

void put(jackson::Writer& w, std::string_view name, const std::optional<std::string>& v) {
    w.key(name);
    if (v) w.string(*v);
    else w.null();
}

void put_model(jackson::Writer& w, const ModelRef& m) {
    w.begin_object();
    w.field("modelId", m.id);
    put(w, "path", m.path);
    put(w, "sourceName", m.source_name);
    w.field("file", m.file);
    w.field("checksum", m.checksum);
    w.field_int("size", m.size);
    w.end_object();
}

void put_axes(jackson::Writer& w, const char* what, const std::array<float, 3>& v) {
    constexpr const char* axes[] = {"X", "Y", "Z"};
    for (std::size_t i = 0; i < 3; ++i) w.field_float(std::string(what) + axes[i], v[i]);
}

void put_instance(jackson::Writer& w, const Instance& i) {
    w.begin_object();
    w.field("id", i.id);
    w.field("name", i.name);
    w.field("modelId", i.model);
    w.key("transform");
    if (i.placed == Transform{}) {
        w.null();  // read as what it is
    } else {
        w.begin_object();
        put_axes(w, "pos", i.placed.position);
        put_axes(w, "rot", i.placed.rotation);
        put_axes(w, "scale", i.placed.scale);
        w.end_object();
    }
    w.field_bool("visible", i.visible);
    w.field_bool("locked", i.locked);
    w.end_object();
}

void put_camera(jackson::Writer& w, const Camera& c) {
    w.begin_object();
    w.field("mode", c.mode);
    w.field_float("distance", c.distance);
    w.field_float("pitch", c.pitch);
    w.field_float("yaw", c.yaw);
    w.field_float("fov", c.fov);
    put_axes(w, "target", c.target);
    w.end_object();
}

void put_view(jackson::Writer& w, const View& v) {
    w.begin_object();
    w.field_int("viewModeIndex", v.view_mode);
    w.field_int("renderModeIndex", v.render_mode);
    w.field_bool("gridVisible", v.grid);
    w.field_bool("axesVisible", v.axes);
    w.field_bool("unrenderedMode", v.unrendered);
    w.field_bool("showVertices", v.vertices);
    w.field_bool("showGizmo", v.gizmo);
    w.field_bool("gridSnappingEnabled", v.snap);
    w.field_float("gridSnappingIncrement", v.snap_step);
    w.end_object();
}

std::string entry_of(std::string_view id) { return std::string(kModels) + std::string(id) + "/" + std::string(kModel); }

}  // namespace

const ModelRef* Document::model(std::string_view id) const {
    const auto it = std::ranges::find(models, id, &ModelRef::id);
    return it == models.end() ? nullptr : &*it;
}

std::string checksum(std::span<const std::byte> data) { return mason::sha256({reinterpret_cast<const char*>(data.data()), data.size()}); }

Document read_manifest(std::string_view text_) {
    yyjson_read_err error{};
    const json::DocPtr doc(yyjson_read_opts(const_cast<char*>(text_.data()), text_.size(), YYJSON_READ_NOFLAG, nullptr, &error));
    if (!doc) fail("its manifest is no JSON: " + std::string(error.msg ? error.msg : "?") + " at byte " + std::to_string(error.pos));
    yyjson_val* const root = yyjson_doc_get_root(doc.get());
    if (!yyjson_is_obj(root)) fail("its manifest is no JSON object");

    Document d;
    d.crlf = text_.find("\r\n") != std::string_view::npos;
    d.version = text(root, "version").value_or(std::string(kVersion));
    if (blank(d.version)) d.version = kVersion;
    d.name = text(root, "sceneName").value_or(std::string(kUntitled));
    if (blank(d.name)) d.name = kUntitled;
    d.author = text(root, "author");
    d.description = text(root, "description");
    d.created = text(root, "createdAt");
    d.saved = text(root, "lastSavedAt");

    std::size_t at = 0, count = 0;
    yyjson_val* v = nullptr;
    if (yyjson_val* const models = yyjson_obj_get(root, "models"); yyjson_is_arr(models)) {
        yyjson_arr_foreach(models, at, count, v) {
            ModelRef m;
            m.id = text(v, "modelId").value_or("");
            m.path = text(v, "path");
            m.source_name = text(v, "sourceName");
            m.file = text(v, "file").value_or("");
            if (blank(m.file)) fail("model " + m.id + " names no file");
            m.checksum = text(v, "checksum").value_or("");
            m.size = whole(v, "size", 0);
            d.models.push_back(std::move(m));
        }
    }
    if (yyjson_val* const instances = yyjson_obj_get(root, "instances"); yyjson_is_arr(instances)) {
        yyjson_arr_foreach(instances, at, count, v) {
            Instance i;
            i.id = text(v, "id").value_or("");
            i.name = text(v, "name").value_or("");
            if (blank(i.name)) i.name = "Instance";
            i.model = text(v, "modelId").value_or("");
            i.placed = transform(member(v, "transform"));
            i.visible = flag(v, "visible", true);
            i.locked = flag(v, "locked", false);
            d.instances.push_back(std::move(i));
        }
    }
    if (yyjson_val* const c = member(root, "camera")) {
        Camera camera;
        camera.mode = text(c, "mode").value_or("");
        if (blank(camera.mode)) camera.mode = "ARCBALL";
        camera.distance = real(c, "distance", camera.distance);
        camera.pitch = real(c, "pitch", camera.pitch);
        camera.yaw = real(c, "yaw", camera.yaw);
        camera.fov = real(c, "fov", camera.fov);
        camera.target = {real(c, "targetX", 0), real(c, "targetY", 0), real(c, "targetZ", 0)};
        d.camera = std::move(camera);
    }
    if (yyjson_val* const s = member(root, "viewport")) {
        View view;
        view.view_mode = small(s, "viewModeIndex");
        view.render_mode = small(s, "renderModeIndex");
        view.grid = flag(s, "gridVisible", view.grid);
        view.axes = flag(s, "axesVisible", view.axes);
        view.unrendered = flag(s, "unrenderedMode", view.unrendered);
        view.vertices = flag(s, "showVertices", view.vertices);
        view.gizmo = flag(s, "showGizmo", view.gizmo);
        view.snap = flag(s, "gridSnappingEnabled", view.snap);
        view.snap_step = real(s, "gridSnappingIncrement", view.snap_step);
        d.view = view;
    }
    yyjson_val* key = nullptr;
    yyjson_obj_foreach(root, at, count, key, v) {
        const std::string_view name(yyjson_get_str(key), yyjson_get_len(key));
        if (std::ranges::contains(kKnown, name)) continue;
        std::size_t length = 0;
        const json::CharPtr out(yyjson_val_write(v, YYJSON_WRITE_NOFLAG, &length));
        if (out) d.unknown.emplace_back(name, std::string(out.get(), length));
    }
    check(d);
    return d;
}

std::string write_manifest(const Document& d) {
    check(d);
    jackson::Writer w(d.crlf, 1024 + d.instances.size() * 512);
    w.begin_object();
    w.field("version", d.version);
    w.field("sceneName", d.name);
    put(w, "author", d.author);
    put(w, "description", d.description);
    put(w, "createdAt", d.created);
    put(w, "lastSavedAt", d.saved);
    w.key("models");
    w.begin_array();
    for (const ModelRef& m : d.models) put_model(w, m);
    w.end_array();
    w.key("instances");
    w.begin_array();
    for (const Instance& i : d.instances) put_instance(w, i);
    w.end_array();
    w.key("camera");
    if (d.camera) put_camera(w, *d.camera);
    else w.null();
    w.key("viewport");
    if (d.view) put_view(w, *d.view);
    else w.null();
    for (const auto& [name, value] : d.unknown) {
        const json::DocPtr doc(yyjson_read_opts(const_cast<char*>(value.data()), value.size(), YYJSON_READ_NUMBER_AS_RAW, nullptr, nullptr));
        if (!doc) continue;
        w.key(name);
        w.value(yyjson_doc_get_root(doc.get()));
    }
    w.end_object();
    return w.take();
}

Scene read(std::span<const std::byte> archive) {
    Scene scene;
    std::map<std::string, std::vector<std::byte>, std::less<>> models;  // by entry
    bool found = false;
    for (ZipEntry& e : read_zip(archive)) {
        if (e.name == kManifest) {
            scene.document = read_manifest({reinterpret_cast<const char*>(e.data.data()), e.data.size()});
            found = true;
        } else if (e.name.starts_with(kModels) && e.name.ends_with(kModel)) {
            models[e.name] = std::move(e.data);
        } else {
            scene.unknown.push_back(std::move(e));
        }
    }
    if (!found) fail("there is no " + std::string(kManifest) + " in it");
    for (const ModelRef& m : scene.document.models) {
        const auto it = models.find(m.file);
        const std::string name = m.source_name.value_or(m.id);
        if (it == models.end()) {
            // Its own file may still be there.
            scene.warnings.push_back("there is no copy of " + name + " in it");
            continue;
        }
        if (!blank(m.checksum) && lower(m.checksum) != checksum(it->second)) scene.warnings.push_back("the copy of " + name + " is not the one that was saved");
        scene.models[m.id] = it->second;
    }
    return scene;
}

std::vector<std::byte> write(const Scene& scene) {
    Document d = scene.document;
    d.version = kVersion;
    d.models.clear();
    std::map<std::string, std::string, std::less<>> ids;  // in the file, by those of the scene
    std::vector<ZipEntry> entries(1);
    for (const ModelRef& m : scene.document.models) {
        const auto bytes = scene.models.find(m.id);
        if (bytes == scene.models.end()) {
            ids[m.id] = m.id;
            if (!d.model(m.id)) d.models.push_back(m);
            continue;
        }
        const std::string sum = checksum(bytes->second), id = sum.substr(0, kIdLength);
        ids[m.id] = id;
        const auto same = std::ranges::find(d.models, id, &ModelRef::id);
        if (same != d.models.end() && same->checksum == sum && same->size > 0 && std::ranges::contains(entries, same->file, &ZipEntry::name)) continue;
        ModelRef to{id, m.path, m.source_name, entry_of(id), sum, static_cast<std::int64_t>(bytes->second.size())};
        entries.push_back({to.file, bytes->second, true});
        if (same != d.models.end()) *same = std::move(to);  // it was listed without them
        else d.models.push_back(std::move(to));
    }
    for (Instance& i : d.instances) {
        const auto id = ids.find(i.model);
        if (id == ids.end()) fail("instance " + i.id + " is of a model that is not listed: " + i.model);
        i.model = id->second;
    }
    const std::string manifest = write_manifest(d);
    const auto* const from = reinterpret_cast<const std::byte*>(manifest.data());
    entries.front() = {std::string(kManifest), {from, from + manifest.size()}};
    entries.insert(entries.end(), scene.unknown.begin(), scene.unknown.end());
    return write_zip(entries);
}

}  // namespace cenda::omformat::omsc
