#include "core/files.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <random>

namespace mason::editor {

std::optional<std::string> read_file(const fs::path& file) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return std::nullopt;
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    std::string content{std::istreambuf_iterator<char>(in), {}};
    if (in.bad()) return std::nullopt;
    return content;
}

bool write_file(const fs::path& file, std::string_view content, std::string* error) {
    const auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    std::error_code ec;
    // A link stays a link: the file behind it is replaced.
    const fs::path target = fs::is_symlink(file, ec) ? fs::weakly_canonical(file, ec) : file;
    if (target.has_parent_path()) fs::create_directories(target.parent_path(), ec);
    fs::path temp = target;
    temp += "." + std::to_string(std::random_device{}()) + ".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.close();
        if (!out) {
            fs::remove(temp, ec);
            return fail("cannot write " + to_utf8(temp));
        }
    }
    if (const auto old = fs::status(target, ec); !ec && fs::exists(old)) fs::permissions(temp, old.permissions(), ec);
    fs::rename(temp, target, ec);
    if (ec) {
        const std::string why = ec.message();
        fs::remove(temp, ec);
        return fail("cannot replace " + to_utf8(target) + ": " + why);
    }
    return true;
}

std::string to_utf8(const fs::path& p) {
    const std::u8string s = p.u8string();
    return {s.begin(), s.end()};
}

std::string with_slashes(const fs::path& p) {
    const std::u8string s = p.generic_u8string();
    return {s.begin(), s.end()};
}

fs::path from_utf8(std::string_view s) { return fs::path(std::u8string(s.begin(), s.end())); }

fs::path normalized(const fs::path& p) {
    std::error_code ec;
    fs::path absolute = fs::absolute(p, ec);
    if (ec) absolute = p;
    absolute = absolute.lexically_normal();
    return absolute.has_filename() || absolute == absolute.root_path() ? absolute : absolute.parent_path();
}

bool is_inside(const fs::path& p, const fs::path& folder) {
    const fs::path file = normalized(p), base = normalized(folder);
    return std::mismatch(base.begin(), base.end(), file.begin(), file.end()).first == base.end();
}

std::string lower(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

namespace {
fs::path environment(const char* name) {
    const char* v = std::getenv(name);
    return v && *v ? from_utf8(v) : fs::path{};
}
}  // namespace

AppPaths AppPaths::of_system() {
#ifdef _WIN32
    const fs::path home = environment("USERPROFILE");
    const fs::path roaming = environment("APPDATA");
    const fs::path data = roaming.empty() ? home / "AppData" / "Roaming" : roaming;
#elifdef __APPLE__
    const fs::path home = environment("HOME");
    const fs::path data = home / "Library" / "Application Support";
#else
    const fs::path home = environment("HOME");
    const fs::path xdg = environment("XDG_DATA_HOME");
    const fs::path data = xdg.empty() ? home / ".local" / "share" : xdg;
#endif
    std::error_code ec;
    return {home / ".openmason", data / "OpenMason", java_layouts_from(fs::current_path(ec))};
}

std::vector<fs::path> java_layouts_from(const fs::path& folder) {
    std::vector<std::pair<fs::file_time_type, fs::path>> found;
    if (folder.empty()) return {};
    for (fs::path at = normalized(folder);; at = at.parent_path()) {
        for (const char* below : {"openmason-tool/imgui.ini", "openmason-tool/openmason-tool/imgui.ini"}) {
            const fs::path file = at / below;
            std::error_code ec;
            const auto written = fs::last_write_time(file, ec);
            // From within openmason-tool the second is also the first of the folder above.
            if (!ec && std::ranges::find(found, file, &decltype(found)::value_type::second) == found.end()) found.emplace_back(written, file);
        }
        if (at == at.parent_path()) break;
    }
    std::ranges::stable_sort(found, std::ranges::greater{}, &decltype(found)::value_type::first);
    std::vector<fs::path> out;
    for (auto& [written, file] : found) out.push_back(std::move(file));
    return out;
}

namespace {

void append_utf8(std::string& out, std::uint32_t c) {
    if (c < 0x80) {
        out += static_cast<char>(c);
    } else if (c < 0x800) {
        out += static_cast<char>(0xC0 | (c >> 6));
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        out += static_cast<char>(0xE0 | (c >> 12));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (c >> 18));
        out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    }
}

// Undoes the escapes of java.util.Properties; bytes above 127 are Latin-1 there.
std::string unescape(std::string_view s) {
    std::string out;
    std::uint32_t high = 0;  // a surrogate waiting for its other half
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 == s.size()) {
            append_utf8(out, static_cast<unsigned char>(s[i]));
            continue;
        }
        const char c = s[++i];
        if (c != 'u' || s.size() - i < 5) {
            out += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'f' ? '\f' : c;
            continue;
        }
        const auto unit = static_cast<std::uint32_t>(std::strtoul(std::string(s.substr(i + 1, 4)).c_str(), nullptr, 16));
        i += 4;
        if (unit >= 0xD800 && unit < 0xDC00) {
            high = unit;
        } else if (unit >= 0xDC00 && unit < 0xE000 && high) {
            append_utf8(out, 0x10000 + ((high - 0xD800) << 10) + (unit - 0xDC00));
            high = 0;
        } else {
            append_utf8(out, unit);
        }
    }
    return out;
}

