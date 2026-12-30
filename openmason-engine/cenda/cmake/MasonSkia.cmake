# The ONE Skia pin of Open Mason (OpenMason #4): the prebuilt static Skia that Skija links.
#
# Skija 0.145.0 (a Java binding of Skia, which the UI was first written with and compared to) is built against
# HumbleUI/SkiaBuild release m145-f2bc5d570a (Skija script/build.py --skia-release). MasonPaint links the
# SAME archives, so native painting and the Java raster reference run identical Skia code: that is what
# makes 0 px parity with the existing goldens possible. Bump both together, never one alone.
#
# The archive (about 40 MB, 600 MB unpacked) lands in FETCHCONTENT_BASE_DIR, which the presets keep
# outside the checkout (cmake/CendaDepsGuard.cmake refuses an in-tree deps dir). Pinned by SHA-256
# (GitHub release asset digests, verified 2026-12-07).
#
# Gives the INTERFACE target mason::skia: headers (SYSTEM), the SK_* defines Skia was built with, every
# static archive of the release and the system libraries they need. MASON_SKIA_AVAILABLE is OFF on a
# platform without a pinned archive.

include(FetchContent)

set(MASON_SKIA_RELEASE "m145-f2bc5d570a")
set(MASON_SKIA_MILESTONE 145)

set(_mason_skia_sha_linux_x64     bd1f3dd1886dabbdf3d28c536ae096f88740fadbc0e10f33768f7549448bfc55)
set(_mason_skia_sha_linux_arm64   d40927c1ad976fd373f01d89339bf0882fc35597dfdd30af71895bf2e41d3422)
set(_mason_skia_sha_macos_arm64   63a46f80823c48b672ad2daa932ed75335949a4d5aab29cb0821a8f19102a140)
set(_mason_skia_sha_macos_x64     5b1d627f464b301f4d89d5ada85e0689949fe9586654692ab00beed8c8f950a1)
set(_mason_skia_sha_windows_x64   ec48b26f6ac2c75d02b988e0150d739e30ee858e4096e8f08d9b6d515cc11d8d)
set(_mason_skia_sha_windows_arm64 6d018768e253c2c9edd37da7b4c75c58b94405ae29cb7ba6bdaf8fb275387ef2)

if(APPLE)
    set(_mason_skia_os macos)
elseif(WIN32)
    set(_mason_skia_os windows)
elseif(UNIX)
    set(_mason_skia_os linux)
else()
    set(_mason_skia_os unknown)
endif()

# The architecture being built for (CMAKE_OSX_ARCHITECTURES / a VS -A platform win over the host's).
set(_mason_skia_cpu "${CMAKE_SYSTEM_PROCESSOR}")
if(APPLE AND CMAKE_OSX_ARCHITECTURES)
    list(GET CMAKE_OSX_ARCHITECTURES 0 _mason_skia_cpu)
elseif(CMAKE_GENERATOR_PLATFORM)
    set(_mason_skia_cpu "${CMAKE_GENERATOR_PLATFORM}")
endif()
string(TOLOWER "${_mason_skia_cpu}" _mason_skia_cpu)
if(_mason_skia_cpu MATCHES "^(x86_64|amd64|x64)$")
    set(_mason_skia_arch x64)
elseif(_mason_skia_cpu MATCHES "^(aarch64|arm64)$")
    set(_mason_skia_arch arm64)
else()
    set(_mason_skia_arch unknown)
endif()

set(MASON_SKIA_AVAILABLE OFF)
if(DEFINED _mason_skia_sha_${_mason_skia_os}_${_mason_skia_arch})
    set(MASON_SKIA_AVAILABLE ON)
endif()

