# The Open Mason editor in C++ (OpenMason #7): apps/editor/README.md.
#
# mason_editor_core  everything without a window: projects, settings, themes, plugins, models. Always built, so that every
#                    platform's CI compiles and tests it.
# openmason          the editor (GLFW, Dear ImGui). Only with MASON_BUILD_EDITOR: GLFW needs the X11 and Wayland development
#                    files on Linux, and nothing that only wants the engine's libraries should need those.
option(MASON_BUILD_EDITOR "Build the C++ editor (needs GLFW's platform headers)" OFF)

# --- Files compiled in: name|path ---
set(_engine ${CMAKE_SOURCE_DIR}/../engine-core/src/main/resources)
set(_embedded "")
foreach(_shader
        model/lit.vert model/lit.frag model/flat.vert model/flat.frag model/skin.glsl model/normal.glsl model/morph.glsl
        model/shading_normal.glsl shadow/csm_uniforms.glsl shadow/csm_functions.glsl shadow/point_shadow.glsl
        shadow/indirect_light.glsl lighting/point_lights.glsl lighting/light_block.glsl lighting/far_lights.glsl
        atmosphere/fog.glsl postfx/tone_curve.glsl sky/painted_horizon.glsl debug/lines.vert debug/lines.frag viewer/grid.vert viewer/grid.frag
        particles/particle.vert particles/particle.frag)
    list(APPEND _embedded "/shaders/${_shader}|${_engine}/shaders/${_shader}")
endforeach()
foreach(_font JetBrainsMono-Regular.ttf JetBrainsMono-Medium.ttf JetBrainsMono-Bold.ttf)
    list(APPEND _embedded "/fonts/${_font}|${CMAKE_CURRENT_SOURCE_DIR}/fonts/${_font}")
endforeach()
foreach(_shader pick.vert pick_face.frag pick_edge.geom pick_edge.frag pick_vertex.frag mesh_line.vert mesh_point.vert mesh_face.vert mesh_mark.frag floor.vert floor.frag rig_mark.vert rig_mark.frag weight_heat.vert weight_heat.frag)
    list(APPEND _embedded "/shaders/editor/${_shader}|${CMAKE_CURRENT_SOURCE_DIR}/shaders/${_shader}")
endforeach()
foreach(_theme mason-spectrum-dark mason-spectrum-light)
    list(APPEND _embedded "/themes/${_theme}.json|${CMAKE_CURRENT_SOURCE_DIR}/themes/${_theme}.json")
endforeach()
# home-screen.png: the Java editor's icons/navigation/home-screen.svg, drawn by its own rasterizer (Batik) at 32 x 32.
# From its icons/textureEditor/svg: tools-24.png and tools-96.png, drawn by Skia as its strip of tools does, in the order of paint::ToolId and then
# the ellipse and the triangle; shape-*.png, at half their size, as its menu of shapes shows them.
# ruler-digits.png: 0 to 9 in Noto Sans Bold, 10 to 18 pixels high (a row each), as Java draws them on the rulers of canvas_capture.
foreach(_icon logo home-screen tools-24 tools-96 shape-rectangle shape-ellipse shape-triangle ruler-digits)
    list(APPEND _embedded "/icons/${_icon}.png|${CMAKE_CURRENT_SOURCE_DIR}/icons/${_icon}.png")
