// What reading and writing a container share: what the entries of a state or a variant are called, and the time.
#pragma once

#include "omformat/container.hpp"

namespace cenda::omformat::container {

inline std::string entry_of(const Description::Rows& rows, const std::string& name, const std::string& entry) { return rows.folder + trimmed(name) + "/" + entry; }

}  // namespace cenda::omformat::container
