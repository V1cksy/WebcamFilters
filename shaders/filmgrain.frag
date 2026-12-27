#version 330 core
in vec2 vUV;

uniform vec2 uResolution;
uniform float uTime;
uniform float uGrainAmount; // ~0.065 for Vintage Film Blush (measured target std=0.0204!), ~0.018 for subtle natural skin texture

out vec4 FragColor;

// Fast, zero-artifact hash for organic 35mm photographic grain
float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// Triangular-distribution (Gaussian-like) pure-luminance silver-halide grain
float triNoise(vec2 p) {
    return (hash12(p) + hash12(p + vec2(37.2, 91.7)) - 1.0);
}

// Rendered with glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR) -> Out = 2.0 * Dest * Src!
// Src = 0.5 leaves pixels untouched; Src = 0.5 + g multiplies Dest by (1.0 + 2.0 * g),
// seamlessly fusing organic 35mm film grain across BOTH skin and makeup/blush/freckles!
void main() {
    // 20 FPS vintage film shutter cadence for authentic 35mm cinema texture
    float frameSeed = floor(uTime * 20.0) * 13.37;
    vec2 px = vUV * uResolution;

    // Combine 68% fine 1px silver grain + 32% softly clumped 1.7px organic emulsion grain
    float fine = triNoise(floor(px) + vec2(frameSeed, frameSeed * 0.71));
    float clump = triNoise(floor(px * 0.58) + vec2(frameSeed * 1.31, frameSeed * 0.43));
    float g = (fine * 0.68 + clump * 0.32) * uGrainAmount;

    // Subtle soft cozy vintage edge vignette (matches target Image 2 framing)
    vec2 vigUV = vUV * 2.0 - 1.0;
    float vig = 1.0 - dot(vigUV, vigUV) * (uGrainAmount > 0.03 ? 0.065 : 0.0);

    float outVal = clamp(0.5 * vig + g, 0.36, 0.64);
    FragColor = vec4(vec3(outVal), 1.0);
}
