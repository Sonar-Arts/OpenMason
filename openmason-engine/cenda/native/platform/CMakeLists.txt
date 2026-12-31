# The platform layer (mpl_*, mason/platform.h, OpenMason #221): windows, events, gamepads and frames over GLFW.
#
# libmason_platform for a host that loads it (the game's Java); mason_platform_static for a program that has it inside (the
# editor, whose interface library must share its GLFW). GLFW opens the libraries of the window system itself, so neither needs a display
# to load.
include(MasonGlfw)

set(_platform src/system.cpp src/window.cpp src/devices.cpp src/frame.cpp)
add_library(mason_platform SHARED ${_platform})
add_library(mason_platform_static STATIC ${_platform})
foreach(_library mason_platform mason_platform_static)
    target_include_directories(${_library} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(${_library} PRIVATE cenda_warnings)
endforeach()
target_include_directories(mason_platform_static PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(mason_platform PRIVATE glfw)
target_link_libraries(mason_platform_static PUBLIC glfw)
if(MSVC)
    set_target_properties(mason_platform PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
    include(MasonImportLibrary)
    mason_import_library(mason_platform ${CMAKE_CURRENT_SOURCE_DIR}/include)
elseif(NOT APPLE)
    target_link_options(mason_platform PRIVATE -Wl,--exclude-libs,ALL -Wl,-Bsymbolic -Wl,--as-needed -Wl,--no-undefined)
endif()
