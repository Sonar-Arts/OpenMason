# MasonPaint: Open Mason's native painting library (Skia behind the mp_* C ABI, OpenMason #4).
#
# A SEPARATE shared library, libmason_paint, on purpose: Skia is 25 MB and needs the system font stack on
# Linux, and only hosts that paint (the UI runtime, the editor) should carry that. The engine's core
# library stays loadable on a server. The Skia it links is the one Skija links (cmake/MasonSkia.cmake).

# The sources are an object library so that a test can reach what lies behind the C ABI. ui_*.cpp is the painting half
# of the UI runtime (native/ui): it draws with Skia directly.
add_library(mason_paint_objects OBJECT src/paint.cpp src/objects.cpp src/draw.cpp src/paragraph.cpp src/text_breaks.cpp src/fallback_fonts.cpp
        src/ui_looks.cpp src/ui_sprite.cpp src/ui_text_layout.cpp src/ui_paint.cpp src/gl_state.cpp src/gl_frame.cpp src/looks_abi.cpp)
target_include_directories(mason_paint_objects PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(mason_paint_objects PRIVATE MASON_PAINT_BUILD "MASON_SKIA_RELEASE=\"${MASON_SKIA_RELEASE}\"")
target_link_libraries(mason_paint_objects PUBLIC mason::skia mason_ui)
# Only mp_*, mui_* and mua_* leave the library: Skia's own symbols stay private, so this copy of Skia can never be bound to
# (or bind to) the one inside Skija's library in the same process.
set_target_properties(mason_paint_objects PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        POSITION_INDEPENDENT_CODE ON)

# mason/ui.h and mason/ui_data.h: the runtime with its painter and what surrounds a document (native/ui_host).
file(GLOB MASON_UI_ABI_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/ui_abi.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/ui_data_abi.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/omt_abi.cpp)
add_library(mason_ui_abi OBJECT ${MASON_UI_ABI_SOURCES})
target_link_libraries(mason_ui_abi PUBLIC mason_paint_objects mason_ui_host)
target_compile_definitions(mason_ui_abi PRIVATE MASON_PAINT_BUILD)
set_target_properties(mason_ui_abi PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON POSITION_INDEPENDENT_CODE ON)

add_library(mason_paint SHARED $<TARGET_OBJECTS:mason_paint_objects> $<TARGET_OBJECTS:mason_ui_abi> $<TARGET_OBJECTS:mason_ui_host>)
target_include_directories(mason_paint PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
# The UI runtime is part of this library: it needs Skia, and nothing else in the engine needs it.
target_link_libraries(mason_paint PRIVATE mason::skia mason_ui mason_ui_author mason_ui_author_miniz mason_ui_omformat)

# Skia is built without RTTI; a TU that subclasses its types must match. Geometry must round exactly like the Java
# painter it is compared with.
if(MSVC)
    # Without cenda_warnings: Skia's templates instantiate in our translation unit and trip /W4 there, which /external
    # does not silence. The prebuilt Skia archives use the static runtime (/MT).
    set_property(TARGET mason_paint mason_paint_objects mason_ui_abi PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
    target_compile_options(mason_paint_objects PRIVATE /GR- /fp:precise)
    target_compile_options(mason_ui_abi PRIVATE /GR- /fp:precise)
else()
    foreach(_library mason_paint_objects mason_ui_abi)
        target_compile_options(${_library} PRIVATE -fno-rtti -ffp-contract=off)
        target_link_libraries(${_library} PRIVATE cenda_warnings)
    endforeach()
endif()
if(APPLE)
    target_link_options(mason_paint PRIVATE -Wl,-dead_strip)
elseif(NOT MSVC)
    target_link_options(mason_paint PRIVATE
            -Wl,--exclude-libs,ALL -Wl,-Bsymbolic -Wl,--gc-sections -Wl,--as-needed -Wl,--no-undefined)
endif()
