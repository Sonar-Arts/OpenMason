#version 330 core
// Debug lines (mason/debug_draw.h): each is a quad over the pixels GL_LINES of its width would cover.
layout (location = 0) in vec3 aFrom;
layout (location = 1) in vec3 aTo;
layout (location = 2) in vec4 aColor;
layout (location = 3) in float aWidth; // pixels; negative: shows through everything

uniform mat4 u_viewProjection;
uniform vec2 u_viewport; // pixels

flat out vec4 v_color;

void main() {
    v_color = aColor;
    vec4 from = u_viewProjection * vec4(aFrom, 1.0);
    vec4 to = u_viewProjection * vec4(aTo, 1.0);

    // Cut at the near plane, or an end behind the eye would turn up on the other side of the screen.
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

    // Wide along the axis the line runs less far on, as GL widens lines; a point is a square.
    vec2 run = abs(to.xy / to.w - from.xy / from.w) * u_viewport;
    vec2 side = run.x >= run.y ? vec2(0.0, 1.0) : vec2(1.0, 0.0);
    vec2 corner = vec2(gl_VertexID >> 1, gl_VertexID & 1) * 2.0 - 1.0;
    vec2 offset = side * corner.y;
    if (aFrom == aTo) offset = corner;

    gl_Position = gl_VertexID < 2 ? from : to;
    gl_Position.xy += offset * abs(aWidth) / u_viewport * gl_Position.w;
    if (aWidth < 0.0) gl_Position.z = -0.99999 * gl_Position.w; // in front of all there is
}
