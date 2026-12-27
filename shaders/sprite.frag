#version 330 core
in vec2 vTexUV;
in vec2 vScreenUV;
in vec4 vTint;

uniform sampler2D uSpriteTex;
uniform sampler2D uFaceMask;
uniform sampler2D uSceneTex;
uniform int uMirrorX;
uniform int uOcclusionMode; // 0 = off, 1 = face-skin only (Band-Aid), 2 = hide behind hands/objects only (Ears/Lashes/Visor)
uniform float uShadowMode;  // 0.0 = normal textured sprite, 1.0 = soft drop shadow pass
uniform int uCosmeticInk;   // 1 = camera-black-level matched velvet ink (for realistic 3D eyelashes!), 0 = standard RGBA sticker

out vec4 FragColor;

void main() {
    vec4 tex = texture(uSpriteTex, vTexUV);
    if (tex.a < 0.01) discard;

    float occVis = 1.0;
    if (uOcclusionMode > 0) {
        vec2 maskUV = (uMirrorX == 1) ? vec2(1.0 - vScreenUV.x, vScreenUV.y) : vScreenUV;
        vec2 occ = texture(uFaceMask, clamp(maskUV, vec2(0.002), vec2(0.998))).rg;
        occVis = (uOcclusionMode == 1) ? occ.r : (1.0 - occ.g);
    }
    float outAlpha = tex.a * vTint.a * occVis;
    if (outAlpha < 0.006) discard;

    if (uShadowMode > 0.5) {
        FragColor = vec4(0.08, 0.04, 0.06, outAlpha);
    } else if (uCosmeticInk == 1) {
        // Match real webcam exposure & black floor so 3D lashes look optically real instead of flat CGI black!
        vec2 sceneUV = clamp(vec2(vScreenUV.x, 1.0 - vScreenUV.y), vec2(0.001), vec2(0.999));
        vec3 skin = texture(uSceneTex, sceneUV).rgb;
        vec3 baseCol = tex.rgb * vTint.rgb;
        vec3 inkCol = mix(skin * (baseCol * 0.72 + vec3(0.14)), baseCol, 0.46);
        FragColor = vec4(clamp(inkCol, 0.0, 1.0), outAlpha);
    } else {
        FragColor = vec4(tex.rgb * vTint.rgb, outAlpha);
    }
}
