#version 330 core
layout (location = 0) in vec2 aPosUV; // Display UV in [0..1], top-left origin
layout (location = 1) in vec4 aColor;

out vec4 vColor;

void main() {
    // Map display UV [0..1] (top-left origin) to OpenGL NDC [-1..1] (y=+1 at top)
    vec2 ndc = vec2(aPosUV.x * 2.0 - 1.0, 1.0 - aPosUV.y * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    vColor = aColor;
}
