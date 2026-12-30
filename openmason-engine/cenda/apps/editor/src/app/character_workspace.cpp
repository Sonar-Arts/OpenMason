#include "app/character_workspace.hpp"

#include "app/cards.hpp"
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

constexpr const char *kMapping = "Characterization###character.mapping", *kHierarchy = "Character Hierarchy###character.hierarchy",
                     *kView = "Character Viewport###character.view", *kPose = "Reference Pose###character.pose", *kChains = "Chains and Goals###character.chains",
                     *kSockets = "Character Sockets###character.sockets", *kMetrics = "Character Metrics###character.metrics",
                     *kChecks = "Character Validation###character.checks";
constexpr const char* kFacings[] = {"-z", "+z", "-x", "+x"};

// The Java editor has these as numbers, whatever the theme.
constexpr ImVec4 kGood{0.35f, 0.85f, 0.45f, 1}, kBad{0.95f, 0.45f, 0.4f, 1}, kNotice{0.95f, 0.8f, 0.4f, 1}, kRemark{0.7f, 0.72f, 0.78f, 1};

// Its camera, which is not the viewer's and does not follow the settings.
constexpr float kFov = 45, kStartYaw = 200, kDegree = std::numbers::pi_v<float> / 180;
constexpr float kStartPitch = 0.18f / kDegree, kMostPitch = 1.45f / kDegree, kTurn = 0.01f / kDegree;  // a pixel
constexpr float kNearest = 0.2f, kFarthest = 80;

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

// As Java writes a number: half of the last digit goes up, and there is a -0.
std::string fixed(float v, int digits) {
    const double scale = std::pow(10., digits);
    return std::format("{:.{}f}", std::round(static_cast<double>(v) * scale) / scale, digits);
}
std::string degrees(const CharacterState::Vector& r) { return fixed(r[0], 1) + " " + fixed(r[1], 1) + " " + fixed(r[2], 1); }

ImU32 packed(float r, float g, float b, float a = 1) { return ImGui::ColorConvertFloat4ToU32({r, g, b, a}); }

// A tooltip on the last item, at once; none while it is disabled.
void tip(const std::string& text) {
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text.c_str());
}

void colored(const ImVec4& color, const std::string& text) { ImGui::TextColored(color, "%s", text.c_str()); }
void dim(const std::string& text) { ImGui::TextDisabled("%s", text.c_str()); }
void line(const std::string& text) { ImGui::TextUnformatted(text.c_str()); }

std::string trimmed(const std::string& s) {
    constexpr const char* blank = " \t";
    const std::size_t first = s.find_first_not_of(blank);
    return first == std::string::npos ? "" : s.substr(first, s.find_last_not_of(blank) - first + 1);
}

// A name to type and a button that adds it. True once: then it is in `added`.
bool add_row(const char* id, const char* what, std::string& typed, bool possible, const char* button, std::string& added) {
    ImGui::SetNextItemWidth(points(140));
    ImGui::InputTextWithHint(id, what, &typed);
    ImGui::SameLine();
    added = trimmed(typed);
    ImGui::BeginDisabled(!possible || added.empty());
    const bool pressed = ImGui::Button(button);
    ImGui::EndDisabled();
    if (pressed) typed.clear();
    return pressed;
}

std::string describe(std::uint32_t role_state) {
    constexpr std::pair<std::uint32_t, const char*> names[] = {
        {CC_ROLE_MAPPED, "mapped"},       {CC_ROLE_REQUIRED, "required"},           {CC_ROLE_JOINT_MISSING, "joint_missing"},     {CC_ROLE_DUPLICATE, "duplicate"},
        {CC_ROLE_HIERARCHY, "hierarchy"}, {CC_ROLE_SIDE_MISMATCH, "side_mismatch"}, {CC_ROLE_MIRROR_MISMATCH, "mirror_mismatch"}, {CC_ROLE_ERROR, "error"}};
    std::string out;
    for (const auto& [bit, name] : names) {
        if (role_state & bit) out += std::string(out.empty() ? "" : ", ") + name;
    }
    return out;
}

bool is_small(std::string_view role) {
    return role.contains("proximal") || role.contains("intermediate") || role.contains("distal") || role.contains("twist") || role.starts_with("eye") ||
           role == "jaw";
}

ImU32 slot_color(std::uint32_t state) {
    if (state & CC_ROLE_ERROR) return packed(0.95f, 0.35f, 0.3f);
    if (state & CC_ROLE_MIRROR_MISMATCH) return packed(0.95f, 0.8f, 0.3f);
    return state & CC_ROLE_MAPPED ? packed(0.35f, 0.85f, 0.45f) : packed(0.38f, 0.4f, 0.46f);
}

