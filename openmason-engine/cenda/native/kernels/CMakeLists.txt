include(FetchContent)

# FastNoise2 + zstd are compiled statically into our shared lib: PIC required.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# The shared FastNoise2 pin (game-owned native libraries include the same file — #386).
include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/CendaFastNoise2.cmake)

set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(ZSTD_BUILD_TESTS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(zstd
        GIT_REPOSITORY https://github.com/facebook/zstd.git
        GIT_TAG v1.5.7
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR build/cmake)
FetchContent_MakeAvailable(zstd)

# Lua 5.5 for UI scripting (#283/#292). The tarball has no CMake build, so we
# compile the core + the curated libraries ourselves. io/os/debug/package and
# linit are deliberately NOT compiled: the sandbox cannot reach what is not in
# the binary. Pinned by SHA-256 (verified against lua.org 2026-10-03).
FetchContent_Declare(lua
        URL https://www.lua.org/ftp/lua-5.5.1.tar.gz
        URL_HASH SHA256=1c4b4068d67061f2a2231ad2b5422e77acea1487ea9890f6320af614f4373dce
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        # Deadline poll at loop back-jumps/calls — see lua/cenda_lua_interrupt.h.
        PATCH_COMMAND ${CMAKE_COMMAND} -DLUA_SRC_DIR=<SOURCE_DIR>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/lua/patch_lvm.cmake)
FetchContent_MakeAvailable(lua)
# PATCH_COMMAND only runs on a fresh download; the deps cache is shared across builds, so re-run
# the (idempotent, per-file) patch at every configure to pick up patches added since.
execute_process(COMMAND ${CMAKE_COMMAND} -DLUA_SRC_DIR=${lua_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/lua/patch_lvm.cmake
        RESULT_VARIABLE _cenda_lua_patch)
if(NOT _cenda_lua_patch EQUAL 0)
    message(FATAL_ERROR "Lua interrupt patch failed (${_cenda_lua_patch})")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/lua/patch_lvm.cmake)

set(CENDA_LUA_SOURCES)
foreach(_src lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject
        lopcodes lparser lstate lstring ltable ltm lundump lvm lzio
        lauxlib lbaselib lcorolib lmathlib lstrlib ltablib lutf8lib)
    list(APPEND CENDA_LUA_SOURCES ${lua_SOURCE_DIR}/src/${_src}.c)
endforeach()
add_library(cenda_lua STATIC ${CENDA_LUA_SOURCES})
target_include_directories(cenda_lua SYSTEM PUBLIC ${lua_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/lua)
# Keep lua_* symbols out of the shared lib's export table; only cl_* is ABI.
set_target_properties(cenda_lua PROPERTIES C_VISIBILITY_PRESET hidden C_STANDARD 99)

# Yoga flexbox for the UI layout spike (#283 decides Yoga-in-Cenda vs Java for #287).
FetchContent_Declare(yoga
        GIT_REPOSITORY https://github.com/facebook/yoga.git
        GIT_TAG v3.2.1
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR yoga)
FetchContent_MakeAvailable(yoga)
get_target_property(_yoga_includes yogacore INTERFACE_INCLUDE_DIRECTORIES)
set_target_properties(yogacore PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_yoga_includes}")
# Yoga builds itself with RTTI off (-fno-rtti / /GR-). With RTTI off, its objects carry their OWN weak copies of
# `typeinfo for std::exception` / logic_error / bad_alloc, which end up inside libcenda_kernels. On macOS (Mach-O, libc++
# comparing type_info by address on arm64) every `catch (const std::exception&)` in the library then binds to that
# copy, while a thrown std::runtime_error subclass names the runtime's own - the handler never matches (macOS CI
# 2026-11-26: libomformat's format_error escaped cc_profile_read & co. and aborted 7 ctests; only exact
# `catch (format_error&)` still worked). Linux's libstdc++ compares type names, which hid it. RTTI back on (the last
# flag wins) = no private copies of the std exception typeinfos; check with
# `nm -C --defined-only libcenda_kernels.* | grep -E "typeinfo for std::(exception|logic_error|bad_alloc)"` (nothing).
if(MSVC)
    target_compile_options(yogacore PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/GR>)
else()
    target_compile_options(yogacore PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-frtti>)
endif()

# miniaudio (public domain / MIT-0) for the audio engine (ca_*): playback device + decoders only;
# the mixer is ours (src/audio). stb_vorbis ships in its extras/ and gives the decoder Ogg Vorbis.
# Pinned by SHA-256 (GitHub tag archive 0.11.26, verified 2026-11-10). No CMakeLists of theirs is
# used: one implementation TU, compiled without the strict warning set.
FetchContent_Declare(miniaudio
        URL https://github.com/mackron/miniaudio/archive/refs/tags/0.11.26.tar.gz
        URL_HASH SHA256=838ba55a21c9142adf7b76bdc4351e5cd8b7ae128f46b25ec25f94ae9969c600
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SOURCE_SUBDIR cenda-no-cmake)
FetchContent_MakeAvailable(miniaudio)
add_library(cenda_miniaudio STATIC src/audio/miniaudio_impl.c)
target_include_directories(cenda_miniaudio SYSTEM PUBLIC ${miniaudio_SOURCE_DIR})
# The engine writes its own mixer: leave out miniaudio's engine, node graph, resource manager,
# encoders and generators. PUBLIC so the header part we include agrees with the implementation.
target_compile_definitions(cenda_miniaudio PUBLIC
        MA_NO_ENGINE MA_NO_NODE_GRAPH MA_NO_RESOURCE_MANAGER MA_NO_ENCODING MA_NO_GENERATION)
# Keep ma_*/stb_vorbis_* out of the shared lib's export table; only ca_* is ABI.
set_target_properties(cenda_miniaudio PROPERTIES C_VISIBILITY_PRESET hidden C_STANDARD 99)
if(NOT MSVC)
    target_compile_options(cenda_miniaudio PRIVATE -w)
endif()
find_package(Threads REQUIRED)
target_link_libraries(cenda_miniaudio PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
if(UNIX AND NOT APPLE)
    target_link_libraries(cenda_miniaudio PUBLIC m)
endif()
if(APPLE)
    target_link_libraries(cenda_miniaudio PUBLIC
            "-framework CoreFoundation" "-framework CoreAudio" "-framework AudioToolbox")
endif()

# pl_mpeg (MIT, Dominic Szablewski) for the video decoder (cmv_*): MPEG-1 video + MPEG-PS demuxer in one
# header. One file at a pinned commit (phoboslab/pl_mpeg c871f2be022ece7ef4f64230b4fb8e1fb9eb6023,
# 2025-12-30 "Fix corrupt slice check"), pinned by SHA-256 (downloaded and hashed with sha256sum, verified
# 2026-11-29). One implementation TU (src/video/pl_mpeg_impl.c) in its own static lib, compiled without the
# strict warning set; its MP2 audio decoder is compiled but never enabled (video only).
FetchContent_Declare(pl_mpeg
        URL https://raw.githubusercontent.com/phoboslab/pl_mpeg/c871f2be022ece7ef4f64230b4fb8e1fb9eb6023/pl_mpeg.h
        URL_HASH SHA256=3a8cb30c83c2a1147719c30fe0c8b93da2987aa43140077c575b39aaa75fc2c9
        DOWNLOAD_NO_EXTRACT TRUE  # a single header: nothing to extract (so no DOWNLOAD_EXTRACT_TIMESTAMP)
        SOURCE_SUBDIR cenda-no-cmake)
FetchContent_MakeAvailable(pl_mpeg)
add_library(cenda_pl_mpeg STATIC src/video/pl_mpeg_impl.c)
target_include_directories(cenda_pl_mpeg SYSTEM PUBLIC ${pl_mpeg_SOURCE_DIR})
# Keep plm_* out of the shared lib's export table; only cmv_* is ABI.
set_target_properties(cenda_pl_mpeg PROPERTIES C_VISIBILITY_PRESET hidden C_STANDARD 99)
if(NOT MSVC)
    target_compile_options(cenda_pl_mpeg PRIVATE -w)
endif()
if(UNIX AND NOT APPLE)
    target_link_libraries(cenda_pl_mpeg PUBLIC m)
endif()

# SMAA's precomputed area and search textures (MIT, Jimenez et al. 2013) for the post stack's CX_AA_SMAA: the
# two C headers of iryoku/smaa at commit 71c806a838bdd7d517df19192a20f0c61b3ca29d, pinned by SHA-256
# (downloaded and hashed with sha256sum, verified 2026-12-18). Read by src/render/smaa_textures.cpp only; the
# shader itself ships with engine-core (shaders/postfx/smaa/, with its licence).
FetchContent_Declare(smaa_area
        URL https://raw.githubusercontent.com/iryoku/smaa/71c806a838bdd7d517df19192a20f0c61b3ca29d/Textures/AreaTex.h
        URL_HASH SHA256=1933bf43ce86ba71f7ed5f0fa94b148610c634dc3395b9bc67a817d51ee73af2
        DOWNLOAD_NO_EXTRACT TRUE
        SOURCE_SUBDIR cenda-no-cmake)
FetchContent_Declare(smaa_search
        URL https://raw.githubusercontent.com/iryoku/smaa/71c806a838bdd7d517df19192a20f0c61b3ca29d/Textures/SearchTex.h
        URL_HASH SHA256=1fac315ab5f87b60083c9b8387af17f056204d3d1bf21500f2acc5b3e8c1a37a
        DOWNLOAD_NO_EXTRACT TRUE
        SOURCE_SUBDIR cenda-no-cmake)
FetchContent_MakeAvailable(smaa_area smaa_search)

# Treat third-party headers as system includes so their warnings don't trip -Werror.
get_target_property(_zstd_includes libzstd_static INTERFACE_INCLUDE_DIRECTORIES)
set_target_properties(libzstd_static PROPERTIES
        INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_zstd_includes}")

add_library(cenda_kernels SHARED
        src/kernels.cpp
        src/mesher.cpp
        src/zstd_codec.cpp
        src/lua_host.cpp
        src/flex_host.cpp
        src/audio/audio_engine.cpp
        src/video/video.cpp
        src/entity/entity_world.cpp
        src/entity/behavior_scheduler.cpp
        src/physics/physics_world.cpp
        src/nav/nav_search.cpp
        src/nav/nav_world.cpp
        src/nav/nav_agents.cpp
        src/nav/nav_facing.cpp
        src/rig/rig.cpp
        src/rig/pose.cpp
        src/rig/modifiers.cpp
        src/rig/skin.cpp
        src/rig/skin_rings.cpp
        src/rig/morph.cpp
        src/rig/first_person.cpp
        src/rig/sockets.cpp
        src/character/character.cpp
        src/character/profile.cpp
        src/character/characterize.cpp
        src/character/retarget.cpp
        src/character/appearance.cpp
        src/character/character_edit.cpp
        src/anim/anim_clip.cpp
        src/anim/anim_author.cpp
        src/model/model_abi.cpp
        src/model/normals.cpp
        src/model/shading.cpp
        src/model/import_omo.cpp
        src/model/mask.cpp
        src/model/mesh_pipeline.cpp
        src/model/sprite_mesh.cpp
        src/graph/anim_graph.cpp
        src/graph/anim_graph_edit.cpp
        src/render/render_abi.cpp
        src/render/gl_api.cpp
        src/render/gl_util.cpp
        src/render/atmosphere.cpp
        src/render/gl_guard.cpp
        src/render/tonemap.cpp
        src/render/post.cpp
        src/render/smaa_textures.cpp
        src/render/scene_copy.cpp
        src/render/water.cpp
        src/render/underwater.cpp
        src/render/volume_plan.cpp
        src/render/volume.cpp
        src/volume_inputs/noise.cpp
        src/volume_inputs/map.cpp
        src/volume_inputs/columns.cpp
        src/atmosphere/atmosphere_core.cpp
        src/atmosphere/sky_model.cpp
        src/atmosphere/fog_model.cpp
        src/atmosphere/fog_ground.cpp
        src/atmosphere/fog_gl.cpp
        src/lights/lights_core.cpp
        src/lights/lights_gl.cpp
        src/lights/point_shadow.cpp
        src/lights/sun_schedule.cpp
        src/lights/indirect.cpp
        src/frame/frame.cpp
        src/frame/profile.cpp
        src/compute/compute.cpp
        src/cull/cull_math.cpp
        src/cull/pyramid.cpp
        src/cull/command_ring.cpp
        src/cull/cull.cpp
        src/vram/vram.cpp
        src/terrain/arena.cpp
        src/terrain/buffers.cpp
        src/terrain/region.cpp
        src/terrain/sets.cpp
        src/terrain/cubes.cpp
        src/terrain/nodes.cpp
        src/shadow/depth_layers.cpp
        src/shadow/casters.cpp
        src/shadow/pass.cpp
        src/model_draw/mesh.cpp
        src/model_draw/plan.cpp
        src/model_draw/remap.cpp
        src/model_draw/pass.cpp
        src/model_draw/target.cpp
        src/tile_array/tile_array.cpp
        src/tile_array/texture.cpp
        src/debug_draw/buffer.cpp
        src/debug_draw/pass.cpp
        src/particles/particle_gpu.cpp
        src/assets/asset_registry.cpp
        src/assets/file_watcher.cpp
        src/replication/schema.cpp
        src/replication/server.cpp
        src/replication/client.cpp
        src/replication/motion.cpp
        src/settings/settings.cpp
        src/tool/tool_catalog.cpp)

target_include_directories(cenda_kernels PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(cenda_kernels SYSTEM PRIVATE ${smaa_area_SOURCE_DIR} ${smaa_search_SOURCE_DIR})
# The settings file has the JSON layout libomformat writes its manifests in (its internal writer).
set_source_files_properties(src/settings/settings.cpp PROPERTIES
        INCLUDE_DIRECTORIES ${CMAKE_SOURCE_DIR}/libomformat/src)
target_link_libraries(cenda_kernels
        PRIVATE FastNoise libzstd_static cenda_lua yogacore cenda_miniaudio cenda_pl_mpeg cenda::omformat cenda_yyjson cenda_warnings)

# Float-op portability: the mesher's lighting math must match Java's IEEE
# single ops exactly (parity-tested). FMA contraction (-ffp-contract=fast, GCC's -O default) would
# fuse a*b+c and break that — keep our kernel TUs contraction-free.
if(MSVC)
    # /fp:precise never contracts a*b+c into an FMA (that needs /fp:contract).
    target_compile_options(cenda_kernels PRIVATE /fp:precise)
    # The C ABI (ck_*, cl_*, cf_*) is plain extern "C"; export it from the DLL without
    # per-function __declspec. Lua stays a static lib, so lua_* are not exported.
    set_target_properties(cenda_kernels PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
else()
    target_compile_options(cenda_kernels PRIVATE -ffp-contract=off)
endif()

# Region store (cv_store_*, OpenMason #120): an object library so its ctest links just the store.
add_library(cenda_voxel_store OBJECT
        src/voxel_store/crc32c.cpp
        src/voxel_store/store_io.cpp
        src/voxel_store/region_file.cpp
        src/voxel_store/region_store.cpp)
target_include_directories(cenda_voxel_store PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(cenda_voxel_store PRIVATE libzstd_static cenda_warnings)
# The store's error reporting (cv_set_error/cv_last_error) lives in src/voxel_world/cv_world.cpp.
target_sources(cenda_kernels PRIVATE $<TARGET_OBJECTS:cenda_voxel_store>)

# Voxel world core (cv_*, OpenMason #141/#144) + native mesher/visibility (mesh_*.cpp, visibility.cpp,
# #143/#123) + streamer (stream*.cpp, #121; stream_toygen.cpp = the test-only toy generator).
target_sources(cenda_kernels PRIVATE
        src/voxel_world/cv_section.cpp
        src/voxel_world/cv_world.cpp
        src/voxel_world/cv_surface.cpp
        src/voxel_world/cv_internal.cpp
        src/voxel_world/mesh_state.cpp
        src/voxel_world/mesh_core_access.cpp
        src/voxel_world/mesh_binary.cpp
        src/voxel_world/mesh_models.cpp
        src/voxel_world/mesh_shapes.cpp
        src/voxel_world/mesh_fluid.cpp
        src/voxel_world/mesh_pack.cpp
        src/voxel_world/visibility.cpp
        src/voxel_world/stream.cpp
        src/voxel_world/stream_jobs.cpp
        src/voxel_world/stream_planner.cpp
        src/voxel_world/stream_state.cpp
        src/voxel_world/stream_tick.cpp
        src/voxel_world/stream_save.cpp
        src/voxel_world/stream_remote.cpp
        src/voxel_world/stream_plan.cpp
        src/voxel_world/stream_toygen.cpp)
# Octree LOD from cubes (cv_lod_*, OpenMason #122 / Phase 5).
target_sources(cenda_kernels PRIVATE
        src/voxel_world/lod.cpp
        src/voxel_world/lod_sources.cpp
        src/voxel_world/lod_dirty.cpp
        src/voxel_world/lod_persist.cpp
        src/voxel_world/lod_select.cpp
        src/voxel_world/lod_owner.cpp
        src/voxel_world/lod_data.cpp
        src/voxel_world/lod_mesh.cpp)

# Inference engine (ci_*, Stonebreak DaedalusTGM-Exp-2): GPU networks through the CUDA driver + NVRTC, both opened at
# run time, so the library builds and loads without a CUDA toolkit (ci_cuda_available reports why it cannot run).
option(CENDA_BUILD_INFER "Build the inference engine (ci_*) into cenda_kernels" ON)
if(CENDA_BUILD_INFER)
    add_subdirectory(src/infer)
    target_sources(cenda_kernels PRIVATE $<TARGET_OBJECTS:cenda_infer>)
    target_link_libraries(cenda_kernels PRIVATE ${CMAKE_DL_LIBS})
endif()
