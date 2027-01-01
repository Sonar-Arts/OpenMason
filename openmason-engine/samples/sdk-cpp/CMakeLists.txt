# A C++ program on Open Mason's SDK (#224), built on its own as a game is:
#   cmake -S . -B build -DCMAKE_PREFIX_PATH=<the unpacked SDK, or openmason-engine/cenda>
cmake_minimum_required(VERSION 3.25)
project(sdk_consumer LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(OpenMason CONFIG REQUIRED)
message(STATUS "Open Mason ${OpenMason_VERSION}: ${OpenMason_RESOURCES}")

add_executable(sdk_consumer main.cpp)
target_link_libraries(sdk_consumer PRIVATE OpenMason::engine OpenMason::paint OpenMason::platform)
if(MSVC)
    target_compile_options(sdk_consumer PRIVATE /W4 /WX /permissive- /utf-8)
else()
    target_compile_options(sdk_consumer PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Werror)
endif()
openmason_copy_libraries(sdk_consumer)
