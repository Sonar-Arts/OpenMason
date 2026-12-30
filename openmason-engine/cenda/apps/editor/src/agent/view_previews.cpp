#include "agent/view_previews.hpp"

#include "agent/args.hpp"
#include "agent/json_text.hpp"
#include "agent/skin_shapes.hpp"
#include "view/animation_shapes.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::agent {

namespace {

constexpr int kWidth = 1024, kHeight = 576;  // before it had a size
constexpr int kSmallest = 8;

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

// Also none when it is there: refuses what is no number.
std::optional<float> strict_float_of(const Value& args, std::string_view key) {
    if (!args[key].is_null() && !args[key].is_number()) throw Refusal(std::string(key) + " must be a number");
    return float_of(args, key);
}

// What is hidden from now on; nothing when it stays as it is.
std::optional<std::vector<std::string>> names_of(const Value& args, std::string_view key) {
    if (!args.find(key)) return std::nullopt;
    std::vector<std::string> out;
    for (std::string& s : texts_of(args, key)) {
        if (!std::ranges::contains(out, s)) out.push_back(std::move(s));
    }
    return out;
}

float half_turn(float degrees) {  // -180 < it <= 180
    const float d = std::fmod(degrees, 360.f);
    return d > 180 ? d - 360 : d <= -180 ? d + 360 : d;
}

Value four_places(float v) { return exact(rounded(v, 10000)); }
Array names(const std::vector<std::string>& all) { return {all.begin(), all.end()}; }

std::vector<std::string> groups_of(const ModelAsset& model) {
    std::vector<std::string> out;
    co_mask_info info{};
    if (!model.groups || co_mask_plan_info(model.groups.get(), &info) < 0) return out;
    for (std::int32_t i = 0; i < info.group_count; ++i) out.emplace_back(co_mask_group_name(model.groups.get(), i));
    return out;
}

// "Stone Axe": STONE_AXE, as the game itself calls it, and the Java editor did.
std::string game_name(std::string label) {
    for (char& c : label) c = c == ' ' ? '_' : c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
    return label;
}

}  // namespace

std::shared_ptr<const CharacterDocument> PreviewView::character() const {
    if (const auto a = animation()) return {a, &a->model()};
    if (const auto g = graph()) {
        GraphPreview& p = graphs_->preview(*g);
        p.follow();
        return p.character();
    }
    return nullptr;
}

void PreviewView::frame(bool again) {
    const auto c = character();
    if (!c) return;
    const std::shared_ptr<const void> of = of_ == Of::animation ? std::shared_ptr<const void>(animation()) : c;
    if (!again && framed_.lock() == of) return;
    camera_.frame(c->model().low, c->model().high);
    framed_ = of;
}

// ---- The picture ------------------------------------------------------------------------------------------------------------------------

bool PreviewView::compose(PreviewPicture& p, int width, int height, std::optional<float> at) {
    const auto a = animation();
    const auto g = graph();
    if (!a && !g) return false;
    frame(false);
    const auto side = [](int asked, int last, int usual) { return std::max(kSmallest, asked > 0 ? asked : last > 0 ? last : usual); };
    p.width = width_ = side(width, width_, kWidth);
    p.height = height_ = side(height, height_, kHeight);
    p.lens = camera_.lens(static_cast<float>(p.width) / static_cast<float>(p.height));
    eyes_problem_.clear();
    a ? compose_animation(p, a, at) : compose_graph(p, *g);
    if (p.model) p.ground = p.model->model().low[1];
    return true;
}

void PreviewView::compose_animation(PreviewPicture& p, const std::shared_ptr<AnimationDocument>& a, std::optional<float> at) {
    if (played_.lock() != a) {
        player_ = std::make_unique<AnimationPlayer>(*a);
        played_ = a;
    }
    AnimationPlayer& player = *player_;
    player.seek(at ? *at : animations_->time(*a));
    player.pose();
    p.of = a, p.model = &a->model();
    p.shapes.assign(player.weights().begin(), player.weights().end());
    const std::size_t joints = static_cast<std::size_t>(p.model->model().joint_count()) * 16;
    if (player.skin()) p.skin.assign(player.skin(), player.skin() + joints);
    if (first_person_) see(p, player.world(), [&](const float* base, auto& skin, auto& world) { return player.pose_again(base, skin, world); });
    if (!first_person_ || !eyes_problem_.empty()) {
        p.lines = [&player, model = p.model, joints_too = skeleton_](mdd_buffer* into) { draw_animation(player, *model, {joints_too, true, -1, ""}, into); };
    }
    if (!mesh_) return p.skin.clear();
    if (!hidden_parts_.empty()) {
        for (const ModelPart& part : p.model->model().parts) p.parts.push_back(!std::ranges::contains(hidden_parts_, part.name) && !std::ranges::contains(hidden_parts_, part.id));
    }
    p.hidden_groups = hidden_groups_;
    hold(p);
}

