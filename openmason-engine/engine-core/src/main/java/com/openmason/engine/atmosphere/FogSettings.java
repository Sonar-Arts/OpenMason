package com.openmason.engine.atmosphere;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * The fog's look: the Java mirror of {@code matm_fog_settings} ({@code mason/atmosphere.h}, where every field is
 * documented). Data the host owns; the engine's defaults ({@link MasonAtmosphere#fogDefaults()}) have no fog in
 * them. Marshalling only.
 */
public final class FogSettings {

    /** {@code sizeof(matm_fog_settings)}. */
    public static final long BYTES = 72;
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

    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    /** Writes the struct into {@code out} (at least {@link #BYTES}). */
    public void writeTo(MemorySegment out) {
        for (int i = 0; i < LAYERS; i++) {
            long at = 20L * i;
            out.set(F32, at, layers[i].density);
            out.set(F32, at + 4, layers[i].baseHeight);
            out.set(F32, at + 8, layers[i].falloffAbove);
            out.set(F32, at + 12, layers[i].falloffBelow);
            out.set(F32, at + 16, layers[i].maxOpacity);
        }
        for (int i = 0; i < 3; i++) out.set(F32, 40 + i * 4L, hazeTint[i]);
        out.set(F32, 52, startDistance);
        out.set(F32, 56, ground.density);
        out.set(F32, 60, ground.depth);
        out.set(F32, 64, ground.below);
        out.set(F32, 68, ground.haze);
    }

    /** Reads the struct from {@code in}. */
    public static FogSettings readFrom(MemorySegment in) {
        FogSettings s = new FogSettings();
        for (int i = 0; i < LAYERS; i++) {
            long at = 20L * i;
            s.layers[i].density = in.get(F32, at);
            s.layers[i].baseHeight = in.get(F32, at + 4);
            s.layers[i].falloffAbove = in.get(F32, at + 8);
            s.layers[i].falloffBelow = in.get(F32, at + 12);
            s.layers[i].maxOpacity = in.get(F32, at + 16);
        }
        for (int i = 0; i < 3; i++) s.hazeTint[i] = in.get(F32, 40 + i * 4L);
        s.startDistance = in.get(F32, 52);
        s.ground.density = in.get(F32, 56);
        s.ground.depth = in.get(F32, 60);
        s.ground.below = in.get(F32, 64);
        s.ground.haze = in.get(F32, 68);
        return s;
    }
}
