#include "uidoc/looks.hpp"

#include "core/log.hpp"
#include "plugin/lua_watchdog.hpp"

#if MASON_EDITOR_PAINT
#include "mason/paint.h"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <span>
#include <stdexcept>

namespace mason::editor::uidoc {

namespace {

constexpr std::size_t kMemory = 32u * 1024 * 1024;
constexpr auto kLongest = std::chrono::milliseconds(500);  // a call; what an editor can bear once

// `mason` for the script. A call of the canvas is one of the host with its name in front.
constexpr std::string_view kPrelude = R"lua(
local host, painters = __host, { surface = {}, symbol = {}, widget = {}, provider = {} }
__host, __cenda_traceback = nil, nil
mason = {
  time = function() return host("time") end,
  millis = function() return host("millis") end,
}
for kind, all in pairs(painters) do
  mason[kind] = function(name, paint, short)
    if type(name) ~= "string" or type(paint) ~= "function" then error("needs a name and a function", 2) end
    host("register", kind, name, short)
    all[name] = paint
  end
end
local canvas = setmetatable({}, { __index = function(all, call)
  local fn = function(...) return host(call, ...) end
  rawset(all, call, fn)
  return fn
end })
local element = { provider = function() host("element", "provider", "") end }
for _, what in ipairs { "prop", "custom", "state", "class" } do
  element[what] = function(name) return host("element", what, name) end
end
function __paint(kind, name, x, y, w, h, last)
  painters[kind][name](canvas, x, y, w, h, last, element)
end
)lua";

const std::string& kind_word(Looks::Kind k) {
    static const std::string kWords[] = {"surface", "symbol", "widget", "provider"};
    return kWords[static_cast<std::size_t>(k)];
}

#if MASON_EDITOR_PAINT

struct Free {
    void operator()(mp_object* o) const { mp_object_destroy(o); }
};
using Object = std::unique_ptr<mp_object, Free>;

struct Picture {
    struct Frame {
        TexturePtr image;
        int millis = 0;
        TexturePtr kept = {};  // over all those before it, whatever the file says of them; null: there are none
    };
    std::vector<Frame> frames;  // empty: there is no such picture
};

const std::uint8_t* raw(const std::string& s) { return reinterpret_cast<const std::uint8_t*>(s.data()); }

// As a decoder would have given it: Skia picks other pixels of a picture that is not premultiplied.
TexturePtr premultiplied(const cenda::omformat::RgbaImage& image) {
    const Object straight(mp_image_from_pixels(image.pixels.data(), image.width, image.height, image.width * int64_t{4}, MP_RGBA_UNPREMUL));
    std::vector<unsigned char> pixels(image.pixels.size());
    if (!straight || mp_image_read_pixels(straight.get(), MP_N32_PREMUL, pixels.data(), static_cast<int64_t>(pixels.size())) != MP_OK) return nullptr;
    mp_object* out = mp_image_from_pixels(pixels.data(), image.width, image.height, image.width * int64_t{4}, MP_N32_PREMUL);
    return out ? TexturePtr(new Texture{PaintObject(out), image.width, image.height}) : nullptr;
}

#endif

// The arguments of one call from the script, by position.
class Arguments {
public:
    Arguments(std::string_view call, std::span<const std::uint8_t> bytes, int count) : call_(call) {
        std::size_t at = 0;
        for (int i = 0; i < count; ++i) values_.push_back(ui::decode(bytes, at));
    }
    const ui::Value& at(std::size_t i) const {
        static const ui::Value none;
        return i < values_.size() ? values_[i] : none;
    }
    float number(std::size_t i) const {
        const double* n = at(i).number();
        if (!n) bad(i, "a number");
        return static_cast<float>(*n);
    }
    const std::string& text(std::size_t i) const {
        const std::string* s = at(i).string();
        if (!s) bad(i, "a text");
        return *s;
    }
    [[noreturn]] void bad(std::size_t i, std::string_view what) const {
        throw std::invalid_argument(call_ + ": argument " + std::to_string(i) + " must be " + std::string(what));
    }

