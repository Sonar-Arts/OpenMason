#version 330 core
// Triangles for translucent face highlights. TRI_INDICES have already been changed to vertex numbers on the CPU.
uniform mat4 u_viewProjection;
uniform bool u_selectedTriangles;
uniform int u_firstTriangle;
uniform int u_triangleNumberCount;
uniform int u_triangleCount;
uniform int u_vertexCount;

uniform samplerBuffer u_positions;
uniform isamplerBuffer u_triangles;         // three vertex numbers per triangle
uniform isamplerBuffer u_triangleNumbers;   // triangle numbers for a selected-face draw

flat out float v_shown;

void main() {
    v_shown = 1.0;
    int triangle;
    if (u_selectedTriangles) {
        if (gl_InstanceID >= u_triangleNumberCount) {
            gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
            return;
        }
        triangle = texelFetch(u_triangleNumbers, gl_InstanceID).r;
    } else {
        triangle = u_firstTriangle + gl_InstanceID;
    }
    if (triangle < 0 || triangle >= u_triangleCount) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    int vertex = texelFetch(u_triangles, triangle * 3 + gl_VertexID).r;
    if (vertex < 0 || vertex >= u_vertexCount) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    vec3 p = texelFetch(u_positions, vertex).xyz;
    gl_Position = u_viewProjection * vec4(p, 1.0);
}
