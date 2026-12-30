package com.openmason.engine.rendering.sky;

import com.openmason.engine.atmosphere.CelestialState;
import com.openmason.engine.atmosphere.SkyState;

/**
 * One frame's sky, as {@link SkyRenderer} draws it.
 *
 * @param sky          the frame's light, {@linkplain SkyState#veiled veiled} by its weather
 * @param celestial    the same moment's sun, moon and pole
 * @param time         seconds, any origin: the stars' twinkle
 * @param viewAltitude the eye's height above the planet's surface, km
 * @param aureole      0..1: how much of the painted aureole round the sun is drawn (0 with bloom off)
 */
public record SkyParams(SkyState sky, CelestialState celestial, float time, float viewAltitude, float aureole) {

    public static SkyParams of(SkyState sky, CelestialState celestial, float time, float viewAltitude, float aureole) {
        return new SkyParams(sky, celestial, time, viewAltitude, aureole);
    }
}