    std::string call_;
    std::vector<ui::Value> values_;  // the call's name first
};

std::uint32_t color_of(const ui::Value& v, std::uint32_t none) {
    const double* n = v.number();
    return n ? static_cast<std::uint32_t>(static_cast<std::int64_t>(*n)) : none;
}
const ui::Value& field(const ui::Value& v, std::string_view key) {
    static const ui::Value none;
    const ui::Value* f = v.field(key);
    return f ? *f : none;
}
float number_in(const ui::Value& v, std::string_view key, float none) {
    const double* n = field(v, key).number();
    return n ? static_cast<float>(*n) : none;
}
std::uint32_t word_in(const ui::Value& v, std::string_view key, std::initializer_list<std::string_view> words) {
    const std::string* s = field(v, key).string();
    if (!s) return 0;
    const auto it = std::ranges::find(words, *s);
    if (it == words.end()) throw std::invalid_argument("a paint has no " + std::string(key) + " \"" + *s + "\"");
    return static_cast<std::uint32_t>(it - words.begin());
}

}  // namespace

struct Looks::State {
    State(std::string name, Files from) : file(std::move(name)), files(std::move(from)),
                                          owned(cl_state_new_seeded(kMemory, std::random_device{}()), cl_state_close), lua(owned.get()), buffer(4096) {
        if (!lua) throw std::runtime_error("no memory for a script");
        cl_set_host_buffer(lua, buffer.data(), static_cast<int32_t>(buffer.size()));
        check(cl_register_host_v(lua, 0, "__host", &State::upcall, static_cast<int64_t>(reinterpret_cast<intptr_t>(this))));
        check(cl_run(lua, kPrelude.data(), kPrelude.size(), "=mason", 0));
        paint = cl_ref_function(lua, 0, "__paint");
        check(cl_run(lua, "__paint = nil", 13, "=mason", 0));
        watchdog.emplace(lua, kLongest);
    }

    std::string file;
    Files files;
    std::function<Time()> now;
    std::vector<std::string> names[4];
    std::map<std::string, std::string, std::less<>> short_names[4];
    std::set<std::string> stopped;  // took too long
    const Task* task = nullptr;     // being painted; a widget may have its draw provider painted meanwhile
    mp_surface* surface = nullptr;
    int saves = 0;                  // the script's own
    std::recursive_mutex mutex;

    std::unique_ptr<cl_state, void (*)(cl_state*)> owned;
    cl_state* lua;
    std::vector<std::uint8_t> buffer;
    int32_t paint = 0;
    std::optional<LuaWatchdog> watchdog;

    void check(int32_t status) const {
        if (status == CL_ERR_DEADLINE) throw std::runtime_error(file + " took too long and was stopped");
        if (status != CL_OK) throw std::runtime_error(cl_last_error(lua));
    }

    static int32_t upcall(int64_t self, const std::uint8_t* arguments, int32_t length, int32_t count) {
        return reinterpret_cast<State*>(static_cast<intptr_t>(self))->serve({arguments, static_cast<std::size_t>(length)}, count);
    }

    // The result, or an error message, goes into the buffer. No exception may reach Lua.
    int32_t serve(std::span<const std::uint8_t> bytes, int32_t count) {
        std::vector<std::uint8_t> out;
        int32_t results = 1;
        try {
            std::size_t at = 0;
            const ui::Value name = count > 0 ? ui::decode(bytes, at) : ui::Value();
            const ui::Value result = call(Arguments(name.string() ? *name.string() : "", bytes, count));
            if (result.is_null()) results = 0;
            else ui::encode(result, out);
        } catch (const std::exception& e) {
            const std::string_view why = e.what();
            out.assign(why.begin(), why.end());
            out.push_back(0);
            results = -1;
        }
        if (out.size() > buffer.size()) {
            buffer.resize(out.size() * 2);
            cl_set_host_buffer(lua, buffer.data(), static_cast<int32_t>(buffer.size()));
        }
        if (!out.empty()) std::memcpy(buffer.data(), out.data(), out.size());
        return results;
    }

