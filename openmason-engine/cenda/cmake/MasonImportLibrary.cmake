# The import library the SDK ships for a DLL that exports everything it has (WINDOWS_EXPORT_ALL_SYMBOLS): only what its public
# headers declare. The one the linker writes has every C++ function too, 55 MB for cenda_kernels, and the insides of zstd.
#
#   mason_import_library(<target> <include folder>...)   writes <target's folder>/sdk/<target>.lib after each link
#
# Run as a script (cmake -P) it does the writing.
if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    set(_declared "")
    foreach(_folder IN LISTS INCLUDES)
        file(GLOB_RECURSE _headers "${_folder}/*.h")
        foreach(_header IN LISTS _headers)
            file(READ "${_header}" _text)
            string(REGEX REPLACE "/\\*([^*]|\\*+[^*/])*\\*+/" " " _text "${_text}")
            string(REGEX MATCHALL "[a-z][a-z0-9]*_[a-z0-9_]+[ \n]*\\(" _names "${_text}")
            list(APPEND _declared ${_names})
        endforeach()
    endforeach()
    list(TRANSFORM _declared REPLACE "[ \n]*\\($" "")
    list(REMOVE_DUPLICATES _declared)

    # As CMake wrote it for the DLL: "\tname" for a function, "\tname \t DATA" for a variable.
    file(STRINGS "${EXPORTS}" _exports REGEX "^\t[a-z][a-z0-9_]*$")
    list(TRANSFORM _exports STRIP)
    set(_kept "")
    foreach(_name IN LISTS _declared)
        if(_name IN_LIST _exports)
            list(APPEND _kept ${_name})
        endif()
    endforeach()
    list(LENGTH _kept _count)
    if(_count LESS 20)
        message(FATAL_ERROR "${EXPORTS} has only ${_count} of the functions declared in ${INCLUDES}")
    endif()
    list(JOIN _kept "\n    " _lines)
    get_filename_component(_folder "${OUT}" DIRECTORY)
    file(MAKE_DIRECTORY "${_folder}")
    file(WRITE "${OUT}.def" "LIBRARY ${DLL}\nEXPORTS\n    ${_lines}\n")
    execute_process(COMMAND "${LIB}" /nologo "/def:${OUT}.def" "/out:${OUT}" "/machine:${MACHINE}" COMMAND_ERROR_IS_FATAL ANY OUTPUT_QUIET)
    return()
endif()

include_guard(GLOBAL)
set(_mason_import_library_script "${CMAKE_CURRENT_LIST_FILE}" CACHE INTERNAL "")

function(mason_import_library target)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
        set(_machine arm64)
    else()
        set(_machine x64)
    endif()
    # With a config folder in between for generators with several configs.
    get_property(_multi GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    set(_exports "${CMAKE_CURRENT_BINARY_DIR}/${target}.dir/$<CONFIG>/exports.def")
    if(NOT _multi)
        set(_exports "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/${target}.dir/exports.def")
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} "-DINCLUDES=${ARGN}" "-DEXPORTS=${_exports}" -DDLL=$<TARGET_FILE_NAME:${target}>
                    "-DLIB=${CMAKE_AR}" -DMACHINE=${_machine} "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/sdk/${target}.lib"
                    -P "${_mason_import_library_script}"
            VERBATIM)
endfunction()
