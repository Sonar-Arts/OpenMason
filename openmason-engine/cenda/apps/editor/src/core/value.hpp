// The editor's one structured value: JSON documents, plugin manifests, and what crosses the plugin host API. It has the
// kinds of the CL value encoding (mason/lua_host.h), so no language binding needs a second wire format.
#pragma once

#include "omformat/value.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace mason::editor {

using cenda::omformat::Array;
using cenda::omformat::Field;
using cenda::omformat::Object;
using cenda::omformat::parse_json;
using cenda::omformat::Value;
using cenda::omformat::write_json;

// CL encoding. decode throws std::runtime_error on bytes that are no encoded value.
void encode(const Value& value, std::vector<std::uint8_t>& out);
Value decode(std::span<const std::uint8_t> bytes, std::size_t& at);

}  // namespace mason::editor
