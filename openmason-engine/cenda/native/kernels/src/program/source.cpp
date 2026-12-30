// GLSL sources (mason/program.h, mpr_source_*): the #include splice, and the memory of which file every spliced line is from.

#include "mason/program.h"

#include "internal.hpp"
#include "program.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mason::program {

namespace {

constexpr std::string_view kDirective = "#include";

struct Line {
    size_t begin;
    size_t size;
    std::optional<std::string> include;  // the path it names
    bool malformed;                      // an #include without one
};

struct File {
    std::string text;
    std::vector<Line> lines;  // of a text that ends in a line break the last one is empty
};

// Without the spaces and control characters round it.
std::string_view trimmed(std::string_view s) {
    const auto blank = [](char c) { return static_cast<unsigned char>(c) <= ' '; };
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    return s;
}

File parse(std::string_view text) {
    File file{std::string(text), {}};
    size_t begin = 0;
    for (;;) {
        const size_t end = std::min(file.text.find('\n', begin), file.text.size());
        Line line{begin, end - begin, std::nullopt, false};
        const std::string_view words = trimmed(std::string_view(file.text).substr(begin, end - begin));
        if (words.starts_with(kDirective)) {
            const size_t open = words.find('"');
            const size_t close = words.rfind('"');
            line.malformed = open == std::string_view::npos || close == open;
            if (!line.malformed) line.include = std::string(words.substr(open + 1, close - open - 1));
        }
        file.lines.push_back(std::move(line));
        if (end == file.text.size()) return file;
        begin = end + 1;
    }
}

struct Origin {
    uint32_t file;  // index into the source's names
    uint32_t line;  // from 1
};

struct Spliced {
    std::string text;
    std::vector<std::string> files;
    std::vector<Origin> origins;  // one per line of the text
};

// ---- what was spliced -------------------------------------------------------------------------------------------------

uint32_t line_hash(std::string_view line) {
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    uint32_t h = 2166136261u;
    for (const char c : line) h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
    return h;
}

std::vector<uint32_t> line_hashes(std::string_view text) {
    std::vector<uint32_t> out;
    size_t begin = 0;
    for (;;) {
        const size_t end = std::min(text.find('\n', begin), text.size());
        out.push_back(line_hash(text.substr(begin, end - begin)));
        if (end == text.size()) return out;
        begin = end + 1;
    }
}

struct Known {
    std::vector<std::string> files;
    std::vector<Origin> origins;
};

std::mutex g_known_mutex;

// By the hashes of its lines.
std::map<std::vector<uint32_t>, Known>& known() {
    static std::map<std::vector<uint32_t>, Known> all;
    return all;
}

void remember(const Spliced& s) {
    std::vector<uint32_t> hashes = line_hashes(s.text);
    const std::lock_guard lock(g_known_mutex);
    known()[std::move(hashes)] = Known{s.files, s.origins};
}

// A run of this many lines is not found twice by chance; a shorter text has to match whole.
constexpr size_t kLeastRun = 3;

// Where line `at` (from 0) of a text came from: the longest run of lines around it that a spliced source has too.
std::string origin_of(const std::vector<uint32_t>& text, size_t at) {
    size_t best = std::min(kLeastRun, text.size()) - 1;
    std::string where;
    for (const auto& [lines, source] : known()) {
        for (size_t i = 0; i < lines.size(); i++) {
            if (lines[i] != text[at]) continue;
            size_t up = 0;
            while (up < i && up < at && lines[i - up - 1] == text[at - up - 1]) up++;
            size_t down = 0;
            while (i + down + 1 < lines.size() && at + down + 1 < text.size() && lines[i + down + 1] == text[at + down + 1]) {
                down++;
            }
            if (up + down + 1 <= best) continue;
            best = up + down + 1;
            where = source.files[source.origins[i].file] + ":" + std::to_string(source.origins[i].line);
        }
    }
    return where;
}

// The line a log line is about: "0(12) : error", "0:12(5): error", "ERROR: 0:12: ". 0 when it names none.
size_t line_named(std::string_view log) {
    for (const std::string_view prefix : {std::string_view("ERROR: "), std::string_view("WARNING: ")}) {
        if (log.starts_with(prefix)) log.remove_prefix(prefix.size());
    }
    const auto number = [&log]() -> std::optional<size_t> {
        size_t n = 0;
        size_t digits = 0;
        while (digits < log.size() && digits < 9 && log[digits] >= '0' && log[digits] <= '9') {
            n = n * 10 + static_cast<size_t>(log[digits] - '0');
            digits++;
        }
        log.remove_prefix(digits);
        return digits > 0 ? std::optional(n) : std::nullopt;
    };
    if (!number() || log.empty() || (log.front() != '(' && log.front() != ':')) return 0;
    log.remove_prefix(1);
    return number().value_or(0);
}

}  // namespace

