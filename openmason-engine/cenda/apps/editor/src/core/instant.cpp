#include "core/instant.hpp"

#include <chrono>
#include <format>

namespace mason::editor {

std::string instant_now() {
    const auto now = std::chrono::time_point_cast<std::chrono::microseconds>(std::chrono::system_clock::now());
    const auto day = std::chrono::floor<std::chrono::days>(now);
    const std::chrono::year_month_day date(day);
    const long long us = (now - day).count(), s = us / 1'000'000, part = us % 1'000'000;
    std::string out = std::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}", static_cast<int>(date.year()), static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()), s / 3600,
                                  s / 60 % 60, s % 60);
    if (part % 1000 != 0) out += std::format(".{:06}", part);
    else if (part != 0) out += std::format(".{:03}", part / 1000);
    return out + "Z";
}

}  // namespace mason::editor
