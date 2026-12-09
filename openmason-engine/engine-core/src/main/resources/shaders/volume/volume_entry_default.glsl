// volEntry for a medium that is the slab alone (volume_common.glsl): the default entry module
// of the volumetrics pass's temporal and composite stages, and what a module with no layers of
// its own includes.
float volEntry(float y, float dirY) {
    if (y < uVolLightSlab.x) return dirY > 1e-5 ? (uVolLightSlab.x - y) / dirY : VOL_NO_ENTRY;
    if (y <= uVolLightSlab.y) return 0.0;
    return dirY < -1e-5 ? (uVolLightSlab.y - y) / dirY : VOL_NO_ENTRY;
}
