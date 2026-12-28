# cmake -DOUT=<file.cpp> -DLIST=<file with "name|path" lines> -P embed.cmake
file(STRINGS ${LIST} _lines)
set(_arrays "")
set(_table "")
set(_n 0)
foreach(_line IN LISTS _lines)
    string(REPLACE "|" ";" _pair "${_line}")
    list(GET _pair 0 _name)
    list(GET _pair 1 _path)
    file(READ ${_path} _hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _bytes "${_hex}")
    string(REGEX REPLACE "((0x[0-9a-f][0-9a-f],){32})" "\\1\n" _bytes "${_bytes}")
    string(APPEND _arrays "const unsigned char f${_n}[] = {\n${_bytes}0};\n")
    string(APPEND _table "    {\"${_name}\", {reinterpret_cast<const char*>(f${_n}), sizeof f${_n} - 1}},\n")
    math(EXPR _n "${_n} + 1")
endforeach()
file(WRITE ${OUT} "#include \"core/embedded.hpp\"\n#include <utility>\nnamespace mason::editor {\nnamespace {\n${_arrays}
const std::pair<std::string_view, std::string_view> k_files[] = {\n${_table}};\n}  // namespace
std::optional<std::string_view> embedded_file(std::string_view name) {
    for (const auto& [n, content] : k_files) {
        if (n == name) return content;
    }
    return std::nullopt;
}
}  // namespace mason::editor\n")
