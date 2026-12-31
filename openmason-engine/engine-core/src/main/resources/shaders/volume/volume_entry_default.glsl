// volEntry for a medium that is the slab alone (volume_common.glsl): the default entry module
// of the volumetrics pass's temporal and composite stages, and what a module with no layers of
// its own includes.
float volEntry(float y, float dirY) {
    // The slab sinks away from the eye (uVolLightSlab.w): against it, the ray climbs this much more, times t * t.
    float bend = uVolLightSlab.w * (1.0 - dirY * dirY);
    if (y < uVolLightSlab.x) {
        float up = uVolLightSlab.x - y, s = dirY + sqrt(dirY * dirY + 4.0 * bend * up);
        return s > 1e-5 ? min(2.0 * up / s, VOL_NO_ENTRY) : VOL_NO_ENTRY;
    }
    if (y <= uVolLightSlab.y) return 0.0;
    float down = y - uVolLightSlab.y, root = dirY * dirY - 4.0 * bend * down;
    return dirY < -1e-5 && root >= 0.0 ? 2.0 * down / (sqrt(root) - dirY) : VOL_NO_ENTRY;
}