// So that the whole character is in view, from where the camera looks.
void look_at_all(OpenCharacter& c) {
    Vec3 middle{};
    float diagonal = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        const float side = c.high()[i] - c.low()[i];
        middle[i] = (c.low()[i] + c.high()[i]) / 2;
        diagonal += side * side;
    }
    const float radius = std::max(0.2f, std::sqrt(diagonal) / 2);
    c.camera.set_target(middle);
    c.camera.set(std::max(0.5f, radius / std::tan(kFov * kDegree / 2) * 1.1f), c.camera.pitch(), c.camera.yaw(), kFov);
}

}  // namespace

OpenCharacter::OpenCharacter(const fs::path& file, const fs::path& project, const Contributions& known) : CharacterDocument(file, project, known) {
    camera.set(1, kStartPitch, kStartYaw, kFov);  // from the front, a little to its side
    look_at_all(*this);
}

// --- Files ---

bool CharacterWorkspace::failed(const char* doing, const fs::path& file, const std::string& why, std::string* error) {
    (active() ? active()->error : error_) = std::format("Could not {} {}: {}", doing, to_utf8(file.filename()), why);
    if (error) *error = why;
    return false;
}

bool CharacterWorkspace::create(const fs::path& model, std::string* error) {
    try {
        documents_.add(std::make_shared<OpenCharacter>(model, fs::path(), known_));
        error_.clear();
        return true;
    } catch (const std::exception& e) {
        return failed("load", model, e.what(), error);
    }
}

bool CharacterWorkspace::open_file(const fs::path& file, std::string* error) {
    if (const Document* open = documents_.find(file)) return documents_.activate(open), true;
    try {
        documents_.add(std::make_shared<OpenCharacter>(file, session_.is_open() ? session_.root() : fs::path(), known_));
        error_.clear();
        return true;
    } catch (const std::exception& e) {
        return failed("open", file, e.what(), error);
    }
}

// --- Edits ---

bool CharacterWorkspace::attempt(OpenCharacter& c, const char* setter, const std::function<void()>& what) {
    try {
        what();
        return true;
    } catch (const Refused& e) {
        c.error = *setter ? std::string(setter) + ": " + e.said : e.said;
    } catch (const std::exception& e) {
        c.error = e.what();
    }
    return false;
}

bool CharacterWorkspace::edit(OpenCharacter& c, const char* setter, const std::string& label, const std::string& merge_key,
                              const std::function<int(cc_char*)>& change) {
    return attempt(c, setter, [&] { c.edit(label, merge_key, change); });
}

void CharacterWorkspace::mirror(OpenCharacter& c, int from_side, std::uint32_t what) {
    attempt(c, "mirror", [&] {
        const CharacterDocument::Mirrored done = c.mirror(from_side, what);
        c.note = std::format("Mirror: {} written", done.written);
        if (done.skipped > 0) c.note += std::format(", {} skipped (see Validation)", done.skipped);
    });
}

void CharacterWorkspace::click_joint(OpenCharacter& c, int joint) {
    const CharacterDocument::Joint* const j = chosen(c.joints(), joint);
    c.joint = joint;
    c.socket = -1;
    const auto s = c.state();
    const auto& roles = s->profile->roles;
    if (const auto* role = chosen(roles, c.role); role && c.assigning && j) {
        if (edit(c, "setRole", "set role " + role->name, {}, [&](cc_char* d) { return cc_char_role_set(d, role->name.c_str(), j->id.c_str()); })) {
            c.assigning = false;
        }
        return;
    }
    c.role = -1;
    for (const CharacterState::Role& r : s->roles) {
        const auto slot = std::ranges::find(roles, r.name, &CharacterProfile::Role::name);
        if (j && r.joint == j->id && slot != roles.end()) c.role = static_cast<int>(slot - roles.begin());
    }
}

void CharacterWorkspace::choose_subject(OpenCharacter& c, const std::string& subject) {
    const auto s = c.state();
    const auto& roles = s->profile->roles;
    if (const auto role = std::ranges::find(roles, subject, &CharacterProfile::Role::name); role != roles.end()) {
        c.role = static_cast<int>(role - roles.begin());
        if (const std::string* joint = s->joint_of(subject)) c.joint = c.joint_index(*joint);
    }
    if (const int joint = c.joint_index(subject); joint >= 0) c.joint = joint;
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
    const OpenCharacter* const c = active();
    DocumentHeader header(c, header_actions);
    if (header.button("New from Model...", "Characterize a model (.omo, or any model container a plugin reads)") && on_new) on_new();
    header.files();
    header.history();
    header.divide();
    header.reset_layout();
    if (!c) return header.about("No character open");
    const auto s = c->state();
    std::string name = s->name;
    if (trimmed(name).empty()) name = c->path().empty() ? "character" : to_utf8(c->path().stem());
    header.about(header_text(*c, name) + (s->locked ? "  [locked]" : ""));
}

