#version 330 core

// FXAA (cx_post, OpenMason #127): Timothy Lottes' FXAA 3.11 "quality" algorithm on the display
// image. The source is the tone-mapped frame with its luma in alpha (tonemap.frag writeLuma). Per
// pixel: skip where the local contrast is low; otherwise find the edge's orientation, walk along
// it both ways until the luma leaves the edge's average (searchSteps steps of stepSizes), and
// sample across the edge by how far this pixel is from the nearer end; a sub-pixel term blends
// single-pixel features (thin geometry, cutout foliage).

in vec2 vUv;

out vec4 fragColor;

uniform sampler2D source;
uniform vec2 texel;              // 1 / the source's size
uniform float subpixel;          // 0..1
uniform float edgeThreshold;     // contrast needed, relative to the local maximum
uniform float edgeThresholdMin;  // contrast needed in the dark
uniform int searchSteps;         // <= 12
uniform float stepSizes[12];

float lumaAt(vec2 uv) {
    return textureLod(source, uv, 0.0).a;
}

void main() {
    vec4 centreSample = textureLod(source, vUv, 0.0);
    float lumaC = centreSample.a;
    float lumaD = lumaAt(vUv + vec2(0.0, -texel.y));
    float lumaU = lumaAt(vUv + vec2(0.0, texel.y));
    float lumaL = lumaAt(vUv + vec2(-texel.x, 0.0));
    float lumaR = lumaAt(vUv + vec2(texel.x, 0.0));

    float lumaMin = min(lumaC, min(min(lumaD, lumaU), min(lumaL, lumaR)));
    float lumaMax = max(lumaC, max(max(lumaD, lumaU), max(lumaL, lumaR)));
    float range = lumaMax - lumaMin;
    if (range < max(edgeThresholdMin, lumaMax * edgeThreshold)) {
        fragColor = vec4(centreSample.rgb, 1.0);
        return;
    }

    float lumaDL = lumaAt(vUv + vec2(-texel.x, -texel.y));
    float lumaUR = lumaAt(vUv + vec2(texel.x, texel.y));
    float lumaUL = lumaAt(vUv + vec2(-texel.x, texel.y));
    float lumaDR = lumaAt(vUv + vec2(texel.x, -texel.y));

    float lumaDU = lumaD + lumaU;
    float lumaLR = lumaL + lumaR;
    float lumaLeftCorners = lumaDL + lumaUL;
    float lumaDownCorners = lumaDL + lumaDR;
    float lumaRightCorners = lumaDR + lumaUR;
    float lumaUpCorners = lumaUR + lumaUL;

    float edgeHorizontal = abs(-2.0 * lumaL + lumaLeftCorners) + abs(-2.0 * lumaC + lumaDU) * 2.0
            + abs(-2.0 * lumaR + lumaRightCorners);
    float edgeVertical = abs(-2.0 * lumaU + lumaUpCorners) + abs(-2.0 * lumaC + lumaLR) * 2.0
            + abs(-2.0 * lumaD + lumaDownCorners);
    bool horizontal = edgeHorizontal >= edgeVertical;

    // The side of the edge with the steeper gradient.
    float luma1 = horizontal ? lumaD : lumaL;
    float luma2 = horizontal ? lumaU : lumaR;
    float gradient1 = luma1 - lumaC;
    float gradient2 = luma2 - lumaC;
    bool steepest1 = abs(gradient1) >= abs(gradient2);
    float gradientScaled = 0.25 * max(abs(gradient1), abs(gradient2));

    float stepLength = horizontal ? texel.y : texel.x;
    float lumaLocalAverage;
    if (steepest1) {
        stepLength = -stepLength;
        lumaLocalAverage = 0.5 * (luma1 + lumaC);
    } else {
        lumaLocalAverage = 0.5 * (luma2 + lumaC);
    }

    // Walk along the edge, half a pixel onto it.
    vec2 uvEdge = vUv;
    if (horizontal) {
        uvEdge.y += stepLength * 0.5;
    } else {
        uvEdge.x += stepLength * 0.5;
    }
    vec2 offset = horizontal ? vec2(texel.x, 0.0) : vec2(0.0, texel.y);
    vec2 uv1 = uvEdge - offset * stepSizes[0];
    vec2 uv2 = uvEdge + offset * stepSizes[0];
    float lumaEnd1 = lumaAt(uv1) - lumaLocalAverage;
    float lumaEnd2 = lumaAt(uv2) - lumaLocalAverage;
    bool reached1 = abs(lumaEnd1) >= gradientScaled;
    bool reached2 = abs(lumaEnd2) >= gradientScaled;
    for (int i = 1; i < searchSteps && !(reached1 && reached2); i++) {
        if (!reached1) {
            uv1 -= offset * stepSizes[i];
            lumaEnd1 = lumaAt(uv1) - lumaLocalAverage;
            reached1 = abs(lumaEnd1) >= gradientScaled;
        }
        if (!reached2) {
            uv2 += offset * stepSizes[i];
            lumaEnd2 = lumaAt(uv2) - lumaLocalAverage;
            reached2 = abs(lumaEnd2) >= gradientScaled;
        }
    }

    float distance1 = horizontal ? vUv.x - uv1.x : vUv.y - uv1.y;
    float distance2 = horizontal ? uv2.x - vUv.x : uv2.y - vUv.y;
    bool direction1 = distance1 < distance2;
    float distanceFinal = min(distance1, distance2);
    float edgeLength = distance1 + distance2;
    float pixelOffset = -distanceFinal / edgeLength + 0.5;
    bool centreSmaller = lumaC < lumaLocalAverage;
    bool correctVariation = ((direction1 ? lumaEnd1 : lumaEnd2) < 0.0) != centreSmaller;
    float finalOffset = correctVariation ? pixelOffset : 0.0;

    // Sub-pixel aliasing: how far the centre stands out from its 3x3 neighbourhood.
    float lumaAverage = (1.0 / 12.0) * (2.0 * (lumaDU + lumaLR) + lumaLeftCorners + lumaRightCorners);
    float sub1 = clamp(abs(lumaAverage - lumaC) / range, 0.0, 1.0);
    float sub2 = (-2.0 * sub1 + 3.0) * sub1 * sub1;
    finalOffset = max(finalOffset, sub2 * sub2 * subpixel);

    vec2 uvFinal = vUv;
    if (horizontal) {
        uvFinal.y += finalOffset * stepLength;
    } else {
        uvFinal.x += finalOffset * stepLength;
    }
    fragColor = vec4(textureLod(source, uvFinal, 0.0).rgb, 1.0);
}