    ui::Value call(const Arguments& a) {
        if (a.call_ == "time") return now().seconds;
        if (a.call_ == "millis") return static_cast<double>(now().millis);
        if (a.call_ == "register") return add(a);
        if (!task) throw std::runtime_error(a.call_ + " is only there while something is painted");
        if (a.call_ == "element") return task->element ? task->element(a.text(1), a.text(2)) : ui::Value();
        return draw(a);
    }

    ui::Value add(const Arguments& a) {
        if (task) throw std::runtime_error("painters are named when the script is loaded");
        const std::string &kind = a.text(1), &name = a.text(2);
        std::size_t k = 0;
        while (kind_word(static_cast<Kind>(k)) != kind) ++k;
        if (!name.contains(':')) throw std::invalid_argument("what a game paints is namespaced: " + name);
        const auto place = std::ranges::lower_bound(names[k], name);
        if (place != names[k].end() && *place == name) throw std::invalid_argument(kind + " " + name + " is already there");
        names[k].insert(place, name);
        if (!a.at(3).is_null()) {
            const std::string& short_name = a.text(3);
            if (short_name.contains(':')) throw std::invalid_argument("a short name has no namespace: " + short_name);
            if (!short_names[k].emplace(short_name, name).second) throw std::invalid_argument(kind + " " + short_name + " is already there");
        }
        return {};
    }

#if MASON_EDITOR_PAINT
    std::map<std::string, Picture> pictures;
    std::map<float, Object> fonts;

    const Picture& picture(const std::string& path) {
        const auto [it, fresh] = pictures.try_emplace(path);
        if (fresh) {
            const auto bytes = files.read ? files.read(path) : std::nullopt;
            if (bytes) it->second = decoded(*bytes);
            if (it->second.frames.empty()) log_warning("{}: {} {}", file, path, bytes ? "is no picture" : "is not in the game's resources");
        }
        return it->second;
    }

    Picture decoded(const std::string& bytes) const {
        Picture p;
        const auto size = static_cast<int64_t>(bytes.size());
        const int frames = mp_frame_count(raw(bytes), size);
        const auto read_frames = [&] {
            cenda::omformat::RgbaImage kept;
            for (int i = 0; i < frames; ++i) {
                cenda::omformat::RgbaImage image;
                int millis = 0;
                mp_decode_frame(raw(bytes), size, i, MP_RGBA_UNPREMUL, &image.width, &image.height, &millis, nullptr, 0);
                image.pixels.resize(static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * 4);
                if (mp_decode_frame(raw(bytes), size, i, MP_RGBA_UNPREMUL, &image.width, &image.height, &millis, image.pixels.data(),
                                    static_cast<int64_t>(image.pixels.size())) != MP_OK) return;
                if (i == 0) kept = image;
                else cenda::omformat::blend_over(kept.pixels, image.pixels, 1);
                TexturePtr frame = premultiplied(image);
                if (!frame) return;
                p.frames.push_back({std::move(frame), millis, i == 0 ? nullptr : premultiplied(kept)});
            }
        };
        if (frames > 1) read_frames();
        else if (TexturePtr t = texture_from(author::Bytes(bytes), files.textures)) p.frames.push_back({std::move(t), 0});
        else read_frames();
        return p;
    }

    const mp_object* font(float size) {
        Object& f = fonts[size];
        const Typeface face = files.font ? files.font : tool_typeface();
        if (!f && face) f.reset(mp_font_create(face->get(), size));
        return f.get();
    }