void CharacterWorkspace::draw_panels(float, bool shown) {
    const bool came = shown && !was_shown_;
    was_shown_ = shown;
    if (!shown) return;
    OpenCharacter* const c = active();
    // The first time, ImGui shows the last one drawn of those in one place: the pose.
    const auto panel = [&](const char* name, void (CharacterWorkspace::*draw)(OpenCharacter&), ImGuiWindowFlags flags = 0) {
        if (ImGui::Begin(name, nullptr, flags) && c) {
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
        draw_messages();
        if (c) {
            ImGui::PushID(c);
            draw_mapping(*c);
            ImGui::PopID();
        } else {
            draw_empty();
        }
    }
    ImGui::End();
    panel(kView, &CharacterWorkspace::draw_view, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (c && !ImGui::IsAnyItemActive()) c->seal();  // whatever was dragged was let go
    if (came) ImGui::SetWindowFocus(kView);
}

void CharacterWorkspace::draw_messages() {
    const auto message = [](std::string& text, const ImVec4& color, const char* button) {
        if (text.empty()) return;
        colored(color, text);
        ImGui::SameLine();
        if (ImGui::SmallButton(button)) text.clear();
    };
    OpenCharacter* const c = active();
    message(c ? c->error : error_, kBad, "ok##err");
    if (c) message(c->note, kNotice, "ok##note");
}

void CharacterWorkspace::draw_empty() {
    ImGui::TextWrapped("No character is open. Characterize a model with New from Model..., or Open... an .omchar.");
    ImGui::Spacing();
    if (ImGui::Button("New from Model...##empty") && on_new) on_new();
}

// --- Characterization ---

void CharacterWorkspace::draw_mapping(OpenCharacter& c) {
    const auto s = c.state();
    const CharacterProfile& profile = *s->profile;
    std::string name = s->name;
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputTextWithHint("##charName", "Character name", &name)) {
        edit(c, "set", "rename", "name", [&](cc_char* d) { return cc_char_set_string(d, CC_FIELD_NAME, name.c_str()); });
    }
    if (!profile.problem.empty()) colored(kNotice, profile.problem);

    ImGui::BeginDisabled(s->locked);
    ImGui::SetNextItemWidth(points(130));
    if (ImGui::BeginCombo("Profile", profile.id.c_str())) {
        for (int i = 0; i < cc_profile_builtin_count(); ++i) {
            const char* const id = cc_profile_builtin_id(i);
            if (!ImGui::Selectable(id, id == profile.id)) continue;
            edit(c, "set", "profile", {}, [&](cc_char* d) { return cc_char_set_string(d, CC_FIELD_PROFILE, id); });
            c.role = -1;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(60));
    if (ImGui::BeginCombo("Facing", s->facing.c_str())) {
        for (const char* f : kFacings) {
            if (ImGui::Selectable(f, s->facing == f)) edit(c, "set", "facing", {}, [&](cc_char* d) { return cc_char_set_string(d, CC_FIELD_FACING, f); });
        }
        ImGui::EndCombo();
    }
    tip("The model's forward axis (auto-map detects it)");
    if (ImGui::Button("Auto-Map")) {
        attempt(c, "autoMap", [&] {
            const std::size_t mapped = c.auto_map().matches.size();
            c.note = std::format("Auto-map: {} role(s), facing {}", mapped, c.state()->facing);
        });
    }
    tip("Map roles from the skeleton: names + positions (sides come from geometry)");
    ImGui::SameLine();
    if (ImGui::Button("Mirror L>R")) mirror(c, CC_SIDE_LEFT, CC_MIRROR_ROLES);
    tip("Map the right side's roles to the joints mirroring the left side's");
    ImGui::SameLine();
    if (ImGui::Button("Mirror R>L")) mirror(c, CC_SIDE_RIGHT, CC_MIRROR_ROLES);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(s->locked ? "Unlock###lock" : "Lock###lock")) attempt(c, s->locked ? "unlock" : "", [&] { c.lock(!s->locked); });
    tip("Lock freezes roles, skeleton, reference pose, profile and facing (refused while there are errors)");

    int mapped = 0, missing = 0;
    for (const std::uint32_t state : s->role_states) {
        if (state & CC_ROLE_MAPPED) ++mapped;
        else if (state & CC_ROLE_REQUIRED) ++missing;
    }
    line(std::format("{} of {} roles mapped", mapped, profile.roles.size()));
    if (missing > 0) {
        ImGui::SameLine();
        colored(kBad, std::format("{} required missing", missing));
    }
    draw_role(c, *c.state());
    draw_body(c, *c.state());
}

// The role that is chosen. Its buttons can be pressed on a locked character too; the engine then says no.
void CharacterWorkspace::draw_role(OpenCharacter& c, const CharacterState& s) {
    const auto* const role = chosen(s.profile->roles, c.role);
    if (!role) return dim("Pick a slot, then a joint (hierarchy or viewport).");
    const std::string* const joint = s.joint_of(role->name);
    line(std::format("Role {}: {}", role->name, joint ? c.label(*joint) : "(unmapped)"));
    ImGui::SameLine();
    if (ImGui::SmallButton(c.assigning ? "Picking...###assign" : "Assign###assign")) c.assigning = !c.assigning;
    tip("Then click a joint in the hierarchy or the viewport");
    if (!joint) return;
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear##role")) edit(c, "setRole", "clear role", {}, [&](cc_char* d) { return cc_char_role_set(d, role->name.c_str(), nullptr); });
    ImGui::SameLine();
    if (ImGui::SmallButton("Select joint##role")) c.joint = c.joint_index(*joint);
}

void CharacterWorkspace::draw_body(OpenCharacter& c, const CharacterState& s) {
    const auto& roles = s.profile->roles;
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float size = std::max(points(160), std::min(room.x, room.y - points(4)));
    const ImVec2 corner = ImGui::GetCursorScreenPos(), at{corner.x + (room.x - size) / 2, corner.y};
    ImGui::InvisibleButton("##diagram", {std::max(room.x, 1.f), size});
    const bool hovered = ImGui::IsItemHovered(), clicked = ImGui::IsItemClicked();
    const auto place = [&](const CharacterProfile::Role& r) { return ImVec2{at.x + r.place[0] * size, at.y + r.place[1] * size}; };
    ImDrawList* const draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(at, {at.x + size, at.y + size}, packed(0.1f, 0.11f, 0.14f), points(6));
    for (const auto& r : roles) {
        if (const auto* parent = chosen(roles, r.parent)) draw->AddLine(place(r), place(*parent), packed(0.4f, 0.42f, 0.48f), points(1.5f));
    }
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    int under = -1;
    float nearest = 0;
    for (std::size_t i = 0; i < roles.size(); ++i) {
        const std::uint32_t state = s.role_states[i];
        const ImVec2 p = place(roles[i]);
        const float radius = size * (is_small(roles[i].name) ? 0.009f : 0.017f) + points(2);
        draw->AddCircleFilled(p, radius, slot_color(state));
        if (state & CC_ROLE_REQUIRED) draw->AddCircle(p, radius + points(1.5f), packed(0.9f, 0.9f, 0.95f, 0.8f), 0, points(1.2f));
        if (static_cast<int>(i) == c.role) draw->AddCircle(p, radius + points(4), packed(0.3f, 0.75f, 1), 0, points(2.5f));
        const float away = std::hypot(mouse.x - p.x, mouse.y - p.y);
        if (away < radius + points(4) && (under < 0 || away < nearest)) {
            under = static_cast<int>(i);
            nearest = away;
        }
    }
    const auto* const role = chosen(roles, under);
    if (!role) return;
    const std::string* const joint = s.joint_of(role->name);
    if (hovered) {
        ImGui::SetTooltip("%s%s\n%s\n%s", role->name.c_str(), role->required ? " (required)" : "", joint ? c.label(*joint).c_str() : "unmapped",
                          describe(s.role_states[static_cast<std::size_t>(under)]).c_str());
    }
    if (!clicked) return;
    c.role = under;
    c.assigning = true;
    if (joint) c.joint = c.joint_index(*joint);
}

// --- Hierarchy ---

void CharacterWorkspace::draw_hierarchy(OpenCharacter& c) {
    const auto s = c.state();
    const auto& joints = c.joints();
    if (c.has_bones()) {
        ImGui::Checkbox("Bones only", &bones_only_);
        tip("Roles map bones when the model has them");
        ImGui::SameLine();
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##jointFilter", "Filter", &filter_);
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
        const bool open = ImGui::TreeNodeEx(joint.id.c_str(), flags, "%s%s", joint.label().c_str(), joint.bone ? "" : "  (part)");
        const bool clicked = ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen();
        if (const auto it = roles.find(joint.id); it != roles.end()) {
            ImGui::SameLine();
            colored(kGood, "[" + it->second + "]");
        }
        if (clicked) click_joint(c, j);
        return open;
    };
    ImGui::BeginChild("##joints");
    const std::string wanted = lower(trimmed(filter_));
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
                if (!row(j, leaf | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth)) continue;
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
    if (OpenCharacter* c = active()) look_at_all(*c);
}

ImVec2 CharacterWorkspace::on_screen(const Vec3& p) const {
    const OpenCharacter* const c = active();
    if (!c || size_.x < 1 || size_.y < 1) return {};
    const Mat4 v = c->camera.view(), m = c->camera.projection(size_.x / size_.y);
    Vec3 e{};
    for (std::size_t r = 0; r < 3; ++r) e[r] = v[r] * p[0] + v[r + 4] * p[1] + v[r + 8] * p[2] + v[r + 12];
    return {at_.x + size_.x * (m[0] * e[0] / -e[2] + 1) / 2, at_.y + size_.y * (1 - m[5] * e[1] / -e[2]) / 2};
}

void CharacterWorkspace::draw_view(OpenCharacter& c) {
    const ImVec2 room = ImGui::GetContentRegionAvail();
    at_ = ImGui::GetCursorScreenPos();
    size_ = {std::max(room.x, 1.f), std::max(points(120), room.y - ImGui::GetFrameHeightWithSpacing() - points(4))};
    try {
        if (!viewport_) viewport_ = std::make_unique<Viewport>();
    } catch (const std::exception& e) {
        return ImGui::TextWrapped("Viewport unavailable: %s", e.what());
    }
    try {
        const auto s = c.state();
        if (!c.gpu) c.gpu = std::make_unique<GpuModel>(c.model());
        Scene scene;
        scene.asset = &c.model();
        scene.model = c.gpu.get();
        scene.skin = cc_overlay_skin(s->overlay.get());
        CharacterShapes shapes = shapes_;
        shapes.joint = c.joint;
        shapes.socket = c.socket;
        shapes.socket_size = std::max(0.04f, c.camera.distance() * 0.03f);
        draw_character(c, *s, shapes, viewport_->shapes());
        ViewOptions options;
        options.preview = true;
        options.grid = floor_;
        options.ground = c.model().low[1];
        // A viewport only knows its own scale when panels may leave the main window.
        const float own = ImGui::GetWindowViewport()->FramebufferScale.x, scale = own > 0 ? own : ImGui::GetIO().DisplayFramebufferScale.x;
        const auto pixels = [&](float length) { return std::max(1, static_cast<int>(length * scale)); };
        viewport_->render(pixels(size_.x), pixels(size_.y), c.camera, {&scene, mesh_ ? 1u : 0u}, options);
    } catch (const std::exception& e) {
        return ImGui::TextWrapped("Viewport: %s", e.what());
    }
    // GL's rows go upwards.
    ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(viewport_->texture()), at_, {at_.x + size_.x, at_.y + size_.y}, {0, 1}, {1, 0});
    ImGui::InvisibleButton("##characterViewport", size_);
    move_camera(c);
    draw_toggles();
}

