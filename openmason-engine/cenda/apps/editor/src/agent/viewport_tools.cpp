#include "agent/args.hpp"
#include "agent/json_text.hpp"
#include "agent/model_desk.hpp"
#include "agent/services.hpp"
#include "agent/skin_shapes.hpp"
#include "agent/ui_picture.hpp"
#include "agent/view_framing.hpp"
#include "agent/view_previews.hpp"
#include "agent/view_shapes.hpp"
#include "agent/view_sheet.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace mason::editor::agent {

namespace {

constexpr const char* kNothingOpen = "No model is open — model_new or model_open first";
constexpr float kMargin = 1.15f, kLeastMargin = 0.1f, kMostMargin = 50;
constexpr float kAroundPoint = 0.25f, kAroundBone = 0.05f;

std::optional<bool> flag_of(const Value& args, std::string_view key) {
    const Value& v = args[key];
    if (v.is_null()) return std::nullopt;
    if (!v.boolean()) throw Refusal(std::string(key) + " must be true or false");
    return *v.boolean();
}

std::optional<float> float_of(const Value& args, std::string_view key) {
    const auto n = number_of(args, key);
    return n ? std::optional(static_cast<float>(*n)) : std::nullopt;
}

Value four_places(float v) { return exact(rounded(v, 10000)); }
Value four_places(const Vec3& v) {
    Array out;
    for (const float c : v) out.push_back(four_places(c));
    return out;
}

// What was asked for and is not what came of it.
class Clamped {
public:
    void note(const char* field, const std::optional<float>& asked, float is) {
        if (asked && std::abs(*asked - is) > 1e-4f) fields_.emplace_back(field);
    }
    void add_to(Fields& out) {
        if (!fields_.empty()) out.add("clamped", std::move(fields_));
    }

private:
    Array fields_;
};

class Views {
public:
    explicit Views(const Services& s) : main_(s.main), models_(s.models), desk_(s.view), animation_(PreviewView::Of::animation, s), graph_(PreviewView::Of::graph, s) {}

    // ---- The camera

    Reply camera() {
        return main_.run([&]() -> Reply { return described(eye()); });
    }

    Reply set_camera(const Value& args) {
        const auto target = vec3_of(args, "target");
        auto distance = float_of(args, "distance"), yaw = float_of(args, "yaw"), pitch = float_of(args, "pitch");
        const auto fov = float_of(args, "fov");
        const auto from = vec3_of(args, "eye");
        if (from && (distance || yaw || pitch)) throw Refusal("eye sets distance/yaw/pitch itself; pass either eye (+ target) or distance/yaw/pitch");
        return main_.run([&]() -> Reply {
            Camera& c = orbiting();
            const Vec3 to = target.value_or(c.target());
            if (from) {
                const Orbit o = orbit_from(*from, to);
                distance = o.distance, yaw = o.yaw, pitch = o.pitch;
            }
            c.set_target(to);
            c.set(distance.value_or(c.distance()), pitch.value_or(c.pitch()), yaw.value_or(c.yaw()), fov.value_or(c.fov()));
            Clamped clamped;
            clamped.note("distance", distance, c.distance()), clamped.note("pitch", pitch, c.pitch()), clamped.note("fov", fov, c.fov());
            Fields out = described(c);
            clamped.add_to(out);
            return out;
        });
    }

    Reply reset_camera() {
        return main_.run([&]() -> Reply {
            Camera& c = orbiting();
            c.reset();
            c.update(1);  // it would glide there
            c.set(c.distance(), c.pitch(), c.yaw(), c.fov());  // its yaw as everybody else has it
            return described(c);
        });
    }