std::string locate(std::string_view text, const std::string& log) {
    const std::vector<uint32_t> hashes = line_hashes(text);
    const std::lock_guard lock(g_known_mutex);
    std::string out;
    size_t begin = 0;
    while (begin < log.size()) {
        const size_t end = std::min(log.find('\n', begin), log.size());
        const std::string_view line = std::string_view(log).substr(begin, end - begin);
        const size_t named = line_named(line);
        if (named >= 1 && named <= hashes.size()) {
            const std::string where = origin_of(hashes, named - 1);
            if (!where.empty()) out += where + ": ";
        }
        out += line;
        if (end < log.size()) out += '\n';
        begin = end + 1;
    }
    return out;
}

}  // namespace mason::program

using namespace mason::program;

struct mpr_source {
    std::string root;
    std::map<std::string, File> files;
    std::string wanted;  // what mpr_source_wants returned
    std::string text;

    enum class State { whole, wants, broken };

    // Walks the includes in the order they are read, up to a missing file or an error. With `out` it splices.
    State walk(const std::string& path, std::vector<std::string>& chain, Spliced* out) {
        if (std::find(chain.begin(), chain.end(), path) != chain.end()) {
            std::string why = "Cyclic shader #include: ";
            for (const std::string& p : chain) why += p + " -> ";
            set_error(why + path);
            return State::broken;
        }
        const auto found = files.find(path);
        if (found == files.end()) {
            wanted = path;
            return State::wants;
        }
        chain.push_back(path);
        const File& file = found->second;
        uint32_t name = 0;
        if (out != nullptr) {
            const auto at = std::find(out->files.begin(), out->files.end(), path);
            name = static_cast<uint32_t>(at - out->files.begin());
            if (at == out->files.end()) out->files.push_back(path);
        }
        const size_t text_at = out != nullptr ? out->text.size() : 0;
        for (size_t i = 0; i < file.lines.size(); i++) {
            const Line& line = file.lines[i];
            const std::string_view own = std::string_view(file.text).substr(line.begin, line.size);
            if (out != nullptr && i > 0) out->text += '\n';
            if (line.malformed) {
                set_error("Malformed shader #include (expected a quoted path): " + std::string(trimmed(own)) + " (" + path
                          + ":" + std::to_string(i + 1) + ")");
                return State::broken;
            }
            if (line.include.has_value()) {
                const State state = walk(*line.include, chain, out);
                if (state != State::whole) return state;
            } else if (out != nullptr) {
                out->text += own;
                out->origins.push_back({name, static_cast<uint32_t>(i + 1)});
            }
        }
        // An included file's last line break is the one of the line that includes it.
        if (out != nullptr && chain.size() > 1 && out->text.size() > text_at && out->text.back() == '\n') {
            out->text.pop_back();
            out->origins.pop_back();
        }
        chain.pop_back();
        return State::whole;
    }
};

extern "C" {

mpr_source* mpr_source_create(const char* path) {
    clear_error();
    if (path == nullptr) {
        set_error("no path");
        return nullptr;
    }
    return guarded_pointer([&] { return new mpr_source{path, {}, {}, {}}; });
}

void mpr_source_destroy(mpr_source* source) { delete source; }

const char* mpr_source_wants(mpr_source* source) {
    clear_error();
    if (source == nullptr) {
        set_error("no source");
        return nullptr;
    }
    return guarded_pointer([&]() -> const char* {
        std::vector<std::string> chain;
        return source->walk(source->root, chain, nullptr) == mpr_source::State::wants ? source->wanted.c_str() : nullptr;
    });
}

int32_t mpr_source_give(mpr_source* source, const char* path, const char* text, int64_t size) {
    clear_error();
    if (source == nullptr || path == nullptr || size < 0 || (text == nullptr && size > 0)) {
        return fail(MPR_ERR_ARG, "no source, path or text");
    }
    return guarded([&] {
        source->files[path] = parse(size > 0 ? std::string_view(text, static_cast<size_t>(size)) : std::string_view());
        return MPR_OK;
    });
}

const char* mpr_source_text(mpr_source* source, int64_t* size, int32_t* why) {
    clear_error();
    int32_t code = MPR_ERR_MEMORY;
    const char* text = guarded_pointer([&]() -> const char* {
        if (source == nullptr) {
            code = fail(MPR_ERR_ARG, "no source");
            return nullptr;
        }
        Spliced out;
        std::vector<std::string> chain;
        switch (source->walk(source->root, chain, &out)) {
            case mpr_source::State::wants:
                code = fail(MPR_ERR_ARG, "Shader resource not found: " + source->wanted);
                return nullptr;
            case mpr_source::State::broken:
                code = MPR_ERR_SOURCE;
                return nullptr;
            case mpr_source::State::whole:
                break;
        }
        remember(out);
        source->text = std::move(out.text);
        code = MPR_OK;
        return source->text.c_str();
    });
    if (why != nullptr) *why = code;
    if (size != nullptr) *size = text != nullptr ? static_cast<int64_t>(source->text.size()) : 0;
    return text;
}

}  // extern "C"
