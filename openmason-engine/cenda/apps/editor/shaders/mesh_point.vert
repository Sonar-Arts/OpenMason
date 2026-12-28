#version 330 core
// A vertex, a face middle, or a tool mark. All positions come from buffer textures.
uniform mat4 u_viewProjection;
uniform float u_pointSize;
uniform bool u_tool;
uniform bool u_face;
uniform bool u_single;
uniform bool u_direct;
uniform int u_first;
uniform int u_number;
uniform int u_numberCount;
uniform int u_vertexCount;
uniform int u_faceBound;

uniform samplerBuffer u_positions;
uniform samplerBuffer u_middles;    // rgba32f by face id; alpha marks a live face
uniform isamplerBuffer u_numbers;   // vertex or face numbers for an indirect draw
uniform samplerBuffer u_toolPoints; // one rgba32f texel per tool mark

flat out float v_shown;

void main() {
    v_shown = 1.0;
    gl_PointSize = u_pointSize;
    vec3 p;
    if (u_tool) {
        p = texelFetch(u_toolPoints, gl_InstanceID).xyz;
    } else {
        int number;
        if (u_single) {
            number = u_number;
        } else if (u_direct) {
            number = u_first + gl_InstanceID;
        } else {
            int at = u_first + gl_InstanceID;
            if (at < 0 || at >= u_numberCount) {
                gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
                gl_PointSize = 0.0;
                return;
            }
            number = texelFetch(u_numbers, at).r;
        }
        if (u_face) {
            if (number < 0 || number >= u_faceBound) {
                gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
                gl_PointSize = 0.0;
                return;
            }
            vec4 middle = texelFetch(u_middles, number);
            if (middle.a < 0.5) {
                gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
                gl_PointSize = 0.0;
                return;
            }
            p = middle.xyz;
        } else {
            if (number < 0 || number >= u_vertexCount) {
                gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
                gl_PointSize = 0.0;
                return;
            }
            p = texelFetch(u_positions, number).xyz;
        }
    }
    gl_Position = u_viewProjection * vec4(p, 1.0);
}
