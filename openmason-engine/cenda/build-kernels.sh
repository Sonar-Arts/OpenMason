#!/usr/bin/env bash
#
# Builds the Cenda native kernels (libcenda_kernels.so) from the CURRENT sources.
#
# Wired into the "Stonebreak" IntelliJ run configuration as a before-launch step
# (exec:exec@cenda-kernels on openmason-engine/cenda/pom.xml, which picks a bash per OS), so launching
# the game always runs against a lib built from the checked-out tree. Also safe to
# run by hand:
#
#     openmason-engine/cenda/build-kernels.sh [debug|release|asan]
#
# The kernels are OPTIONAL — the Java side falls back to pure Java when the lib is
# missing or fails its ABI handshake. So a missing toolchain or a compile error
# prints a warning and exits 0, leaving you with a (slower) working game rather
# than a blocked launch.
#
# The UI runtime (libmason_paint: layout, scripts, painting) has NO fallback. An ABI mismatch between mason/ui.h and
# the Java binding is therefore a blocking error (exit 1): the launch stops with the diagnostic instead of every
# screen failing later.

set -uo pipefail

PRESET="${1:-release}"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="$HERE/build/$PRESET"
case "$(uname -s)" in
  Darwin) LIB_NAME=libcenda_kernels.dylib ;;
  MINGW*|MSYS*|CYGWIN*) LIB_NAME=cenda_kernels.dll ;;
  *) LIB_NAME=libcenda_kernels.so ;;
esac
LIB="$BUILD_DIR/native/kernels/$LIB_NAME"


warn() { echo "[cenda] WARNING: $*" >&2; }

# `cmake --preset` resolves CMakePresets.json against the CWD, so anchor to the
# cenda dir regardless of where the caller (IntelliJ, shell) invoked us from.
cd "$HERE" || { warn "cannot enter $HERE — skipping native kernels."; exit 0; }

# $CMAKE_BIN, then PATH, then the installers' default locations: an IDE launched before CMake was
# installed keeps its old PATH.
CMAKE="${CMAKE_BIN:-}"
if [[ -z "$CMAKE" ]]; then
  for c in "$(command -v cmake 2>/dev/null || true)" \
           "/c/Program Files/CMake/bin/cmake.exe" \
           "/opt/homebrew/bin/cmake" "/usr/local/bin/cmake" "/snap/bin/cmake"; do
    [[ -n "$c" && -x "$c" ]] && CMAKE="$c" && break
  done
fi
if [[ -z "$CMAKE" ]]; then
  warn "cmake not found — skipping native kernels; the game will use the Java fallback path."
  warn "run '$HERE/setup-cenda.sh' to install the toolchain and build."
  exit 0
fi

# Configure only when the cache is absent; cmake re-configures itself on preset changes.
if [[ ! -f "$BUILD_DIR/CMakeCache.txt" ]]; then
  echo "[cenda] configuring '$PRESET' preset..."
  if ! "$CMAKE" --preset "$PRESET" >/dev/null; then
    warn "cmake configure failed — skipping native kernels; the game will use the Java fallback path."
    warn "run '$HERE/setup-cenda.sh --check' to see whether the toolchain is complete."
    exit 0
  fi
fi

# Incremental: a no-op in well under a second when nothing changed.
if ! "$CMAKE" --build --preset "$PRESET" --parallel "$("$BASH" "$HERE/build-jobs.sh" || echo 4)" >/dev/null; then
  warn "native kernels failed to build — the game will use the Java fallback path."
  warn "UI scripting and UI layout have no fallback: a stale library from an earlier build may now fail"
  warn "their ABI handshake, and scripted or migrated screens will refuse to open (loudly) until this builds."
  warn "re-run '$0 $PRESET' without redirection, or 'cmake --build --preset $PRESET', to see the errors."
  exit 0
fi

# Multi-config generators (Visual Studio, Xcode) put the library in a config sub-directory.
if [[ ! -f "$LIB" ]]; then
  for CONFIG in Release Debug; do
    [[ -f "$BUILD_DIR/native/kernels/$CONFIG/$LIB_NAME" ]] && LIB="$BUILD_DIR/native/kernels/$CONFIG/$LIB_NAME" && break
  done
fi

if [[ ! -f "$LIB" ]]; then
  warn "build reported success but $LIB is missing — the game will use the Java fallback path."
  exit 0
fi

