cmake_minimum_required(VERSION 3.25)

project(cenda
        VERSION 0.1.0
        DESCRIPTION "Cenda — C++ Open Mason: format library, tool shell, and native chunk kernels"
        LANGUAGES C CXX)

# Visual Studio builds one project at a time per core (--parallel) but compiles a project's files one by
# one unless told otherwise; /MP compiles them in parallel too (ours and the FetchContent dependencies').
if(MSVC)
    add_compile_options(/MP)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(CENDA_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)

# Shared strict-warnings interface target; link it PRIVATE from every Cenda target.
add_library(cenda_warnings INTERFACE)
if(MSVC)
    # MSVC's /W4 diagnoses differently from GCC/Clang's -Wconversion set; the GCC/Clang build
    # is the warning gate, so MSVC warns without failing the build.
    target_compile_options(cenda_warnings INTERFACE /W3 /permissive- /utf-8)
else()
    target_compile_options(cenda_warnings INTERFACE
            -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion)
    if(CENDA_WARNINGS_AS_ERRORS)
        target_compile_options(cenda_warnings INTERFACE -Werror)
    endif()
endif()

option(CENDA_BUILD_KERNELS "Build the native chunk-kernels shared lib (FastNoise2 via FetchContent)" ON)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)
# libomformat fetches yyjson + miniz, so the guard applies with or without the kernels.
include(CendaDepsGuard)
cenda_require_out_of_tree_deps()

include(CTest)

add_subdirectory(libomformat)
if(CENDA_BUILD_KERNELS)
    add_subdirectory(native/kernels)
endif()

# The platform layer (libmason_platform, OpenMason #221): windows and input. On Linux GLFW needs the X11 and Wayland development
# files; without this option nothing here opens a window.
option(MASON_BUILD_PLATFORM "Build the platform layer (needs GLFW's platform headers)" ON)
if(MASON_BUILD_PLATFORM)
    add_subdirectory(native/platform)
endif()

add_subdirectory(native/ui)
add_subdirectory(native/ui_author)

# MasonPaint (libmason_paint, OpenMason #4): Skia behind the mp_* ABI, its own library. Skipped on a
# platform MasonSkia has no pinned Skia for.
option(MASON_BUILD_PAINT "Build MasonPaint, the native painting library (prebuilt Skia via FetchContent)" ON)
if(MASON_BUILD_PAINT)
    include(MasonSkia)
    if(MASON_SKIA_AVAILABLE)
        add_subdirectory(native/ui_host)
        add_subdirectory(native/paint)
    else()
        message(STATUS "MasonPaint: no pinned Skia for this platform; not built")
    endif()
endif()

# The C++ editor (OpenMason #7): its core always, the program with MASON_BUILD_EDITOR.
if(CENDA_BUILD_KERNELS)
    add_subdirectory(apps/editor)
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