void escape(std::string& out, std::string_view s, bool key) {
    const auto unit = [&](std::uint32_t u) {
        constexpr char hex[] = "0123456789ABCDEF";
        out += "\\u";
        for (int shift = 12; shift >= 0; shift -= 4) out += hex[(u >> shift) & 15];
    };
    for (std::size_t i = 0; i < s.size(); ++i) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c >= 0x80) {
            const int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
            std::uint32_t code = c & (0x3Fu >> extra);
            for (int k = 0; k < extra && i + 1 < s.size(); ++k) code = (code << 6) | (static_cast<unsigned char>(s[++i]) & 0x3F);
            if (code >= 0x10000) {
                unit(0xD800 + ((code - 0x10000) >> 10));
                unit(0xDC00 + ((code - 0x10000) & 0x3FF));
            } else {
                unit(code);
            }
        } else if (c == ' ') {
            if (key || i == 0) out += '\\';
            out += ' ';
        } else if (c == '\n' || c == '\t' || c == '\r' || c == '\f') {
            out += '\\';
            out += c == '\n' ? 'n' : c == '\t' ? 't' : c == '\r' ? 'r' : 'f';
        } else {
            if (c == '\\' || c == '=' || c == ':' || c == '#' || c == '!') out += '\\';
            out += static_cast<char>(c);
        }
    }
}

}  // namespace

Properties parse_properties(std::string_view text) {
    Properties out;
    std::string line;  // a logical line: an odd number of backslashes at the end continues it
    const auto finish = [&] {
        std::size_t start = line.find_first_not_of(" \t\f");
        if (start != std::string::npos && line[start] != '#' && line[start] != '!') {
            std::size_t end = start;
            while (end < line.size() && !std::string_view("=: \t\f").contains(line[end])) end += line[end] == '\\' ? 2u : 1u;
            end = std::min(end, line.size());
            std::size_t value = std::min(line.find_first_not_of(" \t\f", end), line.size());
            if (value < line.size() && (line[value] == '=' || line[value] == ':')) {
                value = std::min(line.find_first_not_of(" \t\f", value + 1), line.size());
            }
            out[unescape(std::string_view(line).substr(start, end - start))] = unescape(std::string_view(line).substr(value));
        }
        line.clear();
    };
    while (!text.empty()) {
        const std::size_t end = std::min(text.find_first_of("\r\n"), text.size());
        std::string_view part = text.substr(0, end);
        text.remove_prefix(end);
        if (text.starts_with("\r\n")) text.remove_prefix(2);
        else if (!text.empty()) text.remove_prefix(1);
        if (!line.empty()) part.remove_prefix(std::min(part.find_first_not_of(" \t\f"), part.size()));
        line += part;
        const std::size_t last = line.find_last_not_of('\\');
        const std::size_t slashes = line.size() - (last == std::string::npos ? 0 : last + 1);
        if (slashes % 2 == 1 && !text.empty()) {
            line.pop_back();
        } else {
            finish();
        }
    }
    return out;
}

std::string write_properties(const Properties& properties, std::string_view comment) {
    std::string out = "#" + std::string(comment) + "\n";
    for (const auto& [key, value] : properties) {
        escape(out, key, true);
        out += '=';
        escape(out, value, false);
        out += '\n';
    }
    return out;
}

}  // namespace mason::editor