void PreviewView::compose_graph(PreviewPicture& p, GraphDocument& g) {
    GraphPreview& preview = graphs_->preview(g);
    preview.follow();
    const bool before = preview.first_person();
    preview.set_first_person(first_person_);
    const bool runs = preview.step(0);  // poses it; no time passes
    const auto c = preview.character();
    p.of = c, p.model = c.get();
    if (runs && c && preview.skin()) p.skin.assign(preview.skin(), preview.skin() + static_cast<std::size_t>(c->model().joint_count()) * 16);
    if (first_person_ && p.skin.empty()) eyes_problem_ = "no preview";
    else if (first_person_) see(p, preview.world(), [&](const float* base, auto& skin, auto& world) { return preview.pose_first_person(base, skin, world); });
    if (before != first_person_) {
        preview.set_first_person(before);
        preview.step(0);
    }
    hold(p);
}

bool PreviewView::see(PreviewPicture& p, const float* world, const EyesView::Pose& pose) {
    const float* const skin = p.skin.empty() ? nullptr : p.skin.data();
    if (skin && world) {
        if (eyes_.look(*p.model, skin, world, pose, static_cast<float>(p.width) / static_cast<float>(p.height))) {
            p.lens = eyes_.lens();
            p.skin.assign(eyes_.skin(), eyes_.skin() + p.skin.size());
            return true;
        }
        eyes_problem_ = "first person: " + eyes_.problem();
    } else {
        eyes_problem_ = "nothing posed";
    }
    return false;
}

void PreviewView::hold(PreviewPicture& p) {
    HeldItems* const items = view_ ? view_->held_items() : nullptr;
    if (item_.empty() || !items || !p.model || p.skin.empty()) return;
    held_problem_.clear();
    const auto item = items->find(item_, &held_problem_);
    const auto at = item ? held_at(*item, *p.model, p.skin.data(), &held_problem_) : std::nullopt;
    if (at) p.held = item, p.held_at = *at;
}

void PreviewView::look_again() {
    PreviewPicture p;
    compose(p, 0, 0, {});
}

ViewDesk::Image PreviewView::picture(int width, int height, std::optional<float> at) {
    PreviewPicture p;
    if (!compose(p, width, height, at)) throw Refusal(std::string("nothing is open in the ") + name() + " tab");
    return view_->picture(p);
}

float PreviewView::frames_per_second() const {
    const auto a = animation();
    if (!a) throw Refusal(std::string("the ") + name() + " tab has no clip timeline");
    const float fps = a->state()->fps;
    return fps > 0 ? fps : 30;
}

// ---- What the tools say -----------------------------------------------------------------------------------------------------------------

