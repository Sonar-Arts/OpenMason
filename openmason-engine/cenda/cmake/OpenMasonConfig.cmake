# find_package(OpenMason CONFIG REQUIRED): the engine for a program of its own, without Java (OpenMason #224).
#
#   list(APPEND CMAKE_PREFIX_PATH <the unpacked SDK, or openmason-engine/cenda of a checkout>)
#   find_package(OpenMason CONFIG REQUIRED)
#   target_link_libraries(game PRIVATE OpenMason::engine OpenMason::platform)
#   openmason_copy_libraries(game)
#
# A checkout is as good as the SDK: it uses what the release preset built, so an engine change is there after its build.
# OpenMason_BUILD names another build folder.
#
#   OpenMason::headers    the C headers (mason/, cenda/) and the C++ ones over them (mason/host/)
#   OpenMason::engine     libcenda_kernels
#   OpenMason::paint      libmason_paint: painting and the UI runtime
#   OpenMason::platform   libmason_platform: windows and input
#   OpenMason_RESOURCES   folders with the engine's shaders and textures: "/shaders/sky/sky.vert" is a file in one of them
#   OpenMason_VERSION     "checkout" for one
#
# find_package(... COMPONENTS engine) asks only for what a program needs: a server has no use for paint and platform.

get_filename_component(OpenMason_DIR_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(_om_known engine paint platform)
set(_om_wanted ${OpenMason_FIND_COMPONENTS})
if(NOT _om_wanted)
    set(_om_wanted ${_om_known})
endif()

# ---- What is where: in the SDK, or in a checkout ------------------------------------------------------------------------------

if(EXISTS "${OpenMason_DIR_ROOT}/cenda-sdk.properties")
    file(STRINGS "${OpenMason_DIR_ROOT}/cenda-sdk.properties" OpenMason_VERSION REGEX "^version=")
    string(REPLACE "version=" "" OpenMason_VERSION "${OpenMason_VERSION}")
    set(OpenMason_RESOURCES "${OpenMason_DIR_ROOT}/resources")

    if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
        set(_om_platform windows)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        set(_om_platform macos)
    else()
        set(_om_platform linux)
    endif()
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _om_processor)
    if(_om_processor MATCHES "^(aarch64|arm64)$")
        string(APPEND _om_platform "-aarch64")
    else()
        string(APPEND _om_platform "-x86_64")
    endif()
    foreach(_om_part IN LISTS _om_known)
        set(_om_folder_${_om_part} "${OpenMason_DIR_ROOT}/lib/${_om_platform}")
        set(_om_import_${_om_part} "${_om_folder_${_om_part}}")
    endforeach()
    set(_om_missing "the SDK ${OpenMason_VERSION} has none for ${_om_platform}")
else()
    set(OpenMason_VERSION checkout)
    set(OpenMason_RESOURCES "")
    foreach(_om_module engine-core engine-voxel)
        get_filename_component(_om_resources "${OpenMason_DIR_ROOT}/../${_om_module}/src/main/resources" ABSOLUTE)
        list(APPEND OpenMason_RESOURCES "${_om_resources}")
    endforeach()

    set(OpenMason_BUILD "${OpenMason_DIR_ROOT}/build/release" CACHE PATH "Where the engine's checkout is built")
    foreach(_om_part IN LISTS _om_known)
        set(_om_module ${_om_part})
        if(_om_part STREQUAL "engine")
            set(_om_module kernels)
        endif()
        set(_om_import_${_om_part} "${OpenMason_BUILD}/native/${_om_module}/sdk")
        set(_om_folder_${_om_part} "${OpenMason_BUILD}/native/${_om_module}")
        if(NOT EXISTS "${_om_import_${_om_part}}")
            set(_om_import_${_om_part} "${_om_folder_${_om_part}}")
        endif()
    endforeach()
    set(_om_missing "build the engine: cmake --preset release && cmake --build --preset release --parallel 4, in ${OpenMason_DIR_ROOT}")
endif()

# ---- The targets -------------------------------------------------------------------------------------------------------------------

if(NOT TARGET OpenMason::headers)
    add_library(OpenMason::headers INTERFACE IMPORTED)
    foreach(_om_module kernels paint ui ui_author platform host)
        set_property(TARGET OpenMason::headers APPEND PROPERTY
                INTERFACE_INCLUDE_DIRECTORIES "${OpenMason_DIR_ROOT}/native/${_om_module}/include")
    endforeach()
endif()

set(OpenMason_FOUND TRUE)
foreach(_om_part IN LISTS _om_wanted)
    if(NOT _om_part IN_LIST _om_known)
        set(OpenMason_FOUND FALSE)
        set(OpenMason_NOT_FOUND_MESSAGE "Open Mason has no component ${_om_part}, only: ${_om_known}")
        break()
    endif()
    set(OpenMason_${_om_part}_FOUND TRUE)
    if(TARGET OpenMason::${_om_part})
        continue()
    endif()
    set(_om_name mason_${_om_part})
    if(_om_part STREQUAL "engine")
        set(_om_name cenda_kernels)
    endif()
    set(_om_file "${_om_folder_${_om_part}}/${CMAKE_SHARED_LIBRARY_PREFIX}${_om_name}${CMAKE_SHARED_LIBRARY_SUFFIX}")
    set(_om_lib "${_om_import_${_om_part}}/${_om_name}.lib")
    if(NOT EXISTS "${_om_file}" OR (WIN32 AND NOT EXISTS "${_om_lib}"))
        set(OpenMason_FOUND FALSE)
        set(OpenMason_${_om_part}_FOUND FALSE)
        set(OpenMason_NOT_FOUND_MESSAGE "No library ${_om_name}: ${_om_missing}")
        break()
    endif()
    add_library(OpenMason::${_om_part} SHARED IMPORTED)
    set_target_properties(OpenMason::${_om_part} PROPERTIES IMPORTED_LOCATION "${_om_file}"
            INTERFACE_LINK_LIBRARIES OpenMason::headers)
    if(WIN32)
        set_target_properties(OpenMason::${_om_part} PROPERTIES IMPORTED_IMPLIB "${_om_lib}")
    endif()
endforeach()

# Puts the engine's libraries that a program links beside it, where it looks for them: Windows knows no other way, and elsewhere
# it makes a folder that can be moved.
function(openmason_copy_libraries target)
    set(_copies "")
    foreach(_part engine paint platform)
        if(TARGET OpenMason::${_part})
            get_target_property(_linked ${target} LINK_LIBRARIES)
            if("OpenMason::${_part}" IN_LIST _linked)
                list(APPEND _copies $<TARGET_FILE:OpenMason::${_part}>)
            endif()
        endif()
    endforeach()
    if(_copies)
        add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_copies} $<TARGET_FILE_DIR:${target}> VERBATIM)
    endif()
    if(APPLE)
        set_property(TARGET ${target} APPEND PROPERTY BUILD_RPATH "@executable_path")
    elseif(NOT WIN32)
        set_property(TARGET ${target} APPEND PROPERTY BUILD_RPATH "$ORIGIN")
    endif()
endfunction()

unset(_om_known)
unset(_om_wanted)
unset(_om_missing)
