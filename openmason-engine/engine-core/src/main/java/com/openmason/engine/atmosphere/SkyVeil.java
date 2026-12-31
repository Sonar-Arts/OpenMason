package com.openmason.engine.atmosphere;

import com.openmason.engine.abi.AtmosphereAbi.matm_sky_veil;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * What stands between the sky and the eye this frame, the host's weather and where the eye is: the Java mirror of
 * {@code matm_sky_veil} ({@code mason/atmosphere.h}). See {@link SkyState#veiled}.
 *
 * @param overcast   0..1: how much cloud hides the sun: dims the afterglow, the Earth's shadow and the aureole
 * @param greying    0..1: how far the sky's colours move toward the overcast's grey
 * @param grey       that grey, for a colour of luminance 1 (r, g, b)
 * @param luminance  the weights that measure a colour's luminance
 * @param aureole    0..1: how much of the painted aureole round the sun is drawn
 * @param seaHorizon {@link SkyModel#seaHorizon}: the aureole fades as the sun sinks below it
 */
public record SkyVeil(float overcast, float greying, float[] grey, float[] luminance, float aureole,
                      float seaHorizon) {

    /** {@code sizeof(matm_sky_veil)}. */
    static final long BYTES = matm_sky_veil.BYTES;

    void writeTo(MemorySegment out) {
        matm_sky_veil.set_overcast(out, overcast);
        matm_sky_veil.set_greying(out, greying);
        for (int i = 0; i < 3; i++) {
            matm_sky_veil.set_grey(out, i, grey[i]);
            matm_sky_veil.set_luminance(out, i, luminance[i]);
        }
        matm_sky_veil.set_aureole(out, aureole);
        matm_sky_veil.set_sea_horizon(out, seaHorizon);
    }
}
