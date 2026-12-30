#include "model/character_document.hpp"

#include "model/model_file.hpp"
#include "model/native_history.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace mason::editor {

namespace {

constexpr std::string_view kProfileExtension = ".omprofile";
constexpr int kMostSteps = 0;  // the engine's own number

using Report = Handle<cc_report, cc_report_destroy>;
using Bytes = Handle<cc_bytes, cc_bytes_destroy>;

// Why the engine refused, without the name of its function in front.
[[noreturn]] void refused() {
    const std::string said = cc_last_error();
    std::string why = said;
    if (const std::size_t colon = why.find(": "); why.starts_with("cc_") && colon != std::string::npos) why.erase(0, colon + 2);
    throw Refused(why, said);
}

int checked(int result) {
    if (result < 0) refused();
    return result;
}

const std::uint8_t* data_of(std::string_view s) { return reinterpret_cast<const std::uint8_t*>(s.data()); }

std::shared_ptr<CharacterProfile> profile_from(cc_profile* native) {
    if (!native) refused();
    auto p = std::make_shared<CharacterProfile>();
    p->native.reset(native);
    p->id = cc_profile_get_string(native, CC_PROFILE_ID);
    const int n = checked(cc_profile_role_count(native));
    std::vector<float> places(static_cast<std::size_t>(n) * 2);
    checked(cc_profile_diagram(native, places.data(), static_cast<std::int32_t>(places.size())));
    for (int i = 0; i < n; ++i) {
        const char *name = nullptr, *parent = nullptr;
        std::int32_t required = 0;
        checked(cc_profile_role_get(native, i, &name, &parent, nullptr, nullptr, &required, nullptr, nullptr));
        const auto at = static_cast<std::size_t>(i) * 2;
        p->roles.push_back({name, *parent ? cc_profile_role_find(native, parent) : -1, required != 0, {places[at], places[at + 1]}});
    }
    p->poses.emplace_back("T");
    for (int i = 0; i < cc_profile_pose_count(native); ++i) {
        if (const std::string pose = cc_profile_pose_name(native, i); pose != "T") p->poses.push_back(pose);
    }
    return p;
}

bool is_builtin(const std::string& id) {
    for (int i = 0; i < cc_profile_builtin_count(); ++i) {
        if (id == cc_profile_builtin_id(i)) return true;
    }
    return false;
}

std::vector<CharacterState::Issue> issues_of(const cc_report* report) {
    std::vector<CharacterState::Issue> out;
    for (int i = 0; i < cc_report_count(report); ++i) {
        CharacterState::Issue issue;
        const char *subject = nullptr, *message = nullptr;
        checked(cc_report_get(report, i, &issue.severity, &issue.code, &subject, &message));
        issue.subject = subject;
        issue.message = message;
        out.push_back(std::move(issue));
    }
    return out;
}

// The file an .omchar means: absolute, beside it, or in the project.
fs::path find_model(const std::string& reference, const fs::path& omchar, const fs::path& project) {
    const std::string name = to_utf8(omchar.filename());
    if (reference.empty()) throw std::runtime_error(name + " has no embedded model and no model reference");
    const fs::path named = from_utf8(reference);
    std::error_code ec;
    for (const fs::path& folder : {omchar.parent_path(), project}) {
        // An absolute path stays itself.
        if (const fs::path p = folder / named; !folder.empty() && fs::is_regular_file(p, ec)) return normalized(p);
    }
    throw std::runtime_error("model '" + reference + "' of " + name + " not found");
}

ModelAsset read_model(const fs::path& file, const Contributions& known) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) throw std::runtime_error("no such model: " + to_utf8(file));
    if (!ModelFile::can_open(file, known)) throw std::runtime_error(cannot_read(file, known));
    auto bytes = read_file(file);
    if (!bytes) throw std::runtime_error(to_utf8(file.filename()) + " cannot be read");
    return ModelFile::open(file, std::move(*bytes), known).model({}, {});
}

}  // namespace

std::string cannot_read(const fs::path& model, const Contributions& known) {
    std::string readable = ".omo";
    for (const ModelContainer* const c : known.containers.all()) {
        if (const FileType* const t = known.file_types.find(c->id)) readable += ", " + t->extension;
    }
    return "cannot read " + to_utf8(model.filename()) + " (readable: " + readable + ")";
}

const std::string* CharacterState::joint_of(std::string_view role) const {
    const auto it = std::ranges::find(roles, role, &Role::name);
    return it == roles.end() ? nullptr : &it->joint;
}

