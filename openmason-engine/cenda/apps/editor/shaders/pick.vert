#version 330 core
// What is under the cursor (view/pick.hpp): the model as the lit pass places it, in numbers instead of colours.
layout (location = 0) in vec3 aPos;
#include "/shaders/model/skin.glsl"

uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;
uniform isamplerBuffer u_vertices;  // the welded vertex of each corner
uniform float u_pointSize;

flat out int vVertex;

void main() {
    gl_Position = projection * view * model * skinPosition(skinMatrix(), morphPosition(aPos));
    gl_PointSize = u_pointSize;
    vVertex = texelFetch(u_vertices, gl_VertexID).r;
}
