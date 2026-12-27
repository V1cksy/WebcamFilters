#version 330 core
in vec2 vStrokeUV; // x = t along lash+wing [0..1], y = across [-1 = sharp bottom lash/wing edge, +1 = upper connect-back edge]
in vec2 vScreenUV;
in float vVis;     // Smooth 3D facing + blink visibility [0..1]

uniform sampler2D uFaceMask;
uniform sampler2D uSceneTex; // Live rendered webcam skin pixels for camera-black-level matched velvet ink!
uniform int uMirrorX;
uniform vec3 uLinerColor;    // Rich velvet charcoal-black / smoky espresso
uniform float uOpacity;      // Overall intensity [0..1]
uniform float uSmudge;       // Edge crispness [0.08 = sleek liquid wing, 0.80 = soft smoky kohl]

out vec4 FragColor;

// Rendered with GL_DEPTH_TEST enabled (clips pixel-perfectly behind nose bridge!)
// Uses hardware fwidth(v) anti-aliasing so both thick joined triangles and 1-px razor wing tips stay crisp & silky!
void main() {
    float v = vStrokeUV.y; // -1 = bottom sharp lash/wing edge, +1 = upper smooth sweep edge

    // Hardware screen-space derivative anti-aliasing: crisp bottom edge, silkier optical upper edge!
    float fw = max(fwidth(v), 0.025);
    float pxFeather = (v < 0.0) ? (fw * 1.45) : (fw * 2.05);
    float av = abs(v);
    float crispEdge = 1.0 - smoothstep(1.0 - pxFeather, 1.0, av);

    float softW = mix(0.22, 0.86, clamp(uSmudge, 0.0, 1.0));
    float softEdge = 1.0 - smoothstep(1.0 - softW, 1.0, av);
    float edge = mix(crispEdge, softEdge, clamp(uSmudge, 0.0, 1.0));

    // Real-time hand/bangs occlusion check (keeps outer temple wing crisp while still hiding behind hands/bangs!)
    vec2 maskUV = (uMirrorX == 1) ? vec2(1.0 - vScreenUV.x, vScreenUV.y) : vScreenUV;
    vec2 occ0 = texture(uFaceMask, clamp(maskUV, vec2(0.002), vec2(0.998))).rg;
    vec2 occ1 = texture(uFaceMask, clamp(maskUV + vec2(0.0, -0.012), vec2(0.002), vec2(0.998))).rg;
    float eyeVis = smoothstep(0.06, 0.28, max(occ0.r, occ1.r)) * (1.0 - occ0.g);

    float alpha = edge * clamp(vVis, 0.0, 1.0) * clamp(uOpacity, 0.0, 0.94) * eyeVis;
    if (alpha < 0.006) discard;

    // Camera-black-level matched velvet ink: blends live skin shadow floor so eyeliner melts realistically into webcam video!
    vec2 sceneUV = clamp(vec2(vScreenUV.x, 1.0 - vScreenUV.y), vec2(0.001), vec2(0.999));
    vec3 skin = texture(uSceneTex, sceneUV).rgb;
    vec3 inkCol = mix(skin * (uLinerColor * 0.72 + vec3(0.14)), uLinerColor, 0.48);

    FragColor = vec4(clamp(inkCol, 0.0, 1.0), alpha);
}
