#version 330 core
// One screen-wide quad per mesh edge or tool segment. The endpoints are fetched, so a move only uploads positions.
uniform mat4 u_viewProjection;
uniform vec2 u_viewport;
uniform float u_width;
uniform bool u_tool;
uniform bool u_single;
uniform bool u_direct;
uniform int u_first;
uniform int u_number;
uniform int u_numberCount;
uniform int u_vertexCount;
uniform int u_edgeCount;

uniform samplerBuffer u_positions;  // rgba32f, one texel per vertex
uniform isamplerBuffer u_edges;     // two vertex numbers per edge
uniform isamplerBuffer u_numbers;   // edge numbers for an indirect draw
uniform samplerBuffer u_toolLines;  // two rgba32f texels per segment

flat out float v_shown;

void main() {
    v_shown = 1.0;
    vec3 aPos, bPos;
    if (u_tool) {
        aPos = texelFetch(u_toolLines, gl_InstanceID * 2).xyz;
        bPos = texelFetch(u_toolLines, gl_InstanceID * 2 + 1).xyz;
    } else {
        int edge = gl_InstanceID;
        if (u_single) {
            edge = u_number;
        } else if (u_direct) {
            edge = u_first + gl_InstanceID;
        } else {
            int at = u_first + gl_InstanceID;
            if (at < 0 || at >= u_numberCount) {
                gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
                return;
            }
            edge = texelFetch(u_numbers, at).r;
        }
        if (edge < 0 || edge >= u_edgeCount) {
            gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
            return;
        }
        int a = texelFetch(u_edges, edge * 2).r;
        int b = texelFetch(u_edges, edge * 2 + 1).r;
        if (a < 0 || a >= u_vertexCount || b < 0 || b >= u_vertexCount) {
            gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
            return;
        }
        aPos = texelFetch(u_positions, a).xyz;
        bPos = texelFetch(u_positions, b).xyz;
    }

    vec4 from = u_viewProjection * vec4(aPos, 1.0);
    vec4 to = u_viewProjection * vec4(bPos, 1.0);

    // Cut at the near plane, as the engine's debug-line shader does.
    float fromInside = from.z + from.w;
    float toInside = to.z + to.w;
    if (fromInside < 0.0 && toInside < 0.0) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    if (fromInside < 0.0) {
        from = mix(from, to, fromInside / (fromInside - toInside));
    } else if (toInside < 0.0) {
        to = mix(to, from, toInside / (toInside - fromInside));
    }

    // Widen along the axis on which the line runs less far, in pixels.
    vec2 run = abs(to.xy / to.w - from.xy / from.w) * u_viewport;
    // Of a dense mesh the lines would hide the model: what is only a few pixels long fades.
    if (u_direct && !u_tool) v_shown = smoothstep(2.0, 12.0, length(run) * 0.5);
    vec2 side = run.x >= run.y ? vec2(0.0, 1.0) : vec2(1.0, 0.0);
    vec2 corner = vec2(float(gl_VertexID >> 1), float(gl_VertexID & 1)) * 2.0 - 1.0;
    vec2 offset = side * corner.y;
    if (aPos == bPos) offset = corner;

    gl_Position = gl_VertexID < 2 ? from : to;
    gl_Position.xy += offset * abs(u_width) / u_viewport * gl_Position.w;
    if (u_tool) gl_Position.z = -0.99999 * gl_Position.w;
}
