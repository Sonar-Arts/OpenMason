// Guarded: an opaque shader includes it once.
#ifndef MASON_AMBIENT_OUT_GLSL
#define MASON_AMBIENT_OUT_GLSL
// The post stack's ambient capture (cx_post, OpenMason #127): an opaque shader that wants
// screen-space ambient occlusion writes, besides its colour (location 0), the part of that colour
// ambient light contributed, as it reaches the screen (after the host's fog), in the scene's
// working space. The tag (alpha) is the fragment's view distance, so the pass can tell whether a
// later draw covered the pixel. While the host's capture is off, location 1 is not a draw buffer
// and the write is dropped.
//
//     layout(location = 0) out vec4 fragColor;   // give the colour its location too
//     (include /shaders/postfx/ambient_out.glsl here)
//     ...
//     fragColor = vec4(lit, alpha);
//     masonWriteAmbient(albedo * ambientLight * fogTransmittance);

layout(location = 1) out vec4 masonAmbientOut;

void masonWriteAmbient(vec3 ambientShare) {
    masonAmbientOut = vec4(max(ambientShare, vec3(0.0)), 1.0 / gl_FragCoord.w);
}

#endif // MASON_AMBIENT_OUT_GLSL