    // A colour, or {color, alpha, stroke, cap, join, aa, image, smooth, radial, tint}, with the objects it refers to.
    struct Ink {
        mp_paint paint{0xFF000000, 1, 0, MP_PAINT_AA, nullptr, nullptr, nullptr};
        Object shader, filter;
        bool nothing = false;  // its picture is missing
    };
    Ink ink(const ui::Value& v) {
        Ink out;
        mp_paint& p = out.paint;
        p.argb = color_of(v.number() ? v : field(v, "color"), 0xFF000000);
        p.alpha = number_in(v, "alpha", static_cast<float>(p.argb >> 24) * (1 / 255.0f));
        if (!v.object()) return out;
        if (const bool* aa = field(v, "aa").boolean(); aa && !*aa) p.flags = 0;
        if (const double* stroke = field(v, "stroke").number()) {
            p.stroke_width = static_cast<float>(*stroke);
            p.flags |= MP_PAINT_STROKE;
        }
        p.flags |= word_in(v, "cap", {"butt", "round", "square"}) << MP_PAINT_CAP_SHIFT;
        p.flags |= word_in(v, "join", {"miter", "round", "bevel"}) << MP_PAINT_JOIN_SHIFT;
        if (const std::string* image = field(v, "image").string()) {
            const Picture& tile = picture(*image);
            out.nothing = tile.frames.empty();
            if (!out.nothing) out.shader.reset(mp_shader_image(tile.frames.front().image->image.get(), 1, 1, field(v, "smooth").is_true() ? 1 : 0, nullptr));
        } else if (const ui::Value& radial = field(v, "radial"); radial.object()) {
            std::vector<std::uint32_t> colors;
            std::vector<float> stops;
            if (const auto* list = field(radial, "colors").array()) for (const ui::Value& c : *list) colors.push_back(color_of(c, 0));
            if (const auto* list = field(radial, "stops").array()) for (const ui::Value& s : *list) stops.push_back(s.number() ? static_cast<float>(*s.number()) : 0);
            if (colors.empty() || colors.size() != stops.size()) throw std::invalid_argument("a radial paint needs as many stops as colors");
            out.shader.reset(mp_shader_radial(number_in(radial, "x", 0), number_in(radial, "y", 0), number_in(radial, "r", 1), colors.data(), stops.data(),
                                              static_cast<int32_t>(colors.size())));
        }
        if (const ui::Value& tint = field(v, "tint"); tint.number()) out.filter.reset(mp_color_filter_modulate(color_of(tint, 0)));
        p.shader = out.shader.get();
        p.color_filter = out.filter.get();
        return out;
    }

    // {"M", x, y, "L", x, y, .., "Z"}: numbers behind a letter go on with it, those behind an M with lines.
    static Object path(const ui::Value& v) {
        const auto* list = v.array();
        if (!list) throw std::invalid_argument("a path is a list of letters and numbers");
        std::string verbs;
        std::vector<float> points;
        char verb = 'M';
        for (std::size_t i = 0; i < list->size();) {
            const ui::Value& e = (*list)[i];
            if (const std::string* letter = e.string()) {
                if (*letter != "M" && *letter != "L" && *letter != "Z") throw std::invalid_argument("a path has no \"" + *letter + "\"");
                verb = letter->front();
                if (verb == 'Z') verbs += 'Z';
                ++i;
                continue;
            }
            if (verb == 'Z' || i + 1 >= list->size() || !e.number() || !(*list)[i + 1].number()) throw std::invalid_argument("a path needs pairs of numbers");
            verbs += verb;
            points.push_back(static_cast<float>(*e.number()));
            points.push_back(static_cast<float>(*(*list)[i + 1].number()));
            verb = 'L';
            i += 2;
        }
        return Object(mp_path_create(reinterpret_cast<const std::uint8_t*>(verbs.data()), static_cast<int32_t>(verbs.size()), points.data(),
                                     static_cast<int32_t>(points.size())));
    }

    // One number for all corners, or four: top left, top right, bottom right, bottom left.
    static std::array<float, 4> radii(const Arguments& a, std::size_t i) {
        const auto* four = a.at(i).array();
        if (!four) return {a.number(i), a.number(i), a.number(i), a.number(i)};
        std::array<float, 4> out{};
        if (four->size() != 4) a.bad(i, "a number or four");
        for (std::size_t k = 0; k < 4; ++k) {
            if (!(*four)[k].number()) a.bad(i, "a number or four");
            out[k] = static_cast<float>(*(*four)[k].number());
        }
        return out;
    }

