#include "agent/args.hpp"
#include "agent/character_desk.hpp"
#include "agent/loose_args.hpp"
#include "model/model_file.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace mason::editor::agent {

namespace {

using Vector = CharacterState::Vector;

constexpr DocumentWords kWords{"no character is open: char_open a model or an .omchar first", "the Character workspace", "char_save", "omchar", "Character"};
constexpr const char* kSections = "roles, joints, pose, limits, chains, goals, sockets, metrics, issues, profile";
constexpr std::string_view kSeverities[] = {"info", "warning", "error"};
constexpr std::string_view kChecks[] = {"other", "no_skeleton", "hash_mismatch", "unknown_joint", "joint_missing", "joint_added", "joint_reparented", "joint_kind_changed", "joint_renamed", "chain_order",
                                        "chain_goal", "limit_inverted", "metric_negative", "required_missing", "duplicate_joint", "hierarchy_order", "mirror_asymmetric", "side_mismatch", "unknown_role",
                                        "profile_mismatch", "side_from_geometry", "promoted", "facing"};
constexpr std::pair<std::uint32_t, const char*> kRoleStates[] = {{CC_ROLE_MAPPED, "mapped"}, {CC_ROLE_REQUIRED, "required"}, {CC_ROLE_JOINT_MISSING, "joint_missing"}, {CC_ROLE_DUPLICATE, "duplicate"},
                                                                 {CC_ROLE_HIERARCHY, "hierarchy"}, {CC_ROLE_SIDE_MISMATCH, "side_mismatch"}, {CC_ROLE_MIRROR_MISMATCH, "mirror_mismatch"}, {CC_ROLE_ERROR, "error"}};
struct Metric {
    const char* name;
    float cc_metrics::*value;
    std::uint32_t bit;
};
constexpr Metric kMetrics[] = {{"height", &cc_metrics::height, CC_METRIC_HEIGHT}, {"eye_height", &cc_metrics::eye_height, CC_METRIC_EYE_HEIGHT},
                               {"width", &cc_metrics::width, CC_METRIC_WIDTH}, {"hip_height", &cc_metrics::hip_height, CC_METRIC_HIP_HEIGHT}};

// --- What is said of a character ---

// To four digits behind the point.
double shorter(float v) { return std::floor(static_cast<double>(v) * 10000 + 0.5) / 10000; }
Value list(const Vector& v) { return Array{shorter(v[0]), shorter(v[1]), shorter(v[2])}; }

Array issues_of(const std::vector<CharacterState::Issue>& issues) {
    Array out;
    for (const CharacterState::Issue& i : issues) {
        const auto code = static_cast<std::size_t>(i.code);
        out.push_back(Object{{"severity", kSeverities[static_cast<std::size_t>(std::clamp(i.severity, 0, 2))]}, {"code", code < std::size(kChecks) ? kChecks[code] : kChecks[0]}, {"subject", i.subject}, {"message", i.message}});
    }
    return out;
}

Array missing_roles(const CharacterState& s) {
    Array out;
    for (std::size_t i = 0; i < s.role_states.size(); ++i) {
        if ((s.role_states[i] & CC_ROLE_REQUIRED) && !(s.role_states[i] & CC_ROLE_MAPPED)) out.push_back(s.profile->roles[i].name);
    }
    return out;
}

Array roles_of(const CharacterDocument& c, const CharacterState& s) {
    Array out;
    for (std::size_t i = 0; i < s.profile->roles.size(); ++i) {
        const CharacterProfile::Role& r = s.profile->roles[i];
        const std::string* const joint = s.joint_of(r.name);
        if (!joint && !r.required) continue;
        Array states;
        for (const auto& [bit, name] : kRoleStates) {
            if (s.role_states[i] & bit) states.push_back(name);
        }
        Fields row;
        row.add("role", r.name);
        if (joint) row.add("joint", c.label(*joint)).add("jointId", *joint);
        out.push_back(row.add("state", std::move(states)));
    }
    for (const CharacterState::Role& r : s.roles) {
        if (!std::ranges::contains(s.profile->roles, r.name, &CharacterProfile::Role::name)) out.push_back(Object{{"role", r.name}, {"joint", c.label(r.joint)}, {"state", Array{"not_in_profile"}}});
    }
    return out;
}

Array joints_of(const CharacterDocument& c, const CharacterState& s) {
    Array out;
    for (const CharacterDocument::Joint& j : c.joints()) {
        Fields row;
        row.add("name", j.name).add("kind", j.bone ? "bone" : "part");
        if (j.parent >= 0) row.add("parent", c.joints()[static_cast<std::size_t>(j.parent)].name);
        const auto role = std::find_if(s.roles.rbegin(), s.roles.rend(), [&](const CharacterState::Role& r) { return r.joint == j.id; });
        if (role != s.roles.rend()) row.add("role", role->name);
        out.push_back(std::move(row));
    }
    return out;
}

Array limits_of(const CharacterDocument& c) {
    Array out;
    for (int i = 0; i < cc_char_limit_count(c.definition()); ++i) {
        const char* joint = nullptr;
        Vector low{}, high{};
        if (cc_char_limit_get(c.definition(), i, &joint, low.data(), high.data()) == CC_OK) out.push_back(Object{{"joint", c.label(joint)}, {"min", list(low)}, {"max", list(high)}});
    }
    return out;
}

Array sockets_of(const CharacterDocument& c, const CharacterState& s) {
    Array out;
    for (const CharacterState::Socket& k : s.sockets) {
        Fields row;
        row.add("name", k.name).add("joint", c.label(k.joint)).add("pos", list(k.position)).add("rot", list(k.rotation));
        if (k.scale != Vector{1, 1, 1}) row.add("scale", list(k.scale));
        out.push_back(std::move(row));
    }
    return out;
}

Value profile_of(const CharacterProfile& p) {
    Array builtin, poses, roles;
    for (int i = 0; i < cc_profile_builtin_count(); ++i) builtin.push_back(cc_profile_builtin_id(i));
    for (const std::string& pose : p.poses) poses.push_back(pose);
    for (std::size_t i = 0; i < p.roles.size(); ++i) {
        const CharacterProfile::Role& r = p.roles[i];
        std::int32_t side = CC_SIDE_CENTER;
        cc_profile_role_get(p.native.get(), static_cast<int>(i), nullptr, nullptr, nullptr, &side, nullptr, nullptr, nullptr);
        Fields row;
        row.add("name", r.name);
        if (r.parent >= 0) row.add("parent", p.roles[static_cast<std::size_t>(r.parent)].name);
        if (r.required) row.add("required", true);
        if (side != CC_SIDE_CENTER) row.add("side", side == CC_SIDE_LEFT ? "left" : "right");
        roles.push_back(std::move(row));
    }
    return Object{{"id", p.id}, {"builtin", std::move(builtin)}, {"poses", std::move(poses)}, {"roles", std::move(roles)}};
}

Value section_of(const CharacterDocument& c, std::string_view section) {
    const auto s = c.state();
    Array out;
    if (section == "roles") return roles_of(c, *s);
    if (section == "joints") return joints_of(c, *s);
    if (section == "limits") return limits_of(c);
    if (section == "sockets") return sockets_of(c, *s);
    if (section == "issues") return issues_of(s->issues);
    if (section == "profile") return profile_of(*s->profile);
    if (section == "pose") {
        for (const CharacterState::Turned& t : s->pose) out.push_back(Object{{"joint", c.label(t.joint)}, {"rot", list(t.rotation)}});
        return out;
    }
    if (section == "chains") {
        for (const CharacterState::Chain& k : s->chains) out.push_back(Fields().add("name", k.name).add("start", c.label(k.start)).add("end", c.label(k.end)).unless_empty("goal", k.goal));
        return out;
    }
    if (section == "goals") {
        for (const CharacterState::Goal& g : s->goals) out.push_back(Object{{"name", g.name}, {"joint", c.label(g.joint)}});
        return out;
    }
    if (section == "metrics") {
        Object metrics;
        for (const Metric& m : kMetrics) {
            metrics.emplace_back(m.name, shorter(s->metrics.*m.value));
            if (s->metrics.overridden & m.bit) out.push_back(m.name);
        }
        metrics.emplace_back("overridden", std::move(out));
        return metrics;
    }
    throw Refusal("unknown section " + std::string(section) + " (" + kSections + ")");
}

// --- Edits, one of char_edit's operations each ---

// What the engine said when it did not do it, behind the Java editor's name for the call.
int done(int result, const char* call) {
    if (result < 0) throw Refusal(std::string(call) + ": " + cc_last_error());
    return result;
}

std::string need_word(const Value& op, std::string_view field) {
    std::string s = loose_text(op[field]);
    if (s.find_first_not_of(" \t\r\n") == std::string::npos) throw Refusal("missing '" + std::string(field) + "'");
    return s;
}

Vector need_vector(const Value& v, std::string_view field) {
    const Array* const a = v.array();
    if (!a || a->size() != 3) throw Refusal("'" + std::string(field) + "' must be [x, y, z]");
    return {static_cast<float>(loose_number((*a)[0])), static_cast<float>(loose_number((*a)[1])), static_cast<float>(loose_number((*a)[2]))};
}

std::string set_metrics(cc_char* c, const Value& op) {
    cc_metrics m{};
    done(cc_char_metrics_get(c, &m), "metrics");
    for (const Metric& k : kMetrics) {
        // A value somebody gives is kept when the character is measured again.
        if (op.find(k.name)) m.*k.value = static_cast<float>(loose_number(op[k.name])), m.overridden |= k.bit;
    }
    if (op.find("overridden")) {
        m.overridden = 0;
        for (const std::string& name : op["overridden"].array() ? loose_texts(op["overridden"]) : std::vector<std::string>{}) {
            const auto k = std::ranges::find_if(kMetrics, [&](const Metric& metric) { return lower(name) == metric.name; });
            if (k == std::end(kMetrics)) throw Refusal("no metric " + name + " (height, eye_height, width, hip_height)");
            m.overridden |= k->bit;
        }
    }
    done(cc_char_metrics_set(c, &m), "setMetrics");
    return "metrics set";
}

std::string set_socket(const CharacterDocument& d, cc_char* c, const Value& op) {
    const std::string name = need_word(op, "name");
    if (loose_flag(op["remove"])) {
        done(cc_char_socket_set(c, name.c_str(), nullptr, nullptr, nullptr, nullptr), "removeSocket");
        return "socket " + name + " removed";
    }
    std::string joint;
    Vector position{}, rotation{}, scale{1, 1, 1};
    for (int i = 0; i < cc_char_socket_count(c); ++i) {
        const char *its = nullptr, *on = nullptr;
        Vector p{}, r{}, k{};
        done(cc_char_socket_get(c, i, &its, &on, p.data(), r.data(), k.data()), "socket");
        if (name == its) joint = on, position = p, rotation = r, scale = k;
    }
    if (op.find("joint")) joint = joint_named(d, need_word(op, "joint"));
    if (joint.empty()) throw Refusal("socket " + name + " needs a joint");
    if (op.find("pos")) position = need_vector(op["pos"], "pos");
    if (op.find("rot")) rotation = need_vector(op["rot"], "rot");
    if (op.find("scale")) scale = need_vector(op["scale"], "scale");
    done(cc_char_socket_set(c, name.c_str(), joint.c_str(), position.data(), rotation.data(), scale.data()), "setSocket");
    return "socket " + name + " on " + d.label(joint);
}

std::string set_field(cc_char* c, const Value& op) {
    constexpr std::pair<std::string_view, int> fields[] = {{"name", CC_FIELD_NAME}, {"objectId", CC_FIELD_OBJECT_ID}, {"profile", CC_FIELD_PROFILE},
                                                           {"animGraph", CC_FIELD_ANIM_GRAPH}, {"modelRef", CC_FIELD_MODEL_REF}, {"facing", CC_FIELD_FACING}};
    const std::string name = need_word(op, "name");
    const auto field = std::ranges::find(fields, name, &std::pair<std::string_view, int>::first);
    if (field == std::end(fields)) throw Refusal("unknown field " + name + " (name, objectId, profile, animGraph, modelRef, facing)");
    done(cc_char_set_string(c, field->second, loose_text(op["value"]).c_str()), "set");
    return name + " set";
}

// What it did, in a line.
std::string apply(const CharacterDocument& d, cc_char* c, const Value& op) {
    const std::string kind = loose_text(op["op"]);
    if (op["op"].is_null()) throw Refusal("missing 'op'");
    const bool remove = loose_flag(op["remove"]);
    const Value& joint = op["joint"];
    if (kind == "role") {
        const std::string role = need_word(op, "role");
        if (remove || joint.is_null()) return done(cc_char_role_set(c, role.c_str(), nullptr), "setRole"), "role " + role + " cleared";
        const std::string id = joint_named(d, loose_text(joint));
        done(cc_char_role_set(c, role.c_str(), id.c_str()), "setRole");
        return "role " + role + " -> " + d.label(id);
    }
    if (kind == "pose") {
        const std::string id = joint_named(d, need_word(op, "joint")), what = "reference rotation of " + d.label(id);
        if (remove || op["rot"].is_null()) return done(cc_char_pose_set(c, id.c_str(), nullptr), "setPose"), what + " cleared";
        done(cc_char_pose_set(c, id.c_str(), need_vector(op["rot"], "rot").data()), "setPose");
        return what + " set";
    }
    if (kind == "limit") {
        const std::string id = joint_named(d, need_word(op, "joint")), what = "limit of " + d.label(id);
        if (remove) return done(cc_char_limit_set(c, id.c_str(), nullptr, nullptr), "setLimit"), what + " removed";
        const Vector low = need_vector(op["min"], "min"), high = need_vector(op["max"], "max");
        done(cc_char_limit_set(c, id.c_str(), low.data(), high.data()), "setLimit");
        return what + " set";
    }
    if (kind == "socket") return set_socket(d, c, op);
    if (kind == "standard_socket") {
        const std::string name = need_word(op, "name");
        done(cc_char_place_standard_socket(c, d.rig(), name.c_str()), "placeStandardSocket");
        return "standard socket " + name + " placed";
    }
    if (kind == "chain") {
        const std::string name = need_word(op, "name");
        if (remove) return done(cc_char_chain_set(c, name.c_str(), nullptr, nullptr, nullptr), "setChain"), "chain " + name + " removed";
        const std::string start = joint_named(d, need_word(op, "start")), end = joint_named(d, need_word(op, "end"));
        done(cc_char_chain_set(c, name.c_str(), start.c_str(), end.c_str(), loose_text(op["goal"]).c_str()), "setChain");
        return "chain " + name + " set";
    }
    if (kind == "goal") {
        const std::string name = need_word(op, "name");
        if (remove || joint.is_null()) return done(cc_char_goal_set(c, name.c_str(), nullptr), "setIkGoal"), "goal " + name + " removed";
        const std::string id = joint_named(d, loose_text(joint));
        done(cc_char_goal_set(c, name.c_str(), id.c_str()), "setIkGoal");
        return "goal " + name + " -> " + d.label(id);
    }
    if (kind == "metrics") return set_metrics(c, op);
    if (kind == "compute_metrics") {
        cc_metrics m{};
        done(cc_char_compute_metrics(c, d.rig(), d.low().data(), d.high().data(), &m), "computeMetrics");
        done(cc_char_metrics_set(c, &m), "setMetrics");
        return std::format("metrics: height {:.3f} eye {:.3f} width {:.3f} hips {:.3f}", m.height, m.eye_height, m.width, m.hip_height);
    }
    if (kind == "field") return set_field(c, op);
    throw Refusal("unknown op " + kind + " (role, pose, limit, socket, standard_socket, chain, goal, metrics, compute_metrics, field)");
}

// What the engine refuses, whole.
template <typename F>
auto said(const std::string& before, F f) {
    try {
        return f();
    } catch (const Refused& e) {
        throw Refusal(before + e.said);
    }
}

class Characters {
public:
    explicit Characters(const Services& s) : s_(s), main_(s.main) {}

