package com.openmason.engine.atmosphere;

import com.openmason.engine.abi.AtmosphereAbi.matm_fog_ground;
import com.openmason.engine.abi.AtmosphereAbi.matm_fog_layer;
import com.openmason.engine.abi.AtmosphereAbi.matm_fog_settings;

import java.lang.foreign.MemorySegment;

/**
 * The fog's look: the Java mirror of {@code matm_fog_settings} ({@code mason/atmosphere.h}, where every field is
 * documented). Data the host owns; the engine's defaults ({@link MasonAtmosphere#fogDefaults()}) have no fog in
 * them. Marshalling only.
 */
public final class FogSettings {

    /** {@code sizeof(matm_fog_settings)}. */
    public static final long BYTES = matm_fog_settings.BYTES;
    /** {@code MATM_FOG_LAYERS}. */
    public static final int LAYERS = 2;

    /** One layer of height fog ({@code matm_fog_layer}): densest at its base, thinning above and below. */
    public static final class Layer {
        public float density;
        public float baseHeight;
        public float falloffAbove;
        public float falloffBelow;
        public float maxOpacity;
    }

    public final Layer[] layers = {new Layer(), new Layer()};
    public final float[] hazeTint = new float[3];
    public float startDistance;
    public final Ground ground = new Ground();

    /** Fog lying on the ground where a {@link FogMap} says ({@code matm_fog_ground}). */
    public static final class Ground {
        /** Extinction per block in the thick of it; 0 = no layer. */
        public float density;
        /** Blocks over the ground it thins out over, and under it. */
        public float depth;
        public float below;
        /** Blocks of it an eye in the thick of it sees at least, whichever way it looks. */
        public float haze;
    }

    /** Writes the struct into {@code out} (at least {@link #BYTES}). */
    public void writeTo(MemorySegment out) {
        for (int i = 0; i < LAYERS; i++) {
            long at = matm_fog_settings.layers + i * matm_fog_layer.BYTES;
            matm_fog_layer.set_density(out, at, layers[i].density);
            matm_fog_layer.set_base_height(out, at, layers[i].baseHeight);
            matm_fog_layer.set_falloff_above(out, at, layers[i].falloffAbove);
            matm_fog_layer.set_falloff_below(out, at, layers[i].falloffBelow);
            matm_fog_layer.set_max_opacity(out, at, layers[i].maxOpacity);
        }
        for (int i = 0; i < 3; i++) matm_fog_settings.set_haze_tint(out, i, hazeTint[i]);
        matm_fog_settings.set_start_distance(out, startDistance);
        long groundAt = matm_fog_settings.ground;
        matm_fog_ground.set_density(out, groundAt, ground.density);
        matm_fog_ground.set_depth(out, groundAt, ground.depth);
        matm_fog_ground.set_below(out, groundAt, ground.below);
        matm_fog_ground.set_haze(out, groundAt, ground.haze);
    }

    /** Reads the struct from {@code in}. */
    public static FogSettings readFrom(MemorySegment in) {
        FogSettings s = new FogSettings();
        for (int i = 0; i < LAYERS; i++) {
            long at = matm_fog_settings.layers + i * matm_fog_layer.BYTES;
            s.layers[i].density = matm_fog_layer.get_density(in, at);
            s.layers[i].baseHeight = matm_fog_layer.get_base_height(in, at);
            s.layers[i].falloffAbove = matm_fog_layer.get_falloff_above(in, at);
            s.layers[i].falloffBelow = matm_fog_layer.get_falloff_below(in, at);
            s.layers[i].maxOpacity = matm_fog_layer.get_max_opacity(in, at);
        }
        for (int i = 0; i < 3; i++) s.hazeTint[i] = matm_fog_settings.get_haze_tint(in, i);
        s.startDistance = matm_fog_settings.get_start_distance(in);
        long groundAt = matm_fog_settings.ground;
        s.ground.density = matm_fog_ground.get_density(in, groundAt);
        s.ground.depth = matm_fog_ground.get_depth(in, groundAt);
        s.ground.below = matm_fog_ground.get_below(in, groundAt);
        s.ground.haze = matm_fog_ground.get_haze(in, groundAt);
        return s;
    }
}