endforeach()
# What agents are told (src/agent): the contract of the tools, the guides and the knowledge.
file(GLOB _agent_files RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS agent/tools/*.json agent/guide/*.md agent/knowledge/*.md agent/scripts/* agent/assistant/*.md)
foreach(_file IN LISTS _agent_files)
    list(APPEND _embedded "/${_file}|${CMAKE_CURRENT_SOURCE_DIR}/${_file}")
endforeach()
list(APPEND _embedded "/script/om.lua|${CMAKE_CURRENT_SOURCE_DIR}/src/script/om.lua")  # what scripts call
string(REPLACE ";" "\n" _lines "${_embedded}")
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/embedded.txt CONTENT "${_lines}\n" @ONLY)
list(TRANSFORM _embedded REPLACE "^.*\\|" "" OUTPUT_VARIABLE _embedded_paths)
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/embedded_files.cpp
        COMMAND ${CMAKE_COMMAND} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/embedded_files.cpp
                -DLIST=${CMAKE_CURRENT_BINARY_DIR}/embedded.txt -P ${CMAKE_CURRENT_SOURCE_DIR}/embed.cmake
        DEPENDS embed.cmake ${CMAKE_CURRENT_BINARY_DIR}/embedded.txt ${_embedded_paths}
        VERBATIM)

# --- Lua for plugins: the UI runtime's host (native/ui), compiled again because libmason_paint does not export it, and on
# Windows is built for another C runtime ---
get_target_property(_lua_sources cenda_lua SOURCES)
get_target_property(_lua_includes cenda_lua INTERFACE_INCLUDE_DIRECTORIES)
get_target_property(_yoga_includes yogacore INTERFACE_INCLUDE_DIRECTORIES)
add_library(mason_editor_lua STATIC ${_lua_sources} ${CMAKE_SOURCE_DIR}/native/ui/src/lua_host.cpp)
target_include_directories(mason_editor_lua SYSTEM PRIVATE ${_lua_includes})
target_include_directories(mason_editor_lua PUBLIC ${CMAKE_SOURCE_DIR}/native/ui/include)
set_target_properties(mason_editor_lua PROPERTIES C_STANDARD 99)

# --- UI documents as files (native/ui_author) and what of the runtime they need: compiled again for the same reason. A document that runs,
# runs in libmason_paint (mason/ui.h) ---
file(GLOB _ui_author CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/native/ui_author/src/*.cpp)
list(FILTER _ui_author EXCLUDE REGEX "/(abi|[a-z_]*_ops)\\.cpp$")
file(GLOB _ui_runtime CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/native/ui/src/*.cpp)
list(FILTER _ui_runtime EXCLUDE REGEX "/lua_host\\.cpp$")  # in mason_editor_lua
add_library(mason_editor_ui STATIC ${_ui_author} ${_ui_runtime} ${CMAKE_BINARY_DIR}/native/ui/prelude.cpp)
# Nothing here lays out, but compiling a graph and checking a script need the runtime, and that is one with its layout: Yoga, too.
get_target_property(_yoga_sources yogacore SOURCES)
add_library(mason_editor_yoga STATIC ${_yoga_sources})
target_include_directories(mason_editor_yoga SYSTEM PUBLIC ${_yoga_includes})
target_link_libraries(mason_editor_ui PRIVATE mason_editor_yoga)
target_include_directories(mason_editor_ui PUBLIC ${CMAKE_SOURCE_DIR}/native/ui_author/src ${CMAKE_SOURCE_DIR}/native/ui/src
        PRIVATE ${CMAKE_SOURCE_DIR}/native/common ${CMAKE_SOURCE_DIR}/native/kernels/include)
target_include_directories(mason_editor_ui SYSTEM PRIVATE ${_lua_includes})
target_link_libraries(mason_editor_ui PUBLIC mason_editor_lua PRIVATE cenda_miniz cenda_warnings)

# What surrounds a document that runs (native/ui_host): the same sources as in libmason_paint, over its mp_* functions.
file(GLOB _ui_host CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/native/ui_host/*.cpp)
file(GLOB _uidoc CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/uidoc/*.cpp)
file(GLOB _asset CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/asset/*.cpp)

file(GLOB _agent CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/agent/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/script/*.cpp)
file(GLOB _assistant CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/assistant/*.cpp)
include(MasonHttp)

add_library(mason_editor_core STATIC ${_ui_host} ${_uidoc} ${_asset} ${_agent} ${_assistant}
        src/core/value.cpp src/core/files.cpp src/core/log.cpp src/core/preferences.cpp src/core/keybinds.cpp
        src/core/theme.cpp src/core/disk_file.cpp src/core/history.cpp src/core/document.cpp src/core/project.cpp src/core/desktop.cpp src/core/embedded.cpp src/core/instant.cpp ${CMAKE_CURRENT_BINARY_DIR}/embedded_files.cpp
        src/plugin/source.cpp src/plugin/schema.cpp src/plugin/target.cpp src/plugin/manifest.cpp src/plugin/lua_logic.cpp
        src/plugin/host.cpp src/plugin/assets.cpp src/model/asset_picture.cpp
        src/model/model_asset.cpp src/model/model_file.cpp src/model/scaffold.cpp src/model/pick_table.cpp
        src/model/character_document.cpp src/model/graph_document.cpp src/model/graph_preview.cpp
        src/model/animation_document.cpp src/model/animation_player.cpp src/model/animation_keys.cpp src/model/held_items.cpp
        src/model/mesh_file.cpp src/model/mesh_document.cpp src/model/mesh_rig.cpp src/model/mesh_selection.cpp src/model/mesh_tools.cpp src/model/face_texture.cpp src/model/model_import.cpp
        src/model/scene_document.cpp
        src/paint/pixels.cpp src/paint/layers.cpp src/paint/symmetry.cpp src/paint/transform.cpp src/paint/tools.cpp src/paint/noise.cpp
        src/paint/palette.cpp src/paint/texture_document.cpp src/paint/painter.cpp
        src/fx/names.cpp src/fx/presets.cpp src/fx/graph_draft.cpp src/fx/timeline.cpp src/fx/sprite_files.cpp src/fx/fx_document.cpp src/fx/fresh_entries.cpp src/fx/player.cpp
        src/fx/fx_container.cpp src/fx/fx_export.cpp src/fx/fx_catalog.cpp
        src/view/camera.cpp src/view/gizmo.cpp src/view/point_drag.cpp src/view/character_shapes.cpp src/view/animation_shapes.cpp
        src/view/canvas_view.cpp src/view/eyes.cpp src/view/rig_shapes.cpp src/view/scene_space.cpp)
target_include_directories(mason_editor_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/native)
target_include_directories(mason_editor_core PRIVATE ${CMAKE_SOURCE_DIR}/libomformat/src)  # its JSON layout
find_package(Threads REQUIRED)
target_link_libraries(mason_editor_core
        PUBLIC cenda_kernels cenda::omformat mason_editor_ui mason_editor_lua Threads::Threads
        PRIVATE cenda_yyjson cenda_miniz mason_http cenda_warnings)
if(TARGET mason_paint)  # runs and paints UI documents
    target_link_libraries(mason_editor_core PUBLIC mason_paint)
    target_compile_definitions(mason_editor_core PUBLIC MASON_EDITOR_PAINT=1 MASON_HAS_PAINT=1)
endif()

# Positions, normals and the camera round as in the Java viewer.
foreach(_library mason_editor_core mason_editor_ui)
    if(MSVC)
        target_compile_options(${_library} PRIVATE /fp:precise)
    else()
        target_compile_options(${_library} PRIVATE -ffp-contract=off)
    endif()
endforeach()

if(MASON_BUILD_EDITOR)
    include(app.cmake)
endif()