    Reply frame(const Value& args) {
        // One name alone will do.
        const std::string* const one = args["parts"].string();
        const auto parts = one ? std::vector<std::string>(one->find_first_not_of(" \t\r\n") == std::string::npos ? 0 : 1, *one) : texts_of(args, "parts");
        const auto bone = text_of(args, "bone");
        const auto low = vec3_of(args, "box_min"), high = vec3_of(args, "box_max"), point = vec3_of(args, "point");
        const auto radius = float_of(args, "radius"), yaw = float_of(args, "yaw"), pitch = float_of(args, "pitch");
        const float margin = std::clamp(float_of(args, "margin").value_or(kMargin), kLeastMargin, kMostMargin);
        const auto view = text_of(args, "view");
        const auto named = view ? std::optional(orbit_named(*view)) : std::nullopt;
        if (low.has_value() != high.has_value()) throw Refusal("box_min and box_max go together");
        return main_.run([&]() -> Reply {
            Camera& c = eye();
            const MeshDocument& m = model();
            const Mat4 placed = placed_at(m);
            const auto s = m.state();
            Around all;
            for (const std::string& name : parts) add_part(all, m, static_cast<std::int32_t>(part_named(*s, name)), placed);
            if (bone) {
                const auto b = static_cast<std::int32_t>(bone_named(*s, *bone));
                for (const bool tail : {false, true}) {
                    const Mat4 at = bone_frame(m, b, tail);
                    all.add(transformed(placed, {at[12], at[13], at[14]}));
                }
            }
            if (low) all.add(*low), all.add(*high);
            if (point) {
                const float r = std::abs(radius.value_or(kAroundPoint));
                all.add({(*point)[0] - r, (*point)[1] - r, (*point)[2] - r});
                all.add({(*point)[0] + r, (*point)[1] + r, (*point)[2] + r});
            }
            if (parts.empty() && !bone && !low && !point) {
                for (std::size_t p = 0; p < s->parts.size(); ++p) {
                    if (s->parts[p].visible) add_part(all, m, static_cast<std::int32_t>(p), placed);
                }
            }
            if (!all.any) throw Refusal("Nothing to frame: the model has no visible parts (pass parts, bone, box_min/box_max or point)");

            orbiting();
            const float ball = std::max(all.radius(), bone ? kAroundBone : kSmallestRadius);
            const float turned = yaw ? *yaw : named ? named->yaw : c.yaw(), up = pitch ? *pitch : named ? named->pitch : c.pitch();
            const float far = distance_to_fit(ball, c.fov(), aspect(), margin);
            c.set_target(all.middle());
            c.set(far, up, turned, c.fov());
            Fields out = described(c);
            out.add("framed", Fields().add("center", four_places(all.middle())).add("radius", four_places(ball)).add("min", four_places(all.low)).add("max", four_places(all.high)));
            out.add("margin", four_places(margin));
            Clamped clamped;
            clamped.note("distance", far, c.distance()), clamped.note("pitch", up, c.pitch());
            clamped.add_to(out);
            return out;
        });
    }

    // ---- What is over the model

    Reply gizmo(const Value& args) {
        const auto shown = flag_of(args, "visible");
        const auto mode = text_of(args, "mode");
        const auto uniform = flag_of(args, "uniform_scale");
        static const std::vector<std::string> modes{"translate", "rotate", "scale"};
        std::size_t wanted = modes.size();
        if (mode) {
            const std::string m = lower(trimmed(*mode));
            wanted = static_cast<std::size_t>(std::ranges::find(modes, m == "move" ? "translate" : m) - modes.begin());
            if (wanted == modes.size()) throw invalid_choice("mode", *mode, modes);
        }
        return main_.run([&]() -> Reply {
            eye();
            Gizmo& g = desk_->gizmo();
            if ((mode || uniform) && desk_->busy()) throw Refusal("busy: somebody is dragging or cutting in the model editor — try again when it is done");
            if (mode) g.mode = static_cast<Gizmo::Mode>(wanted);
            if (uniform) g.uniform = *uniform;
            if (shown) desk_->show_gizmo(*shown);
            return Object{{"visible", desk_->shows_gizmo()}, {"mode", modes[static_cast<std::size_t>(g.mode)]}, {"uniform_scale", g.uniform}, {"space", "world"},
                          {"display_mode", desk_->gizmo_follows_choice() ? "auto_show_on_select" : "manual_toggle"}};
        });
    }

    Reply mark(const Value& args) {
        const std::vector<Mark> marks = marks_from(args["shapes"]);
        const bool clear = flag_of(args, "clear").value_or(false);
        return main_.run([&]() -> Reply {
            eye();
            mdd_buffer* const into = desk_->marks();
            if (clear) mdd_clear(into);
            for (const Mark& m : marks) m(into);
            std::int32_t lines = 0;
            mdd_count(into, &lines, nullptr);
            return Object{{"lines", lines}};
        });
    }

    // ---- Pictures

    Reply capture(const Value& args) {
        const int longest = std::clamp(int_or(args, "max_size", 1024), 64, 2048);
        const std::string view = text_of(args, "view").value_or("scene");
        const int width = std::clamp(int_or(args, "width", 0), 0, 2048), height = std::clamp(int_or(args, "height", 0), 0, 2048);
        auto times = floats_of(args, "times");
        const auto frames = ints_of(args, "frames");
        PreviewView* const preview = preview_named(view);
        ViewDesk::Image image;
        if (times || frames) {
            if (!preview) throw Refusal("frames/times need a tab preview view (animation)");
            image = sheet(*preview, std::move(times), frames.value_or(std::vector<int>()), int_or(args, "columns", 0), width, height);
        } else if (width > 0 || height > 0) {
            if (!preview) throw Refusal("width/height need a tab preview view");
            image = main_.run([&] { return preview->picture(width, height); });
        } else if (view == "scene") {
            image = main_.run([&] { return eye(), desk_->picture(); });
        } else {
            if (!preview) throw Refusal("unknown view '" + view + "' (scene, animation, animgraph)");
            image = main_.run([&] { return preview->picture(0, 0); });
        }
        return picture_of(shrunk(image, longest));
    }

    template <typename F>
    Reply preview(const Value& args, F what) {
        PreviewView* const p = preview_named(text_of(args, "view").value_or(""));
        if (!p) throw Refusal("view must be animation or animgraph");
        return main_.run([&]() -> Reply { return (p->*what)(args); });
    }

private:
    static std::string trimmed(const std::string& s) {
        const auto from = s.find_first_not_of(" \t\r\n"), to = s.find_last_not_of(" \t\r\n");
        return s.substr(from, to - from + 1);
    }

