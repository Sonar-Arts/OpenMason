#include "app/character_workspace.hpp"

#include "app/document_tabs.hpp"
#include "app/ui.hpp"
#include "core/log.hpp"
#include "view/gizmo.hpp"

#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <numbers>

namespace mason::editor {

namespace {

constexpr const char *kMapping = "Characterization###character.mapping", *kHierarchy = "Hierarchy###character.hierarchy", *kView = "Character###character.view",
                     *kPose = "Pose###character.pose", *kChains = "Chains###character.chains",
                     *kSockets = "Sockets###character.sockets", *kMetrics = "Metrics###character.metrics", *kChecks = "Validation###character.checks";
constexpr const char* kFacings[] = {"-z", "+z", "-x", "+x"};
constexpr float kFov = 45;

template <typename T>
T* chosen(std::vector<T>& list, int at) {
    return at >= 0 && at < static_cast<int>(list.size()) ? &list[static_cast<std::size_t>(at)] : nullptr;
}
template <typename T>
const T* chosen(const std::vector<T>& list, int at) {
    return at >= 0 && at < static_cast<int>(list.size()) ? &list[static_cast<std::size_t>(at)] : nullptr;
}

// The id of the joint that is chosen; "" for none.
std::string joint_of(const OpenCharacter& c) {
    const CharacterDocument::Joint* j = chosen(c.joints(), c.joint);
    return j ? j->id : "";
}

std::string counted(int n, const char* what) { return std::format("{} {}{}", n, what, n == 1 ? "" : "s"); }

std::string degrees(const CharacterState::Vector& r) {
    const auto tenth = [](float v) { return std::round(v * 10) / 10 + 0.f; };  // and no -0
    return std::format("{:.1f} {:.1f} {:.1f}", tenth(r[0]), tenth(r[1]), tenth(r[2]));
}

ImU32 packed(const Color& c) { return ImGui::ColorConvertFloat4ToU32({c[0], c[1], c[2], c[3]}); }

// The next button goes beside the last one, when it fits there.
void beside(const char* label) {
    const float end = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2;
    if (end < ImGui::GetWindowPos().x + ImGui::GetContentRegionMax().x) ImGui::SameLine();
}

// A name to type and a button that adds it. True once: then it is in `added`.
bool add_row(const char* id, const char* what, std::string& typed, bool possible, const char* button, std::string& added) {
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
    ImGui::InputTextWithHint(id, what, &typed);
    ImGui::SameLine();
    const std::size_t first = typed.find_first_not_of(' ');
    ImGui::BeginDisabled(!possible || first == std::string::npos);
    const bool pressed = ImGui::Button(button);
    ImGui::EndDisabled();
    if (!pressed) return false;
    added = typed.substr(first, typed.find_last_not_of(' ') - first + 1);
    typed.clear();
    return true;
}

std::string describe(std::uint32_t role_state) {
    constexpr std::pair<std::uint32_t, const char*> names[] = {
        {CC_ROLE_JOINT_MISSING, "The model has no such joint"}, {CC_ROLE_DUPLICATE, "Another role has the same joint"},
        {CC_ROLE_HIERARCHY, "Not below the joint of its parent role"}, {CC_ROLE_SIDE_MISMATCH, "The joint is on the other side"},
        {CC_ROLE_MIRROR_MISMATCH, "Not the mirror image of the other side's"}};
    std::string out;
    for (const auto& [bit, name] : names) {
        if (role_state & bit) out += std::string("\n") + name;
    }
    return out;
}

bool is_small(std::string_view role) {
    return role.contains("proximal") || role.contains("intermediate") || role.contains("distal") || role.contains("twist") || role.starts_with("eye") ||
           role == "jaw";
}

}  // namespace

OpenCharacter::OpenCharacter(const fs::path& file, const fs::path& project, const Contributions& known) : CharacterDocument(file, project, known) {
    camera.set(4, 10, 200, kFov);  // from the front, a little to its side
    camera.frame(model().low, model().high);
    camera.update(1);
}

// --- Files ---

bool CharacterWorkspace::create(const fs::path& model, std::string* error) {
    try {
        documents_.add(std::make_shared<OpenCharacter>(model, fs::path(), known_));
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

bool CharacterWorkspace::open_file(const fs::path& file, std::string* error) {
    if (const Document* open = documents_.find(file)) return documents_.activate(open), true;
    try {
        documents_.add(std::make_shared<OpenCharacter>(file, session_.is_open() ? session_.root() : fs::path(), known_));
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

// --- Edits ---

bool CharacterWorkspace::attempt(OpenCharacter& c, const std::function<void()>& what) {
    c.note.clear();
    c.error.clear();
    try {
        what();
        return true;
    } catch (const std::exception& e) {
        c.error = e.what();
        return false;
    }
}

bool CharacterWorkspace::edit(OpenCharacter& c, const std::string& label, const std::string& merge_key, const std::function<int(cc_char*)>& change) {
    return attempt(c, [&] { c.edit(label, merge_key, change); });
}

void CharacterWorkspace::mirror(OpenCharacter& c, int from_side, std::uint32_t what) {
    attempt(c, [&] {
        const auto [written, skipped] = c.mirror(from_side, what);
        c.note = std::format("Mirror: {} written", written);
        if (skipped > 0) c.note += std::format(", {} without a counterpart", skipped);
    });
}

void CharacterWorkspace::click_joint(OpenCharacter& c, int joint) {
    const CharacterDocument::Joint* j = chosen(c.joints(), joint);
    if (!j) return;
    c.joint = joint;
    c.socket = -1;
    const auto s = c.state();
    const auto& roles = s->profile->roles;
    if (const auto* role = chosen(roles, c.role); role && c.assigning) {
        if (edit(c, "Map " + role->name, {}, [&](cc_char* d) { return cc_char_role_set(d, role->name.c_str(), j->id.c_str()); })) c.assigning = false;
        return;
    }
    c.role = -1;
    for (std::size_t r = 0; r < roles.size(); ++r) {
        if (const std::string* mapped = s->joint_of(roles[r].name); mapped && *mapped == j->id) c.role = static_cast<int>(r);
    }
}

void CharacterWorkspace::choose_subject(OpenCharacter& c, const std::string& subject) {
    const auto s = c.state();
    const auto place = [&](const auto& list) {
        const auto it = std::ranges::find_if(list, [&](const auto& e) { return e.name == subject; });
        return it == list.end() ? -1 : static_cast<int>(it - list.begin());
    };
    if (const int role = place(s->profile->roles); role >= 0) {
        c.role = role;
        c.assigning = false;
        if (const std::string* joint = s->joint_of(subject)) c.joint = c.joint_index(*joint);
    } else if (const int joint = c.joint_index(subject); joint >= 0) {
        c.joint = joint;
    } else if (const int chain = place(s->chains); chain >= 0) {
        c.chain = chain;
        ImGui::SetWindowFocus(kChains);
    }
}

// --- Layout ---

void CharacterWorkspace::build_layout(ImGuiID dock, ImVec2) {
    ImGuiID middle = dock, left_below = 0;
    ImGuiID left = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Left, 0.28f, nullptr, &middle);
    const ImGuiID right = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Right, 0.33f, nullptr, &middle);
    left = ImGui::DockBuilderSplitNode(left, ImGuiDir_Up, 0.55f, nullptr, &left_below);
    const ImGuiID below = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Down, 0.26f, nullptr, &middle);
    ImGui::DockBuilderDockWindow(kMapping, left);
    ImGui::DockBuilderDockWindow(kHierarchy, left_below);
    ImGui::DockBuilderDockWindow(kView, middle);
    ImGui::DockBuilderDockWindow(kChecks, below);
    Workspaces::dock_tabs(right, {kPose, kChains, kSockets, kMetrics});
    Workspaces::show_first(right, kPose);
}

std::vector<std::string> CharacterWorkspace::panels() const { return {kMapping, kHierarchy, kView, kPose, kChains, kSockets, kMetrics, kChecks}; }

std::vector<JavaPanel> CharacterWorkspace::java_panels() const {
    return {{"Character Viewport", kView}, {"Characterization", kMapping}, {"Character Hierarchy", kHierarchy}, {"Reference Pose", kPose},
            {"Chains and Goals", kChains}, {"Character Sockets", kSockets}, {"Character Metrics", kMetrics}, {"Character Validation", kChecks}};
}

void CharacterWorkspace::draw_toolbar() {
    draw_document_tabs(documents_, saving_);
    if (ImGui::Button("New from Model...") && on_new) on_new();
    help("Make a character of a model");
    ImGui::SameLine();
    ImGui::BeginDisabled(!active());
    if (ImGui::Button("Frame")) frame();
    help("Look at the whole model");
    ImGui::EndDisabled();
    const auto toggle = [](const char* label, bool& on, const char* what) {
        ImGui::SameLine();
        ImGui::Checkbox(label, &on);
        help(what);
    };
    toggle("Model", mesh_, "The model itself");
    toggle("Joints", shapes_.bones, "Green: they have a role. Red: something is wrong with it");
    toggle("Chains", shapes_.chains, "What animations of other characters are carried over by");
    toggle("Sockets", shapes_.sockets, "Where things are held and worn");
    toggle("Lines", shapes_.lines, "The height of the eyes and of the hips");
    toggle("Capsule", shapes_.capsule, "The size the metrics give it");
    toggle("X-Ray", shapes_.through, "Shows all this through the model");
    toggle("Grid", grid_, "The ground under its feet, one line a block");
}

void CharacterWorkspace::draw_panels(float seconds, bool shown) {
    OpenCharacter* const c = active();
    if (c) {
        c->camera.mouse_sensitivity = static_cast<float>(preferences_.number(pref::kMouseSensitivity, 3));
        c->camera.pan_sensitivity = static_cast<float>(preferences_.number(pref::kPanSensitivity, 1));
        c->camera.update(seconds);
    }
    if (!shown) return;
    // The first time, ImGui shows the last one drawn of those in one place: the pose.
    const auto panel = [&](const char* name, void (CharacterWorkspace::*draw)(OpenCharacter&)) {
        if (ImGui::Begin(name) && c) {
            ImGui::PushID(c);  // so that what somebody types into belongs to this character
            (this->*draw)(*c);
            ImGui::PopID();
        }
        ImGui::End();
    };
    panel(kChecks, &CharacterWorkspace::draw_checks);
    panel(kMetrics, &CharacterWorkspace::draw_metrics);
    panel(kSockets, &CharacterWorkspace::draw_sockets);
    panel(kChains, &CharacterWorkspace::draw_chains);
    panel(kPose, &CharacterWorkspace::draw_pose);
    panel(kHierarchy, &CharacterWorkspace::draw_hierarchy);
    if (ImGui::Begin(kMapping)) {
        if (c) {
            ImGui::PushID(c);
            draw_mapping(*c);
            ImGui::PopID();
        } else {
            hint("No character is open. Make one from a model, or open a character file.");
        }
    }
    ImGui::End();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    const bool view = ImGui::Begin(kView);
    ImGui::PopStyleVar();
    if (view && c) draw_view(*c);
    ImGui::End();
    if (c && !ImGui::IsAnyItemActive()) c->seal();  // whatever was dragged was let go
}

// --- Characterization ---

void CharacterWorkspace::draw_mapping(OpenCharacter& c) {
    const auto s = c.state();
    const CharacterProfile& profile = *s->profile;
    const float em = ImGui::GetFontSize();
    if (!c.error.empty()) toned_text(Tone::error, c.error);
    if (!c.note.empty()) hint(c.note);
    if (!profile.problem.empty()) toned_text(Tone::warning, profile.problem);

    std::string name = s->name;
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputTextWithHint("##name", "Name", &name)) edit(c, "Rename", "name", [&](cc_char* d) { return cc_char_set_string(d, CC_FIELD_NAME, name.c_str()); });

    ImGui::BeginDisabled(s->locked);
    ImGui::SetNextItemWidth(em * 9);
    if (ImGui::BeginCombo("Profile", profile.id.c_str())) {
        for (const std::string& id : c.profiles()) {
            if (!ImGui::Selectable(id.c_str(), id == profile.id)) continue;
            edit(c, "Profile", {}, [&](cc_char* d) { return cc_char_set_string(d, CC_FIELD_PROFILE, id.c_str()); });
            c.role = -1;
        }
        ImGui::EndCombo();
    }
    help("The roles there are");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(em * 4);
    if (ImGui::BeginCombo("Facing", s->facing.c_str())) {
        for (const char* f : kFacings) {
            if (ImGui::Selectable(f, s->facing == f)) edit(c, "Facing", {}, [&](cc_char* d) { return cc_char_set_string(d, CC_FIELD_FACING, f); });
        }
        ImGui::EndCombo();
    }
    help("The way the model looks. Auto-Map finds it");
    if (ImGui::Button("Auto-Map")) {
        attempt(c, [&] {
            const int mapped = c.auto_map();
            c.note = std::format("Auto-Map: {}, facing {}", counted(mapped, "role"), c.state()->facing);
        });
    }
    help("Gives the joints their roles by names and places. Left and right come from where they are");
    beside("Mirror L>R");
    if (ImGui::Button("Mirror L>R")) mirror(c, CC_SIDE_LEFT, CC_MIRROR_ROLES);
    help("The roles of the right side go to the joints opposite the left side's");
    beside("Mirror R>L");
    if (ImGui::Button("Mirror R>L")) mirror(c, CC_SIDE_RIGHT, CC_MIRROR_ROLES);
    help("The roles of the left side go to the joints opposite the right side's");
    ImGui::EndDisabled();
    beside("Unlock");
    if (ImGui::Button(s->locked ? "Unlock###lock" : "Lock###lock")) attempt(c, [&] { c.lock(!s->locked); });
    help("A locked character keeps its roles, joints, reference pose, profile and facing. One with errors cannot be locked");

    int mapped = 0, missing = 0;
    for (const std::uint32_t state : s->role_states) {
        if (state & CC_ROLE_MAPPED) ++mapped;
        else if (state & CC_ROLE_REQUIRED) ++missing;
    }
    ImGui::Text("%d of %d roles mapped", mapped, static_cast<int>(profile.roles.size()));
    if (missing > 0) {
        ImGui::SameLine();
        ImGui::TextColored(tone(Tone::error), "%d required missing", missing);
    }

    if (const auto* role = chosen(profile.roles, c.role)) {
        const std::string* joint = s->joint_of(role->name);
        ImGui::Text("%s: %s", role->name.c_str(), joint ? c.label(*joint).c_str() : "no joint");
        ImGui::BeginDisabled(s->locked);
        if (ImGui::SmallButton(c.assigning ? "Click a Joint...###assign" : "Assign###assign")) c.assigning = !c.assigning;
        help("The joint clicked next, in the hierarchy or the view, gets this role");
        ImGui::SameLine();
        ImGui::BeginDisabled(!joint);
        if (ImGui::SmallButton("Clear")) edit(c, "Clear " + role->name, {}, [&](cc_char* d) { return cc_char_role_set(d, role->name.c_str(), nullptr); });
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!joint);
        if (ImGui::SmallButton("Show Joint") && joint) c.joint = c.joint_index(*joint);
        ImGui::EndDisabled();
    } else {
        ImGui::TextDisabled("No role is chosen");
        ImGui::NewLine();
    }
    draw_body(c, *s);
}

