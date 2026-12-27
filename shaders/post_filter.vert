#version 330 core
layout (location = 0) in vec2 aPos;
layout (location = 1) in vec2 aTexCoord;

out vec2 vSceneUV;   // Bottom-up [0..1] matching glCopyTexSubImage2D FBO texture directly
out vec2 vDisplayUV; // Top-down [0..1] matching face tracking landmarks & occlusion mask

void main() {
    gl_Position = vec4(aPos, 0.0, 1.0);
    vSceneUV   = aTexCoord;
    vDisplayUV = vec2(aTexCoord.x, 1.0 - aTexCoord.y);
}
