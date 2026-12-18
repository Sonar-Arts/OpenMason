#version 330 core

// Bloom, one step up the chain (cx_post, OpenMason #127): the smaller level blurred with a 3x3
// tent (a 4-tap box at low quality) and ADDED onto the larger one by the blend state, so each
// level ends as its own light plus everything below it.

in vec2 vUv;

out vec4 fragColor;

uniform sampler2D source;
uniform vec2 sourceTexel;  // 1 / the smaller level's size
uniform float radius;      // the tent's reach in the smaller level's texels
uniform int wideFilter;    // 1: 9-tap tent, 0: 4-tap box

void main() {
    vec2 t = sourceTexel * radius;
    vec3 c;
    if (wideFilter == 0) {
        c = 0.25 * (texture(source, vUv + t * vec2(-0.5, -0.5)).rgb
                + texture(source, vUv + t * vec2(0.5, -0.5)).rgb
                + texture(source, vUv + t * vec2(-0.5, 0.5)).rgb
                + texture(source, vUv + t * vec2(0.5, 0.5)).rgb);
    } else {
        c = texture(source, vUv).rgb * 4.0;
        c += (texture(source, vUv + t * vec2(-1.0, 0.0)).rgb + texture(source, vUv + t * vec2(1.0, 0.0)).rgb
                + texture(source, vUv + t * vec2(0.0, -1.0)).rgb + texture(source, vUv + t * vec2(0.0, 1.0)).rgb)
                * 2.0;
        c += texture(source, vUv + t * vec2(-1.0, -1.0)).rgb + texture(source, vUv + t * vec2(1.0, -1.0)).rgb
                + texture(source, vUv + t * vec2(-1.0, 1.0)).rgb + texture(source, vUv + t * vec2(1.0, 1.0)).rgb;
        c *= 1.0 / 16.0;
    }
    fragColor = vec4(c, 1.0);
}