void CharacterWorkspace::move_camera(OpenCharacter& c) {
    if (!ImGui::IsItemHovered() && !ImGui::IsItemActive()) return;
    const ImGuiIO& io = ImGui::GetIO();
    Camera& camera = c.camera;
    const auto set = [&](float distance, float pitch, float yaw) { camera.set(distance, std::clamp(pitch, -kMostPitch, kMostPitch), yaw, kFov); };
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3)) {
        set(camera.distance(), camera.pitch() + io.MouseDelta.y * kTurn, camera.yaw() - io.MouseDelta.x * kTurn);
    } else if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
        const float yaw = camera.yaw() * kDegree, step = camera.distance() * 0.0016f;
        const Vec3 t = camera.target();
        camera.set_target({t[0] - std::cos(yaw) * io.MouseDelta.x * step, t[1] + io.MouseDelta.y * step, t[2] + std::sin(yaw) * io.MouseDelta.x * step});
    }
    if (io.MouseWheel != 0) set(std::clamp(camera.distance() * std::pow(0.88f, io.MouseWheel), kNearest, kFarthest), camera.pitch(), camera.yaw());
    if (ImGui::IsItemActivated()) pressed_ = io.MousePos;
    const float dx = io.MousePos.x - pressed_.x, dy = io.MousePos.y - pressed_.y;
    if (!ImGui::IsItemDeactivated() || dx * dx + dy * dy >= 9) return;

    constexpr float reach = 8;  // pixels
    const Ray ray = ray_at({camera.view(), camera.projection(size_.x / size_.y), size_.x, size_.y}, io.MousePos.x - at_.x, io.MousePos.y - at_.y);
    const float spread = std::tan(kFov * kDegree / 2) * 2 / size_.y * reach;
    std::int32_t index = -1;
    const auto s = c.state();
    const cc_overlay* const o = s->overlay.get();
    switch (cc_overlay_pick(o, ray.origin.data(), ray.direction.data(), 0.004f, spread, 1, &index, nullptr)) {
        case CC_PICK_JOINT: return click_joint(c, index);
        case CC_PICK_SOCKET:
            c.socket = cc_overlay_sockets(o)[index].index;
            c.joint = -1;
            return;
        default:
            if (!c.assigning) c.joint = c.socket = -1;
    }
}