    Camera& eye() const {
        Camera* const c = desk_ ? desk_->camera() : nullptr;
        if (!c) throw Refusal(desk_ ? kNothingOpen : "Viewport not initialized");
        return *c;
    }
    // Every tool that turns it turns the one that goes round the model.
    Camera& orbiting() const {
        Camera& c = eye();
        c.set_mode(Camera::Mode::orbit);
        return c;
    }
    const MeshDocument& model() const {
        const auto m = models_ ? models_->model() : nullptr;
        if (!m) throw Refusal(kNothingOpen);
        return *m;
    }
    static Mat4 placed_at(const MeshDocument& m) {
        const auto& p = m.file().placed;
        return matrix_of({{p[0], p[1], p[2]}, {p[3], p[4], p[5]}, {p[6], p[7], p[8]}});
    }
    float aspect() const {
        const auto [width, height] = desk_->size();
        return height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1;
    }

    static void add_part(Around& all, const MeshDocument& m, std::int32_t part, const Mat4& placed) {
        Mat4 world = identity();
        med_part_world(m.model(), part, world.data());
        const Mat4 at = product(placed, world);
        med_geometry g{};
        if (med_part_geometry(m.model(), part, &g) < 0 || g.vertex_count < 1) return all.add(transformed(at, {}));
        for (std::int32_t v = 0; v < g.vertex_count; ++v) {
            const float* const p = g.positions + static_cast<std::ptrdiff_t>(v) * 3;
            all.add(transformed(at, {p[0], p[1], p[2]}));
        }
    }

    Fields described(const Camera& c) const {
        const Vec3 at = c.position(), target = c.target();
        Vec3 forward{target[0] - at[0], target[1] - at[1], target[2] - at[2]};
        if (const float far = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]); far > 0) {
            for (float& f : forward) f /= far;
        }
        bool in_place = true;
        const Mat4 placed = placed_at(model()), nowhere = identity();
        for (std::size_t i = 0; i < placed.size(); ++i) in_place = in_place && std::abs(placed[i] - nowhere[i]) <= 1e-6f;
        Fields out;
        out.add("mode", c.mode() == Camera::Mode::orbit ? "arcball" : "first_person").add("projection", "perspective").add("target", four_places(target));
        out.add("distance", four_places(c.distance())).add("yaw", four_places(c.yaw())).add("pitch", four_places(c.pitch())).add("fov", four_places(c.fov()));
        out.add("eye", four_places(at)).add("forward", four_places(forward)).add("aspect", four_places(aspect())).add("model_transform_identity", in_place);
        return out;
    }

    PreviewView* preview_named(std::string_view name) { return name == "animation" ? &animation_ : name == "animgraph" ? &graph_ : nullptr; }

    ViewDesk::Image sheet(PreviewView& preview, std::optional<std::vector<float>> times, const std::vector<int>& frames, int columns, int width, int height) {
        constexpr std::size_t kMost = 64;
        return main_.run([&] {
            const float fps = preview.frames_per_second();
            if (!times) {
                times.emplace();
                for (const int f : frames) times->push_back(static_cast<float>(f) / fps);
            }
            if (times->empty() || times->size() > kMost) throw Refusal("1-" + std::to_string(kMost) + " frames per sheet");
            const int count = static_cast<int>(times->size());
            ViewSheet out(count, columns > 0 ? std::min(columns, count) : static_cast<int>(std::ceil(std::sqrt(count))));
            for (const float t : *times) out.add(preview.picture(width, height, t), std::format("f{}  {:.3f}s", static_cast<long long>(std::floor(t * fps + 0.5f)), t));
            return out.take();
        });
    }

    MainThread& main_;
    ModelDesk* models_;
    ViewDesk* desk_;
    PreviewView animation_, graph_;
};

}  // namespace

ToolGroup viewport_tools(const Services& s) {
    ToolGroup g = contract_group("core.viewport");
    const auto t = std::make_shared<Views>(s);
    g.handle("viewport_capture", [t](const Value& a) { return t->capture(a); });
    g.handle("viewport_preview", [t](const Value& a) { return t->preview(a, &PreviewView::look); });
    g.handle("viewport_eyes", [t](const Value& a) { return t->preview(a, &PreviewView::eyes); });
    g.handle("viewport_held", [t](const Value& a) { return t->preview(a, &PreviewView::held); });
    g.handle("viewport_camera_get", [t](const Value&) { return t->camera(); });
    g.handle("viewport_camera_set", [t](const Value& a) { return t->set_camera(a); });
    g.handle("viewport_camera_frame", [t](const Value& a) { return t->frame(a); });
    g.handle("viewport_camera_reset", [t](const Value&) { return t->reset_camera(); });
    g.handle("viewport_gizmo", [t](const Value& a) { return t->gizmo(a); });
    g.handle("viewport_debug_draw", [t](const Value& a) { return t->mark(a); });
    return g;
}

}  // namespace mason::editor::agent
