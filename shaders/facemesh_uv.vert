#version 330 core
layout (location = 0) in vec3 aPosUVZ;  // x,y = display UV [0..1], z = mapped NDC depth [-0.95..+0.95] (smaller = closer)
layout (location = 1) in vec2 aCanonUV; // Static MediaPipe canonical face UV [0..1]
layout (location = 2) in float aFacing; // 3D surface facing factor [0..1] (0 = side/back-facing, 1 = facing camera)

out vec2 vCanonUV;
out vec2 vScreenUV;
out float vFacing;

void main() {
    vec2 ndc = vec2(aPosUVZ.x * 2.0 - 1.0, 1.0 - aPosUVZ.y * 2.0);
    gl_Position = vec4(ndc, aPosUVZ.z, 1.0);
    vCanonUV = aCanonUV;
    vScreenUV = aPosUVZ.xy;
    vFacing = aFacing;
}
