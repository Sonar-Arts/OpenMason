#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec2 aTexCoord;
#include "/shaders/model/skin.glsl"
#include "/shaders/model/normal.glsl"

uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;
uniform float u_skyLight;       // at the model, 0 .. 1
uniform float u_selfGlow;
uniform int u_instanceLights;   // the texel of u_jointPalette the instances' own (sky light, glow) begin at, + 1; 0 = none

out vec2 TexCoord;
out vec3 FragWorldPos;
out float ViewDepth;
flat out vec2 vLight;

void main() {
    vLight = u_instanceLights != 0 ? texelFetch(u_jointPalette, u_instanceLights - 1 + gl_InstanceID).xy
            : vec2(u_skyLight, u_selfGlow);
    mat4 skin = skinMatrix();
    vec4 worldPos = model * skinPosition(skin, morphPosition(aPos));
    FragWorldPos = worldPos.xyz;
    ViewDepth = -(view * worldPos).z;
    gl_Position = projection * view * worldPos;
    TexCoord = aTexCoord;
    vSmooth = modelNormalSmooth();
    vNormal = modelWorldNormal(model, skin);
}