    Reply open(const Value& args) const {
        const auto path = text_of(args, "path"), model = text_of(args, "model");
        if (path.has_value() == model.has_value()) throw Refusal("give exactly one of 'path' (an .omchar) or 'model' (a model to characterize)");
        const fs::path file = s_.files.sandbox().existing(path ? *path : *model);
        return main_.run([&]() -> Reply {
            CharacterDesk& d = desk();
            const bool discard = flag_or(args, "discard", false);
            if (discard) need_free(d, kWords);
            if (path) {
                need_character_file(file);
                if (open_already(d, file, discard)) return summary(*need());
            } else if (!ModelFile::can_open(file, d.known())) {
                throw Refusal(cannot_read(file, d.known()));
            }
            d.put(d.make(file), discard);
            return summary(*need());
        });
    }

    Reply close(const Value& args) const {
        return main_.run([&]() -> Reply { return closed(desk(), kWords, name_of, flag_or(args, "discard", false)); });
    }

    Reply get(const Value& args) const {
        const auto section = text_of(args, "section");
        return main_.run([&]() -> Reply {
            const auto c = need();
            if (section) return section_of(*c, *section);
            Object out = summary(*c);
            for (const char* const s : {"roles", "sockets", "chains", "goals", "metrics", "issues"}) out.emplace_back(s, section_of(*c, s));
            return out;
        });
    }