void CharacterWorkspace::draw_body(OpenCharacter& c, const CharacterState& s) {
    const auto& roles = s.profile->roles;
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float size = std::max(ImGui::GetFontSize() * 12, std::min(room.x, room.y));
    const ImVec2 corner = ImGui::GetCursorScreenPos(), at{corner.x + std::max(0.f, room.x - size) / 2, corner.y};
    ImGui::InvisibleButton("##body", {std::max(room.x, 1.f), size});
    const bool hovered = ImGui::IsItemHovered(), clicked = ImGui::IsItemClicked();
    const auto place = [&](const CharacterProfile::Role& r) { return ImVec2{at.x + r.place[0] * size, at.y + r.place[1] * size}; };
    ImDrawList* const draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(at, {at.x + size, at.y + size}, ImGui::GetColorU32(ImGuiCol_FrameBg), ImGui::GetStyle().FrameRounding);
    for (const auto& r : roles) {
        if (const auto* parent = chosen(roles, r.parent)) draw->AddLine(place(r), place(*parent), ImGui::GetColorU32(ImGuiCol_TextDisabled, 0.6f), 1.5f);
    }
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    int under = -1;
    float nearest = 0;
    for (std::size_t i = 0; i < roles.size(); ++i) {
        const std::uint32_t state = s.role_states[i];
        const ImVec2 p = place(roles[i]);
        const float radius = size * (is_small(roles[i].name) ? 0.009f : 0.017f) + 2;
        draw->AddCircleFilled(p, radius, packed(role_color(state)));
        if (state & CC_ROLE_REQUIRED) draw->AddCircle(p, radius + 1.5f, ImGui::GetColorU32(ImGuiCol_Text, 0.8f), 0, 1.2f);
        if (static_cast<int>(i) == c.role) draw->AddCircle(p, radius + 4, ImGui::GetColorU32(ImGuiCol_CheckMark), 0, 2.5f);
        const float away = std::hypot(mouse.x - p.x, mouse.y - p.y);
        if (hovered && away < radius + 4 && (under < 0 || away < nearest)) {
            under = static_cast<int>(i);
            nearest = away;
        }
    }
    const auto* role = chosen(roles, under);
    if (!role) return;
    const std::string* joint = s.joint_of(role->name);
    ImGui::SetTooltip("%s%s\n%s%s", role->name.c_str(), role->required ? " (required)" : "", joint ? c.label(*joint).c_str() : "No joint",
                      describe(s.role_states[static_cast<std::size_t>(under)]).c_str());
    if (!clicked) return;
    c.role = under;
    c.assigning = !s.locked;
    if (joint) c.joint = c.joint_index(*joint);
}

