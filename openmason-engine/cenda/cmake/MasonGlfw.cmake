# GLFW, pinned: the platform layer (native/platform) has it built in, and the editor's interface library draws with it.
include(FetchContent)
FetchContent_Declare(glfw
        URL https://github.com/glfw/glfw/archive/refs/tags/3.5.1.tar.gz
        URL_HASH SHA256=5234f4f29473e9a06bc7847d8371858dd135d38466eeeaa652fdc9f8f9ff0c20
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(GLFW_BUILD_DOCS OFF CACHE INTERNAL "")
set(GLFW_BUILD_TESTS OFF CACHE INTERNAL "")
set(GLFW_BUILD_EXAMPLES OFF CACHE INTERNAL "")
set(GLFW_INSTALL OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(glfw)
set_target_properties(glfw PROPERTIES POSITION_INDEPENDENT_CODE ON)
