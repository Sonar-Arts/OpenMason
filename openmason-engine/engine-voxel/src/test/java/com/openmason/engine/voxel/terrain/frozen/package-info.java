/**
 * The Java terrain renderer as it was before the native pass (OpenMason #145): region arenas, mesh handles, the staging
 * ring, the multi-draw, and Stonebreak's cube renderer over them ({@code ChunkRegionRenderer}, {@code CubeVisibility}).
 * The parity tests hold {@code mason/terrain.h} against it. Never edit it to make a test pass.
 *
 * <p>{@link com.openmason.engine.voxel.terrain.frozen.MmsGpuCuller} and
 * {@link com.openmason.engine.voxel.terrain.frozen.MmsHiZPyramid} bind the live native culler ({@code mason/cull.h}); the
 * Hi-Z tests here drive it over the old regions.
 */
package com.openmason.engine.voxel.terrain.frozen;
