#include "core/embedded.hpp"

#include <algorithm>
#include <stdexcept>
#include <vector>

namespace mason::editor {

namespace {

std::string fill_in(std::string_view name, std::vector<std::string_view>& chain) {
    if (std::ranges::find(chain, name) != chain.end()) throw std::runtime_error("shader includes itself: " + std::string(name));
    const auto file = embedded_file(name);
    if (!file) throw std::runtime_error("no shader " + std::string(name));
    chain.push_back(name);
    std::string out;
    std::string_view rest = *file;
    while (!rest.empty()) {
        const std::size_t end = std::min(rest.find('\n'), rest.size());
        const std::string_view line = rest.substr(0, end);
        rest.remove_prefix(std::min(end + 1, rest.size()));
        if (line.starts_with("#include")) {
            const std::size_t open = line.find('"'), close = line.rfind('"');
            if (open == close) throw std::runtime_error("malformed include in " + std::string(name));
            out += fill_in(line.substr(open + 1, close - open - 1), chain);
        } else {
            out += line;
            out += '\n';
        }
    }
    chain.pop_back();
    return out;
}

}  // namespace

std::string shader_source(std::string_view name) {
    std::vector<std::string_view> chain;
    return fill_in(name, chain);
}

}  // namespace mason::editor
