#version 330 core
layout (location = 0) in vec3 aPosUVZ;  // x,y = display UV [0..1], z = NDC depth (0.0 for 2D, real 3D depth for 3D stickers)
layout (location = 1) in vec2 aTexUV;   // Sprite texture UV in [0..1]
layout (location = 2) in vec4 aTint;    // RGBA tint + opacity

out vec2 vTexUV;
out vec2 vScreenUV;
out vec4 vTint;

void main() {
    vec2 ndc = vec2(aPosUVZ.x * 2.0 - 1.0, 1.0 - aPosUVZ.y * 2.0);
    gl_Position = vec4(ndc, aPosUVZ.z, 1.0);
    vTexUV = aTexUV;
    vScreenUV = aPosUVZ.xy;
    vTint = aTint;
}
