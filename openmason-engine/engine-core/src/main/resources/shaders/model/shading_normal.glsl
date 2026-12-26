// The fragment's side of normal.glsl.
in vec3 vNormal;
in float vSmooth;

// The lighting normal: the interpolated corner normal on smooth corners, the drawn triangle's face normal
// on flat ones; always on the side of the triangle the viewer sees (models draw double-sided).
vec3 modelShadingNormal(vec3 normal, float smoothShade, vec3 worldPos) {
    vec3 face = cross(dFdx(worldPos), dFdy(worldPos));
    if (smoothShade < 0.5) return normalize(face);
    vec3 n = normalize(normal);
    return dot(n, face) < 0.0 ? -n : n;
}
