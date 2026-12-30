# HTTP for the editor (its MCP server, and the assistant's client): cpp-httplib, one header, pinned. In this folder because CI keys its
# download cache on it.
include(FetchContent)
FetchContent_Declare(httplib
        URL https://github.com/yhirose/cpp-httplib/archive/refs/tags/v0.73.0.tar.gz
        URL_HASH SHA256=edb729bc92a6df6ccc803fca25177a051cc3263397a8e234d12ca1520651da69
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SOURCE_SUBDIR mason-no-cmake)
FetchContent_MakeAvailable(httplib)
add_library(mason_http INTERFACE)
target_include_directories(mason_http SYSTEM INTERFACE ${httplib_SOURCE_DIR})
if(WIN32)
    target_link_libraries(mason_http INTERFACE ws2_32)
endif()
# https for the assistant's client, where OpenSSL is found; without it such an endpoint is refused in words. Everybody who includes httplib.h
# has to see the same switch, so it is this target's.
option(MASON_HTTPS "https for the C++ editor's assistant, when OpenSSL is found" ON)
if(MASON_HTTPS)
    find_package(OpenSSL 3.0 QUIET)
    if(OpenSSL_FOUND)
        target_compile_definitions(mason_http INTERFACE CPPHTTPLIB_OPENSSL_SUPPORT)
        target_link_libraries(mason_http INTERFACE OpenSSL::SSL OpenSSL::Crypto)
        if(APPLE)
            target_link_libraries(mason_http INTERFACE "-framework CoreFoundation" "-framework Security")
        elseif(WIN32)
            target_link_libraries(mason_http INTERFACE crypt32)
        endif()
    endif()
endif()
