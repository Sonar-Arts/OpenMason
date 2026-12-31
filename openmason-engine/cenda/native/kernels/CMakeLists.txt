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
        src/zstd_codec.cpp
        src/audio/audio_engine.cpp
        src/sound/system.cpp
        src/sound/events.cpp
        src/sound/timing.cpp
        src/sound/music.cpp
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
        src/program/source.cpp
        src/program/program.cpp
        src/render/render_abi.cpp
        src/render/gl_api.cpp
        src/render/gl_util.cpp
        src/render/atmosphere.cpp
        src/render/gl_guard.cpp
        src/render/tonemap.cpp
        src/render/post.cpp
        src/render/post_chain.cpp
        src/render/camera.cpp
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
        src/atmosphere/sky_dome.cpp
        src/lights/lights_core.cpp
        src/lights/lights_gl.cpp
        src/lights/point_shadow.cpp
        src/lights/sun_schedule.cpp
        src/lights/sun_fit.cpp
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
        src/terrain/context.cpp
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
        src/model_load/model_load.cpp
        src/model_edit/edit_mesh.cpp
        src/model_edit/mesh_ops.cpp
        src/model_edit/textures.cpp
        src/model_edit/parts.cpp
        src/model_edit/palette.cpp
        src/model_edit/shading.cpp
        src/model_edit/write_back.cpp
        src/model_edit/skeleton.cpp
        src/model_edit/weights.cpp
        src/model_edit/vertex_data.cpp
        src/model_edit/rigging.cpp
        src/model_edit/model.cpp
        src/model_edit/shapes.cpp
        src/model_edit/winding.cpp
        src/model_edit/topology.cpp
        src/model_edit/abi.cpp
        src/model_edit/rig_files.cpp
        src/model_edit/rig_abi.cpp
        src/tile_array/tile_array.cpp
        src/tile_array/texture.cpp
        src/stamp/bake.cpp
        src/stamp/shape.cpp
        src/stamp/model.cpp
        src/stamp/display.cpp
        src/stamp/abi.cpp
        src/debug_draw/buffer.cpp
        src/debug_draw/pass.cpp
        src/particles/particle_gpu.cpp
        src/particles/fx_compiler.cpp
        src/particles/particle_system.cpp
        src/particles/fx_world.cpp
        src/particles/gpu_queue.cpp
        src/particles/sprites.cpp
        src/particles/presets.cpp
        src/particles/batch.cpp
        src/particles/gpu_source.cpp
        src/particles/gpu_backend.cpp
        src/particles/renderer.cpp
        src/particles/abi.cpp
        src/particles/documents.cpp
        src/assets/asset_registry.cpp
        src/assets/file_watcher.cpp
        src/replication/schema.cpp
        src/replication/server.cpp
        src/replication/client.cpp
        src/replication/motion.cpp
        src/net/socket.cpp
        src/net/host.cpp
        src/net/host_thread.cpp
        src/net/blob.cpp
        src/net/abi.cpp
        src/settings/settings.cpp
        src/input/input.cpp
        src/loop/fixed_step.cpp
        src/scene/scene_file.cpp
        src/container/container.cpp
        src/tool/tool_catalog.cpp)

target_include_directories(cenda_kernels PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(cenda_kernels SYSTEM PRIVATE ${smaa_area_SOURCE_DIR} ${smaa_search_SOURCE_DIR})
# The settings file has the JSON layout libomformat writes its manifests in (its internal writer).
set_source_files_properties(src/settings/settings.cpp PROPERTIES
        INCLUDE_DIRECTORIES ${CMAKE_SOURCE_DIR}/libomformat/src)
target_link_libraries(cenda_kernels
        PRIVATE FastNoise libzstd_static cenda_miniaudio cenda_pl_mpeg cenda::omformat cenda_yyjson cenda_warnings)
# Networking (mnt_*, #221): sockets, and a thread for them.
find_package(Threads REQUIRED)
target_link_libraries(cenda_kernels PRIVATE Threads::Threads)
if(WIN32)
    target_link_libraries(cenda_kernels PRIVATE ws2_32)
endif()

# Float-op portability: the mesher's lighting math must match Java's IEEE
# single ops exactly (parity-tested). FMA contraction (-ffp-contract=fast, GCC's -O default) would
# fuse a*b+c and break that — keep our kernel TUs contraction-free.
if(MSVC)
    # /fp:precise never contracts a*b+c into an FMA (that needs /fp:contract).
    target_compile_options(cenda_kernels PRIVATE /fp:precise)
    # The C ABI is plain extern "C"; export it from the DLL without
    # per-function __declspec.
    set_target_properties(cenda_kernels PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
    include(MasonImportLibrary)
    mason_import_library(cenda_kernels ${CMAKE_CURRENT_SOURCE_DIR}/include)
else()
    target_compile_options(cenda_kernels PRIVATE -ffp-contract=off)
    if(NOT APPLE)
        # A program that links this library (the SDK, #224) may have a zstd or yyjson of its own: neither gets the other's.
        target_link_options(cenda_kernels PRIVATE -Wl,--exclude-libs,ALL -Wl,-Bsymbolic-functions)
    endif()
    # Lets loops with float comparisons run on several particles at once. It is about the exception flags nobody
    # reads; results stay the same bits.
    set_source_files_properties(src/particles/particle_system.cpp PROPERTIES COMPILE_OPTIONS -fno-trapping-math)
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
        src/voxel_world/lod_surface.cpp
        src/voxel_world/lod_surface_mesh.cpp
        src/voxel_world/lod_surface.cpp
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