void CharacterWorkspace::draw_toggles() {
    ImGui::Checkbox("Mesh", &mesh_);
    ImGui::SameLine();
    ImGui::Checkbox("Bones", &shapes_.bones);
    ImGui::SameLine();
    ImGui::Checkbox("Chains", &shapes_.chains);
    ImGui::SameLine();
    ImGui::Checkbox("Sockets", &shapes_.sockets);
    ImGui::SameLine();
    ImGui::Checkbox("Capsule", &shapes_.capsule);
    ImGui::SameLine();
    ImGui::Checkbox("Lines", &shapes_.lines);
    ImGui::SameLine();
    ImGui::Checkbox("X-ray", &shapes_.through);
    tip("Overlay drawn through the mesh");
    ImGui::SameLine();
    ImGui::Checkbox("Floor", &floor_);
}

// --- Reference pose ---

void CharacterWorkspace::draw_pose(OpenCharacter& c) {
    const auto s = c.state();
    ImGui::BeginDisabled(s->locked);
    dim("Fit to the profile (rest normalization):");
    for (const std::string& pose : s->profile->poses) {
        if (ImGui::Button(("Fit " + pose + "-pose").c_str())) {
            attempt(c, "fitReferencePose", [&] { c.note = std::format("Fit {}: {} joint(s) turned", pose, c.fit_pose(pose)); });
        }
        ImGui::SameLine();
    }
    if (ImGui::Button("Clear")) attempt(c, "setPose", [&] { c.clear_pose(); });
    tip("Back to the rest pose");
    ImGui::Separator();
    if (const auto* joint = chosen(c.joints(), c.joint)) {
        line("Joint " + joint->label());
        const auto turned = std::ranges::find(s->pose, joint->id, &CharacterState::Turned::joint);
        auto rotation = turned == s->pose.end() ? joint->rotation : turned->rotation;
        const auto set = [&](const std::string& what, const std::string& key, const float* to) {
            edit(c, "setPose", what + " " + joint->label(), key, [&](cc_char* d) { return cc_char_pose_set(d, joint->id.c_str(), to); });
        };
        if (ImGui::DragFloat3("Rotation##pose", rotation.data(), 0.25f, -360, 360, "%.2f")) set("rotate", "pose:" + joint->id, rotation.data());
        tip("Local Euler XYZ degrees (absolute, like an animation key)");
        dim("rest " + degrees(joint->rotation));
        if (turned != s->pose.end()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Reset joint")) set("reset", {}, nullptr);
        }
    } else {
        dim("Select a joint to rotate it by hand.");
    }
    ImGui::EndDisabled();
    ImGui::Separator();
    dim(std::format("{} posed joint(s)", s->pose.size()));
    // The Java editor writes the angles too, but behind the mark after which nothing shows.
    for (const CharacterState::Turned& t : s->pose) {
        const int j = c.joint_index(t.joint);
        if (ImGui::Selectable(std::format("{}##{}", c.label(t.joint), t.joint).c_str(), j == c.joint)) click_joint(c, j);
    }
}