if(MASON_SKIA_AVAILABLE AND NOT TARGET mason::skia)
    set(_mason_skia_zip "Skia-${MASON_SKIA_RELEASE}-${_mason_skia_os}-Release-${_mason_skia_arch}.zip")
    FetchContent_Declare(mason_skia
            URL "https://github.com/HumbleUI/SkiaBuild/releases/download/${MASON_SKIA_RELEASE}/${_mason_skia_zip}"
            URL_HASH SHA256=${_mason_skia_sha_${_mason_skia_os}_${_mason_skia_arch}}
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
            SOURCE_SUBDIR mason-no-cmake)
    FetchContent_MakeAvailable(mason_skia)

    set(MASON_SKIA_DIR "${mason_skia_SOURCE_DIR}")
    set(_mason_skia_lib_dir "${MASON_SKIA_DIR}/out/Release-${_mason_skia_arch}")
    if(NOT EXISTS "${_mason_skia_lib_dir}/defines.cmake")
        message(FATAL_ERROR "MasonSkia: ${_mason_skia_zip} has no out/Release-${_mason_skia_arch}/defines.cmake")
    endif()

    add_library(mason_skia_libs INTERFACE)
    add_library(mason::skia ALIAS mason_skia_libs)
    # Skia's public headers include each other as "include/core/...": the root is the include dir.
    target_include_directories(mason_skia_libs SYSTEM INTERFACE "${MASON_SKIA_DIR}")

    # The defines the archives were compiled with (defines.cmake ships beside them). Only Skia's own
    # switches reach our translation units: they change what its headers declare (SK_GANESH, SK_GL) and
    # the pixel layout (SK_R32_SHIFT). The *_IMPLEMENTATION ones are for building Skia itself.
    file(STRINGS "${_mason_skia_lib_dir}/defines.cmake" _mason_skia_define_lines REGEX "^ *-DSK_")
    foreach(_line IN LISTS _mason_skia_define_lines)
        string(REGEX REPLACE "^ *-D" "" _define "${_line}")
        string(STRIP "${_define}" _define)
        if(NOT _define MATCHES "_IMPLEMENTATION")
            target_compile_definitions(mason_skia_libs INTERFACE "${_define}")
        endif()
    endforeach()

    if(WIN32)
        file(GLOB _mason_skia_archives "${_mason_skia_lib_dir}/*.lib")
    else()
        file(GLOB _mason_skia_archives "${_mason_skia_lib_dir}/*.a")
    endif()
    list(SORT _mason_skia_archives)
    if(NOT _mason_skia_archives)
        message(FATAL_ERROR "MasonSkia: no static archives in ${_mason_skia_lib_dir}")
    endif()

    if(APPLE)
        target_link_libraries(mason_skia_libs INTERFACE ${_mason_skia_archives}
                "-framework CoreFoundation" "-framework CoreGraphics" "-framework CoreText"
                "-framework CoreServices" "-framework ApplicationServices" "-framework Foundation"
                "-framework Metal" "-framework QuartzCore" "-framework OpenGL")
    elseif(WIN32)
        target_link_libraries(mason_skia_libs INTERFACE ${_mason_skia_archives}
                user32 gdi32 advapi32 shell32 ole32 oleaut32 uuid usp10 fontsub dwrite d3d12 dxgi d3dcompiler opengl32)
    else()
        # The archives reference each other in cycles: one group. FreeType is INSIDE the archives since
        # SkiaBuild m143-...-6, m145 included (text no longer depends on the machine's FreeType). GL and EGL are system
        # libraries: Skia's GL context factory shares an object file with its native-interface lookup,
        # which calls them directly. A host that runs Skija already has both. The versioned names are
        # accepted so a machine without the -dev packages (a CI runner) still links.
        find_library(MASON_GL_LIBRARY NAMES GL libGL.so.1 REQUIRED)
        find_library(MASON_EGL_LIBRARY NAMES EGL libEGL.so.1 REQUIRED)
        target_link_libraries(mason_skia_libs INTERFACE
                -Wl,--start-group ${_mason_skia_archives} -Wl,--end-group
                ${MASON_GL_LIBRARY} ${MASON_EGL_LIBRARY} ${CMAKE_DL_LIBS} pthread)
    endif()
endif()
