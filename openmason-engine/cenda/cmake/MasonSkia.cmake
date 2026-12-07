# The ONE Skia pin of Open Mason (OpenMason #4): the prebuilt static Skia that Skija links.
#
# Skija 0.143.19 (the engine's Java binding, root pom skija.version) is built against
# HumbleUI/SkiaBuild release m143-da51f0d60e-6 (Skija script/build.py --skia-release). MasonPaint links the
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

set(MASON_SKIA_RELEASE "m143-da51f0d60e-6")
set(MASON_SKIA_MILESTONE 143)

set(_mason_skia_sha_linux_x64     36fb6a62c16bcc268f00addf5e2994107f74f75baff9157a269f4a240c05c9d8)
set(_mason_skia_sha_linux_arm64   622e7f0ccca3f2d16452fde90913df7d68e63fec1db63083b97b30024d7b1ecd)
set(_mason_skia_sha_macos_arm64   7d4b49b9bd7648f6c530396a53f9337c8c853806b9b27639edd0dcd435583f97)
set(_mason_skia_sha_macos_x64     aa98ffc1d29daa5c5309e523a1b7b8f493f880749001f8bb4ddb548f3705124f)
set(_mason_skia_sha_windows_x64   24a39e3aee4ac642b8abe516e66ceec4324aa17e9c38e3405fe08d31412e7603)
set(_mason_skia_sha_windows_arm64 754035eef8b7bf2354834d42e9fc68bdbd8bbac40ddef861e2e07bb54b69a945)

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
        # SkiaBuild m143-...-6 (text no longer depends on the machine's FreeType). GL and EGL are system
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
