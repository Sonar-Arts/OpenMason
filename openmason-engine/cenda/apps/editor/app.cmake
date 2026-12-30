# The editor program.
include(MasonEditorDeps)
if(NOT TARGET mason_platform_static)
    message(FATAL_ERROR "The editor's windows are the platform layer's: MASON_BUILD_EDITOR needs MASON_BUILD_PLATFORM")
endif()

add_library(mason_imgui STATIC
        ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp)
target_include_directories(mason_imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends ${imgui_SOURCE_DIR}/misc/cpp)
target_link_libraries(mason_imgui PUBLIC glfw ${CMAKE_DL_LIBS})

file(GLOB _uidoc_app CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/app/uidoc/*.cpp)
file(GLOB _agent_app CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/app/agent/*.cpp)
file(GLOB _assistant_app CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/app/assistant/*.cpp)
file(GLOB _asset_app CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/app/asset/*.cpp)

# Everything but main, so that the layout test can drive it.
add_library(mason_editor_app STATIC ${_uidoc_app} ${_asset_app} ${_agent_app} ${_assistant_app}
        src/view/gl.cpp src/view/program.cpp src/view/pick.cpp src/view/viewport.cpp src/view/edit_model.cpp src/view/mesh_overlay.cpp src/view/rig_marks.cpp src/view/weight_heat.cpp src/view/fx_view.cpp src/view/gl_state.cpp src/view/ui_surface.cpp
        src/app/window.cpp src/app/key_tap.cpp src/app/ui.cpp src/app/preference_rows.cpp src/app/schema_editor.cpp src/app/file_dialog.cpp src/app/workspaces.cpp src/app/java_layout.cpp
        src/app/save_flow.cpp src/app/document_tabs.cpp src/app/document_header.cpp src/app/viewport_panel.cpp src/app/held_view.cpp src/app/thumbnails.cpp
        src/app/project_browser.cpp src/app/viewer.cpp src/app/import_dialog.cpp src/app/mesh_workspace.cpp src/app/scene_viewer.cpp src/app/panel_rows.cpp src/app/rigging_panel.cpp src/app/rigging_skin.cpp src/app/rigging_shapes.cpp src/app/mesh_shapes.cpp src/app/mesh_properties.cpp src/app/character_workspace.cpp
        src/app/node_canvas.cpp src/app/graph_workspace.cpp src/app/graph_panels.cpp
        src/app/animation_workspace.cpp src/app/animation_timeline.cpp src/app/animation_panels.cpp src/app/animation_clip_panels.cpp
        src/app/texture_workspace.cpp src/app/face_editing.cpp src/app/texture_canvas.cpp src/app/texture_color.cpp src/app/texture_tools.cpp src/app/texture_panels.cpp src/app/texture_dialogs.cpp
        src/app/fx_export_window.cpp
        src/app/fx_workspace.cpp src/app/fx_panels.cpp src/app/fx_stack.cpp src/app/fx_graph.cpp
        src/app/cards.cpp src/app/toolbar.cpp src/app/hub.cpp src/app/preferences_window.cpp src/app/editor.cpp)
target_include_directories(mason_editor_app SYSTEM PUBLIC ${glfw_SOURCE_DIR}/deps)  # glad
target_link_libraries(mason_editor_app PUBLIC mason_editor_core mason_imgui mason_platform_static PRIVATE cenda_miniz cenda_warnings)
if(MSVC)
    target_compile_options(mason_editor_app PRIVATE /fp:precise)
else()
    target_compile_options(mason_editor_app PRIVATE -ffp-contract=off)
endif()

add_executable(openmason src/main.cpp)
target_link_libraries(openmason PRIVATE mason_editor_app cenda_warnings)
if(APPLE)
    set_target_properties(openmason PROPERTIES MACOSX_BUNDLE ON OUTPUT_NAME "Open Mason"
            MACOSX_BUNDLE_BUNDLE_NAME "Open Mason" MACOSX_BUNDLE_GUI_IDENTIFIER com.openmason.editor)
endif()
if(WIN32)
    enable_language(RC)
    target_sources(openmason PRIVATE package/openmason.rc)
    # No rpath there: the engine's libraries lie beside the program.
    add_custom_command(TARGET openmason POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:cenda_kernels> $<TARGET_FILE_DIR:openmason>)
    if(TARGET mason_paint)
        add_custom_command(TARGET openmason POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:mason_paint> $<TARGET_FILE_DIR:openmason>)
    endif()
endif()

include(package.cmake)