Value PreviewView::look(const Value& args) {
    const auto target = vec3_of(args, "target");
    const auto distance = float_of(args, "distance"), yaw = float_of(args, "yaw"), pitch = float_of(args, "pitch");
    const bool again = flag_of(args, "frame").value_or(false);
    auto parts = names_of(args, "hide_parts"), groups = names_of(args, "hide_groups");
    const auto mesh = flag_of(args, "mesh"), skeleton = flag_of(args, "skeleton");
    if (of_ == Of::graph && (parts || groups || mesh || skeleton)) throw Refusal("the animgraph preview takes camera fields only");

    frame(again);
    if (target) camera_.set_target(*target);
    if (distance) camera_.set_distance(*distance);
    if (yaw) camera_.set_yaw(*yaw);
    if (pitch) camera_.set_pitch(*pitch);
    const float turned = std::fmod(camera_.yaw(), 360.f);
    Array at;
    for (const float v : camera_.target()) at.push_back(four_places(v));
    Fields out;
    out.add("target", std::move(at)).add("distance", four_places(camera_.distance()));
    out.add("yaw", four_places(turned < 0 ? turned + 360 : turned)).add("pitch", four_places(camera_.pitch()));
    if (of_ == Of::graph) return out;

    mesh_ = mesh.value_or(mesh_), skeleton_ = skeleton.value_or(skeleton_);
    if (parts) hidden_parts_ = *std::move(parts);
    if (groups) hidden_groups_ = *std::move(groups);
    out.add("mesh", mesh_).add("skeleton", skeleton_).add("hidden_parts", names(hidden_parts_)).add("hidden_groups", names(hidden_groups_));
    const auto a = animation();
    if (!a) return out;
    const ModelAsset& model = a->model().model();
    const std::vector<std::string> known = groups_of(model);
    Array all, unknown;
    for (const ModelPart& p : model.parts) all.push_back(p.name);
    for (const std::string& h : hidden_parts_) {
        if (std::ranges::none_of(model.parts, [&](const ModelPart& p) { return p.name == h || p.id == h; })) unknown.push_back("part " + h);
    }
    for (const std::string& h : hidden_groups_) {
        if (!std::ranges::contains(known, h)) unknown.push_back("group " + h);
    }
    out.add("parts", std::move(all)).add("groups", names(known));
    if (!unknown.empty()) out.add("unknown", std::move(unknown));
    const auto s = a->state();
    return out.add("time", exact(animations_->time(*a))).add("duration", exact(s->duration)).add("fps", exact(s->fps));
}

Value PreviewView::eyes(const Value& args) {
    const auto enabled = flag_of(args, "enabled");
    const auto yaw = strict_float_of(args, "yaw"), pitch = strict_float_of(args, "pitch"), fov = strict_float_of(args, "fov");
    const auto follow = flag_of(args, "arms_follow_look");
    if (flag_of(args, "reset").value_or(false)) eyes_.yaw = eyes_.pitch = 0, eyes_.fov = EyesView().fov, eyes_.arms_follow = true;
    first_person_ = enabled.value_or(first_person_);
    if (yaw) eyes_.yaw = half_turn(*yaw);
    if (pitch) eyes_.pitch = std::clamp(*pitch, -Camera::kMaxPitch, Camera::kMaxPitch);
    if (fov) eyes_.fov = std::clamp(*fov, EyesView::kMinFov, EyesView::kMaxFov);
    eyes_.arms_follow = follow.value_or(eyes_.arms_follow);
    if (first_person_) look_again();
    Fields out;
    out.add("enabled", first_person_).add("yaw", exact(eyes_.yaw)).add("pitch", exact(eyes_.pitch)).add("fov", exact(eyes_.fov));
    out.add("arms_follow_look", eyes_.arms_follow);
    if (first_person_) out.unless_empty("problem", eyes_problem_);
    return out;
}

// As "provider:item", or the item alone.
std::string PreviewView::item_named(const std::string& given) const {
    HeldItems* const items = view_ ? view_->held_items() : nullptr;
    if (items) {
        for (const HeldItems::Listed& i : items->list()) {
            if (i.id == given || i.id.substr(i.id.find(':') + 1) == given) return i.id;
        }
        const std::size_t colon = given.find(':');
        for (const HeldItems::Listed& i : items->list()) {
            const std::string name = game_name(i.label);
            if (name == given || (colon != std::string::npos && i.id.starts_with(given.substr(0, colon + 1)) && name == given.substr(colon + 1))) return i.id;
        }
    }
    const bool any = items && items->any();
    throw Refusal("no held item provider knows '" + given + "'" + (any ? "" : " (no game plugin contributes held items)"));
}

Value PreviewView::held(const Value& args) {
    if (const Value* const given = args.find("item")) {
        const std::string item = given->as_string();
        const std::string found = item.find_first_not_of(" \t\r\n") == std::string::npos ? "" : item_named(item);
        item_ = found;
        held_problem_.clear();
        if (!item_.empty()) look_again();
    }
    HeldItems* const items = view_ ? view_->held_items() : nullptr;
    Fields out;
    if (!item_.empty() && items) {
        std::string why;
        out.add("item", item_);
        if (const auto item = items->find(item_, &why)) out.add("label", item->label).add("socket", item->socket);
        out.unless_empty("problem", held_problem_);
    }
    if (flag_of(args, "list").value_or(false)) {
        Array all;
        if (items) {
            for (const HeldItems::Listed& i : items->list()) all.emplace_back(i.id);
        }
        out.add("items", std::move(all));
    }
    return out;
}

}  // namespace mason::editor::agent
