# What the C++ editor (apps/editor) is built on, pinned: GLFW and Dear ImGui (docking branch, the series the Java tool
# uses). In this folder because CI keys its download cache on it.
include(FetchContent)
FetchContent_Declare(glfw
        URL https://github.com/glfw/glfw/archive/refs/tags/3.5.1.tar.gz
        URL_HASH SHA256=5234f4f29473e9a06bc7847d8371858dd135d38466eeeaa652fdc9f8f9ff0c20
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(imgui
        URL https://github.com/ocornut/imgui/archive/refs/tags/v1.92.9b-docking.tar.gz
        URL_HASH SHA256=90ded916bd57db2e0e171b6b098940a47c6f5042725dcdc67fb19940ca8bfdcc
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SOURCE_SUBDIR mason-no-cmake)
set(GLFW_BUILD_DOCS OFF CACHE INTERNAL "")
set(GLFW_BUILD_TESTS OFF CACHE INTERNAL "")
set(GLFW_BUILD_EXAMPLES OFF CACHE INTERNAL "")
set(GLFW_INSTALL OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(glfw imgui)
