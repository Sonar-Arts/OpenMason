#version 330 core
// One pass of a column cache (mvi_columns_*, mason/volume_inputs.h): the host's column, resolved once per texel
// of grids that lie side by side in the targets. The host's module takes the place of the marked line and defines
//   void volColumn(vec2 xz, ivec2 texel, out vec4 c0, out vec4 c1, out vec4 c2, out vec4 c3)
//     xz     the column, render space blocks
//     texel  where it goes in the targets: an earlier pass' values for the same column are at that texel of its
//            targets, which the module samples on the units the cache was given
//     c0..   the pass' targets in order; what has no target may stay unwritten
layout(location = 0) out vec4 volColumn0;
layout(location = 1) out vec4 volColumn1;
layout(location = 2) out vec4 volColumn2;
layout(location = 3) out vec4 volColumn3;

uniform vec3 uVolColumnGrid[4];   // xz of texel (0, 0)'s corner, blocks per texel
uniform int uVolColumnTexels;     // a side of every grid

// @volume-module

void main() {
    ivec2 texel = ivec2(gl_FragCoord.xy);
    int grid = texel.x / uVolColumnTexels;
    vec2 local = vec2(float(texel.x - grid * uVolColumnTexels), float(texel.y)) + 0.5;
    volColumn(uVolColumnGrid[grid].xy + local * uVolColumnGrid[grid].z, texel,
              volColumn0, volColumn1, volColumn2, volColumn3);
}