# Guard the failure mode that silently disables the whole native stack: the C ABI
# version the sources export must match the one the Java FFM binding expects, or
# CendaKernels rejects the library at load time and every native path falls back.
HEADER="$HERE/native/kernels/include/cenda/kernels.h"
BINDING="$HERE/../engine-core/src/main/java/com/openmason/engine/cenda/CendaKernels.java"
if [[ -f "$HEADER" && -f "$BINDING" ]]; then
  NATIVE_ABI="$(sed -n 's/^#define CK_ABI_VERSION[[:space:]]\+\([0-9]\+\).*/\1/p' "$HEADER" | head -1)"
  JAVA_ABI="$(sed -n 's/.*EXPECTED_ABI[[:space:]]*=[[:space:]]*\([0-9]\+\).*/\1/p' "$BINDING" | head -1)"
  if [[ -n "$NATIVE_ABI" && -n "$JAVA_ABI" && "$NATIVE_ABI" != "$JAVA_ABI" ]]; then
    warn "ABI mismatch: kernels.h exports $NATIVE_ABI but CendaKernels.EXPECTED_ABI is $JAVA_ABI."
    warn "CendaKernels will REJECT the library and every native path (noise, mesher, zstd codec)"
    warn "will silently fall back to Java. Fix one side to match."
    exit 0
  fi
fi

# Same guard for the UI runtime (libmason_paint, OpenMason #5): layout, scripts and painting have no Java fallback, so
# with a mismatch no document would open.
UI_HEADER="$HERE/native/ui/include/mason/ui.h"
UI_BINDING="$HERE/../engine-ui/src/main/java/com/openmason/engine/ui/runtime/NativeUi.java"
if [[ -f "$UI_HEADER" && -f "$UI_BINDING" ]]; then
  NATIVE_UI="$(sed -n 's/^#define MUI_ABI_VERSION[[:space:]]\+\([0-9]\+\).*/\1/p' "$UI_HEADER" | head -1)"
  JAVA_UI="$(sed -n 's/.*EXPECTED_ABI[[:space:]]*=[[:space:]]*\([0-9]\+\).*/\1/p' "$UI_BINDING" | head -1)"
  if [[ -n "$NATIVE_UI" && -n "$JAVA_UI" && "$NATIVE_UI" != "$JAVA_UI" ]]; then
    echo "[cenda] ERROR: UI ABI mismatch: ui.h exports $NATIVE_UI but NativeUi.EXPECTED_ABI is $JAVA_UI." >&2
    echo "[cenda] ERROR: the UI has no fallback; fix one side to match. Launch stopped." >&2
    exit 1
  fi
fi

# And for the sound system (msnd_*): no Java fallback, but silence is not worth stopping a launch
# for — MasonSound logs the same diagnostic and the game runs without sound.
SOUND_HEADER="$HERE/native/kernels/include/mason/sound.h"
SOUND_BINDING="$HERE/../engine-core/src/main/java/com/openmason/engine/audio/MasonSound.java"
if [[ -f "$SOUND_HEADER" && -f "$SOUND_BINDING" ]]; then
  NATIVE_MSND="$(sed -n 's/^#define MSND_ABI_VERSION[[:space:]]\+\([0-9]\+\).*/\1/p' "$SOUND_HEADER" | head -1)"
  JAVA_MSND="$(sed -n 's/.*EXPECTED_ABI[[:space:]]*=[[:space:]]*\([0-9]\+\).*/\1/p' "$SOUND_BINDING" | head -1)"
  if [[ -n "$NATIVE_MSND" && -n "$JAVA_MSND" && "$NATIVE_MSND" != "$JAVA_MSND" ]]; then
    warn "sound ABI mismatch: sound.h exports $NATIVE_MSND but MasonSound.EXPECTED_ABI is $JAVA_MSND."
    warn "sound has no fallback: the game will run SILENT until one side is fixed."
  fi
fi

