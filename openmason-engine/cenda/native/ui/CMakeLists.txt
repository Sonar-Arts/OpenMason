# The native UI runtime (OpenMason #5, docs/ui-program/ui-native.md): documents, cascade, layout, input, scripting.
# An object library that becomes part of libmason_paint; the tests link its objects directly.
file(GLOB MASON_UI_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
add_library(mason_ui OBJECT ${MASON_UI_SOURCES})
target_include_directories(mason_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/native/kernels/include)
target_link_libraries(mason_ui PUBLIC yogacore PRIVATE cenda_warnings)
set_target_properties(mason_ui PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden)
target_compile_definitions(mason_ui PRIVATE MASON_PAINT_BUILD)
# Layout and animation must round exactly like the Java runtime they are compared with.
if(MSVC)
    target_compile_options(mason_ui PRIVATE /fp:precise)
else()
    target_compile_options(mason_ui PRIVATE -ffp-contract=off)
endif()
