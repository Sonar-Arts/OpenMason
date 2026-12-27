# The native UI runtime (OpenMason #5, docs/ui-program/ui-native.md): documents, cascade, layout, input, scripting.
# An object library that becomes part of libmason_paint; the tests link its objects directly.
file(GLOB MASON_UI_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
add_library(mason_ui OBJECT ${MASON_UI_SOURCES})
target_include_directories(mason_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/native/kernels/include)
target_link_libraries(mason_ui PRIVATE cenda_warnings)
if(MSVC)
    # libmason_paint must use the static C runtime (/MT) like the prebuilt Skia archives, and MSVC refuses to link
    # objects of both kinds. The kernels library keeps the DLL runtime, so the UI gets its own copy of Yoga.
    get_target_property(_yoga_sources yogacore SOURCES)
    get_target_property(_yoga_dir yogacore SOURCE_DIR)
    list(TRANSFORM _yoga_sources PREPEND "${_yoga_dir}/" REGEX "^[^:]*$")
    add_library(mason_yoga STATIC ${_yoga_sources})
    target_include_directories(mason_yoga SYSTEM PUBLIC $<TARGET_PROPERTY:yogacore,INTERFACE_INCLUDE_DIRECTORIES>)
    target_compile_features(mason_yoga PUBLIC cxx_std_20)
    set_target_properties(mason_ui mason_yoga PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)
    target_link_libraries(mason_ui PUBLIC mason_yoga)
else()
    target_link_libraries(mason_ui PUBLIC yogacore)
endif()
set_target_properties(mason_ui PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden)
target_compile_definitions(mason_ui PRIVATE MASON_PAINT_BUILD)
# Layout and animation must round exactly like the Java runtime they are compared with.
if(MSVC)
    target_compile_options(mason_ui PRIVATE /fp:precise)
else()
    target_compile_options(mason_ui PRIVATE -ffp-contract=off)
endif()
