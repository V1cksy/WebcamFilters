#version 330 core
layout (location = 0) in vec3 aPosUVZ;    // x,y = display UV [0..1], z = mapped NDC depth (smaller = closer)
layout (location = 1) in vec2 aStrokeUV;  // x = t along lash line [0..1], y = across [-1..+1]
layout (location = 2) in float aVis;      // Smooth 3D visibility fade [0..1] for far eye during steep profile

out vec2 vStrokeUV;
out vec2 vScreenUV;
out float vVis;

void main() {
    vec2 ndc = vec2(aPosUVZ.x * 2.0 - 1.0, 1.0 - aPosUVZ.y * 2.0);
    gl_Position = vec4(ndc, aPosUVZ.z, 1.0);
    vStrokeUV = aStrokeUV;
    vScreenUV = aPosUVZ.xy;
    vVis = aVis;
}
