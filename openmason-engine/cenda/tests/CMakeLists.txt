# Plain-assert smoke tests for now; switch to Catch2/doctest via FetchContent
# once the conformance suite grows real fixtures.
add_executable(omformat_smoke smoke_test.cpp)
target_link_libraries(omformat_smoke PRIVATE cenda::omformat cenda_warnings)
add_test(NAME omformat_smoke COMMAND omformat_smoke)

# Model importers (glTF 2.0 + OBJ, OpenMason #173): libomformat only, fixtures in tests/fixtures/import.
add_executable(import import_test.cpp)
target_link_libraries(import PRIVATE cenda::omformat cenda_warnings)
target_compile_definitions(import PRIVATE CENDA_IMPORT_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/import")
add_test(NAME import COMMAND import)
set_tests_properties(import PROPERTIES TIMEOUT 120)

# The UI runtime (OpenMason #5): its objects, no shared library.
file(GLOB _ui_tests CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/ui_*_test.cpp)
list(APPEND _ui_tests ${CMAKE_CURRENT_SOURCE_DIR}/lua_host_test.cpp)
list(FILTER _ui_tests EXCLUDE REGEX "ui_paint_test|ui_looks_test|ui_doc_")  # need Skia: at the end of this file
foreach(_file IN LISTS _ui_tests)
    get_filename_component(_test ${_file} NAME_WE)
    string(REGEX REPLACE "_test$" "" _test ${_test})
    add_executable(${_test} ${_file})
    target_link_libraries(${_test} PRIVATE mason_ui cenda_warnings)
    if(_test MATCHES "^ui_author_")  # documents as files (native/ui_author)
        target_link_libraries(${_test} PRIVATE mason_ui_author mason_ui_author_miniz)
        target_include_directories(${_test} PRIVATE ${CMAKE_SOURCE_DIR}/native/common)
        target_compile_definitions(${_test} PRIVATE UI_AUTHOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ui_author"
                UI_DOCUMENTS="${CMAKE_SOURCE_DIR}/../engine-ui/src/test/resources/ui"
                GAME_DOCUMENTS="${CMAKE_SOURCE_DIR}/../../test-fixtures/stonebreak/resources/ui")
    endif()
    set_target_properties(${_test} PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)  # as mason_ui (native/ui/CMakeLists.txt)
    add_test(NAME ${_test} COMMAND ${_test})
    set_tests_properties(${_test} PROPERTIES TIMEOUT 60)
endforeach()
add_test(NAME ui_script_deadlines COMMAND ui_script --deadlines)  # how long a script may take: a busy machine can miss it
set_tests_properties(ui_script_deadlines PROPERTIES TIMEOUT 60 LABELS data)
set_tests_properties(ui_author_assets PROPERTIES TIMEOUT 300)  # writes hundreds of small folders, which Windows is slow at

if(CENDA_BUILD_KERNELS)
    set(_kernel_tests kernels_smoke audio_engine sound video entity_world physics_world behavior_scheduler nav_world rig character characterize anim_clip anim_graph rig_modifiers locomotion retarget first_person sockets appearance character_edit anim_graph_edit anim_author omo normals import_omo mask morph mesh_pipeline skin_rings sprite_mesh render program sky post tool_catalog atmosphere lights gl_state frame_graph frame_profiler asset_registry replication net settings input compute vram cull particle_gpu terrain shadow model_draw debug_draw volume_inputs tile_array stamp model_edit model_edit_parts model_rig model_load particles particles_sim particles_draw fx_world omfx fx_documents scene_file container)
    foreach(_test IN LISTS _kernel_tests)
        add_executable(${_test} ${_test}_test.cpp)
        target_link_libraries(${_test} PRIVATE cenda_kernels cenda_warnings)
        # Same float rule as the library (native/kernels/CMakeLists.txt): the tests check kernel
        # results bit-for-bit against reference math written in the test (entity_world's nearest =
        # sqrt(dx*dx + (dy*dy + dz*dz))). Where the compiler may fuse a*b+c into an FMA (ARM, macOS,
        # FMA-enabled x86 builds) the test's own reference rounds differently and the checks fail
        # although the library is right. Contraction off keeps both sides on plain IEEE ops.
        if(MSVC)
            target_compile_options(${_test} PRIVATE /fp:precise)
        else()
            target_compile_options(${_test} PRIVATE -ffp-contract=off)
        endif()
        add_test(NAME ${_test} COMMAND ${_test})
    endforeach()

    # The C++ helpers a game gets in the SDK (native/host, #224).
    foreach(_test host_settings host_assets host_packets host_net host_net_tcp host_replication host_motion)
        add_executable(${_test} ${_test}_test.cpp)
        target_include_directories(${_test} PRIVATE ${CMAKE_SOURCE_DIR}/native/host/include)
        target_link_libraries(${_test} PRIVATE cenda_kernels cenda_warnings)
        add_test(NAME ${_test} COMMAND ${_test})
        set_tests_properties(${_test} PROPERTIES TIMEOUT 60)
    endforeach()

    # host_packets: text that Java repaired.
    target_compile_definitions(host_packets PRIVATE MASON_HOST_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/host")

    # Over localhost TCP: on a developer's machine, as net below.
    set_tests_properties(host_net_tcp PROPERTIES LABELS data)

    # net (mnt_*, #221): its hostile peers write to plain sockets. Never on CI: networking is tested on a developer's machine (release-data).
    set_tests_properties(net PROPERTIES LABELS data)
    target_sources(net PRIVATE ${CMAKE_SOURCE_DIR}/native/kernels/src/net/socket.cpp)
    target_include_directories(net PRIVATE ${CMAKE_SOURCE_DIR}/native/kernels/src)
    if(WIN32)
        target_link_libraries(net PRIVATE ws2_32)
    endif()

    # atmosphere (matm_*, #125): reads the engine GLSL its native fog model mirrors.
    target_compile_definitions(atmosphere PRIVATE
            MASON_SHADER_ROOT="${CMAKE_SOURCE_DIR}/../engine-core/src/main/resources/shaders")

    # lights (mlt_*, #131): reads the engine GLSL whose block layout the native packer mirrors.
    target_compile_definitions(lights PRIVATE
            MASON_SHADER_ROOT="${CMAKE_SOURCE_DIR}/../engine-core/src/main/resources/shaders"
            MASON_LIGHT_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/lights")

    # program (mpr_*, #219): include graphs recorded from the Java loader it replaced.
    target_compile_definitions(program PRIVATE MASON_PROGRAM_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/program")

    # sky (msk_*, #219): draws with the engine's own shaders and moon.
    target_compile_definitions(sky PRIVATE MASON_RESOURCES="${CMAKE_SOURCE_DIR}/../engine-core/src/main/resources")

    # post (mpo_*, #219): projections and reprojections recorded from the Java renderer.
    target_compile_definitions(post PRIVATE MASON_POST_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/post")

    # gl_state (mgs_*, #145): its passes are written with the engine-internal StateGuard.
    target_include_directories(gl_state PRIVATE ${CMAKE_SOURCE_DIR}/native/kernels/src)

    # sound (msnd_*, #221): a session of the Java sound system, operation by operation, with the mixer commands it submitted.
    target_compile_definitions(sound PRIVATE MASON_SOUND_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/sound")

    # video (cmv_*): a tiny MPEG-1 program stream, frame i = grey level i * 20.
    target_compile_definitions(video PRIVATE CENDA_VIDEO_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/video")

    # The character test also builds hand-made archives with libomformat (unknown sections, future versions).
    target_link_libraries(character PRIVATE cenda::omformat)
    target_compile_definitions(anim_graph_edit PRIVATE
            CENDA_LOCOMOTION_GRAPH="${CMAKE_SOURCE_DIR}/../engine-core/src/test/resources/animgraph/humanoid_locomotion.omanimgraph")
    # omo (OpenMason #167): native OMO codec + co_* ABI over every fixture OMO / SBE / SBO.
    target_link_libraries(omo PRIVATE cenda::omformat)
    target_compile_definitions(omo PRIVATE
            CENDA_FIXTURES_ROOT="${CMAKE_SOURCE_DIR}/../../test-fixtures/stonebreak/resources"
            CENDA_OMO_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden/omo")
    # model_load (OpenMason #196): every model of the fixtures, compared with recorded digests.
    target_link_libraries(model_load PRIVATE cenda::omformat)
    target_compile_definitions(model_load PRIVATE
            CENDA_FIXTURES_ROOT="${CMAKE_SOURCE_DIR}/../../test-fixtures/stonebreak/resources"
            MASON_MODEL_DIGESTS="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/model_load/digests.txt")
    # model_draw: the plans of the player and hair among them.
    target_link_libraries(model_draw PRIVATE cenda::omformat)
    target_compile_definitions(model_draw PRIVATE CENDA_FIXTURES_ROOT="${CMAKE_SOURCE_DIR}/../../test-fixtures/stonebreak/resources")
    # import_omo (OpenMason #173): glTF/OBJ scene -> OMO 1.9 document (co_import_*), over the import fixtures.
    target_link_libraries(import_omo PRIVATE cenda::omformat)
    target_compile_definitions(import_omo PRIVATE CENDA_IMPORT_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/import")
    # mesh_pipeline (OpenMason #175 F3): the editor's weld / loops / triangulation / render mesh / topology, native.
    target_link_libraries(mesh_pipeline PRIVATE cenda::omformat)
    # stamp (mbs_*, OpenMason #219): block meshes and digests recorded from the Java it replaced.
    target_compile_definitions(stamp PRIVATE MASON_STAMP_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/stamp")
    # model_edit (OpenMason #6): the model editing core, against edits recorded from the Java it replaced.
    target_compile_definitions(model_edit PRIVATE MASON_MODEL_EDITS="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/model_edit/")
    # particles (mfx_*, OpenMason #200): the runtime's insides too (GPU queue, compiler, presets).
    foreach(_test particles particles_sim particles_draw fx_world omfx)
        target_link_libraries(${_test} PRIVATE cenda::omformat)
        target_include_directories(${_test} PRIVATE ${CMAKE_SOURCE_DIR}/native/kernels/src ${CMAKE_SOURCE_DIR}/native/common)
        target_compile_definitions(${_test} PRIVATE MASON_PARTICLE_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/particles")
    endforeach()
    # fx_documents (mfx_document_*, OpenMason #222): what the Java model of effects said and played, recorded.
    target_link_libraries(fx_documents PRIVATE cenda::omformat)
    target_compile_definitions(fx_documents PRIVATE MASON_PARTICLE_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/particles"
            MASON_REPOSITORY="${CMAKE_SOURCE_DIR}/../..")
    # Every FX the game ships, from a checkout beside this one: data-intensive, not on CI.
    add_test(NAME fx_documents_shipped COMMAND fx_documents --data)
    set_tests_properties(fx_documents_shipped PROPERTIES TIMEOUT 120 LABELS data)
    # container (mct_*, OpenMason #222): a game's asset containers, against what its Java parsers said.
    target_link_libraries(container PRIVATE cenda::omformat)
    target_include_directories(container PRIVATE ${CMAKE_SOURCE_DIR}/native/common)
    target_compile_definitions(container PRIVATE MASON_CONTAINER_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/container"
            MASON_EDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/editor")
    # morph (OpenMason #171): shape keys - rig morph targets, pose morph weights, OMANIM morph tracks.
    target_link_libraries(morph PRIVATE cenda::omformat)
    # normals (OpenMason #169): native corner normals + the editor shading store (co_mesh_normals, co_shading_*).
    target_link_libraries(normals PRIVATE cenda::omformat)
    target_compile_definitions(normals PRIVATE CENDA_NORMALS_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/normals")
    # sprite_mesh compares against frozen pre -Z-front outputs (2026-12-04).
    target_compile_definitions(sprite_mesh PRIVATE CENDA_SPRITE_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/sprite_mesh")
    # anim_clip round-trips every clip of the Stonebreak fixture SBEs (skips them when the folder is absent).
    target_link_libraries(anim_clip PRIVATE cenda::omformat)
    target_compile_definitions(anim_clip PRIVATE
            CENDA_FIXTURES_DIR="${CMAKE_SOURCE_DIR}/../../test-fixtures/stonebreak/resources/sbe"
            MASON_CLIP_ANSWERS="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/anim_clip/clips.txt")

    # Windows has no rpath: the test exes (tests/<Config>/) cannot see cenda_kernels.dll
    # (native/kernels/<Config>/), and the loader's "DLL not found" box then blocks a headless
    # CI runner until ctest's 1500 s default timeout. Put the DLL's folder on the test PATH.
    if(WIN32)
        set_tests_properties(${_kernel_tests} host_settings host_assets host_packets host_net host_net_tcp host_replication host_motion PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:cenda_kernels>")
    endif()
    # volume_plan (cx_volume_*, #112): links the plan's object file directly (not the shared lib): shader
    # splicing, the light volume's addressing and its bake schedule are internal and need no GL context.
    add_executable(volume_plan volume_plan_test.cpp ${CMAKE_SOURCE_DIR}/native/kernels/src/render/volume_plan.cpp)
    target_include_directories(volume_plan PRIVATE ${CMAKE_SOURCE_DIR}/native/kernels/src)
    target_link_libraries(volume_plan PRIVATE cenda_warnings)
    add_test(NAME volume_plan COMMAND volume_plan)
    set_tests_properties(volume_plan PROPERTIES TIMEOUT 120)

    # Each test finishes in well under a second; a hang should fail fast, not stall CI.
    set_tests_properties(omformat_smoke ${_kernel_tests} PROPERTIES TIMEOUT 120)
    # Every fixture and golden model (~500; 13 s release, ~2 min under ASan alone): data-intensive, not on CI.
    add_test(NAME omo_fixtures COMMAND omo --data)
    set_tests_properties(omo_fixtures PROPERTIES TIMEOUT 900 LABELS data)
endif()

# Region store (cv_store_*, #120): links the store's object files directly (not the shared lib) so the
# test reaches its internal tuning / fault-injection seams; it stubs cv_set_error itself.
if(CENDA_BUILD_KERNELS)
    find_package(Threads REQUIRED)
    add_executable(voxel_store voxel_store_test.cpp $<TARGET_OBJECTS:cenda_voxel_store>)
    target_include_directories(voxel_store PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../native/kernels/include)
    target_link_libraries(voxel_store PRIVATE libzstd_static Threads::Threads cenda_warnings)
    add_test(NAME voxel_store COMMAND voxel_store)
    set_tests_properties(voxel_store PROPERTIES TIMEOUT 300)
endif()

# Voxel world core (cv_*, #141/#144): links the shared lib and reaches the engine-internal API
# (src/voxel_world/cv_internal.hpp) the mesher and streamer use.
if(CENDA_BUILD_KERNELS)
    find_package(Threads REQUIRED)
    add_executable(voxel_world voxel_world_test.cpp)
    target_include_directories(voxel_world PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../native/kernels/src/voxel_world)
    target_link_libraries(voxel_world PRIVATE cenda_kernels Threads::Threads cenda_warnings)
    if(MSVC)
        target_compile_options(voxel_world PRIVATE /fp:precise)
    else()
        target_compile_options(voxel_world PRIVATE -ffp-contract=off)
    endif()
    add_test(NAME voxel_world COMMAND voxel_world)
    set_tests_properties(voxel_world PROPERTIES TIMEOUT 300)
    if(WIN32)
        set_tests_properties(voxel_world PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:cenda_kernels>")
    endif()
endif()

# Native cube mesher + visibility (#143/#123, Phase 1b): shared lib + the mesher's internal headers.
if(CENDA_BUILD_KERNELS)
    find_package(Threads REQUIRED)
    add_executable(voxel_mesh voxel_mesh_test.cpp)
    target_include_directories(voxel_mesh PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../native/kernels/src/voxel_world)
    target_link_libraries(voxel_mesh PRIVATE cenda_kernels Threads::Threads cenda_warnings)
    if(MSVC)
        target_compile_options(voxel_mesh PRIVATE /fp:precise)
    else()
        target_compile_options(voxel_mesh PRIVATE -ffp-contract=off)
    endif()
    add_test(NAME voxel_mesh COMMAND voxel_mesh)
    set_tests_properties(voxel_mesh PROPERTIES TIMEOUT 600)
    if(WIN32)
        set_tests_properties(voxel_mesh PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:cenda_kernels>")
        # Flaky on the Windows CI runner (2026-11-20: 7 failures in the shaped-model checks at voxel_mesh_test.cpp
        # 835-910 - model cull/fills/stamp boxes - on one run, green on earlier runs; Linux/macOS stay green). Disabled
        # on Windows only (ctest lists it as "Not Run (Disabled)", the job stays green) until #151 is fixed.
        # Re-enable by removing this line; the binary is still built.
        set_tests_properties(voxel_mesh PROPERTIES DISABLED TRUE)
    endif()

    # Differential test: the mesher against a test-only copy of its pre-rewrite code (byte-identical output).
    add_executable(voxel_mesh_diff voxel_mesh_diff_test.cpp voxel_mesh_ref.cpp)
    target_include_directories(voxel_mesh_diff PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../native/kernels/src/voxel_world)
    target_link_libraries(voxel_mesh_diff PRIVATE cenda_kernels Threads::Threads cenda_warnings)
    if(MSVC)
        target_compile_options(voxel_mesh_diff PRIVATE /fp:precise)
    else()
        target_compile_options(voxel_mesh_diff PRIVATE -ffp-contract=off)
    endif()
    add_test(NAME voxel_mesh_diff COMMAND voxel_mesh_diff)
    # Data-intensive, 3 minutes on CI: left out of the ordinary presets. When the mesher changes: ctest --preset release-data
    set_tests_properties(voxel_mesh_diff PROPERTIES TIMEOUT 900 LABELS data)
    if(WIN32)
        set_tests_properties(voxel_mesh_diff PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:cenda_kernels>")
    endif()
endif()

# Streamer (cv_stream_*, #121): links the shared lib, uses the engine-internal API and the toy generator.
if(CENDA_BUILD_KERNELS)
    find_package(Threads REQUIRED)
    add_executable(voxel_stream voxel_stream_test.cpp)
    target_include_directories(voxel_stream PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../native/kernels/src/voxel_world)
    target_link_libraries(voxel_stream PRIVATE cenda_kernels Threads::Threads cenda_warnings)
    if(MSVC)
        target_compile_options(voxel_stream PRIVATE /fp:precise)
    else()
        target_compile_options(voxel_stream PRIVATE -ffp-contract=off)
    endif()
    add_test(NAME voxel_stream COMMAND voxel_stream)
    # Data-intensive, over a minute on CI: left out of the ordinary presets. When the streamer changes: ctest --preset release-data -R '^voxel_stream$'
    set_tests_properties(voxel_stream PROPERTIES TIMEOUT 600 LABELS data)
    if(WIN32)
        set_tests_properties(voxel_stream PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:cenda_kernels>")
    endif()
endif()

# Octree LOD (cv_lod_*, #122 / Phase 5): shared lib + the LOD's internal header (downsampling / record tests).
if(CENDA_BUILD_KERNELS)
    find_package(Threads REQUIRED)
    add_executable(voxel_lod voxel_lod_test.cpp)
    target_include_directories(voxel_lod PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../native/kernels/src/voxel_world)
    target_link_libraries(voxel_lod PRIVATE cenda_kernels Threads::Threads cenda_warnings)
    if(MSVC)
        target_compile_options(voxel_lod PRIVATE /fp:precise)
    else()
        target_compile_options(voxel_lod PRIVATE -ffp-contract=off)
    endif()
    add_test(NAME voxel_lod COMMAND voxel_lod)
    set_tests_properties(voxel_lod PROPERTIES TIMEOUT 1500)   # ~6 min under ASan
    if(WIN32)
        set_tests_properties(voxel_lod PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:cenda_kernels>")
    endif()

    # Unexplored land drawn from the generator's surface; replays what the game's Java far terrain made of the same samples.
    add_executable(voxel_lod_surface voxel_lod_surface_test.cpp)
    target_include_directories(voxel_lod_surface PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../native/kernels/src/voxel_world)
    target_link_libraries(voxel_lod_surface PRIVATE cenda_kernels Threads::Threads cenda_warnings)
    target_compile_definitions(voxel_lod_surface PRIVATE LOD_SURFACE_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/lod_surface")
    if(MSVC)
        target_compile_options(voxel_lod_surface PRIVATE /fp:precise)
    else()
        target_compile_options(voxel_lod_surface PRIVATE -ffp-contract=off)
    endif()
    add_test(NAME voxel_lod_surface COMMAND voxel_lod_surface)
    set_tests_properties(voxel_lod_surface PROPERTIES TIMEOUT 300)
    if(WIN32)
        set_tests_properties(voxel_lod_surface PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:cenda_kernels>")
    endif()
endif()

# Inference engine (ci_*): ABI + plan executor with a tiny in-test model (exit 77 = SKIP without a CUDA device).
if(CENDA_BUILD_KERNELS AND CENDA_BUILD_INFER)
    add_executable(infer_engine infer_engine_test.cpp)
    target_link_libraries(infer_engine PRIVATE cenda_kernels Threads::Threads cenda_warnings)
    target_compile_definitions(infer_engine PRIVATE
            CI_VIT_CU="${CMAKE_CURRENT_SOURCE_DIR}/../native/kernels/src/infer/cuda/ci_vit.cu")
    add_test(NAME infer_engine COMMAND infer_engine)
    set_tests_properties(infer_engine PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77)
    if(WIN32)
        set_tests_properties(infer_engine PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:cenda_kernels>")
    endif()
endif()

if(TARGET input)
    target_compile_definitions(input PRIVATE PLATFORM_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/platform")
endif()

# The platform layer (mpl_*, OpenMason #221) against what the Java it replaced answered (fixtures/platform), and its events on GLFW's
# headless platform. It has the layer inside, to reach GLFW behind it; platform_library asks the shared one for its handshake.
if(TARGET mason_platform)
    add_executable(platform platform_test.cpp)
    target_link_libraries(platform PRIVATE mason_platform_static cenda_warnings)
    target_compile_definitions(platform PRIVATE PLATFORM_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/platform")
    add_test(NAME platform COMMAND platform)
    add_executable(platform_library platform_library_test.cpp)
    target_link_libraries(platform_library PRIVATE mason_platform cenda_warnings)
    add_test(NAME platform_library COMMAND platform_library)
    set_tests_properties(platform platform_library PROPERTIES TIMEOUT 60)
    if(WIN32)
        set_tests_properties(platform_library PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:mason_platform>")
    endif()
endif()

# MasonPaint (mp_*, OpenMason #4): the library answers its handshake and paints on a raster surface. Pixel
# parity with the Java raster reference is the Java-side MasonPaintSpikeTest (0 px over the golden scenes).
if(TARGET mason_paint)
    add_executable(paint paint_test.cpp)
    target_link_libraries(paint PRIVATE mason_paint cenda_warnings)
    target_compile_definitions(paint PRIVATE MASON_SKIA_MILESTONE=${MASON_SKIA_MILESTONE}
            "MASON_SKIA_RELEASE=\"${MASON_SKIA_RELEASE}\"")
    add_test(NAME paint COMMAND paint)
    set_tests_properties(paint PROPERTIES TIMEOUT 60)
    if(WIN32)
        # The test loads mason_paint.dll from its own directory.
        add_custom_command(TARGET paint POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:mason_paint> $<TARGET_FILE_DIR:paint>)
    endif()
endif()

# The engine's looks (mason/paint.h) against calls recorded with the Java painters they replaced (fixtures/ui/looks.txt).
if(TARGET mason_paint)
    add_executable(ui_looks ui_looks_test.cpp)
    target_link_libraries(ui_looks PRIVATE mason_paint cenda_warnings)
    target_compile_definitions(ui_looks PRIVATE UI_LOOKS_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ui/looks.txt"
            UI_PAINT_FONTS="${CMAKE_SOURCE_DIR}/../engine-ui/src/test/resources/fonts")
    add_test(NAME ui_looks COMMAND ui_looks)
    set_tests_properties(ui_looks PROPERTIES TIMEOUT 60)
    if(WIN32)
        set_tests_properties(ui_looks PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:mason_paint>")
    endif()
endif()

# The painting half of the UI runtime against pictures of the Java painter (fixtures/ui/paint). It links the library's
# objects, because it looks behind the C ABI.
if(TARGET mason_paint)
    add_executable(ui_paint ui_paint_test.cpp)
    target_link_libraries(ui_paint PRIVATE mason_paint_objects mason_ui)
    target_compile_definitions(ui_paint PRIVATE MASON_PAINT_BUILD UI_PAINT_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ui/paint"
            UI_PAINT_FONTS="${CMAKE_SOURCE_DIR}/../engine-ui/src/test/resources/fonts")
    if(MSVC)
        set_property(TARGET ui_paint PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
        target_compile_options(ui_paint PRIVATE /GR-)
    else()
        target_compile_options(ui_paint PRIVATE -fno-rtti)
        target_link_libraries(ui_paint PRIVATE cenda_warnings)
    endif()
    add_test(NAME ui_paint COMMAND ui_paint)
    set_tests_properties(ui_paint PROPERTIES TIMEOUT 120)
endif()

# Running documents over the C ABI (mason/ui.h, mason/ui_author.h), written with ui_doc_rig.hpp. A new ui_doc_*_test.cpp needs no line
# here. Its DATA_CASEs run as <name>_data with the label "data": never on CI, only with `ctest --preset release-data`. (The first
# DATA_CASE of a file shows after the next configure.)
if(TARGET mason_paint)
    add_library(ui_doc_rig OBJECT ui_doc_rig.cpp)
    target_link_libraries(ui_doc_rig PRIVATE mason_paint mason_ui cenda_warnings)  # mason_ui: values, lists, UTF-16
    target_include_directories(ui_doc_rig PRIVATE $<TARGET_PROPERTY:mason_ui_author,INTERFACE_INCLUDE_DIRECTORIES> ${CMAKE_SOURCE_DIR}/native/common)
    target_compile_definitions(ui_doc_rig PRIVATE UI_TEST_RESOURCES="${CMAKE_SOURCE_DIR}/../engine-ui/src/test/resources")
    set_target_properties(ui_doc_rig PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)
    file(GLOB _ui_doc_tests CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/ui_doc_*_test.cpp)
    foreach(_file IN LISTS _ui_doc_tests)
        get_filename_component(_test ${_file} NAME_WE)
        string(REGEX REPLACE "_test$" "" _test ${_test})
        add_executable(${_test} ${_file})
        target_link_libraries(${_test} PRIVATE ui_doc_rig mason_paint mason_ui cenda_warnings)
        set_target_properties(${_test} PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)
        add_test(NAME ${_test} COMMAND ${_test})
        set_tests_properties(${_test} PROPERTIES TIMEOUT 60)
        set(_names ${_test})
        file(STRINGS ${_file} _data REGEX "^DATA_CASE\\(")
        if(_data)
            add_test(NAME ${_test}_data COMMAND ${_test} --data)
            set_tests_properties(${_test}_data PROPERTIES TIMEOUT 600 LABELS data)
            list(APPEND _names ${_test}_data)
        endif()
        if(WIN32)
            set_tests_properties(${_names} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:mason_paint>")
        endif()
    endforeach()
endif()

# The C++ editor without its window (apps/editor, OpenMason #7). Its plugins: fixtures/editor/plugins; the game files it
# opens: the Stonebreak fixtures.
if(TARGET mason_editor_core)
    add_executable(editor editor_test.cpp)
    target_link_libraries(editor PRIVATE mason_editor_core cenda_warnings)
    target_compile_definitions(editor PRIVATE
            MASON_EDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/editor"
            MASON_GAME_FIXTURES="${CMAKE_SOURCE_DIR}/../../test-fixtures/stonebreak/resources")
    foreach(_part core plugins models characters graphs animations)
        add_test(NAME editor_${_part} COMMAND editor ${_part})
        set_tests_properties(editor_${_part} PROPERTIES TIMEOUT 120)
        if(WIN32)
            set_tests_properties(editor_${_part} PROPERTIES
                    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:cenda_kernels>")
        endif()
    endforeach()
endif()

# The models it edits (#205), also without a window.
if(TARGET mason_editor_core)
    add_executable(editor_meshes editor_mesh_test.cpp editor_mesh_selection_test.cpp editor_mesh_tools_test.cpp
            editor_mesh_import_test.cpp editor_mesh_replay_test.cpp editor_mesh_faces_test.cpp)
    target_link_libraries(editor_meshes PRIVATE mason_editor_core cenda_warnings)
    target_compile_definitions(editor_meshes PRIVATE MASON_EDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/editor"
            MASON_IMPORT_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/import")
    add_test(NAME editor_meshes COMMAND editor_meshes)
    set_tests_properties(editor_meshes PROPERTIES TIMEOUT 120)
    if(WIN32)
        set_tests_properties(editor_meshes PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:cenda_kernels>")
    endif()
endif()

# Its scenes (#207), also without a window.
if(TARGET mason_editor_core)
    add_executable(editor_scenes editor_scene_test.cpp)
    target_link_libraries(editor_scenes PRIVATE mason_editor_core cenda_warnings)
    target_compile_definitions(editor_scenes PRIVATE MASON_EDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/editor")
    add_test(NAME editor_scenes COMMAND editor_scenes)
    set_tests_properties(editor_scenes PROPERTIES TIMEOUT 120)
    if(WIN32)
        set_tests_properties(editor_scenes PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:cenda_kernels>")
    endif()
endif()

# Its textures (#208), also without a window.
if(TARGET mason_editor_core)
    add_executable(editor_textures editor_texture_test.cpp)
    target_link_libraries(editor_textures PRIVATE mason_editor_core cenda_warnings)
    target_compile_definitions(editor_textures PRIVATE MASON_EDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/editor")
    add_test(NAME editor_textures COMMAND editor_textures)
    set_tests_properties(editor_textures PROPERTIES TIMEOUT 120)
    if(WIN32)
        set_tests_properties(editor_textures PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:cenda_kernels>")
    endif()
endif()

# Exporting its FX (#209), also without a window.
if(TARGET mason_editor_core)
    add_executable(editor_fx_export editor_fx_export_test.cpp)
    target_link_libraries(editor_fx_export PRIVATE mason_editor_core cenda_warnings)
    target_compile_definitions(editor_fx_export PRIVATE MASON_EDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/editor")
    add_test(NAME editor_fx_export COMMAND editor_fx_export)
    set_tests_properties(editor_fx_export PROPERTIES TIMEOUT 120)
    if(WIN32)
        set_tests_properties(editor_fx_export PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:cenda_kernels>")
    endif()
endif()

# Its FX documents (#209), also without a window.
if(TARGET mason_editor_core)
    add_executable(editor_fx editor_fx_test.cpp)
    target_link_libraries(editor_fx PRIVATE mason_editor_core cenda_warnings)
    target_compile_definitions(editor_fx PRIVATE MASON_EDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/editor")
    add_test(NAME editor_fx COMMAND editor_fx)
    set_tests_properties(editor_fx PROPERTIES TIMEOUT 120)
    if(WIN32)
        set_tests_properties(editor_fx PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:cenda_kernels>")
    endif()
endif()

# Where Windows finds the libraries of what runs UI documents.
set(_editor_libraries "PATH=path_list_prepend:$<TARGET_FILE_DIR:cenda_kernels>")
if(TARGET mason_paint)
    list(APPEND _editor_libraries "PATH=path_list_prepend:$<TARGET_FILE_DIR:mason_paint>")
endif()

# Its UI documents (#210) and a game's asset containers (#211), also without a window: one test a file, editor_uidoc_<what>_test.cpp and editor_asset_<what>_test.cpp.
if(TARGET mason_editor_core)
    file(GLOB _uidoc_tests CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/editor_uidoc_*_test.cpp ${CMAKE_CURRENT_SOURCE_DIR}/editor_asset_*_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/editor_agent_*_test.cpp)  # and the tools of agents (#9)
    foreach(_file IN LISTS _uidoc_tests)
        get_filename_component(_test ${_file} NAME_WE)
        string(REGEX REPLACE "_test$" "" _test ${_test})
        add_executable(${_test} ${_file})
        target_link_libraries(${_test} PRIVATE mason_editor_core mason_http cenda_warnings)
        if(NOT MSVC)  # they compile the editor's inline maths themselves: the same float rule as in its library
            target_compile_options(${_test} PRIVATE -ffp-contract=off)
        endif()
        target_compile_definitions(${_test} PRIVATE MASON_EDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/editor"
                MASON_GAME_FIXTURES="${CMAKE_SOURCE_DIR}/../../test-fixtures/stonebreak/resources"
                UI_DOCUMENTS="${CMAKE_SOURCE_DIR}/../engine-ui/src/test/resources/ui")
        add_test(NAME ${_test} COMMAND ${_test})
        set_tests_properties(${_test} PROPERTIES TIMEOUT 120)
        if(WIN32)
            set_tests_properties(${_test} PROPERTIES
                    ENVIRONMENT_MODIFICATION "${_editor_libraries}")
        endif()
    endforeach()
    # Every file of the game there is a copy of, saved again: data-intensive, not on CI.
    add_test(NAME editor_asset_every_file COMMAND editor_asset_replay every_file)
    set_tests_properties(editor_asset_every_file PROPERTIES TIMEOUT 120 LABELS data)
    if(WIN32)
        set_tests_properties(editor_asset_every_file PROPERTIES
                ENVIRONMENT_MODIFICATION "${_editor_libraries}")
    endif()
endif()

# The same with its windows, worked without a desktop. Skipped where there is no OpenGL.
if(TARGET mason_editor_app)
    add_executable(editor_ui editor_ui_test.cpp)
    target_link_libraries(editor_ui PRIVATE mason_editor_app cenda_warnings)
    target_compile_definitions(editor_ui PRIVATE
            MASON_EDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/editor"
            MASON_GAME_FIXTURES="${CMAKE_SOURCE_DIR}/../../test-fixtures/stonebreak/resources"
            UI_DOCUMENTS="${CMAKE_SOURCE_DIR}/../engine-ui/src/test/resources/ui")
    foreach(_part shell hub documents browser picking held characters graphs animations models rigging scenes assistant textures texture_panels texture_color texture_faces particles uidoc_surface uidoc_canvas uidoc_details uidoc_shell uidoc_graphs uidoc_sprites uidoc_styles uidoc_script uidoc_timeline uidoc_typing uidoc_tree asset_forms asset_editors asset_export)
        add_test(NAME editor_ui_${_part} COMMAND editor_ui ${_part})
        set_tests_properties(editor_ui_${_part} PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)
        if(WIN32)
            set_tests_properties(editor_ui_${_part} PROPERTIES
                    ENVIRONMENT_MODIFICATION "${_editor_libraries}")
        endif()
    endforeach()
    # They draw the whole editor for every step, over a minute each where there is no GPU (those of the Texture Editor some ten
    # seconds; what they paint is in editor_textures): left out of the ordinary presets and so of CI. When the editor's windows change: ctest --preset release-data -R editor_ui
    foreach(_part shell characters graphs animations models rigging assistant textures texture_panels texture_color texture_faces particles uidoc_canvas uidoc_details uidoc_shell uidoc_graphs uidoc_sprites uidoc_styles uidoc_script uidoc_timeline uidoc_typing uidoc_tree asset_forms asset_editors asset_export)
        set_tests_properties(editor_ui_${_part} PROPERTIES LABELS data)
    endforeach()
endif()
