#version 330 core

// Screen-space ambient occlusion (cx_post, OpenMason #127), at half resolution: horizon-based
// (HBAO-style) from the scene depth alone. Normals are rebuilt from the depth, each side taking
// the neighbour nearer in depth so silhouettes do not bend them. Writes r = visibility (1 = open),
// g = view distance, for the depth-aware blur and upsample.

in vec2 vUv;

out vec4 fragColor;

uniform float radius;      // world units the search reaches
uniform float projScale;   // full-resolution pixels a world unit spans at distance 1
uniform float bias;        // cosine a horizon must rise above the surface to count
uniform int directions;
uniform int steps;
uniform float noiseOffset; // per frame
uniform vec2 fade;         // view distances where AO starts and stops fading

#include "/shaders/postfx/ao_common.glsl"

// Jimenez's interleaved gradient noise.
float gradientNoise(vec2 p) {
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

vec3 nearerSide(vec3 centre, vec3 a, vec3 b, int at, int size) {
    // a = the neighbour on the negative side, b = on the positive side; returns a forward difference. At the
    // screen's edge only one of them exists.
    if (at <= 0) return b - centre;
    if (at >= size - 1) return centre - a;
    return abs(b.z - centre.z) < abs(centre.z - a.z) ? b - centre : centre - a;
}

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy) * 2;
    vec3 centre = aoViewPosition(p);
    float distance = -centre.z;
    if (distance >= AO_SKY_DEPTH * 0.5 || distance >= fade.y) {
        fragColor = vec4(1.0, distance, 0.0, 1.0);
        return;
    }
    vec3 dx = nearerSide(centre, aoViewPosition(p - ivec2(1, 0)), aoViewPosition(p + ivec2(1, 0)), p.x, fullSize.x);
    vec3 dy = nearerSide(centre, aoViewPosition(p - ivec2(0, 1)), aoViewPosition(p + ivec2(0, 1)), p.y, fullSize.y);
    vec3 normal = normalize(cross(dx, dy));
    if (dot(normal, centre) > 0.0) normal = -normal;  // face the eye

    float radiusPx = min(radius * projScale / distance, 0.25 * float(fullSize.y));
    if (radiusPx < 1.0) {
        fragColor = vec4(1.0, distance, 0.0, 1.0);
        return;
    }

    float noise = gradientNoise(gl_FragCoord.xy + noiseOffset);
    float jitter = gradientNoise(gl_FragCoord.yx * 1.37 + noiseOffset * 0.618);
    float radius2 = radius * radius;
    float occlusion = 0.0;
    const float TAU = 6.28318530718;
    for (int i = 0; i < directions; i++) {
        float angle = (float(i) + noise) * TAU / float(directions);
        vec2 dir = vec2(cos(angle), sin(angle));
        for (int j = 0; j < steps; j++) {
            float along = max((float(j) + jitter) / float(steps) * radiusPx, 1.0);
            vec3 tap = aoViewPosition(p + ivec2(round(dir * along)));
            vec3 v = tap - centre;
            float vv = dot(v, v);
            float falloff = clamp(1.0 - vv / radius2, 0.0, 1.0);
            occlusion += clamp(dot(normal, v) * inversesqrt(max(vv, 1e-6)) - bias, 0.0, 1.0) * falloff;
        }
    }
    // Half the directions face away from any occluder on open ground, so a fully enclosed point
    // sums to about half the samples: x 2 (as NVIDIA's HBAO) makes that full occlusion.
    occlusion = clamp(2.0 * occlusion / (float(directions * steps) * (1.0 - bias)), 0.0, 1.0);
    occlusion *= 1.0 - smoothstep(fade.x, fade.y, distance);
    fragColor = vec4(1.0 - occlusion, distance, 0.0, 1.0);
}
