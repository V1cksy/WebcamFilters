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
uniform float uSideLashBoost; // 0.0 = frontal (unchanged!), >0 = side-profile foreshortening anti-aliasing & bright-wall ink protection

out vec4 FragColor;

void main() {
    vec4 tex = texture(uSpriteTex, vTexUV);
    float rawAlpha = tex.a;
    if (uCosmeticInk == 1 && uSideLashBoost > 0.001) {
        // Under steep horizontal foreshortening in side profile, thin manga lash spikes get squashed
        // into ~1-2 screen pixels and lose opacity from bilinear filtering; use a fine 3-tap max
        // to preserve razor-sharp spike tips cleanly without bloating or altering frontal lashes!
        float du = 0.0022 * uSideLashBoost;
        float aL = texture(uSpriteTex, vec2(clamp(vTexUV.x - du, 0.001, 0.999), vTexUV.y)).a;
        float aR = texture(uSpriteTex, vec2(clamp(vTexUV.x + du, 0.001, 0.999), vTexUV.y)).a;
        float maxA = max(rawAlpha, max(aL, aR));
        rawAlpha = mix(rawAlpha, clamp(maxA * 1.06, 0.0, 1.0), uSideLashBoost * 0.55);
    }
    if (rawAlpha < 0.01) discard;

    float occVis = 1.0;
    if (uOcclusionMode > 0) {
        vec2 maskUV = (uMirrorX == 1) ? vec2(1.0 - vScreenUV.x, vScreenUV.y) : vScreenUV;
        vec2 occ = texture(uFaceMask, clamp(maskUV, vec2(0.002), vec2(0.998))).rg;
        occVis = (uOcclusionMode == 1) ? occ.r : (1.0 - occ.g);
    }
    float outAlpha = rawAlpha * vTint.a * occVis;
    if (outAlpha < 0.006) discard;

    if (uShadowMode > 0.5) {
        FragColor = vec4(0.08, 0.04, 0.06, outAlpha);
    } else if (uCosmeticInk == 1) {
        // Match real webcam exposure & black floor so 3D lashes look optically real instead of flat CGI black!
        vec2 sceneUV = clamp(vec2(vScreenUV.x, 1.0 - vScreenUV.y), vec2(0.001), vec2(0.999));
        vec3 skin = texture(uSceneTex, sceneUV).rgb;
        // When side-profile lashes extend past the eyelid silhouette over a bright wall background,
        // cap sampled background brightness so protruding lashes stay crisp dark ink instead of washing out!
        vec3 effSkin = (uSideLashBoost > 0.001) ? mix(skin, min(skin, vec3(0.42)), uSideLashBoost) : skin;
        vec3 baseCol = tex.rgb * vTint.rgb;
        vec3 inkCol = mix(effSkin * (baseCol * 0.72 + vec3(0.14)), baseCol, 0.46 + 0.16 * uSideLashBoost);
        FragColor = vec4(clamp(inkCol, 0.0, 1.0), outAlpha);
    } else {
        FragColor = vec4(tex.rgb * vTint.rgb, outAlpha);
    }
}