int CharacterState::count(int severity) const { return static_cast<int>(std::ranges::count(issues, severity, &Issue::severity)); }

CharacterDocument::CharacterDocument(const fs::path& file, const fs::path& project, const Contributions& known)
    : Document(to_utf8(file.stem())) {
    if (lower(to_utf8(file.extension())) == kExtension) open(file, project, known);
    else start(file, known);
    session_.reset(cc_charedit_create(character_.get(), kMostSteps));
    if (!session_) refused();
    history_ = std::make_unique<CharacterHistory>(session_.get());
}

void CharacterDocument::open(const fs::path& file, const fs::path& project, const Contributions& known) {
    const std::string content = read(file);
    character_.reset(cc_char_read(data_of(content), static_cast<std::int64_t>(content.size()), nullptr));
    if (!character_) throw std::runtime_error(to_utf8(file.filename()) + ": " + cc_last_error());
    folder_ = path().parent_path();
    const std::uint8_t* embedded = nullptr;
    std::int64_t size = 0;
    checked(cc_char_model_get(character_.get(), &embedded, &size));
    if (size > 0) {
        model_ = load_model({reinterpret_cast<const char*>(embedded), static_cast<std::size_t>(size)}, Bare::yes);
    } else {
        model_file_ = find_model(text(CC_FIELD_MODEL_REF), path(), project);
        model_ = read_model(model_file_, known);
    }
    take_model();
}

void CharacterDocument::start(const fs::path& model, const Contributions& known) {
    model_file_ = normalized(model);
    model_ = read_model(model_file_, known);
    take_model();
    character_.reset(cc_char_create());
    cc_char* c = character_.get();
    checked(cc_char_set_string(c, CC_FIELD_NAME, to_utf8(model.stem()).c_str()));
    checked(cc_char_set_string(c, CC_FIELD_MODEL_REF, to_utf8(model_file_).c_str()));
    checked(cc_char_set_string(c, CC_FIELD_PROFILE, std::string(kDefaultProfile).c_str()));
    checked(cc_char_set_skeleton(c, rig()));
}

void CharacterDocument::take_model() {
    for (const ModelPart& p : model_.parts) joints_.push_back({p.id, p.name, p.parent, false});
    for (const ModelBone& b : model_.bones) joints_.push_back({b.id, b.name, b.parent, true});
    rest_.resize(joints_.size() * 9);
    if (cr_rig_local_pose(rig(), nullptr, 0, nullptr, 0, rest_.data()) != CR_OK) throw std::runtime_error(cr_last_error());
    for (std::size_t j = 0; j < joints_.size(); ++j) std::copy_n(rest_.begin() + static_cast<std::ptrdiff_t>(j * 9 + 3), 3, joints_[j].rotation.begin());
    // Of every vertex, also one no face uses: what the engine measures a character by.
    low_.fill(std::numeric_limits<float>::infinity());
    high_.fill(-std::numeric_limits<float>::infinity());
    for (std::size_t i = 0; i < model_.positions.size(); ++i) {
        low_[i % 3] = std::min(low_[i % 3], model_.positions[i]);
        high_[i % 3] = std::max(high_[i % 3], model_.positions[i]);
    }
}

int CharacterDocument::joint_index(std::string_view id) const { return id.empty() ? -1 : cr_rig_find(rig(), std::string(id).c_str()); }

std::string CharacterDocument::label(std::string_view id) const {
    const int j = joint_index(id);
    return j < 0 ? std::string(id) : joints_[static_cast<std::size_t>(j)].label();
}

CharacterState::Vector CharacterDocument::rest_point(int joint) const {
    const Handle<cc_overlay, cc_overlay_destroy> rest(cc_char_overlay(character_.get(), rig(), nullptr, rest_.data(), nullptr, nullptr));
    if (!rest || joint < 0 || joint >= cc_overlay_joint_count(rest.get())) throw std::runtime_error("no such joint");
    return std::to_array(cc_overlay_joints(rest.get())[joint].point);
}