    ui::Value draw(const Arguments& a) {
        const std::string& call = a.call_;
        // x, y, width, height from argument 1 on, as left, top, right, bottom.
        const auto box = [&] { return std::array{a.number(1), a.number(2), a.number(1) + a.number(3), a.number(2) + a.number(4)}; };
        if (call == "rect") {
            const auto r = box();
            if (const Ink i = ink(a.at(5)); !i.nothing) mp_draw_rect(surface, r[0], r[1], r[2], r[3], &i.paint);
        } else if (call == "round") {
            if (const Ink i = ink(a.at(6)); !i.nothing) mp_draw_rrect(surface, box().data(), radii(a, 5).data(), &i.paint);
        } else if (call == "circle") {
            if (const Ink i = ink(a.at(4)); !i.nothing) mp_draw_circle(surface, a.number(1), a.number(2), a.number(3), &i.paint);
        } else if (call == "line") {
            if (const Ink i = ink(a.at(5)); !i.nothing) mp_draw_line(surface, a.number(1), a.number(2), a.number(3), a.number(4), &i.paint);
        } else if (call == "arc") {
            const auto r = box();
            if (const Ink i = ink(a.at(7)); !i.nothing) mp_draw_arc(surface, r[0], r[1], r[2], r[3], a.number(5), a.number(6), 0, &i.paint);
        } else if (call == "path") {
            const Object p = path(a.at(1));
            if (const Ink i = ink(a.at(2)); p && !i.nothing) mp_draw_path(surface, p.get(), &i.paint);
        } else if (call == "stone") {
            const float at[4] = {a.number(1), a.number(2), a.number(3), a.number(4)};
            static constexpr std::string_view kColors[] = {"fill", "border", "highlight", "shadow", "drop", "dark", "light"};
            std::uint32_t colors[7];
            for (std::size_t i = 0; i < 7; ++i) colors[i] = color_of(field(a.at(6), kColors[i]), 0);
            mp_draw_stone(surface, at, a.number(5), colors);
        } else if (call == "image") {
            const Picture& p = picture(a.text(1));
            const float w = a.number(4), h = a.number(5), to[4] = {a.number(2), a.number(3), a.number(2) + w, a.number(3) + h};
            const ui::Value& how = a.at(6);
            const auto frame = static_cast<std::size_t>(std::max(0.0f, number_in(how, "frame", 0)));
            if (frame >= p.frames.size() || !(w > 0) || !(h > 0)) return {};
            const Picture::Frame& f = p.frames[frame];
            const Texture& t = f.kept && field(how, "kept").is_true() ? *f.kept : *f.image;
            std::array<float, 4> from{0, 0, static_cast<float>(t.width), static_cast<float>(t.height)};
            if (const auto* part = field(how, "part").array()) {
                if (part->size() != 4 || !std::ranges::all_of(*part, [](const ui::Value& v) { return v.number() != nullptr; })) a.bad(6, "with a part of four numbers");
                for (std::size_t i = 0; i < 4; ++i) from[i] = static_cast<float>(*(*part)[i].number());
                from[2] += from[0];
                from[3] += from[1];
            }
            const Ink i = ink(how);
            mp_draw_image(surface, t.image.get(), from.data(), to, field(how, "smooth").is_true() ? 1 : 0, &i.paint);
        } else if (call == "image_size") {
            const Picture& p = picture(a.text(1));
            return p.frames.empty() ? ui::Value() : ui::Value(ui::Array{p.frames.front().image->width, p.frames.front().image->height});
        } else if (call == "frames") {
            ui::Array out;
            for (const Picture::Frame& f : picture(a.text(1)).frames) out.push_back(f.millis);
            return out;
        } else if (call == "text") {
            const std::string& text = a.text(1);
            const mp_object* f = font(a.number(4));
            if (!f) return {};
            float x = a.number(2);
            if (!a.at(6).is_null()) {
                const std::string& align = a.text(6);
                if (align != "left") x -= mp_font_measure(f, text.data(), static_cast<int32_t>(text.size())) / (align == "center" ? 2.0f : 1.0f);
            }
            const Ink i = ink(a.at(5));
            mp_draw_text(surface, text.data(), static_cast<int32_t>(text.size()), x, a.number(3), f, &i.paint);
        } else if (call == "text_width") {
            const mp_object* f = font(a.number(2));
            return f ? static_cast<double>(mp_font_measure(f, a.text(1).data(), static_cast<int32_t>(a.text(1).size()))) : 0.0;
        } else if (call == "save") {
            mp_save(surface);
            ++saves;
        } else if (call == "restore") {
            if (saves == 0) throw std::runtime_error("restore without a save");
            mp_restore_to(surface, mp_save_count(surface) - 1);
            --saves;
        } else if (call == "translate") {
            mp_translate(surface, a.number(1), a.number(2));
        } else if (call == "scale") {
            mp_scale(surface, a.number(1), a.number(2));
        } else if (call == "rotate") {
            mp_rotate(surface, a.number(1));
        } else if (call == "clip") {
            const auto r = box();
            mp_clip_rect(surface, r[0], r[1], r[2], r[3], a.at(5).is_true() ? 1 : 0);
        } else if (call == "clip_round") {
            mp_clip_rrect(surface, box().data(), radii(a, 5).data(), a.at(6).is_true() ? 1 : 0);
        } else if (call == "clip_path") {
            if (const Object p = path(a.at(1))) mp_clip_path(surface, p.get(), a.at(2).is_true() ? 1 : 0);
        } else {
            throw std::invalid_argument("the canvas has no " + call);
        }
        return {};
    }
#else
    ui::Value draw(const Arguments&) { return {}; }  // paint() does not get here
#endif
};