# And for the video decoder (cmv_*): it plays clips such as a startup intro, which a host can skip when
# CendaVideo is unavailable (it logs the same diagnostic), so a mismatch is a warning, not a stop.
VIDEO_HEADER="$HERE/native/kernels/include/cenda/video.h"
VIDEO_BINDING="$HERE/../engine-core/src/main/java/com/openmason/engine/video/CendaVideo.java"
if [[ -f "$VIDEO_HEADER" && -f "$VIDEO_BINDING" ]]; then
  NATIVE_CMV="$(sed -n 's/^#define CMV_ABI_VERSION[[:space:]]\+\([0-9]\+\).*/\1/p' "$VIDEO_HEADER" | head -1)"
  JAVA_CMV="$(sed -n 's/.*EXPECTED_ABI[[:space:]]*=[[:space:]]*\([0-9]\+\).*/\1/p' "$VIDEO_BINDING" | head -1)"
  if [[ -n "$NATIVE_CMV" && -n "$JAVA_CMV" && "$NATIVE_CMV" != "$JAVA_CMV" ]]; then
    warn "video ABI mismatch: video.h exports $NATIVE_CMV but CendaVideo.EXPECTED_ABI is $JAVA_CMV."
    warn "video has no fallback: clips (the startup intro) will not play until one side is fixed."
  fi
fi

# The entity model (ce_*, #114) has no Java fallback either, and a game cannot run its
# entities without it: EntityWorld.create throws with this same diagnostic.
ENTITY_HEADER="$HERE/native/kernels/include/cenda/entity.h"
ENTITY_BINDING="$HERE/../engine-core/src/main/java/com/openmason/engine/entity/CendaEntities.java"
if [[ -f "$ENTITY_HEADER" && -f "$ENTITY_BINDING" ]]; then
  NATIVE_CE="$(sed -n 's/^#define CE_ABI_VERSION[[:space:]]\+\([0-9]\+\).*/\1/p' "$ENTITY_HEADER" | head -1)"
  JAVA_CE="$(sed -n 's/.*EXPECTED_ABI[[:space:]]*=[[:space:]]*\([0-9]\+\).*/\1/p' "$ENTITY_BINDING" | head -1)"
  if [[ -n "$NATIVE_CE" && -n "$JAVA_CE" && "$NATIVE_CE" != "$JAVA_CE" ]]; then
    echo "[cenda] ERROR: entity ABI mismatch: entity.h exports $NATIVE_CE but CendaEntities.EXPECTED_ABI is $JAVA_CE." >&2
    echo "[cenda] ERROR: the entity model has no fallback; fix one side to match. Launch stopped." >&2
    exit 1
  fi
fi

# Physics (cp_*, #117) has no Java fallback either: PhysicsWorld.create throws with this diagnostic.
PHYSICS_HEADER="$HERE/native/kernels/include/cenda/physics.h"
PHYSICS_BINDING="$HERE/../engine-core/src/main/java/com/openmason/engine/physics/CendaPhysics.java"
if [[ -f "$PHYSICS_HEADER" && -f "$PHYSICS_BINDING" ]]; then
  NATIVE_CP="$(sed -n 's/^#define CP_ABI_VERSION[[:space:]]\+\([0-9]\+\).*/\1/p' "$PHYSICS_HEADER" | head -1)"
  JAVA_CP="$(sed -n 's/.*EXPECTED_ABI[[:space:]]*=[[:space:]]*\([0-9]\+\).*/\1/p' "$PHYSICS_BINDING" | head -1)"
  if [[ -n "$NATIVE_CP" && -n "$JAVA_CP" && "$NATIVE_CP" != "$JAVA_CP" ]]; then
    echo "[cenda] ERROR: physics ABI mismatch: physics.h exports $NATIVE_CP but CendaPhysics.EXPECTED_ABI is $JAVA_CP." >&2
    echo "[cenda] ERROR: physics has no fallback; fix one side to match. Launch stopped." >&2
    exit 1
  fi
fi

# The behaviour scheduler (cb_*, #115) and navigation (cn_*, #116) have no Java fallback either:
# BehaviorScheduler.create / NavWorld.create throw with these diagnostics.
check_abi() { # name header define binding
  local name="$1" header="$2" define="$3" binding="$4"
  if [[ -f "$header" && -f "$binding" ]]; then
    local native java
    native="$(sed -n "s/^#define $define[[:space:]]\+\([0-9]\+\).*/\1/p" "$header" | head -1)"
    java="$(sed -n 's/.*EXPECTED_ABI[[:space:]]*=[[:space:]]*\([0-9]\+\).*/\1/p' "$binding" | head -1)"
    if [[ -n "$native" && -n "$java" && "$native" != "$java" ]]; then
      echo "[cenda] ERROR: $name ABI mismatch: $(basename "$header") exports $native but $(basename "$binding" .java).EXPECTED_ABI is $java." >&2
      echo "[cenda] ERROR: $name has no fallback; fix one side to match. Launch stopped." >&2
      exit 1
    fi
  fi
}
check_abi "UI authoring" "$HERE/native/ui_author/include/mason/ui_author.h" MUA_ABI_VERSION \
  "$HERE/../engine-ui/src/main/java/com/openmason/engine/format/omui/io/NativeAuthor.java"