std::shared_ptr<const CharacterProfile> CharacterDocument::profile() const {
    std::string id = text(CC_FIELD_PROFILE);
    if (id.empty()) id = kDefaultProfile;
    // One that stood in for another says so until a third is wanted.
    if (profile_ && (id == profile_id_ || id == profile_->id) && folder_ == profile_folder_) return profile_;
    std::shared_ptr<CharacterProfile> found;
    std::string problem;
    if (is_builtin(id)) {
        found = profile_from(cc_profile_builtin(id.c_str()));
    } else if (const auto json = folder_.empty() ? std::nullopt : read_file(folder_ / from_utf8(id + std::string(kProfileExtension)))) {
        try {
            found = profile_from(cc_profile_read(data_of(*json), static_cast<std::int64_t>(json->size()), nullptr));
        } catch (const std::exception& e) {
            problem = "profile " + id + ": " + e.what();
        }
    } else {
        problem = "profile " + id + " is not built in and no " + id + std::string(kProfileExtension) + " is beside the file";
    }
    if (!found) found = profile_from(cc_profile_builtin(std::string(kDefaultProfile).c_str()));
    found->problem = std::move(problem);
    profile_id_ = std::move(id);
    profile_folder_ = folder_;
    return profile_ = std::move(found);
}

std::vector<std::string> CharacterDocument::profiles() const {
    std::vector<std::string> out;
    for (int i = 0; i < cc_profile_builtin_count(); ++i) out.emplace_back(cc_profile_builtin_id(i));
    const auto builtin = static_cast<std::ptrdiff_t>(out.size());
    std::error_code ec;
    for (fs::directory_iterator it(folder_, ec), end; !ec && it != end; it.increment(ec)) {
        if (lower(to_utf8(it->path().extension())) == kProfileExtension) out.push_back(to_utf8(it->path().stem()));
    }
    std::ranges::sort(out.begin() + builtin, out.end());
    return out;
}

std::shared_ptr<const CharacterState> CharacterDocument::state() const {
    const std::int64_t revision = cc_charedit_revision(session_.get());
    auto with = profile();
    if (state_ && revision == revision_ && state_->profile == with) return state_;
    const cc_char* c = character_.get();
    auto s = std::make_shared<CharacterState>();
    s->profile = std::move(with);
    const cc_profile* const p = s->profile->native.get();
    s->name = text(CC_FIELD_NAME);
    s->facing = text(CC_FIELD_FACING);
    if (s->facing.empty()) s->facing = "-z";
    s->locked = cc_char_locked(c) > 0;
    const char *a = nullptr, *b = nullptr, *d = nullptr, *e = nullptr;
    for (int i = 0; i < cc_char_role_count(c); ++i) {
        checked(cc_char_role_get(c, i, &a, &b));
        s->roles.push_back({a, b});
    }
    for (int i = 0; i < cc_char_pose_count(c); ++i) {
        CharacterState::Turned t;
        checked(cc_char_pose_get(c, i, &a, t.rotation.data()));
        t.joint = a;
        s->pose.push_back(std::move(t));
    }
    for (int i = 0; i < cc_char_chain_count(c); ++i) {
        checked(cc_char_chain_get(c, i, &a, &b, &d, &e));
        s->chains.push_back({a, b, d, e});
    }
    for (int i = 0; i < cc_char_goal_count(c); ++i) {
        checked(cc_char_goal_get(c, i, &a, &b));
        s->goals.push_back({a, b});
    }
    for (int i = 0; i < cc_char_socket_count(c); ++i) {
        CharacterState::Socket k;
        checked(cc_char_socket_get(c, i, &a, &b, k.position.data(), k.rotation.data(), k.scale.data()));
        k.name = a;
        k.joint = b;
        s->sockets.push_back(std::move(k));
    }
    checked(cc_char_metrics_get(c, &s->metrics));
    s->role_states.resize(s->profile->roles.size());
    checked(cc_char_role_states(c, rig(), p, s->role_states.data(), static_cast<std::int32_t>(s->role_states.size())));
    const Report report(cc_char_validate(c, rig(), p));
    if (!report) refused();
    s->issues = issues_of(report.get());
    s->overlay.reset(cc_char_overlay(c, rig(), p, nullptr, low_.data(), high_.data()));
    if (!s->overlay) refused();
    revision_ = revision;
    return state_ = std::move(s);
}

int CharacterDocument::edit(const std::string& label, const std::string& merge_key, const std::function<int(cc_char*)>& change) {
    checked(cc_charedit_begin(session_.get(), label.c_str(), merge_key.c_str()));
    int result = 0;
    try {
        result = checked(change(character_.get()));
    } catch (...) {
        cc_charedit_cancel(session_.get());
        throw;
    }
    checked(cc_charedit_commit(session_.get()));
    return result;
}

