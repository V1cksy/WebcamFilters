#version 330 core
layout (location = 0) in vec3 aPosUVZ; // x,y = display UV [0..1], z = NDC depth [-0.95..+0.95]
layout (location = 1) in vec4 aColor;  // RGBA material color (translucent glass, rose-gold metal rim, temple arm)
layout (location = 2) in vec2 aLocal;  // Local lens UV [-1..+1] for glass specular reflection

out vec4 vColor;
out vec2 vLocal;
out vec2 vScreenUV;

void main() {
    vec2 ndc = vec2(aPosUVZ.x * 2.0 - 1.0, 1.0 - aPosUVZ.y * 2.0);
    gl_Position = vec4(ndc, aPosUVZ.z, 1.0);
    vColor = aColor;
    vLocal = aLocal;
    vScreenUV = aPosUVZ.xy;
}