    Reply edit(const Value& args) const {
        return main_.run([&]() -> Reply {
            const auto c = to_edit();
            const Array* const ops = args["ops"].array();
            if (!ops || ops->empty()) throw Refusal("ops must be a non-empty array");
            Array applied;
            c->edit(text_of(args, "label").value_or("edit character"), {}, [&](cc_char* d) {
                for (std::size_t i = 0; i < ops->size(); ++i) {
                    try {
                        applied.push_back(apply(*c, d, (*ops)[i]));
                    } catch (const std::exception& e) {
                        const Value& op = (*ops)[i]["op"];
                        throw Refusal("ops[" + std::to_string(i) + "] (" + (op.is_null() ? "?" : loose_text(op)) + "): " + e.what());
                    }
                }
                return 0;
            });
            return with_state(*c, Object{{"ok", true}, {"applied", std::move(applied)}});
        });
    }

    Reply auto_map(const Value& args) const {
        return main_.run([&]() -> Reply {
            const auto c = to_edit();
            const CharacterDocument::Mapped m = said({}, [&] { return c->auto_map(text_of(args, "profile").value_or("")); });
            Array matches;
            for (const auto& [role, joint, confidence] : m.matches) {
                matches.push_back(Object{{"role", role}, {"joint", c->label(joint)}, {"confidence", std::floor(static_cast<double>(confidence * 100) + 0.5) / 100}});
            }
            const auto s = c->state();
            const auto mapped = static_cast<int>(matches.size());
            return with_state(*c, Object{{"ok", true}, {"profile", s->profile->id}, {"facing", s->facing}, {"mapped", mapped}, {"matches", std::move(matches)}, {"notes", issues_of(m.notes)},
                                         {"unmappedRequired", missing_roles(*s)}});
        });
    }

