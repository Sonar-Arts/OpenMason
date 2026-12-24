/**
 * The terrain pass: the binding of the native renderer ({@code mason/terrain.h}, {@code mtr_*}) that holds a voxel
 * world's meshes on the GPU and issues their draw calls. {@link com.openmason.engine.voxel.terrain.MasonTerrain} is the
 * context; {@link com.openmason.engine.voxel.terrain.TerrainCubes} the near world,
 * {@link com.openmason.engine.voxel.terrain.TerrainNodes} the octree LOD,
 * {@link com.openmason.engine.voxel.terrain.TerrainMeshes} meshes the host builds itself.
 */
package com.openmason.engine.voxel.terrain;