// --- Chains and goals ---

void CharacterWorkspace::draw_chains(OpenCharacter& c) {
    const auto s = c.state();
    const std::string joint = joint_of(c);
    const auto set = [&](const char* what, const CharacterState::Chain& k) {
        return edit(c, "setChain", what, {}, [&](cc_char* d) { return cc_char_chain_set(d, k.name.c_str(), k.start.c_str(), k.end.c_str(), k.goal.c_str()); });
    };
    dim("Retarget chains (start is an ancestor of end)");
    if (ImGui::BeginTable("##chains", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable)) {
        for (const char* column : {"Chain", "Start", "End", "Goal"}) ImGui::TableSetupColumn(column);
        ImGui::TableHeadersRow();
        for (std::size_t i = 0; i < s->chains.size(); ++i) {
            const CharacterState::Chain& k = s->chains[i];
            const Color color = chain_color(i);
            ImGui::TableNextColumn();
            ImGui::PushStyleColor(ImGuiCol_Text, packed(color[0], color[1], color[2]));
            if (ImGui::Selectable(std::format("{}##c{}", k.name, i).c_str(), static_cast<int>(i) == c.chain, ImGuiSelectableFlags_SpanAllColumns)) {
                c.chain = static_cast<int>(i);
            }
            ImGui::PopStyleColor();
            for (const std::string& cell : {c.label(k.start), c.label(k.end), k.goal}) {
                ImGui::TableNextColumn();
                line(cell);
            }
        }
        ImGui::EndTable();
    }
    if (const CharacterState::Chain* now = chosen(s->chains, c.chain)) {
        CharacterState::Chain k = *now;
        ImGui::BeginDisabled(joint.empty());
        if (ImGui::SmallButton("Start <- joint")) k.start = joint, set("chain start", k);
        ImGui::SameLine();
        if (ImGui::SmallButton("End <- joint")) k.end = joint, set("chain end", k);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(points(110));
        if (ImGui::BeginCombo("Goal##chainGoal", trimmed(k.goal).empty() ? "(none)" : k.goal.c_str())) {
            if (ImGui::Selectable("(none)")) k.goal.clear(), set("chain goal", k);
            for (const auto& g : s->goals) {
                if (ImGui::Selectable(g.name.c_str())) k.goal = g.name, set("chain goal", k);
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove##chain")) {
            edit(c, "setChain", "remove chain", {}, [&](cc_char* d) { return cc_char_chain_set(d, k.name.c_str(), nullptr, nullptr, nullptr); });
            c.chain = -1;
        }
    }
    if (std::string name; add_row("##newChain", "chain name", new_chain_, !joint.empty(), "Add on joint##chain", name)) set("add chain", {name, joint, joint, ""});
    tip("A one-joint chain on the selected joint; then set its end");
    ImGui::Separator();
    draw_goals(c, *s, joint);
}

void CharacterWorkspace::draw_goals(OpenCharacter& c, const CharacterState& s, const std::string& joint) {
    const auto set = [&](const char* what, const std::string& name, const char* to) {
        return edit(c, "setIkGoal", what, {}, [&](cc_char* d) { return cc_char_goal_set(d, name.c_str(), to); });
    };
    dim("IK goals");
    for (std::size_t i = 0; i < s.goals.size(); ++i) {
        const auto& g = s.goals[i];
        if (ImGui::Selectable(std::format("{}  ->  {}##g{}", g.name, c.label(g.joint), i).c_str(), static_cast<int>(i) == c.goal)) c.goal = static_cast<int>(i);
    }
    if (const CharacterState::Goal* g = chosen(s.goals, c.goal)) {
        ImGui::BeginDisabled(joint.empty());
        if (ImGui::SmallButton("Joint <- selected##goal")) set("goal joint", g->name, joint.c_str());
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove##goal")) {
            set("remove goal", g->name, nullptr);
            c.goal = -1;
        }
    }
    if (std::string name; add_row("##newGoal", "goal name", new_goal_, !joint.empty(), "Add on joint##goal", name)) set("add goal", name, joint.c_str());
}

