/**
 * Open Mason engine voxel stack (#387): the native cubic voxel world and its binding ({@code voxel.world}: CubeWorld,
 * CubeStore, CubeMesh over Cenda {@code cv_*}), the stamps of its blocks' models ({@code voxel.stamp}), the texture array
 * their faces are drawn from ({@code voxel.tiles}) and the terrain and shadow passes
 * ({@code voxel.terrain}).
 * Builds on {@code openmason.engine.core} only.
 */
module openmason.engine.voxel {

    requires transitive openmason.engine.core;

    requires java.logging;

    exports com.openmason.engine.voxel.stamp;
    exports com.openmason.engine.voxel.terrain;
    exports com.openmason.engine.voxel.tiles;
    exports com.openmason.engine.voxel.world;
}
