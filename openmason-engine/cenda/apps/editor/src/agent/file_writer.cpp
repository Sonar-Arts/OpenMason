#include "agent/file_writer.hpp"

#include "core/log.hpp"

#include <algorithm>
#include <cctype>

namespace mason::editor::agent {

namespace {

struct PolicyName {
    WritePolicy policy;
    std::string_view name, label;
};
constexpr PolicyName kNames[] = {
    {WritePolicy::ask_always, "ASK_ALWAYS", "Ask for every write"},
    {WritePolicy::ask_risky, "ASK_RISKY", "Ask for overwrites and game resources"},
    {WritePolicy::ask_never_in_project, "ASK_NEVER_IN_PROJECT", "Only ask for game resources"},
    {WritePolicy::never_ask, "NEVER_ASK", "Never ask (sandbox still applies)"},
};

const PolicyName& named(WritePolicy p) { return *std::ranges::find(kNames, p, &PolicyName::policy); }

bool must_ask(const WriteTarget& t, const WriteRequest& r, WritePolicy policy) {
    switch (policy) {
        case WritePolicy::ask_always: return true;
        case WritePolicy::never_ask: return false;
        case WritePolicy::ask_risky: return t.exists || t.asks;
        case WritePolicy::ask_never_in_project: break;
    }
    if (t.asks) return true;
    if (t.exists && !r.overwrite) {
        throw Refusal("file_exists: " + to_utf8(t.path) + " — pass overwrite:true to replace it, or prompt:true to let the user decide");
    }
    return false;
}

std::vector<std::string> folders_in(const fs::path& root) {
    constexpr std::size_t kMost = 40;
    std::vector<std::string> out;
    std::error_code e;
    for (fs::directory_iterator it(root, e), end; !e && it != end; it.increment(e)) {
        std::error_code ignored;
        const std::string name = to_utf8(it->path().filename());
        if (it->is_directory(ignored) && !name.starts_with('.')) out.push_back(name);
    }
    std::ranges::sort(out);
    if (out.size() > kMost) out.resize(kMost);
    return out;
}

std::string capital(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

}  // namespace

std::string_view name_of(WritePolicy p) { return named(p).name; }
std::string_view label_of(WritePolicy p) { return named(p).label; }

WritePolicy write_policy(std::string_view name, WritePolicy fallback) {
    std::string n = lower(name);
    std::ranges::replace(n, '-', '_');
    for (const PolicyName& p : kNames) {
        if (lower(p.name) == n) return p.policy;
    }
    return fallback;
}

Value WriteOutcome::value() const {
    Object out{{"ok", ok}, {"status", status}};
    const auto text = [&](const char* key, const std::string& s) {
        if (!s.empty()) out.emplace_back(key, s);
    };
    const auto flag = [&](const char* key, std::optional<bool> b) {
        if (b) out.emplace_back(key, *b);
    };
    text("path", path), text("root", root);
    flag("overwritten", overwritten), flag("promptedUser", prompted), flag("inPlace", in_place);
    text("reason", reason), text("message", message);
    return out;
}

WriteOutcome WriteOutcome::failed(std::string reason, std::string message, const fs::path& path) {
    WriteOutcome o;
    o.status = "failed", o.reason = std::move(reason), o.message = std::move(message), o.path = to_utf8(path);
    return o;
}

WriteOutcome WriteOutcome::declined(std::string reason, std::string message) {
    WriteOutcome o;
    o.status = "declined", o.reason = std::move(reason), o.message = std::move(message), o.prompted = true;
    return o;
}

WriteOutcome FileWriter::save(const WriteRequest& r, const Write& write) {
    std::optional<WriteTarget> target;
    if (r.path && r.path->find_first_not_of(" \t\r\n") != std::string::npos) target = sandbox_.resolve(r.kind, *r.path);
    bool prompted = false;
    if (!target || r.prompt || must_ask(*target, r, policy())) {
        if (main_.here()) throw std::logic_error("a file cannot be asked for on the editor's own thread");
        const int seconds = r.timeout_seconds <= 0 ? 180 : std::min(r.timeout_seconds, 600);
        const SaveSheetAnswer answer = sheet_ ? sheet_->ask(question(r, target), std::chrono::seconds(seconds)) : SaveSheetAnswer{SaveSheetAnswer::Status::unavailable, {}};
        switch (answer.status) {
            using enum SaveSheetAnswer::Status;
            case saved: break;
            case unavailable:
                return WriteOutcome::declined("prompt_unavailable", "the Open Mason UI is not running, so nobody can pick a target — "
                                                                    "pass an explicit file_path inside a writable root");
            case busy: return WriteOutcome::declined("busy", "another dialog is already open in Open Mason — retry shortly");
            case timeout: return WriteOutcome::declined("timeout", "the Save Sheet timed out without a user decision");
            case declined: return WriteOutcome::declined("user_declined", "the user cancelled the save");
        }
        target = sandbox_.check(r.kind, answer.path);
        prompted = true;
    }
    WriteOutcome saved;
    std::error_code e;
    saved.root = name_of(target->root);
    saved.overwritten = fs::exists(target->path, e);
    saved.prompted = prompted;
    return put(target->path, write, std::move(saved));
}

WriteOutcome FileWriter::save_in_place(const fs::path& file, const Write& write) {
    if (file.empty()) return WriteOutcome::failed("no_current_path", "nothing is open under a file path yet — pass file_path or prompt:true");
    WriteOutcome saved;
    saved.overwritten = true, saved.prompted = false, saved.in_place = true;
    return put(normalized(file), write, std::move(saved));
}

WriteOutcome FileWriter::put(const fs::path& file, const Write& write, WriteOutcome saved) {
    try {
        const bool written = main_.run([&] {
            fs::create_directories(file.parent_path());
            return write(file);
        }, std::chrono::seconds(60));
        if (!written) return WriteOutcome::failed("write_failed", "the editor reported a failed save — see the Open Mason log", file);
    } catch (const std::exception& e) {
        log_warning("An agent could not write {}: {}", to_utf8(file), e.what());
        return WriteOutcome::failed("write_failed", e.what(), file);
    }
    log_info("An agent wrote {}", to_utf8(file));
    saved.ok = true, saved.status = "saved", saved.path = to_utf8(file);
    return saved;
}

SaveSheetQuestion FileWriter::question(const WriteRequest& r, const std::optional<WriteTarget>& target) const {
    SaveSheetQuestion q;
    q.kind = r.kind.id, q.extension = r.kind.extension;
    q.agent = "an agent";
    q.title = "Save " + r.kind.extension + " — requested by " + q.agent;
    q.details = r.details;
    q.saves_model_first = r.saves_model_first;
    if (target) {
        q.root = name_of(target->root);
        if (const auto root = sandbox_.path(target->root)) {
            const fs::path folder = target->path.lexically_relative(WriteSandbox::canonical(*root)).parent_path();
            q.folder = to_utf8(folder);
        }
        q.name = to_utf8(target->path.filename());
        if (target->exists) q.overwrites = target->path;
    } else {
        q.root = name_of(r.root.value_or(sandbox_.root_of(r.kind)));
        q.folder = r.folder ? *r.folder : sandbox_.folder_of(r.kind);
        q.name = r.name.empty() ? r.kind.fallback : r.name;
    }
    return q;
}

Value FileWriter::targets() const {
    Object out{{"policy", name_of(policy())},
               {"policyMeaning", label_of(policy())},
               {"pathGrammar", "absolute | project:<rel> | target:<rel> | exports:<rel> | bare name (kind's default root + sub-folder); "
                               "the extension is added when missing; game:<rel> is an old spelling of target:<rel>"}};
    if (const auto g = sandbox_.game()) {
        Object folders;
        for (const auto& [key, folder] : g->folders) folders.emplace_back(key, folder);
        out.emplace_back("target", Object{{"id", g->id}, {"displayName", g->name}, {"namespace", g->name_space}, {"folders", std::move(folders)}});
    } else {
        out.emplace_back("target", "none");
    }
    out.emplace_back("saveSheetAvailable", sheet_ != nullptr);
    Array roots;
    for (const WriteRoot r : kWriteRoots) {
        const auto path = sandbox_.path(r);
        Object row{{"root", name_of(r)}, {"present", path.has_value()}};
        if (path) {
            Array folders;
            for (std::string& f : folders_in(*path)) folders.push_back(std::move(f));
            row.emplace_back("path", to_utf8(*path)), row.emplace_back("subfolders", std::move(folders));
        }
        roots.push_back(std::move(row));
    }
    out.emplace_back("roots", std::move(roots));
    std::vector<WriteKind> kinds = core_write_kinds();
    if (more_kinds) std::ranges::move(more_kinds(), std::back_inserter(kinds));
    Array rows;
    for (const WriteKind& k : kinds) {
        const std::string root(name_of(sandbox_.root_of(k))), folder = sandbox_.folder_of(k);
        rows.push_back(Object{{"kind", k.id}, {"extension", k.extension}, {"defaultRoot", root}, {"defaultSubdir", folder},
                              {"example", root + ":" + (folder.empty() ? "" : folder + "/") + "My" + capital(k.fallback) + k.extension}});
    }
    out.emplace_back("kinds", std::move(rows));
    return out;
}

Value FileWriter::prompt_status() const {
    if (const auto p = sheet_ ? sheet_->pending() : std::nullopt) {
        return Object{{"dialog", "save_sheet"}, {"title", p->question.title}, {"kind", p->question.kind}, {"secondsRemaining", p->seconds_left}, {"pending", true}};
    }
    if (const auto p = approvals_ ? approvals_->pending() : std::nullopt) {
        return Object{{"dialog", "approval"}, {"title", p->question.title}, {"action", p->question.action}, {"secondsRemaining", p->seconds_left}, {"pending", true}};
    }
    return Object{{"pending", false}, {"dialog", "none"}};
}

}  // namespace mason::editor::agent
