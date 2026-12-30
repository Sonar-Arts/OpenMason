// Reads recordings of the Java that a C++ part replaced: lines of words, `#` for comments.
#pragma once

#include <bit>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace recorded {

inline int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++recorded::failures;                                                         \
        }                                                                                 \
    } while (0)

inline std::vector<std::string> split(std::string_view s, char by) {
    std::vector<std::string> out(1);
    for (const char c : s) c == by ? void(out.emplace_back()) : out.back().push_back(c);
    return out;
}

template <class T = int32_t>
T number(std::string_view s, int base = 10) {
    T v{};
    if (std::from_chars(s.data(), s.data() + s.size(), v, base).ec != std::errc{}) CHECK(!"a number");
    return v;
}
inline float real(std::string_view bits) { return std::bit_cast<float>(number<uint32_t>(bits, 16)); }
inline double real64(std::string_view bits) { return std::bit_cast<double>(number<uint64_t>(bits, 16)); }
inline bool same(float a, float b) { return std::bit_cast<uint32_t>(a) == std::bit_cast<uint32_t>(b); }
inline bool same(double a, double b) { return std::bit_cast<uint64_t>(a) == std::bit_cast<uint64_t>(b); }

// Calls each(words) for the lines of a file; says which line it was when a check in it fails.
template <class F>
void replay(const std::string& path, char separator, F each) {
    std::ifstream file(path, std::ios::binary);
    int at = 0, questions = 0;
    for (std::string line; std::getline(file, line);) {
        ++at;
        if (line.starts_with('#') || line.empty()) continue;
        const int before = failures;
        each(split(line, separator), line);
        ++questions;
        if (failures != before) std::fprintf(stderr, "  %s:%d: %s\n", path.c_str(), at, line.c_str());
    }
    CHECK(questions > 100);
}

}  // namespace recorded
