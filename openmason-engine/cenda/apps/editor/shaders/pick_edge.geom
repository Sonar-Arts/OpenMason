#version 330 core
// The sides of a triangle that are edges of its face, not the diagonals it was cut along.
layout (triangles) in;
layout (line_strip, max_vertices = 6) out;

uniform isamplerBuffer u_triangles;
uniform int u_firstTriangle;

flat out int gNumber;

void main() {
    ivec4 t = texelFetch(u_triangles, u_firstTriangle + gl_PrimitiveIDIn);
    for (int side = 0; side < 3; side++) {
        int edge = t[side + 1];
        if (edge < 0) continue;
        gNumber = edge;
        gl_Position = gl_in[side].gl_Position;
        EmitVertex();
        gNumber = edge;
        gl_Position = gl_in[(side + 1) % 3].gl_Position;
        EmitVertex();
        EndPrimitive();
    }
}
