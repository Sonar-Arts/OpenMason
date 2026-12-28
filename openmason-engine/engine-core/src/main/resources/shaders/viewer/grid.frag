#version 330 core

in vec3 nearPoint;
in vec3 farPoint;
in mat4 fragView;
in mat4 fragProj;

uniform float uGridScale;
uniform float uLineWidthPx;
uniform float uFadeDistance;
uniform float uMaxDistance;
uniform vec3 uMinorColor;
uniform vec3 uMajorColor;
uniform vec3 uAxisXColor;
uniform vec3 uAxisZColor;
uniform vec3 uFogColor;

out vec4 FragColor;

// A grid level starts fading out once its cells shrink below this many pixels
const float MIN_PIXELS_PER_CELL = 4.0;

// Compute depth for proper depth testing
float computeDepth(vec3 pos) {
    vec4 clipSpacePos = fragProj * fragView * vec4(pos, 1.0);
    float ndcDepth = clipSpacePos.z / clipSpacePos.w;
    // Convert NDC depth to [0, 1] for gl_FragDepth
    return (ndcDepth + 1.0) / 2.0;
}

float log10(float x) {
    return log(x) / log(10.0);
}

// Anti-aliased coverage of a line whose center is distPx pixels away
float lineAA(float distPx, float widthPx) {
    return 1.0 - smoothstep(widthPx * 0.5, widthPx * 0.5 + 1.0, distPx);
}

// Coverage of grid lines for one cell size; dudv is world units per pixel
float gridAlpha(vec2 uv, float cellSize, vec2 dudv, float widthPx) {
    vec2 dist = abs(mod(uv + 0.5 * cellSize, cellSize) - 0.5 * cellSize) / dudv;
    return lineAA(min(dist.x, dist.y), widthPx);
}

void main() {
    // Compute intersection with ground plane (y = 0)
    float t = -nearPoint.y / (farPoint.y - nearPoint.y);

    // Discard if ray doesn't intersect the ground plane (looking up/down too much)
    if (t < 0.0) {
        discard;
    }

    vec3 fragPos3D = nearPoint + t * (farPoint - nearPoint);

    // Clamp depth to valid range instead of discarding
    // This allows the grid to extend beyond the far plane
    gl_FragDepth = clamp(computeDepth(fragPos3D), 0.0, 1.0);

    vec2 uv = fragPos3D.xz;
    vec2 dudv = max(fwidth(uv), vec2(1e-6)); // world units per pixel

    // Continuous LOD: pick the power-of-ten cell size that keeps cells at
    // least MIN_PIXELS_PER_CELL wide, blending smoothly between levels so
    // the grid subdivides on zoom-in and merges on zoom-out at any scale
    float lod = max(0.0, log10(length(dudv) * MIN_PIXELS_PER_CELL / uGridScale) + 1.0);
    float lodFade = fract(lod);
    float lod0 = uGridScale * pow(10.0, floor(lod)); // finest visible level
    float lod1 = lod0 * 10.0;
    float lod2 = lod1 * 10.0;

    float a0 = gridAlpha(uv, lod0, dudv, uLineWidthPx);
    float a1 = gridAlpha(uv, lod1, dudv, uLineWidthPx);
    float a2 = gridAlpha(uv, lod2, dudv, uLineWidthPx);

    // Major lines stay solid; the finest level fades out as levels merge
    vec4 color;
    if (a2 > 0.0) {
        color = vec4(uMajorColor, a2);
    } else if (a1 > 0.0) {
        color = vec4(mix(uMajorColor, uMinorColor, lodFade), a1);
    } else {
        color = vec4(uMinorColor, a0 * (1.0 - lodFade));
    }

    // Axis lines on top: slightly wider, anti-aliased in screen space
    float axisWidthPx = uLineWidthPx + 1.0;
    float xAxis = lineAA(abs(uv.y) / dudv.y, axisWidthPx); // X axis runs along z = 0
    float zAxis = lineAA(abs(uv.x) / dudv.x, axisWidthPx); // Z axis runs along x = 0
    color.rgb = mix(color.rgb, uAxisZColor, zAxis);
    color.a = max(color.a, zAxis);
    color.rgb = mix(color.rgb, uAxisXColor, xAxis);
    color.a = max(color.a, xAxis);

    // Fade relative to the camera (nearPoint sits on the near plane, which
    // is close enough) so the grid stays visible wherever the camera goes
    float viewDist = distance(fragPos3D, nearPoint);
    color.a *= 1.0 - smoothstep(uFadeDistance, uMaxDistance, viewDist);

    if (color.a <= 0.001) {
        discard;
    }

    // Atmospheric fog toward the horizon, matched to the viewport background
    float fogFactor = smoothstep(uFadeDistance * 0.6, uMaxDistance, viewDist);
    color.rgb = mix(color.rgb, uFogColor, fogFactor);

    FragColor = color;
}