check_abi "behaviour scheduler" "$HERE/native/kernels/include/cenda/behavior.h" CB_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/entity/CendaBehaviors.java"
check_abi "navigation" "$HERE/native/kernels/include/cenda/nav.h" CN_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/nav/CendaNav.java"
# The voxel world (cv_*, #141) has no Java fallback either: CubeWorld.create throws with this diagnostic.
check_abi "voxel world" "$HERE/native/kernels/include/cenda/voxel_world.h" CV_ABI_VERSION \
  "$HERE/../engine-voxel/src/main/java/com/openmason/engine/voxel/world/CendaVoxelWorld.java"

# The rig (cr_*, skeletons/posing/skinning) has no Java fallback either: Rig.create throws with this diagnostic.
check_abi "rig" "$HERE/native/kernels/include/cenda/rig.h" CR_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/rig/CendaRig.java"
# The character definition (cc_*, .omchar, #153) has no Java fallback either.
check_abi "character" "$HERE/native/kernels/include/cenda/character.h" CC_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/character/CendaCharacter.java"
# Animation clip documents (cm_*, .omanim 1.2, #155) have no Java fallback either.
check_abi "animation clips" "$HERE/native/kernels/include/cenda/anim_clip.h" CM_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/anim/CendaAnimClip.java"
check_abi "animation graph" "$HERE/native/kernels/include/cenda/anim_graph.h" CG_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/animgraph/CendaAnimGraph.java"
# The .omo model codec (co_*, #167) has no Java fallback either: OMOReader / OMOSerializer throw with this diagnostic.
check_abi "model" "$HERE/native/kernels/include/cenda/model.h" CO_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/format/omo/CendaOmo.java"
# The render passes (cx_*: the sky's atmosphere tables, the tone map) have no Java fallback either:
# SkyRenderer / PostProcessingPipeline construction throws with this diagnostic.
check_abi "render" "$HERE/native/kernels/include/cenda/render.h" CX_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/rendering/CendaRender.java"
# The atmosphere (matm_*, #125: the celestial clock, the sky's curves, the fog block) has no Java fallback either.
check_abi "shader programs" "$HERE/native/kernels/include/mason/program.h" MPR_ABI_VERSION \
          "$HERE/../engine-core/src/main/java/com/openmason/engine/rendering/shaders/MasonPrograms.java"
check_abi "sky" "$HERE/native/kernels/include/mason/sky.h" MSK_ABI_VERSION \
          "$HERE/../engine-core/src/main/java/com/openmason/engine/rendering/sky/SkyRenderer.java"
check_abi "post chain" "$HERE/native/kernels/include/mason/post.h" MPO_ABI_VERSION \
          "$HERE/../engine-core/src/main/java/com/openmason/engine/rendering/postfx/MasonPost.java"