    Reply mirror(const Value& args) const {
        const std::string from = lower(text_of(args, "from").value_or("left"));
        const std::vector<std::string> what = loose_texts(args["what"]);
        return main_.run([&]() -> Reply {
            const auto c = to_edit();
            const bool left = from == "left" || from == "l";
            if (!left && from != "right" && from != "r") throw Refusal("from must be left or right");
            std::uint32_t parts = 0;
            for (const std::string& w : what) {
                if (w == "roles") parts |= CC_MIRROR_ROLES;
                else if (w == "limits") parts |= CC_MIRROR_LIMITS;
                else if (w == "sockets") parts |= CC_MIRROR_SOCKETS;
                else throw Refusal("what: roles, limits, sockets");
            }
            if (!parts) parts = CC_MIRROR_ROLES | CC_MIRROR_LIMITS | CC_MIRROR_SOCKETS;
            const auto done = said("mirror: ", [&] { return c->mirror(left ? CC_SIDE_LEFT : CC_SIDE_RIGHT, parts, left ? "mirror left" : "mirror right"); });
            return with_state(*c, Object{{"ok", true}, {"written", done.written}, {"notes", issues_of(done.notes)}});
        });
    }

    Reply pose(const Value& args) const {
        const auto fit = text_of(args, "fit");
        const bool clear = flag_or(args, "clear", false);
        return main_.run([&]() -> Reply {
            const auto c = to_edit();
            const auto before = c->state();
            int turned = -1;
            c->edit("reference pose", {}, [&](cc_char* d) {
                if (clear) {
                    for (const CharacterState::Turned& t : before->pose) done(cc_char_pose_set(d, t.joint.c_str(), nullptr), "setPose");
                }
                if (fit) turned = done(cc_char_fit_reference_pose_named(d, c->rig(), before->profile->native.get(), fit->c_str()), "fitReferencePose");
                for (const auto& [joint, v] : args["rotations"].object() ? *args["rotations"].object() : Object{}) {
                    const std::string id = joint_named(*c, joint);
                    done(cc_char_pose_set(d, id.c_str(), v.is_null() ? nullptr : need_vector(v, joint).data()), "setPose");
                }
                return 0;
            });
            Array poses;
            for (const std::string& p : before->profile->poses) poses.push_back(p);
            Object out{{"ok", true}, {"posedJoints", cc_char_pose_count(c->definition())}, {"poses", std::move(poses)}};
            if (turned >= 0) out.emplace_back("fitted", turned);
            return with_state(*c, std::move(out));
        });
    }

