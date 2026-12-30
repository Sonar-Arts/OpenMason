# What the C++ editor (apps/editor) is built on, pinned: GLFW and Dear ImGui (docking branch, the series the Java tool
# uses). In this folder because CI keys its download cache on it.
include(MasonGlfw)
FetchContent_Declare(imgui
        URL https://github.com/ocornut/imgui/archive/refs/tags/v1.92.9b-docking.tar.gz
        URL_HASH SHA256=90ded916bd57db2e0e171b6b098940a47c6f5042725dcdc67fb19940ca8bfdcc
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SOURCE_SUBDIR mason-no-cmake)
FetchContent_MakeAvailable(imgui)
