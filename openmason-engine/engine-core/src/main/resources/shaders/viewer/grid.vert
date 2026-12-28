#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec2 aUV;

uniform mat4 uViewMatrix;
uniform mat4 uProjectionMatrix;

out vec3 nearPoint;
out vec3 farPoint;
out mat4 fragView;
out mat4 fragProj;

// Unproject point from NDC to world space
vec3 unprojectPoint(float x, float y, float z, mat4 view, mat4 projection) {
    mat4 viewInv = inverse(view);
    mat4 projInv = inverse(projection);
    vec4 unprojectedPoint = viewInv * projInv * vec4(x, y, z, 1.0);
    return unprojectedPoint.xyz / unprojectedPoint.w;
}

void main() {
    // Pass through position for full-screen quad
    gl_Position = vec4(aPos.xy, 0.0, 1.0);

    // Compute near and far points in world space
    nearPoint = unprojectPoint(aPos.x, aPos.y, 0.0, uViewMatrix, uProjectionMatrix);
    farPoint = unprojectPoint(aPos.x, aPos.y, 1.0, uViewMatrix, uProjectionMatrix);

    // Pass matrices to fragment shader
    fragView = uViewMatrix;
    fragProj = uProjectionMatrix;
}