    Reply sockets(const Value& args) const {
        const std::vector<std::string> place = loose_texts(args["place"]);
        return main_.run([&]() -> Reply {
            const auto c = need();
            const bool all = std::ranges::contains(place, "all");  // then those that find no place are left out
            Array standard, skipped;
            std::vector<std::string> names;
            for (int i = 0; i < cc_char_standard_socket_count(); ++i) {
                standard.push_back(Object{{"name", cc_char_standard_socket_name(i)}, {"role", cc_char_standard_socket_role(i)}});
            }
            for (const std::string& p : place) {
                if (p != "all") names.push_back(p);
                else for (const Value& k : standard) names.push_back(k["name"].as_string());
            }
            if (!names.empty()) {
                need_free(desk(), kWords);
                c->edit("place sockets", {}, [&](cc_char* d) {
                    for (const std::string& name : names) {
                        try {
                            done(cc_char_place_standard_socket(d, c->rig(), name.c_str()), "placeStandardSocket");
                        } catch (const Refusal& e) {
                            if (!all) throw;
                            skipped.push_back(name + ": " + e.what());
                        }
                    }
                    return 0;
                });
            }
            return with_state(*c, Object{{"ok", true}, {"sockets", section_of(*c, "sockets")}, {"standard", std::move(standard)}, {"skipped", std::move(skipped)}});
        });
    }