check_abi "atmosphere" "$HERE/native/kernels/include/mason/atmosphere.h" MATM_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/atmosphere/MasonAtmosphere.java"
# Dynamic lights (mlt_*, #131: selection, the light block, point shadows, sun cascades, bounce light).
check_abi "lights" "$HERE/native/kernels/include/mason/lights.h" MLT_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/rendering/lighting/MasonLights.java"
# The frame graph (mfg_*, #132: pass order, the shared scene copies, the state between passes).
check_abi "frame graph" "$HERE/native/kernels/include/mason/frame.h" MFG_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/rendering/frame/FrameGraph.java"
# The GL state guard (mgs_*, #145: what native passes leave changed).
check_abi "GL state guard" "$HERE/native/kernels/include/mason/gl_state.h" MGS_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/rendering/gl/GlStateGuard.java"
# The frame profiler (mfp_*: CPU + GPU scopes over a window of frames).
check_abi "frame profiler" "$HERE/native/kernels/include/mason/profile.h" MFP_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/rendering/frame/FrameProfiler.java"
# The asset registry (mas_*, #133: loading by id, references, dependencies, hot reload).
check_abi "asset registry" "$HERE/native/kernels/include/mason/assets.h" MAS_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/assets/AssetRegistry.java"
# Entity replication (mrp_*, #135: snapshots and deltas per viewer, the client's mirror, interpolation, prediction).
check_abi "replication" "$HERE/native/kernels/include/mason/replication.h" MRP_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/replication/MasonReplication.java"
# Networking (mnt_*, #221: connections, frames, queues, limits, compressed blobs).
check_abi "networking" "$HERE/native/kernels/include/mason/net.h" MNT_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/net/MasonNet.java"
# Settings (mst_*, #138: typed values with defaults and ranges, the JSON file, what changed).
check_abi "settings" "$HERE/native/kernels/include/mason/settings.h" MST_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/settings/SettingsStore.java"
# Compute kernels (mcp_*), the VRAM policy (mvr_*), and the GPU particles' kernels (mpg_*).
check_abi "compute kernels" "$HERE/native/kernels/include/mason/compute.h" MCP_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/rendering/compute/ComputeKernel.java"
check_abi "VRAM policy" "$HERE/native/kernels/include/mason/vram.h" MVR_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/vram/VramPolicy.java"
# The terrain pass (mtr_*, #145: regions, the cube pass, LOD nodes, their draw calls).
check_abi "terrain" "$HERE/native/kernels/include/mason/terrain.h" MTR_ABI_VERSION \
  "$HERE/../engine-voxel/src/main/java/com/openmason/engine/voxel/terrain/MasonTerrain.java"
# The shadow passes (msd_*, #192: the sun map and point-light faces, terrain and casters).
check_abi "shadow passes" "$HERE/native/kernels/include/mason/shadow.h" MSD_ABI_VERSION \
  "$HERE/../engine-voxel/src/main/java/com/openmason/engine/voxel/terrain/ShadowPass.java"
# Model drawing (mmd_*, #184: meshes, draw plans, palette remaps, the lit / flat / wireframe pass, thumbnail targets).
check_abi "model drawing" "$HERE/native/kernels/include/mason/model_draw.h" MMD_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/rendering/model/draw/ModelDraw.java"
# Model loading (mml_*, #196: from an .omo document to a model ready to draw).
check_abi "model loading" "$HERE/native/kernels/include/mason/model_load.h" MML_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/entity/model/NativeModelLoad.java"
# Debug draw (mdd_*, #188: lines, boxes, spheres, frusta and wire models).
check_abi "debug draw" "$HERE/native/kernels/include/mason/debug_draw.h" MDD_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/rendering/debug/DebugDraw.java"
# Volume inputs (mvi_*, #185: noise volumes, streamed maps, column caches).
check_abi "volume inputs" "$HERE/native/kernels/include/mason/volume_inputs.h" MVI_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/rendering/volume/VolumeInputs.java"
# Tile arrays (mta_*, #189: block face images -> texture-array layers and the table that says which face has which).
check_abi "tile array" "$HERE/native/kernels/include/mason/tile_array.h" MTA_ABI_VERSION \
  "$HERE/../engine-voxel/src/main/java/com/openmason/engine/voxel/tiles/BlockTiles.java"
# Block stamps (mbs_*, #219: a block's model as the faces the native mesher places, and the meshes that show one block).
check_abi "block stamps" "$HERE/native/kernels/include/mason/stamp.h" MBS_ABI_VERSION \
  "$HERE/../engine-voxel/src/main/java/com/openmason/engine/voxel/stamp/BlockStamps.java"
check_abi "particles" "$HERE/native/kernels/include/mason/particles.h" MFX_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/rendering/particles/wire/ParticleApi.java"
# Input and the fixed step (mip_*, mfs_*, #221), and the platform layer in its own library (mpl_*).
check_abi "input" "$HERE/native/kernels/include/mason/input.h" MIP_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/input/MasonInput.java"
check_abi "fixed step" "$HERE/native/kernels/include/mason/fixed_step.h" MFS_ABI_VERSION \
  "$HERE/../engine-core/src/main/java/com/openmason/engine/loop/FixedStep.java"
check_abi "platform" "$HERE/native/platform/include/mason/platform.h" MPL_ABI_VERSION \
  "$HERE/../engine-platform/src/main/java/com/openmason/engine/platform/MasonPlatform.java"

echo "[cenda] kernels ready: $LIB"