Looks::Looks(const std::string& script, std::string file, Files files) : state_(std::make_unique<State>(std::move(file), std::move(files))) {
    state_->now = [this, start = std::chrono::steady_clock::now()] {
        if (time) return time();
        using namespace std::chrono;
        return Time{duration<double>(steady_clock::now() - start).count(), duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count()};
    };
    state_->check(cl_run(state_->lua, script.data(), script.size(), ("@" + state_->file).c_str(), 0));
}

Looks::~Looks() = default;

const std::vector<std::string>& Looks::names(Kind kind) const { return state_->names[static_cast<std::size_t>(kind)]; }

bool Looks::paints(Kind kind, std::string_view name) const {
    const auto k = static_cast<std::size_t>(kind);
    return std::ranges::binary_search(state_->names[k], name) || state_->short_names[k].contains(name);
}

bool Looks::paint([[maybe_unused]] mp_surface& surface, const Task& task) {
    if (!paints(task.kind, task.name)) return false;
#if MASON_EDITOR_PAINT
    State& s = *state_;
    const std::scoped_lock lock(s.mutex);
    const auto& short_names = s.short_names[static_cast<std::size_t>(task.kind)];
    const auto full = short_names.find(task.name);
    const std::string name = full == short_names.end() ? std::string(task.name) : full->second;
    const std::string mark = kind_word(task.kind) + " " + name;
    if (s.stopped.contains(mark)) throw std::runtime_error(s.file + " took too long and was stopped");

    // As it was, however this ends.
    const struct Before {
        State& s;
        mp_surface& surface;
        const Task* task;
        mp_surface* outer;
        int saves, count;
        ~Before() {
            s.task = task;
            s.surface = outer;
            s.saves = saves;
            mp_restore_to(&surface, count);
        }
    } before{s, surface, s.task, s.surface, s.saves, mp_save(&surface)};
    s.task = &task;
    s.surface = &surface;
    s.saves = 0;
    const auto run = [&](float offset, double last) {
        std::vector<std::uint8_t> bytes;
        for (const std::string& text : {kind_word(task.kind), name}) ui::encode(text, bytes);
        for (const float f : {task.box.x + offset, task.box.y + offset, task.box.width, task.box.height}) ui::encode(static_cast<double>(f), bytes);
        ui::encode(last, bytes);
        const std::uint8_t* out = nullptr;
        int32_t length = 0, count = 0;
        const int32_t status = cl_call_v(s.lua, s.paint, bytes.data(), static_cast<int32_t>(bytes.size()), 7, 0, &out, &length, &count);
        if (status == CL_ERR_DEADLINE) s.stopped.insert(mark);
        s.check(status);
    };
    if (task.kind != Kind::symbol) {
        run(0, static_cast<double>(task.scale));
    } else {
        if (task.shadow != 0) run(1, task.shadow);
        run(0, task.color);
    }
#endif
    return true;
}

}  // namespace mason::editor::uidoc