    Reply validate() const {
        return main_.run([&]() -> Reply {
            const auto s = need()->state();
            return Object{{"ok", true}, {"errors", s->count(CC_SEVERITY_ERROR)}, {"warnings", s->count(CC_SEVERITY_WARNING)}, {"issues", issues_of(s->issues)},
                          {"unmappedRequired", missing_roles(*s)}, {"locked", s->locked}};
        });
    }

    Reply lock(const Value& args) const {
        return main_.run([&]() -> Reply {
            const auto c = to_edit();
            said({}, [&] { return c->lock(!flag_or(args, "unlock", false)), 0; });
            return with_state(*c, Object{{"ok", true}, {"locked", c->state()->locked}});
        });
    }

    Reply undo(const Value& args) const {
        const bool redo = flag_or(args, "redo", false);
        return main_.run([&]() -> Reply {
            const auto c = to_edit();
            History& h = c->history();
            const std::string label = redo ? h.redo_label() : h.undo_label();
            Object out{{"ok", true}};
            if (redo ? h.redo() : h.undo()) out.emplace_back(redo ? "redone" : "undone", label);
            return with_state(*c, std::move(out));
        });
    }

    Reply save(const Value& args) const { return save_document(s_, desk(), kWords, [this] { return need(); }, name_of, args); }

private:
    CharacterDesk& desk() const {
        if (!s_.characters) throw Refusal("characters are unavailable");
        return *s_.characters;
    }
    std::shared_ptr<CharacterDocument> need() const {
        auto c = desk().character();
        if (!c) throw Refusal(kWords.none);
        return c;
    }
    std::shared_ptr<CharacterDocument> to_edit() const {
        auto c = need();
        need_free(desk(), kWords);
        return c;
    }
    static std::string name_of(const Document& d) {
        const std::string& name = static_cast<const CharacterDocument&>(d).state()->name;
        return !name.empty() ? name : d.path().empty() ? "character" : to_utf8(d.path().stem());
    }