// --- Sockets ---

void CharacterWorkspace::draw_sockets(OpenCharacter& c) {
    const auto s = c.state();
    const std::string joint = joint_of(c);
    dim("Standard sockets (placed on their role's joint):");
    // One row, also where it is wider than the panel.
    for (int i = 0; i < cc_char_standard_socket_count(); ++i) {
        const std::string name = cc_char_standard_socket_name(i);
        if (ImGui::SmallButton(name.c_str())) {
            edit(c, "placeStandardSocket", "place " + name, {}, [&](cc_char* d) { return cc_char_place_standard_socket(d, c.rig(), name.c_str()); });
        }
        tip(std::format("On the {} role's joint", cc_char_standard_socket_role(i)));
        ImGui::SameLine();
    }
    if (ImGui::SmallButton("Mirror L>R##sockets")) mirror(c, CC_SIDE_LEFT, CC_MIRROR_SOCKETS);
    ImGui::SameLine();
    if (ImGui::SmallButton("Mirror R>L##sockets")) mirror(c, CC_SIDE_RIGHT, CC_MIRROR_SOCKETS);
    ImGui::Separator();
    for (std::size_t i = 0; i < s->sockets.size(); ++i) {
        const auto& k = s->sockets[i];
        if (ImGui::Selectable(std::format("{}  ->  {}##s{}", k.name, c.label(k.joint), i).c_str(), static_cast<int>(i) == c.socket)) c.socket = static_cast<int>(i);
    }
    if (const CharacterState::Socket* now = chosen(s->sockets, c.socket)) {
        CharacterState::Socket k = *now;
        const auto set = [&](const std::string& what, const std::string& key) {
            return edit(c, "setSocket", what, key, [&](cc_char* d) {
                return cc_char_socket_set(d, k.name.c_str(), k.joint.c_str(), k.position.data(), k.rotation.data(), k.scale.data());
            });
        };
        ImGui::Separator();
        line("Socket " + k.name);
        const std::string key = "socket:" + k.name;
        if (ImGui::DragFloat3("Position", k.position.data(), 0.002f, -100, 100, "%.3f")) set("move " + k.name, key);
        tip("Rest model space (moves with the joint)");
        if (ImGui::DragFloat3("Rotation##socket", k.rotation.data(), 0.25f, -360, 360, "%.1f")) set("rotate " + k.name, key);
        if (ImGui::DragFloat3("Scale##socket", k.scale.data(), 0.005f, 0.001f, 100, "%.3f")) set("scale " + k.name, key);
        ImGui::BeginDisabled(joint.empty());
        if (ImGui::SmallButton("Joint <- selected##socket")) k.joint = joint, set("socket joint", {});
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove##socket")) {
            edit(c, "removeSocket", "remove socket", {}, [&](cc_char* d) { return cc_char_socket_set(d, k.name.c_str(), nullptr, nullptr, nullptr, nullptr); });
            c.socket = -1;
        }
    }
    ImGui::Separator();
    if (std::string name; add_row("##newSocket", "socket name", new_socket_, !joint.empty(), "Add on joint##socket", name)) {
        attempt(c, "setSocket", [&] { c.add_socket(name, c.joint); });
    }
    tip("A custom socket on the selected joint");
}