// --- Hierarchy ---

void CharacterWorkspace::draw_hierarchy(OpenCharacter& c) {
    const auto s = c.state();
    const auto& joints = c.joints();
    if (c.has_bones()) {
        ImGui::Checkbox("Bones Only", &bones_only_);
        help("Leaves out the model's parts. Roles go to its bones");
        ImGui::SameLine();
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##filter", "Filter", &filter_);
    const bool bones = c.has_bones() && bones_only_;
    std::map<std::string, std::string, std::less<>> roles;  // of each joint
    for (const auto& r : s->roles) {
        std::string& all = roles[r.joint];
        all += (all.empty() ? "" : ", ") + r.name;
    }
    std::vector<std::vector<int>> below(joints.size());
    std::vector<int> tops;
    for (std::size_t j = 0; j < joints.size(); ++j) {
        (joints[j].parent < 0 ? tops : below[static_cast<std::size_t>(joints[j].parent)]).push_back(static_cast<int>(j));
    }
    // What stands below a joint when parts are left out: the bones below them.
    const std::function<void(const std::vector<int>&, std::vector<int>&)> shown = [&](const std::vector<int>& from, std::vector<int>& out) {
        for (const int j : from) {
            if (!bones || joints[static_cast<std::size_t>(j)].bone) out.push_back(j);
            else shown(below[static_cast<std::size_t>(j)], out);
        }
    };

    const auto row = [&](int j, ImGuiTreeNodeFlags flags) {
        const auto& joint = joints[static_cast<std::size_t>(j)];
        if (j == c.joint) flags |= ImGuiTreeNodeFlags_Selected;
        const bool open = ImGui::TreeNodeEx(joint.id.c_str(), flags | ImGuiTreeNodeFlags_SpanAvailWidth, "%s%s", joint.label().c_str(), joint.bone ? "" : "  (part)");
        const bool clicked = ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen();
        if (const auto it = roles.find(joint.id); it != roles.end()) {
            ImGui::SameLine();
            ImGui::TextColored(tone(Tone::success), "%s", it->second.c_str());
        }
        if (clicked) click_joint(c, j);
        return open;
    };
    ImGui::BeginChild("##joints");
    const std::string wanted = lower(filter_);
    if (!wanted.empty()) {
        for (std::size_t j = 0; j < joints.size(); ++j) {
            const auto it = roles.find(joints[j].id);
            if (bones && !joints[j].bone) continue;
            if (!lower(joints[j].label()).contains(wanted) && (it == roles.end() || !it->second.contains(wanted))) continue;
            row(static_cast<int>(j), ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
        }
    } else {
        const std::function<void(const std::vector<int>&)> tree = [&](const std::vector<int>& from) {
            std::vector<int> here;
            shown(from, here);
            for (const int j : here) {
                std::vector<int> children;
                shown(below[static_cast<std::size_t>(j)], children);
                const ImGuiTreeNodeFlags leaf = children.empty() ? ImGuiTreeNodeFlags_Leaf : 0;
                if (!row(j, leaf | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen)) continue;
                tree(children);
                ImGui::TreePop();
            }
        };
        tree(tops);
    }
    ImGui::EndChild();
}

// --- The view ---

void CharacterWorkspace::frame() {
    if (OpenCharacter* c = active()) c->camera.frame(c->model().low, c->model().high);
}

ImVec2 CharacterWorkspace::on_screen(const Vec3& p) const {
    const OpenCharacter* const c = active();
    if (!c || view_.size.x < 1 || view_.size.y < 1) return {};
    const Mat4 v = c->camera.view(), m = c->camera.projection(view_.size.x / view_.size.y);
    Vec3 e{};
    for (std::size_t r = 0; r < 3; ++r) e[r] = v[r] * p[0] + v[r + 4] * p[1] + v[r + 8] * p[2] + v[r + 12];
    return {view_.at.x + view_.size.x * (m[0] * e[0] / -e[2] + 1) / 2, view_.at.y + view_.size.y * (1 - m[5] * e[1] / -e[2]) / 2};
}

void CharacterWorkspace::draw_view(OpenCharacter& c) {
    const auto s = c.state();
    view_ = panel_.draw(c.camera, [&](int width, int height) {
        Viewport& view = panel_.viewport();
        if (!c.gpu) c.gpu = std::make_unique<GpuModel>(c.model());
        Scene scene;
        scene.asset = &c.model();
        scene.model = c.gpu.get();
        scene.skin = cc_overlay_skin(s->overlay.get());
        CharacterShapes shapes = shapes_;
        shapes.joint = c.joint;
        shapes.socket = c.socket;
        shapes.socket_size = std::max(0.04f, c.camera.distance() * 0.03f);
        draw_character(c, *s, shapes, view.shapes());
        ViewOptions options;
        options.grid = grid_;
        options.ground = c.model().low[1];
        view.render(width, height, c.camera, {&scene, mesh_ ? 1u : 0u}, options);
    });
    if (!view_.clicked) return;
    constexpr float reach = 8;  // pixels
    const float width = view_.size.x, height = view_.size.y;
    const ImVec2 mouse{view_.mouse->x / view_.scale, view_.mouse->y / view_.scale};
    const Ray ray = ray_at({c.camera.view(), c.camera.projection(width / height), width, height}, mouse.x, mouse.y);
    const float spread = std::tan(c.camera.fov() * std::numbers::pi_v<float> / 360) * 2 / height * reach;
    std::int32_t index = -1;
    const cc_overlay* const o = s->overlay.get();
    switch (cc_overlay_pick(o, ray.origin.data(), ray.direction.data(), 0.004f, spread, 1, &index, nullptr)) {
        case CC_PICK_JOINT: return click_joint(c, index);
        case CC_PICK_SOCKET:
            c.socket = cc_overlay_sockets(o)[index].index;
            c.joint = -1;
            return ImGui::SetWindowFocus(kSockets);
        default:
            if (!c.assigning) c.joint = c.socket = -1;
    }
}

// --- Reference pose ---

void CharacterWorkspace::draw_pose(OpenCharacter& c) {
    const auto s = c.state();
    ImGui::BeginDisabled(s->locked);
    for (const std::string& pose : s->profile->poses) {
        const std::string label = "Fit " + pose + "-Pose";
        if (&pose != &s->profile->poses.front()) beside(label.c_str());
        if (ImGui::Button(label.c_str())) {
            attempt(c, [&] { c.note = std::format("{}-Pose: {} turned", pose, counted(c.fit_pose(pose), "joint")); });
        }
        help("Turns the joints until the character stands as its profile says");
    }
    beside("Clear");
    ImGui::BeginDisabled(s->pose.empty());
    if (ImGui::Button("Clear")) attempt(c, [&] { c.clear_pose(); });
    help("Back to how the model is at rest");
    ImGui::EndDisabled();

    if (const auto* joint = chosen(c.joints(), c.joint)) {
        section(joint->label().c_str());
        const auto turned = std::ranges::find(s->pose, joint->id, &CharacterState::Turned::joint);
        auto rotation = turned == s->pose.end() ? joint->rotation : turned->rotation;
        ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 5);
        if (ImGui::DragFloat3("Rotation", rotation.data(), 0.25f, -360, 360, "%.2f")) {
            edit(c, "Turn " + joint->label(), "pose:" + joint->id, [&](cc_char* d) { return cc_char_pose_set(d, joint->id.c_str(), rotation.data()); });
        }
        help("Degrees about its own X, Y and Z, as in an animation");
        ImGui::TextDisabled("At rest %s", degrees(joint->rotation).c_str());
        ImGui::SameLine();
        ImGui::BeginDisabled(turned == s->pose.end());
        if (ImGui::SmallButton("Reset")) {
            edit(c, "Reset " + joint->label(), {}, [&](cc_char* d) { return cc_char_pose_set(d, joint->id.c_str(), nullptr); });
        }
        ImGui::EndDisabled();
    }
    ImGui::EndDisabled();
    section(std::format("Turned Joints ({})", s->pose.size()).c_str());
    for (const CharacterState::Turned& t : s->pose) {
        const int j = c.joint_index(t.joint);
        const std::string row = std::format("{}  {}###{}", c.label(t.joint), degrees(t.rotation), t.joint);
        if (ImGui::Selectable(row.c_str(), j >= 0 && j == c.joint)) c.joint = j;
    }
}

// --- Chains and goals ---

void CharacterWorkspace::draw_chains(OpenCharacter& c) {
    const auto s = c.state();
    const std::string joint = joint_of(c);
    const auto set = [&](const char* what, const CharacterState::Chain& k) {
        return edit(c, what, {}, [&](cc_char* d) { return cc_char_chain_set(d, k.name.c_str(), k.start.c_str(), k.end.c_str(), k.goal.c_str()); });
    };
    section("Chains");
    if (!s->chains.empty() && ImGui::BeginTable("##chains", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable)) {
        for (const char* column : {"Chain", "Start", "End", "Goal"}) ImGui::TableSetupColumn(column);
        ImGui::TableHeadersRow();
        for (std::size_t i = 0; i < s->chains.size(); ++i) {
            const CharacterState::Chain& k = s->chains[i];
            const Color color = chain_color(i);
            ImGui::TableNextColumn();
            ImGui::PushStyleColor(ImGuiCol_Text, packed(color));
            if (ImGui::Selectable(k.name.c_str(), static_cast<int>(i) == c.chain, ImGuiSelectableFlags_SpanAllColumns)) c.chain = static_cast<int>(i);
            ImGui::PopStyleColor();
            for (const std::string& cell : {c.label(k.start), c.label(k.end), k.goal}) {
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(cell.c_str());
            }
        }
        ImGui::EndTable();
    }
    if (const CharacterState::Chain* now = chosen(s->chains, c.chain)) {
        CharacterState::Chain k = *now;
        ImGui::PushID("chain");
        ImGui::BeginDisabled(joint.empty());
        if (ImGui::SmallButton("Start Here")) k.start = joint, set("Chain Start", k);
        help("From the joint that is chosen");
        ImGui::SameLine();
        if (ImGui::SmallButton("End Here")) k.end = joint, set("Chain End", k);
        help("To the joint that is chosen, somewhere below its start");
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove")) {
            edit(c, "Remove Chain", {}, [&](cc_char* d) { return cc_char_chain_set(d, k.name.c_str(), nullptr, nullptr, nullptr); });
            c.chain = -1;
        }
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
        if (ImGui::BeginCombo("Goal", k.goal.empty() ? "None" : k.goal.c_str())) {
            if (ImGui::Selectable("None", k.goal.empty())) k.goal.clear(), set("Chain Goal", k);
            for (const auto& g : s->goals) {
                if (ImGui::Selectable(g.name.c_str(), g.name == k.goal)) k.goal = g.name, set("Chain Goal", k);
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
    }
    if (std::string name; add_row("##chain", "Name", new_chain_, !joint.empty(), "Add Chain", name)) set("Add Chain", {name, joint, joint, ""});
    help("Of the joint that is chosen alone, until it gets another end");
    draw_goals(c, *s, joint);
}

void CharacterWorkspace::draw_goals(OpenCharacter& c, const CharacterState& s, const std::string& joint) {
    const auto set = [&](const char* what, const std::string& name) {
        return edit(c, what, {}, [&](cc_char* d) { return cc_char_goal_set(d, name.c_str(), joint.c_str()); });
    };
    section("Goals");
    for (std::size_t i = 0; i < s.goals.size(); ++i) {
        const auto& g = s.goals[i];
        if (ImGui::Selectable(std::format("{}: {}###goal-{}", g.name, c.label(g.joint), g.name).c_str(), static_cast<int>(i) == c.goal)) c.goal = static_cast<int>(i);
    }
    if (const CharacterState::Goal* g = chosen(s.goals, c.goal)) {
        ImGui::PushID("goal");
        ImGui::BeginDisabled(joint.empty());
        if (ImGui::SmallButton("Move Here")) set("Goal Joint", g->name);
        help("To the joint that is chosen");
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove")) {
            edit(c, "Remove Goal", {}, [&](cc_char* d) { return cc_char_goal_set(d, g->name.c_str(), nullptr); });
            c.goal = -1;
        }
        ImGui::PopID();
    }
    if (std::string name; add_row("##goal", "Name", new_goal_, !joint.empty(), "Add Goal", name)) set("Add Goal", name);
    help("On the joint that is chosen");
}

// --- Sockets ---

void CharacterWorkspace::draw_sockets(OpenCharacter& c) {
    const auto s = c.state();
    const std::string joint = joint_of(c);
    section("Standard");
    for (int i = 0; i < cc_char_standard_socket_count(); ++i) {
        const std::string name = cc_char_standard_socket_name(i), role = cc_char_standard_socket_role(i);
        if (i > 0) beside(name.c_str());
        if (ImGui::Button(name.c_str())) edit(c, "Place " + name, {}, [&](cc_char* d) { return cc_char_place_standard_socket(d, c.rig(), name.c_str()); });
        help("Puts it where it usually is, on the joint of " + role);
    }
    if (ImGui::Button("Mirror L>R")) mirror(c, CC_SIDE_LEFT, CC_MIRROR_SOCKETS);
    help("The sockets named for the left side, copied to the right");
    beside("Mirror R>L");
    if (ImGui::Button("Mirror R>L")) mirror(c, CC_SIDE_RIGHT, CC_MIRROR_SOCKETS);
    help("The sockets named for the right side, copied to the left");

    section(std::format("Sockets ({})###sockets", s->sockets.size()).c_str());
    for (std::size_t i = 0; i < s->sockets.size(); ++i) {
        const auto& k = s->sockets[i];
        if (ImGui::Selectable(std::format("{}: {}###socket-{}", k.name, c.label(k.joint), k.name).c_str(), static_cast<int>(i) == c.socket)) c.socket = static_cast<int>(i);
    }
    if (const CharacterState::Socket* now = chosen(s->sockets, c.socket)) {
        CharacterState::Socket k = *now;
        const auto set = [&](const std::string& what, const std::string& key) {
            return edit(c, what, key, [&](cc_char* d) {
                return cc_char_socket_set(d, k.name.c_str(), k.joint.c_str(), k.position.data(), k.rotation.data(), k.scale.data());
            });
        };
        section(k.name.c_str());
        ImGui::PushItemWidth(-ImGui::GetFontSize() * 5);
        const std::string key = "socket:" + k.name;
        if (ImGui::DragFloat3("Position", k.position.data(), 0.002f, -100, 100, "%.3f")) set("Move " + k.name, key);
        help("In the model at rest. It moves with its joint");
        if (ImGui::DragFloat3("Rotation", k.rotation.data(), 0.25f, -360, 360, "%.1f")) set("Turn " + k.name, key);
        if (ImGui::DragFloat3("Scale", k.scale.data(), 0.005f, 0.001f, 100, "%.3f")) set("Scale " + k.name, key);
        ImGui::PopItemWidth();
        ImGui::BeginDisabled(joint.empty());
        if (ImGui::SmallButton("Move Here")) k.joint = joint, set("Socket Joint", {});
        help("To the joint that is chosen. Its place in the model stays");
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove")) {
            edit(c, "Remove Socket", {}, [&](cc_char* d) { return cc_char_socket_set(d, k.name.c_str(), nullptr, nullptr, nullptr, nullptr); });
            c.socket = -1;
        }
    }
    ImGui::Separator();
    if (std::string name; add_row("##socket", "Name", new_socket_, !joint.empty(), "Add Socket", name)) attempt(c, [&] { c.add_socket(name, c.joint); });
    help("On the joint that is chosen");
}

