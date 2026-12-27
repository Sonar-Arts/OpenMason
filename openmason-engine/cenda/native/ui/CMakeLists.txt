# The native UI runtime (OpenMason #5, docs/ui-program/ui-native.md): documents, cascade, layout, input, scripting.
# An object library that becomes part of libmason_paint; the tests link its objects directly.
file(GLOB MASON_UI_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)

# The Lua side of the `ui` API, compiled in as bytes (MSVC caps string literals).
set(MASON_UI_PRELUDE ${CMAKE_SOURCE_DIR}/../engine-ui/src/main/resources/com/openmason/engine/ui/script/prelude.lua)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${MASON_UI_PRELUDE})
file(READ ${MASON_UI_PRELUDE} _prelude HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _prelude "${_prelude}")
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/prelude.cpp CONTENT
        "extern const unsigned char mason_ui_prelude[];\nextern const unsigned long mason_ui_prelude_size;\nconst unsigned char mason_ui_prelude[] = {@_prelude@};\nconst unsigned long mason_ui_prelude_size = sizeof mason_ui_prelude;\n" @ONLY)

# Lua 5.5 for UI scripting (#283/#292). The tarball has no CMake build, so we
# compile the core + the curated libraries ourselves. io/os/debug/package and
# linit are deliberately NOT compiled: the sandbox cannot reach what is not in
# the binary. Pinned by SHA-256 (verified against lua.org 2026-10-03).
FetchContent_Declare(lua
        URL https://www.lua.org/ftp/lua-5.5.1.tar.gz
        URL_HASH SHA256=1c4b4068d67061f2a2231ad2b5422e77acea1487ea9890f6320af614f4373dce
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        # Deadline poll at loop back-jumps/calls — see lua/cenda_lua_interrupt.h.
        PATCH_COMMAND ${CMAKE_COMMAND} -DLUA_SRC_DIR=<SOURCE_DIR>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/lua/patch_lvm.cmake)
FetchContent_MakeAvailable(lua)
# PATCH_COMMAND only runs on a fresh download; the deps cache is shared across builds, so re-run
# the (idempotent, per-file) patch at every configure to pick up patches added since.
execute_process(COMMAND ${CMAKE_COMMAND} -DLUA_SRC_DIR=${lua_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/lua/patch_lvm.cmake
        RESULT_VARIABLE _cenda_lua_patch)
if(NOT _cenda_lua_patch EQUAL 0)
    message(FATAL_ERROR "Lua interrupt patch failed (${_cenda_lua_patch})")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/lua/patch_lvm.cmake)

set(CENDA_LUA_SOURCES)
foreach(_src lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject
        lopcodes lparser lstate lstring ltable ltm lundump lvm lzio
        lauxlib lbaselib lcorolib lmathlib lstrlib ltablib lutf8lib)
    list(APPEND CENDA_LUA_SOURCES ${lua_SOURCE_DIR}/src/${_src}.c)
endforeach()
add_library(cenda_lua STATIC ${CENDA_LUA_SOURCES})
target_include_directories(cenda_lua SYSTEM PUBLIC ${lua_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/lua)
# Keep lua_* symbols out of the shared lib's export table; nothing of Lua is ABI.
set_target_properties(cenda_lua PROPERTIES C_VISIBILITY_PRESET hidden C_STANDARD 99)

# Yoga: the flexbox layout (#287).
FetchContent_Declare(yoga
        GIT_REPOSITORY https://github.com/facebook/yoga.git
        GIT_TAG v3.2.1
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR yoga)
FetchContent_MakeAvailable(yoga)
get_target_property(_yoga_includes yogacore INTERFACE_INCLUDE_DIRECTORIES)
set_target_properties(yogacore PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_yoga_includes}")
# Yoga builds itself with RTTI off (-fno-rtti / /GR-). With RTTI off, its objects carry their OWN weak copies of
# `typeinfo for std::exception` / logic_error / bad_alloc, which end up inside libmason_paint. On macOS (Mach-O, libc++
# comparing type_info by address on arm64) every `catch (const std::exception&)` in the library then binds to that
# copy, while a thrown std::runtime_error subclass names the runtime's own - the handler never matches (macOS CI
# 2026-11-26: libomformat's format_error escaped cc_profile_read & co. and aborted 7 ctests; only exact
# `catch (format_error&)` still worked). Linux's libstdc++ compares type names, which hid it. RTTI back on (the last
# flag wins) = no private copies of the std exception typeinfos; check with
# `nm -C --defined-only libmason_paint.* | grep -E "typeinfo for std::(exception|logic_error|bad_alloc)"` (nothing).
if(MSVC)
    target_compile_options(yogacore PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/GR>)
else()
    target_compile_options(yogacore PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-frtti>)
endif()

add_library(mason_ui OBJECT ${MASON_UI_SOURCES} ${CMAKE_CURRENT_BINARY_DIR}/prelude.cpp)
target_include_directories(mason_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/native/kernels/include)
target_link_libraries(mason_ui PRIVATE cenda_warnings)
target_link_libraries(mason_ui PUBLIC yogacore cenda_lua)
set_target_properties(yogacore cenda_lua PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    # libmason_paint must use the static C runtime (/MT) like the prebuilt Skia archives, and MSVC refuses to link
    # objects of both kinds.
    set_target_properties(mason_ui yogacore cenda_lua PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)
endif()
set_target_properties(mason_ui PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden)
target_compile_definitions(mason_ui PRIVATE MASON_PAINT_BUILD)
# Layout and animation must round exactly like the Java runtime they are compared with.
if(MSVC)
    target_compile_options(mason_ui PRIVATE /fp:precise)
else()
    target_compile_options(mason_ui PRIVATE -ffp-contract=off)
endif()