CharacterDocument::Mapped CharacterDocument::auto_map(const std::string& with) {
    Mapped out;
    edit("auto-map", {}, [&](cc_char* c) {
        if (!with.empty()) checked(cc_char_set_string(c, CC_FIELD_PROFILE, with.c_str()));
        const Handle<cc_automap, cc_automap_destroy> m(cc_char_auto_map(c, rig(), profile()->native.get()));
        if (!m) refused();
        for (int i = 0; i < cc_automap_count(m.get()); ++i) {
            const char *role = nullptr, *joint = nullptr;
            float confidence = 0;
            checked(cc_automap_get(m.get(), i, &role, &joint, &confidence));
            out.matches.push_back({role, joint, confidence});
        }
        out.notes = issues_of(cc_automap_notes(m.get()));
        return 0;
    });
    return out;
}

CharacterDocument::Mirrored CharacterDocument::mirror(int from_side, std::uint32_t what, const std::string& label) {
    Mirrored out;
    edit(label, {}, [&](cc_char* c) {
        std::int32_t written = 0;
        const Report r(cc_char_mirror(c, rig(), profile()->native.get(), from_side, what, &written));
        if (!r) refused();
        out.written = written;
        out.notes = issues_of(r.get());
        out.skipped = static_cast<int>(std::ranges::count(out.notes, CC_SEVERITY_WARNING, &CharacterState::Issue::severity));
        return written;
    });
    return out;
}

void CharacterDocument::lock(bool locked) {
    edit(locked ? "lock" : "unlock", {}, [&](cc_char* c) { return locked ? cc_char_lock(c, rig(), profile()->native.get()) : cc_char_unlock(c); });
}

int CharacterDocument::fit_pose(const std::string& pose) {
    return edit("fit " + pose + "-pose", {},
                [&](cc_char* c) { return cc_char_fit_reference_pose_named(c, rig(), profile()->native.get(), pose.c_str()); });
}

void CharacterDocument::clear_pose() {
    edit("clear reference pose", {}, [s = state()](cc_char* c) {
        for (const CharacterState::Turned& t : s->pose) checked(cc_char_pose_set(c, t.joint.c_str(), nullptr));
        return 0;
    });
}

void CharacterDocument::compute_metrics() {
    edit("compute metrics", {}, [this](cc_char* c) {
        cc_metrics m{};
        checked(cc_char_compute_metrics(c, rig(), low_.data(), high_.data(), &m));
        return cc_char_metrics_set(c, &m);
    });
}

void CharacterDocument::add_socket(const std::string& name, int joint) {
    const auto at = rest_point(joint);
    edit("add socket", {}, [&](cc_char* c) {
        return cc_char_socket_set(c, name.c_str(), joints_[static_cast<std::size_t>(joint)].id.c_str(), at.data(), nullptr, nullptr);
    });
}

std::string CharacterDocument::title() const {
    const std::string name = path().empty() ? text(CC_FIELD_NAME) : "";
    return name.empty() ? Document::title() : name;
}

std::string CharacterDocument::model_reference() const {
    if (model_file_.empty()) return text(CC_FIELD_MODEL_REF);
    const fs::path relative = folder_.empty() ? fs::path() : model_file_.lexically_relative(folder_);
    if (relative.empty() || std::ranges::count(relative, fs::path("..")) > 2) return to_utf8(model_file_);
    return with_slashes(relative);
}

std::string CharacterDocument::bytes() const {
    // Only for the file: where that lies is no edit.
    cc_char* const c = character_.get();
    const std::string before = text(CC_FIELD_MODEL_REF);
    checked(cc_char_set_string(c, CC_FIELD_MODEL_REF, model_reference().c_str()));
    const Bytes b(cc_char_write(c));
    const std::string why = b ? "" : cc_last_error();
    checked(cc_char_set_string(c, CC_FIELD_MODEL_REF, before.c_str()));
    if (!b) throw std::runtime_error(why);
    return {reinterpret_cast<const char*>(cc_bytes_data(b.get())), static_cast<std::size_t>(cc_bytes_size(b.get()))};
}

SaveResult CharacterDocument::save_as(const fs::path& file, std::string* error) {
    const fs::path before = std::exchange(folder_, normalized(file).parent_path());
    const SaveResult r = Document::save_as(file, error);
    if (r != SaveResult::saved) folder_ = before;
    return r;
}

}  // namespace mason::editor
