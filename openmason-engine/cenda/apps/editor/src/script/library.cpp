#include "script/library.hpp"

#include "core/embedded.hpp"
#include "script/command.hpp"

#include <algorithm>
#include <chrono>
#include <stdexcept>

namespace mason::editor::script {

namespace {

constexpr const char* kExamples[] = {"checker_texture.lua", "staircase_parts.lua", "bounce_anim.lua", "ops_sample.json"};

bool ends(const std::string& name, std::string_view ending) { return lower(name).ends_with(ending); }
bool is_script(const std::string& name) { return ends(name, ".lua") || ends(name, ".json") || ends(name, ".py"); }
bool is_example(const std::string& name) { return std::ranges::contains(kExamples, name, [](const char* e) { return std::string_view(e); }); }

std::int64_t milliseconds(fs::file_time_type t) {
    using namespace std::chrono;
    // Through both clocks' now: not every library can convert one into the other.
    const auto at = system_clock::now() + duration_cast<system_clock::duration>(t - fs::file_time_type::clock::now());
    return duration_cast<std::chrono::milliseconds>(at.time_since_epoch()).count();
}

}  // namespace

std::string python_retired(const std::string& name) {
    return "'" + name + "' is Python, which Open Mason no longer runs — translate it to Lua (the same om API; describe_api topic scripting has a table) or to a JSON op batch, "
                        "and keep it as .lua or .json";
}

std::string Library::language_of(const std::string& name) { return ends(name, ".json") ? "json_ops" : ends(name, ".py") ? "python" : "lua"; }

std::string Library::checked(const std::string& given) {
    if (blank(given)) throw std::invalid_argument("script name is required");
    const std::string name = trimmed(given);
    if (name.find_first_of("/\\") != std::string::npos || name.find("..") != std::string::npos || name.starts_with('.')) {
        throw std::invalid_argument("script name must be a plain file name (no folders): " + given);
    }
    return is_script(name) ? name : name + ".lua";
}

std::vector<Library::Entry> Library::list() const {
    std::vector<Entry> out;
    std::error_code e;
    for (fs::directory_iterator at(folder_, e), end; !e && at != end; at.increment(e)) {
        std::error_code inner;
        const std::string name = to_utf8(at->path().filename());
        if (!is_script(name) || !at->is_regular_file(inner)) continue;
        const auto size = at->file_size(inner);
        const auto time = inner ? fs::file_time_type() : at->last_write_time(inner);
        if (!inner) out.push_back({name, language_of(name), static_cast<std::int64_t>(size), milliseconds(time), false});
    }
    std::ranges::sort(out, {}, &Entry::name);
    for (const char* const name : kExamples) out.push_back({name, language_of(name), -1, 0, true});
    return out;
}

void Library::unknown(const std::string& name) const {
    std::string known;
    for (const Entry& e : list()) known += (known.empty() ? "" : ", ") + e.name;
    throw std::invalid_argument("No script '" + name + "'. Known: [" + known + "] (call script_list)");
}

std::string Library::read(const std::string& given) const {
    const std::string name = checked(given);
    const fs::path file = folder_ / from_utf8(name);
    std::error_code e;
    if (fs::is_regular_file(file, e)) {
        if (fs::file_size(file, e) > kMostBytes) throw std::invalid_argument("script '" + name + "' exceeds the " + std::to_string(kMostBytes / 1024) + " KB read cap");
        if (const auto text = read_file(file)) return *text;
        throw std::invalid_argument("cannot read script '" + name + "'");
    }
    if (is_example(name)) {
        if (const auto text = embedded_file("/agent/scripts/" + name)) return std::string(*text);
    }
    unknown(name);
}

void Library::save(const std::string& given, const std::string& source, bool overwrite) const {
    const std::string name = checked(given);
    if (language_of(name) == "python") throw std::invalid_argument(python_retired(name));
    if (source.size() > kMostBytes) throw std::invalid_argument("script exceeds the " + std::to_string(kMostBytes / 1024) + " KB cap");
    const fs::path file = folder_ / from_utf8(name);
    std::error_code e;
    if (!overwrite && fs::exists(file, e)) throw std::invalid_argument("script_exists: '" + name + "' already exists — pass overwrite:true to replace it");
    std::string error;
    if (!write_file(file, source, &error)) throw std::invalid_argument("cannot save script '" + name + "': " + error);
}

void Library::remove(const std::string& given) const {
    const std::string name = checked(given);
    const fs::path file = folder_ / from_utf8(name);
    std::error_code e;
    if (fs::is_regular_file(file, e)) {
        if (!fs::remove(file, e)) throw std::invalid_argument("cannot delete script '" + name + "': " + e.message());
        return;
    }
    if (is_example(name)) throw std::invalid_argument("'" + name + "' is a bundled read-only example — duplicate it into your library instead");
    unknown(name);
}

}  // namespace mason::editor::script