// --- Metrics ---

void CharacterWorkspace::draw_metrics(OpenCharacter& c) {
    if (ImGui::Button("Compute")) attempt(c, "computeMetrics", [&] { c.compute_metrics(); });
    tip("Measure the reference pose (typed values are kept as overrides)");
    const auto s = c.state();
    struct Row {
        const char* name;
        std::uint32_t bit;
        float cc_metrics::* value;
    };
    constexpr Row rows[] = {{"Height", CC_METRIC_HEIGHT, &cc_metrics::height}, {"Eye height", CC_METRIC_EYE_HEIGHT, &cc_metrics::eye_height},
                            {"Width", CC_METRIC_WIDTH, &cc_metrics::width}, {"Hip height", CC_METRIC_HIP_HEIGHT, &cc_metrics::hip_height}};
    for (const Row& r : rows) {
        cc_metrics m = s->metrics;
        const auto set = [&](const std::string& what, const std::string& key) {
            return edit(c, "setMetrics", what, key, [&](cc_char* d) { return cc_char_metrics_set(d, &m); });
        };
        bool own = m.overridden & r.bit;
        if (ImGui::Checkbox((std::string("##ov") + r.name).c_str(), &own)) m.overridden ^= r.bit, set("metric override", {});
        tip("Overridden: Compute keeps the typed value");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(points(120));
        if (ImGui::DragFloat(r.name, &(m.*r.value), 0.002f, 0, 1000, "%.3f")) m.overridden |= r.bit, set("edit " + lower(r.name), std::string("metric:") + r.name);
    }
    const cc_overlay_capsule& capsule = *cc_overlay_get_capsule(s->overlay.get());
    ImGui::Separator();
    dim("Capsule preview: radius " + fixed(capsule.radius, 3) + ", height " + fixed(capsule.height, 3));
    ImGui::Checkbox("Capsule", &shapes_.capsule);
    ImGui::SameLine();
    ImGui::Checkbox("Eye / hip lines", &shapes_.lines);
}

// --- Validation ---

void CharacterWorkspace::draw_checks(OpenCharacter& c) {
    const auto s = c.state();
    if (const int errors = s->count(CC_SEVERITY_ERROR)) colored(kBad, std::format("{} error(s)", errors));
    else colored(kGood, "No errors");
    ImGui::SameLine();
    dim(std::format("{} warning(s){}", s->count(CC_SEVERITY_WARNING), s->locked ? "   mapping locked" : ""));
    for (std::size_t i = 0; i < s->issues.size(); ++i) {
        const CharacterState::Issue& issue = s->issues[i];
        ImGui::PushStyleColor(ImGuiCol_Text, issue.severity == CC_SEVERITY_ERROR ? kBad : issue.severity == CC_SEVERITY_WARNING ? kNotice : kRemark);
        const bool pressed = ImGui::Selectable(std::format("{}##i{}", issue.message, i).c_str());
        ImGui::PopStyleColor();
        if (pressed) choose_subject(c, issue.subject);
    }
}

}  // namespace mason::editor