// --- Metrics ---

void CharacterWorkspace::draw_metrics(OpenCharacter& c) {
    const auto s = c.state();
    if (ImGui::Button("Compute")) attempt(c, [&] { c.compute_metrics(); });
    help("Measures the reference pose. What is marked keeps its value");
    struct Row {
        const char* name;
        std::uint32_t bit;
        float cc_metrics::* value;
    };
    constexpr Row rows[] = {{"Height", CC_METRIC_HEIGHT, &cc_metrics::height}, {"Eye Height", CC_METRIC_EYE_HEIGHT, &cc_metrics::eye_height},
                            {"Width", CC_METRIC_WIDTH, &cc_metrics::width}, {"Hip Height", CC_METRIC_HIP_HEIGHT, &cc_metrics::hip_height}};
    for (const Row& r : rows) {
        cc_metrics m = s->metrics;
        const auto set = [&](const std::string& what, const std::string& key) { return edit(c, what, key, [&](cc_char* d) { return cc_char_metrics_set(d, &m); }); };
        ImGui::PushID(r.name);
        bool own = m.overridden & r.bit;
        if (ImGui::Checkbox("##own", &own)) m.overridden ^= r.bit, set(std::string("Keep ") + r.name, {});
        help("Compute leaves it as it is");
        ImGui::PopID();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
        if (ImGui::DragFloat(r.name, &(m.*r.value), 0.002f, 0, 1000, "%.3f")) m.overridden |= r.bit, set(std::string("Set ") + r.name, std::string("metric:") + r.name);
    }
    const cc_overlay_capsule& capsule = *cc_overlay_get_capsule(s->overlay.get());
    section("Capsule");
    ImGui::TextDisabled("Radius %.3f, height %.3f", capsule.radius, capsule.height);
}

// --- Validation ---

void CharacterWorkspace::draw_checks(OpenCharacter& c) {
    const auto s = c.state();
    const int errors = s->count(CC_SEVERITY_ERROR), warnings = s->count(CC_SEVERITY_WARNING);
    ImGui::TextColored(tone(errors ? Tone::error : Tone::success), "%s", errors ? counted(errors, "error").c_str() : "No errors");
    ImGui::SameLine();
    ImGui::TextDisabled("%s%s", counted(warnings, "warning").c_str(), s->locked ? ", locked" : "");
    for (std::size_t i = 0; i < s->issues.size(); ++i) {
        const CharacterState::Issue& issue = s->issues[i];
        ImGui::PushStyleColor(ImGuiCol_Text, issue.severity == CC_SEVERITY_ERROR     ? tone(Tone::error)
                                             : issue.severity == CC_SEVERITY_WARNING ? tone(Tone::warning)
                                                                                     : ImGui::GetStyleColorVec4(ImGuiCol_Text));
        const bool pressed = ImGui::Selectable(std::format("{}###issue-{}", issue.message, i).c_str());
        ImGui::PopStyleColor();
        if (pressed) choose_subject(c, issue.subject);
    }
}

}  // namespace mason::editor