    static Object summary(const CharacterDocument& c) {
        const auto s = c.state();
        Object out{{"name", name_of(c)}};
        const auto maybe = [&](const char* key, const std::string& text) {
            if (!text.empty()) out.emplace_back(key, text);
        };
        maybe("file", to_utf8(c.path()));
        out.emplace_back("model", c.model_file().empty() ? "(embedded)" : to_utf8(c.model_file()));
        out.emplace_back("profile", s->profile->id);
        maybe("profileProblem", s->profile->problem);
        out.emplace_back("facing", s->facing), out.emplace_back("locked", s->locked);
        out.emplace_back("joints", static_cast<int>(c.joints().size()));
        out.emplace_back("bones", static_cast<int>(std::ranges::count(c.joints(), true, &CharacterDocument::Joint::bone)));
        out.emplace_back("mapped", static_cast<int>(s->roles.size())), out.emplace_back("unmappedRequired", missing_roles(*s));
        out.emplace_back("dirty", c.unsaved()), out.emplace_back("undo", c.history().undo_label()), out.emplace_back("redo", c.history().redo_label());
        return out;
    }

    static Value with_state(const CharacterDocument& c, Object out) {
        out.emplace_back("errors", c.state()->count(CC_SEVERITY_ERROR)), out.emplace_back("dirty", c.unsaved());
        return out;
    }

    Services s_;
    MainThread& main_;
};

}  // namespace

ToolGroup character_tools(const Services& s) {
    ToolGroup g = contract_group("character");
    const Characters c(s);
    g.handle("char_open", [c](const Value& v) { return c.open(v); });
    g.handle("char_get", [c](const Value& v) { return c.get(v); });
    g.handle("char_auto_map", [c](const Value& v) { return c.auto_map(v); });
    g.handle("char_edit", [c](const Value& v) { return c.edit(v); });
    g.handle("char_mirror", [c](const Value& v) { return c.mirror(v); });
    g.handle("char_reference_pose", [c](const Value& v) { return c.pose(v); });
    g.handle("char_sockets", [c](const Value& v) { return c.sockets(v); });
    g.handle("char_validate", [c](const Value&) { return c.validate(); });
    g.handle("char_lock", [c](const Value& v) { return c.lock(v); });
    g.handle("char_undo", [c](const Value& v) { return c.undo(v); });
    g.handle("char_save", [c](const Value& v) { return c.save(v); });
    g.handle("char_close", [c](const Value& v) { return c.close(v); });
    return g;
}

}  // namespace mason::editor::agent
