# UI documents as files (OpenMason #201, docs/ui-program/ui-author-native.md): codecs, validation, assets, export, graphs.
# An object library beside the runtime's (native/ui), without Skia; both become part of libmason_paint.
file(GLOB MASON_UI_AUTHOR_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)

# Deflate, compiled here: on Windows this library needs the static C runtime, libomformat's copy has the other one.
get_target_property(_miniz_source cenda_miniz SOURCES)
get_target_property(_miniz_include cenda_miniz INTERFACE_INCLUDE_DIRECTORIES)
get_target_property(_miniz_defines cenda_miniz INTERFACE_COMPILE_DEFINITIONS)
add_library(mason_ui_author_miniz OBJECT ${_miniz_source})
target_include_directories(mason_ui_author_miniz SYSTEM PUBLIC ${_miniz_include})
target_compile_definitions(mason_ui_author_miniz PUBLIC ${_miniz_defines})
if(NOT MSVC)
    target_compile_options(mason_ui_author_miniz PRIVATE -w)
endif()

add_library(mason_ui_author OBJECT ${MASON_UI_AUTHOR_SOURCES})
target_include_directories(mason_ui_author PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/src
        PRIVATE ${CMAKE_SOURCE_DIR}/native/common)
target_link_libraries(mason_ui_author PRIVATE cenda_warnings)
target_link_libraries(mason_ui_author PUBLIC mason_ui mason_ui_author_miniz)
target_compile_definitions(mason_ui_author PRIVATE MASON_PAINT_BUILD)
set_target_properties(mason_ui_author mason_ui_author_miniz PROPERTIES POSITION_INDEPENDENT_CODE ON
        C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden)
if(MSVC)
    set_target_properties(mason_ui_author mason_ui_author_miniz PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)
    target_compile_options(mason_ui_author PRIVATE /fp:precise)
else()
    target_compile_options(mason_ui_author PRIVATE -ffp-contract=off)  # numbers as Java computes them
endif()
