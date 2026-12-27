# MasonPaint: Open Mason's native painting library (Skia behind the mp_* C ABI, OpenMason #4).
#
# A SEPARATE shared library, libmason_paint, on purpose: Skia is 25 MB and needs the system font stack on
# Linux, and only hosts that paint (the UI runtime, the editor) should carry that. The engine's core
# library stays loadable on a server. The Skia it links is the one Skija links (cmake/MasonSkia.cmake).

add_library(mason_paint SHARED src/paint.cpp src/objects.cpp src/draw.cpp)
target_include_directories(mason_paint PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_definitions(mason_paint PRIVATE MASON_PAINT_BUILD "MASON_SKIA_RELEASE=\"${MASON_SKIA_RELEASE}\"")
# The UI runtime is part of this library: it needs Skia, and nothing else in the engine needs it.
target_link_libraries(mason_paint PRIVATE mason::skia mason_ui)
if(NOT MSVC)
    # MSVC is left out: Skia's templates instantiate in our translation unit and trip /W4 there, which
    # /external does not silence.
    target_link_libraries(mason_paint PRIVATE cenda_warnings)
endif()

# Only mp_* and mui_* leave the library: Skia's own symbols stay private, so this copy of Skia can never be bound to
# (or bind to) the one inside Skija's library in the same process.
set_target_properties(mason_paint PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    # The prebuilt Skia archives use the static runtime (/MT), and RTTI off like Skia itself.
    set_property(TARGET mason_paint PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
    target_compile_options(mason_paint PRIVATE /GR-)
elseif(APPLE)
    target_compile_options(mason_paint PRIVATE -fno-rtti)
    target_link_options(mason_paint PRIVATE -Wl,-dead_strip)
else()
    # Skia is built without RTTI; a TU that subclasses its types must match.
    target_compile_options(mason_paint PRIVATE -fno-rtti)
    target_link_options(mason_paint PRIVATE
            -Wl,--exclude-libs,ALL -Wl,-Bsymbolic -Wl,--gc-sections -Wl,--as-needed -Wl,--no-undefined)
endif()
