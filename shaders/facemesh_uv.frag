#version 330 core
in vec2 vCanonUV;
in vec2 vScreenUV;
in float vFacing;

uniform sampler2D uFaceMask;    // R = visible face skin, G = foreground hand blocker
uniform sampler2D uSceneTex;    // Live rendered webcam+filter skin pixels for Photoshop Soft Light / Screen!
uniform sampler2D uMakeupAtlas; // 512x512 Gaussian-airbrushed UV atlas: R=upperEye, G=underEye, B=lidShimmer, A=wideBlush
uniform sampler2D uEyelashMap;  // Pass 0: wispy lashes; Pass 1 (Band-Aid): nose_bandaid.png!
uniform int uMirrorX;

// Modular independent layer uniforms!
uniform int uPass;          // -1 = Depth Occluder, 0 = Independent Makeup Layer, 1 = Independent 3D Mesh Accessory Layer
uniform int uMakeupStyle;   // 0=Bare, 1=AnimeDoll, 2=SnowNatural, 3=SnowIdol, 4=CoquettePink, 5=Y2KFrost,
                            // 6=GothGlam, 7=VintageSunkissed, 8=PeachDaily, 9=Custom
uniform int uAccessoryType; // 1=NoseBandAid, 4=SoftKitty3D, 9=ButterflyPearls, 10=StarFreckles, 12=CyberCircuits
uniform float uAccessoryScale;
uniform float uBandAidAspect;

uniform float uTime;
uniform float uSmile;
uniform float uMouthOpen;
uniform float uInnerMouthGap; // Raw zero-lag inner lip gap (clears teeth even at 3-5% parted lips!)
uniform float uWinkActive;
uniform float uHeadYaw;
uniform float uHeadPitch;

// Fully separated independent Makeup controls (0.00 = OFF!)
uniform float uMakeupBlush;
uniform float uMakeupNoseBlush;
uniform float uMakeupLip;
uniform float uMakeupLipGloss;
uniform float uMakeupShadow;
uniform float uMakeupLashes;
uniform float uMakeupShimmer;
uniform float uMakeupFreckles;

// Personalized Custom Makeup RGB colors (used when uMakeupStyle == 9!)
uniform vec3 uCustomLipColor;
uniform vec3 uCustomShadowColor;
uniform vec3 uCustomAegyoColor;
uniform vec3 uCustomBlushColor;
uniform vec3 uCustomFreckleColor;

out vec4 FragColor;

// =========================================================================
// PHOTOSHOP / SNOW COSMETIC BLEND MODES
// =========================================================================
vec3 blendSoftLight(vec3 base, vec3 blend) {
    vec3 low  = base - (1.0 - 2.0 * blend) * base * (1.0 - base);
    vec3 d    = mix(((16.0 * base - 12.0) * base + 4.0) * base, sqrt(max(base, vec3(0.0))), step(vec3(0.25), base));
    vec3 high = base + (2.0 * blend - 1.0) * (d - base);
    return mix(low, high, step(vec3(0.5), blend));
}

vec3 blendScreen(vec3 base, vec3 blend) {
    return 1.0 - (1.0 - base) * (1.0 - blend);
}

vec3 applyCosmetic(vec3 skin, vec3 pigment, float alpha, float depthWeight) {
    float a = clamp(alpha, 0.0, 0.92);
    if (a <= 0.001) return skin;
    vec3 sl = blendSoftLight(skin, pigment);
    vec3 ml = skin * pigment;
    vec3 target = mix(sl, ml, clamp(depthWeight, 0.0, 1.0));
    return mix(skin, target, a);
}

vec3 applySatinScreen(vec3 skin, vec3 pearlColor, float alpha) {
    float a = clamp(alpha, 0.0, 0.85);
    if (a <= 0.001) return skin;
    return mix(skin, blendScreen(skin, pearlColor), a);
}

vec2 hash22(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
}

float hash21(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float sdStar4(vec2 p, float r) {
    p = abs(p);
    float d1 = length(vec2(p.x * 0.42, p.y)) - r;
    float d2 = length(vec2(p.x, p.y * 0.42)) - r;
    return min(d1, d2);
}

float sdSegment(vec2 p, vec2 a, vec2 b) {
    vec2 pa = p - a, ba = b - a;
    float h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);
    return length(pa - ba * h);
}

vec4 alphaOver(vec4 dst, vec4 src) {
    float outA = src.a + dst.a * (1.0 - src.a);
    if (outA < 1e-5) return vec4(0.0);
    vec3 outRgb = (src.rgb * src.a + dst.rgb * dst.a * (1.0 - src.a)) / outA;
    return vec4(outRgb, outA);
}

float evalPiecewiseY(float x, const vec2 pts[6]) {
    if (x <= pts[0].x) return pts[0].y;
    for (int i = 0; i < 5; ++i) {
        if (x <= pts[i + 1].x) {
            float t = (x - pts[i].x) / max(1e-5, pts[i + 1].x - pts[i].x);
            return mix(pts[i].y, pts[i + 1].y, t);
        }
    }
    return pts[5].y;
}

// Anti-aliased velvet MLBB lip mask with INSTANT zero-lag teeth protection (even at 3-5% parted lips!)
float computeExactLipMask(vec2 sym, out float innerWeight) {
    const vec2 upperOuter[6] = vec2[6](
        vec2(0.0000, 0.3475), vec2(0.0282, 0.3496), vec2(0.0602, 0.3428),
        vec2(0.0854, 0.3335), vec2(0.1076, 0.3223), vec2(0.1180, 0.3053)
    );
    const vec2 lowerOuter[6] = vec2[6](
        vec2(0.0000, 0.2630), vec2(0.0277, 0.2638), vec2(0.0552, 0.2692),
        vec2(0.0817, 0.2799), vec2(0.1039, 0.2898), vec2(0.1180, 0.3053)
    );

    float upY = evalPiecewiseY(sym.x, upperOuter);
    float loY = evalPiecewiseY(sym.x, lowerOuter);

    float inX = 1.0 - smoothstep(0.092, 0.116, sym.x);
    float belowUpper = 1.0 - smoothstep(upY - 0.013, upY + 0.001, sym.y);
    float aboveLower = smoothstep(loY - 0.001, loY + 0.013, sym.y);

    // Trigger inner-lip anti-aliasing strictly above resting closed-lip noise (> 0.042 -> genuinely parted lips!)
    float openW = smoothstep(0.042, 0.088, uInnerMouthGap);
    float dInner = (sym.y >= 0.3061) ? max(0.0, sym.y - 0.3076) : max(0.0, 0.3047 - sym.y);
    float innerAA = mix(1.0, smoothstep(0.0012, 0.0128, dInner), openW);

    float mask = inX * belowUpper * aboveLower * innerAA;
    float distSeam = abs(sym.y - 0.306);
    innerWeight = (1.0 - smoothstep(0.004, 0.032, distSeam)) * (1.0 - smoothstep(0.045, 0.102, sym.x));
    return mask;
}

// Smooth 2D value noise for organic domain-warping (eliminates polka-dot look!)
float valueNoise2D(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

// Photorealistic warm sun-kissed freckles (visible, organic, skin-adaptive warm brown — NEVER black, NEVER invisible!)
// Clustered softly across upper cheeks (right over blush!) and nose bridge/tip matching anime/Douyin makeup!
float computeOrganicSunFreckles(vec2 uv, vec2 sym) {
    // Exact canonical UV zones verified against canonical_face_model.obj:
    // Nose bridge/tip: sym=(0.00, 0.505); Upper cheeks over blush: sym=(0.185, 0.498)
    float noseZone  = exp(-pow(sym.x / 0.068, 2.0) - pow((sym.y - 0.505) / 0.044, 2.0));
    float cheekZone = exp(-pow((sym.x - 0.185) / 0.092, 2.0) - pow((sym.y - 0.498) / 0.056, 2.0));
    float densityMask = clamp(noseZone * 0.88 + cheekZone * 1.00, 0.0, 1.0);
    // Natural macro clustering so freckles group organically instead of evenly spacing like polka dots
    float macroCluster = 0.65 + 0.55 * valueNoise2D(uv * 15.0 + vec2(3.7, 9.2));
    densityMask = clamp(densityMask * macroCluster, 0.0, 1.0);
    if (densityMask < 0.05) return 0.0;

    // Gentle organic domain warp breaks geometric circle symmetry
    vec2 warp = vec2(valueNoise2D(uv * 54.0 + vec2(1.4, 5.1)),
                     valueNoise2D(uv * 54.0 + vec2(8.3, 2.7))) - 0.5;
    vec2 wuv = uv + warp * 0.0042;

    float total = 0.0;
    const float scales[3]  = float[3](50.0, 78.0, 118.0);
    const float keeps[3]   = float[3](0.66, 0.56, 0.50);
    const float weights[3] = float[3](0.92, 1.00, 0.78);

    for (int layer = 0; layer < 3; ++layer) {
        vec2 g = wuv * scales[layer] + vec2(float(layer) * 23.7, float(layer) * 11.9);
        vec2 cell = floor(g);
        vec2 f = fract(g);
        vec2 rnd = hash22(cell);
        float h = hash21(cell + vec2(41.3, 17.9));
        if (h < keeps[layer]) continue;

        vec2 center = vec2(0.18) + rnd * 0.64;
        vec2 d = f - center;
        float ang = h * 6.28318;
        float ca = cos(ang), sa = sin(ang);
        vec2 rd = vec2(d.x * ca - d.y * sa, (d.x * sa + d.y * ca) * mix(1.04, 1.42, rnd.y));
        float r = mix(0.12, 0.24, rnd.x);
        float distNorm = length(rd) / max(0.01, r);
        // Soft diffused melanin spot with natural translucent rim (zero hard sticker edges!)
        float spot = exp(-distNorm * distNorm * 1.85) * smoothstep(1.38, 0.12, distNorm);
        total = max(total, spot * mix(0.48, 1.0, fract(h * 13.7)) * weights[layer]);
    }
    return clamp(total * densityMask, 0.0, 1.0);
}

vec3 applyMicroGlitterScreen(vec3 col, vec2 uv, float mask, float sparkleIntensity, vec3 tintA, vec3 tintB) {
    if (mask <= 0.01 || sparkleIntensity <= 0.01) return col;
    vec3 outCol = col;
    for (int layer = 0; layer < 2; ++layer) {
        float density = (layer == 0) ? 220.0 : 145.0;
        vec2 g = (uv + vec2(float(layer) * 0.37, float(layer) * 0.21)) * density;
        vec2 cell = floor(g);
        vec2 f = fract(g);
        vec2 rnd = hash22(cell);
        float h = hash21(cell + vec2(17.3, 41.7));
        float keep = step(0.64, h);
        vec2 offset = vec2(0.20) + rnd * 0.60;
        float d = length(f - offset);
        float phase = h * 6.28318 + uHeadYaw * 9.5 + uHeadPitch * 6.5 + uTime * (1.4 + 1.1 * rnd.x);
        float glint = pow(max(0.0, 0.5 + 0.5 * sin(phase)), 3.2);
        float fleckR = mix(0.08, 0.16, rnd.y);
        float core = (1.0 - smoothstep(fleckR * 0.12, fleckR, d)) * keep;
        float halo = (1.0 - smoothstep(fleckR * 0.25, fleckR * 1.85, d)) * keep;
        vec3 sparkCol = mix(tintA, tintB, rnd.x);
        sparkCol = mix(sparkCol, vec3(1.0), clamp(core * (0.35 + 0.65 * glint), 0.0, 1.0));
        float a = (halo * 0.16 + core * (0.32 + 0.58 * glint)) * mask * clamp(sparkleIntensity, 0.0, 1.25);
        outCol = applySatinScreen(outCol, sparkCol, a);
    }
    return outCol;
}

vec2 rot2D(vec2 p, float a) {
    float c = cos(a), s = sin(a);
    return vec2(p.x * c - p.y * s, p.x * s + p.y * c);
}

vec4 drawSakuraDecal(vec2 uv, vec2 center, float radius, float angle, vec3 petalCol) {
    vec2 p = rot2D(uv - center, angle);
    float r = length(p);
    if (r > radius * 1.4) return vec4(0.0);
    float theta = atan(p.y, p.x);
    float petalEdge = radius * (0.62 + 0.38 * pow(0.5 + 0.5 * cos(5.0 * theta), 0.7));
    float body = 1.0 - smoothstep(petalEdge - 0.0025, petalEdge + 0.0020, r);
    float outline = (1.0 - smoothstep(petalEdge - 0.001, petalEdge + 0.0038, r)) * (1.0 - body * 0.85);
    float centerDot = 1.0 - smoothstep(radius * 0.16, radius * 0.28, r);
    vec3 col = mix(petalCol, vec3(1.0, 0.95, 0.72), centerDot);
    col = mix(col, vec3(0.45, 0.20, 0.30), outline * 0.55);
    return vec4(col, clamp(max(body * 0.86, outline * 0.60), 0.0, 0.88));
}

vec4 drawKawaiiKittyDecal(vec2 uv, vec2 center, float scale, float angle, vec3 bowCol) {
    vec2 p = rot2D(uv - center, angle) / max(scale, 1e-4);
    if (length(p) > 1.75) return vec4(0.0);
    float dHead = length(vec2(p.x * 0.78, p.y * 1.02)) - 0.85;
    vec2 ep = vec2(abs(p.x) - 0.58, p.y - 0.56);
    float dEar = max(abs(ep.x) * 0.92 + ep.y * 0.62 - 0.34, -ep.y - 0.34);
    float dShape = min(dHead, dEar);
    float fillMask = 1.0 - smoothstep(-0.04, 0.04, dShape);
    float outlineMask = (1.0 - smoothstep(0.02, 0.13, abs(dShape))) * (1.0 - smoothstep(0.11, 0.16, dShape));

    vec4 acc = vec4(0.0);
    acc = alphaOver(acc, vec4(0.22, 0.12, 0.14, (1.0 - smoothstep(-0.05, 0.22, dShape + 0.05)) * 0.16));
    acc = alphaOver(acc, vec4(0.99, 0.98, 0.97, fillMask * 0.88));
    acc = alphaOver(acc, vec4(0.20, 0.16, 0.18, outlineMask * 0.82));

    vec2 eyeP = vec2(abs(p.x) - 0.40, p.y + 0.04);
    acc = alphaOver(acc, vec4(0.14, 0.11, 0.13, (1.0 - smoothstep(0.07, 0.12, length(vec2(eyeP.x * 1.15, eyeP.y * 0.85)))) * 0.90));
    acc = alphaOver(acc, vec4(1.0, 0.82, 0.26, (1.0 - smoothstep(0.06, 0.11, length(vec2(p.x * 0.78, (p.y + 0.14) * 1.25)))) * 0.92));

    vec2 chP = vec2(abs(p.x) - 0.56, p.y + 0.16);
    acc = alphaOver(acc, vec4(1.0, 0.58, 0.68, (1.0 - smoothstep(0.04, 0.16, length(chP))) * 0.36));

    float dWh = min(sdSegment(vec2(abs(p.x), p.y), vec2(0.76, -0.02), vec2(1.14,  0.04)),
                    sdSegment(vec2(abs(p.x), p.y), vec2(0.78, -0.18), vec2(1.16, -0.22)));
    acc = alphaOver(acc, vec4(0.22, 0.18, 0.20, (1.0 - smoothstep(0.02, 0.065, dWh)) * 0.72));

    vec2 bp = rot2D(p - vec2(0.46, 0.64), -0.35);
    float bowM = clamp((1.0 - smoothstep(0.14, 0.20, length(vec2((bp.x + 0.18) * 1.1, bp.y * 1.35))))
                     + (1.0 - smoothstep(0.14, 0.20, length(vec2((bp.x - 0.18) * 1.1, bp.y * 1.35))))
                     + (1.0 - smoothstep(0.08, 0.13, length(bp))), 0.0, 1.0);
    acc = alphaOver(acc, vec4(bowCol, bowM * 0.92));
    return acc;
}

// =========================================================================
// PASS 0: INDEPENDENT MODULAR MAKEUP LAYER (works over ANY Color Filter & ANY Accessory!)
// Every single makeup element renders independently even if uMakeupStyle == 0!
// =========================================================================
void runMakeupPass(vec2 uv, float vis) {
    if (vis < 0.004) discard;
    bool anyActive = (uMakeupBlush > 0.005 || uMakeupNoseBlush > 0.005 || uMakeupLip > 0.005 ||
                      uMakeupLipGloss > 0.005 || uMakeupShadow > 0.005 || uMakeupShimmer > 0.005 ||
                      uMakeupFreckles > 0.005);
    if (!anyActive) discard;

    vec2 sceneUV = clamp(vec2(vScreenUV.x, 1.0 - vScreenUV.y), vec2(0.001), vec2(0.999));
    vec3 col = texture(uSceneTex, sceneUV).rgb;
    vec4 atlas = texture(uMakeupAtlas, uv); // R=upperEye, G=underEye, B=lidShimmer, A=wideBlush
    vec2 sym   = vec2(abs(uv.x - 0.5), uv.y);

    float innerW = 0.0;
    float lipMask = computeExactLipMask(sym, innerW);

    // Palette selector (defaults to Anime Doll palette when Bare Face + manual sliders are raised!)
    // 1=AnimeDoll, 2=SnowNatural, 3=SnowIdol, 4=CoquettePink, 5=Y2KFrost, 6=GothGlam, 7=VintageSunkissed, 8=PeachDaily, 9=Custom
    int pal = (uMakeupStyle == 0) ? 1 : uMakeupStyle;

    // 1. CHEEK BLUSH (Independent!)
    if (uMakeupBlush > 0.005) {
        if (pal == 9) {
            float igariHigh = exp(-pow((sym.x - 0.215) / 0.098, 2.0) - pow((sym.y - 0.525) / 0.068, 2.0));
            float blushM = clamp(atlas.a * 0.44 + igariHigh * 0.30, 0.0, 0.62) * uMakeupBlush;
            col = applyCosmetic(col, uCustomBlushColor, blushM, 0.16);
        } else if (pal == 1) {
            // Anime Doll: high dreamy strawberry-rose Igari cheek blush right beneath outer eyes!
            float igariHigh = exp(-pow((sym.x - 0.215) / 0.098, 2.0) - pow((sym.y - 0.525) / 0.068, 2.0));
            float blushM = clamp(atlas.a * 0.42 + igariHigh * 0.34, 0.0, 0.62) * uMakeupBlush;
            col = applyCosmetic(col, vec3(0.97, 0.44, 0.55), blushM, 0.14);
        } else if (pal == 4) {
            // Coquette Pink: airy balletcore baby-pink high blush
            float igariHigh = exp(-pow((sym.x - 0.210) / 0.105, 2.0) - pow((sym.y - 0.532) / 0.066, 2.0));
            col = applyCosmetic(col, vec3(1.00, 0.58, 0.72), clamp(atlas.a * 0.38 + igariHigh * 0.36, 0.0, 0.62) * uMakeupBlush, 0.10);
        } else if (pal == 5) {
            // Y2K Frost: cool rosy-mauve cheek flush
            col = applyCosmetic(col, vec3(0.90, 0.48, 0.70), atlas.a * 0.40 * uMakeupBlush, 0.14);
        } else if (pal == 2) {
            col = applyCosmetic(col, vec3(0.96, 0.48, 0.58), atlas.a * 0.38 * uMakeupBlush, 0.10);
        } else if (pal == 3) {
            col = applyCosmetic(col, vec3(0.96, 0.52, 0.65), atlas.a * 0.36 * uMakeupBlush, 0.10);
        } else if (pal == 6) {
            col = applyCosmetic(col, vec3(0.82, 0.36, 0.48), atlas.a * 0.40 * uMakeupBlush, 0.20);
        } else if (pal == 7) {
            col = applyCosmetic(col, vec3(0.95, 0.46, 0.40), atlas.a * 0.42 * uMakeupBlush, 0.20);
        } else {
            col = applyCosmetic(col, vec3(0.98, 0.54, 0.48), atlas.a * 0.40 * uMakeupBlush, 0.14);
        }
    }

    // 2. SEPARATE NOSE-TIP & BRIDGE BLUSH + CUTE SATIN NOSE TIP GLOW
    if (uMakeupNoseBlush > 0.005) {
        float noseTipM = exp(-pow(sym.x / 0.062, 2.0) - pow((sym.y - 0.484) / 0.044, 2.0));
        float noseBrM  = exp(-pow(sym.x / 0.046, 2.0) - pow((sym.y - 0.522) / 0.042, 2.0));
        float nBlush = clamp(noseTipM * 0.44 + noseBrM * 0.18, 0.0, 0.54) * uMakeupNoseBlush;
        vec3 nCol = vec3(0.96, 0.42, 0.50);
        if (pal == 9)      nCol = uCustomBlushColor;
        else if (pal == 4) nCol = vec3(1.00, 0.58, 0.72);
        else if (pal == 5) nCol = vec3(0.90, 0.48, 0.70);
        else if (pal == 7 || pal == 8) nCol = vec3(0.95, 0.46, 0.40);
        col = applyCosmetic(col, nCol, nBlush, 0.18);

        float tipShine = exp(-pow(sym.x / 0.020, 2.0) - pow((sym.y - 0.473) / 0.017, 2.0));
        col = applySatinScreen(col, vec3(1.0, 0.94, 0.92), tipShine * 0.18 * min(uMakeupNoseBlush, 1.1));
    }

    // 3. SEPARATE EYESHADOW (Upper lid + outer-V flush!)
    if (uMakeupShadow > 0.005) {
        float outerRose = exp(-pow((sym.x - 0.238) / 0.056, 2.0) - pow((sym.y - 0.618) / 0.036, 2.0));
        if (pal == 9) {
            vec3 deeperShadow = uCustomShadowColor * 0.82;
            col = applyCosmetic(col, uCustomShadowColor, (atlas.r * 0.42 + outerRose * 0.28) * uMakeupShadow, 0.26);
            col = applyCosmetic(col, deeperShadow, atlas.g * 0.30 * uMakeupShadow, 0.28);
        } else if (pal == 1) {
            col = applyCosmetic(col, vec3(0.92, 0.52, 0.62), (atlas.r * 0.34 + outerRose * 0.28) * uMakeupShadow, 0.18);
            col = applyCosmetic(col, vec3(0.84, 0.48, 0.56), atlas.g * 0.26 * uMakeupShadow, 0.20);
        } else if (pal == 4) {
            // Coquette Pink: soft pastel ballet rose-peach lid shadow
            col = applyCosmetic(col, vec3(0.98, 0.66, 0.76), (atlas.r * 0.36 + outerRose * 0.24) * uMakeupShadow, 0.14);
            col = applyCosmetic(col, vec3(0.90, 0.58, 0.68), atlas.g * 0.24 * uMakeupShadow, 0.16);
        } else if (pal == 5) {
            // Y2K Frost: cool pastel lavender-silver lid shadow
            col = applyCosmetic(col, vec3(0.70, 0.62, 0.94), (atlas.r * 0.42 + outerRose * 0.22) * uMakeupShadow, 0.24);
            col = applyCosmetic(col, vec3(0.58, 0.50, 0.80), atlas.g * 0.28 * uMakeupShadow, 0.24);
        } else if (pal == 2) {
            col = applyCosmetic(col, vec3(0.82, 0.54, 0.60), atlas.r * 0.34 * uMakeupShadow, 0.16);
            col = applyCosmetic(col, vec3(0.76, 0.50, 0.56), atlas.g * 0.24 * uMakeupShadow, 0.18);
        } else if (pal == 3) {
            col = applyCosmetic(col, vec3(0.78, 0.60, 0.64), atlas.r * 0.30 * uMakeupShadow, 0.16);
            col = applyCosmetic(col, vec3(0.64, 0.50, 0.55), atlas.g * 0.26 * uMakeupShadow, 0.22);
        } else if (pal == 6) {
            col = applyCosmetic(col, vec3(0.42, 0.24, 0.40), atlas.r * 0.48 * uMakeupShadow, 0.36);
            col = applyCosmetic(col, vec3(0.30, 0.18, 0.32), atlas.g * 0.36 * uMakeupShadow, 0.42);
        } else if (pal == 7) {
            col = applyCosmetic(col, vec3(0.82, 0.56, 0.48), atlas.r * 0.28 * uMakeupShadow, 0.18);
            col = applyCosmetic(col, vec3(0.72, 0.48, 0.42), atlas.g * 0.20 * uMakeupShadow, 0.20);
        } else {
            col = applyCosmetic(col, vec3(0.86, 0.58, 0.50), atlas.r * 0.30 * uMakeupShadow, 0.16);
            col = applyCosmetic(col, vec3(0.76, 0.52, 0.46), atlas.g * 0.20 * uMakeupShadow, 0.18);
        }
    }

    // 4. SEPARATE AEGYO-SAL & SHIMMER (Under-eye cushion + inner tear-duct highlight + lid pearl!)
    if (uMakeupShimmer > 0.005) {
        float aegyoCushion = exp(-pow((sym.x - 0.152) / 0.056, 2.0) - pow((sym.y - 0.579) / 0.013, 2.0));
        float aegyoCrease  = exp(-pow((sym.x - 0.154) / 0.058, 2.0) - pow((sym.y - 0.560) / 0.009, 2.0));
        float innerSpark   = exp(-pow((sym.x - 0.084) / 0.020, 2.0) - pow((sym.y - 0.610) / 0.018, 2.0));

        if (pal == 9) {
            // Personalized Custom Aegyo-Sal & Shimmer Color!
            col = applyCosmetic(col, vec3(0.72, 0.54, 0.52), aegyoCrease * 0.24 * uMakeupShimmer, 0.24);
            col = applySatinScreen(col, uCustomAegyoColor, (aegyoCushion * 0.30 + innerSpark * 0.26 + atlas.b * 0.18) * uMakeupShimmer);
            col = applyMicroGlitterScreen(col, uv, clamp(aegyoCushion * 0.90 + innerSpark * 0.95 + atlas.b * 0.55, 0.0, 1.0),
                                          uMakeupShimmer * 0.55, uCustomAegyoColor, mix(uCustomAegyoColor, vec3(1.0), 0.5));
        } else if (pal == 1 || pal == 4) {
            vec3 pearlC = (pal == 4) ? vec3(1.0, 0.91, 0.96) : vec3(1.0, 0.94, 0.91);
            col = applyCosmetic(col, vec3(0.72, 0.54, 0.52), aegyoCrease * 0.26 * uMakeupShimmer, 0.24);
            col = applySatinScreen(col, pearlC, (aegyoCushion * 0.24 + innerSpark * 0.22 + atlas.b * 0.14) * uMakeupShimmer);
            col = applyMicroGlitterScreen(col, uv, clamp(aegyoCushion * 0.85 + innerSpark * 0.90 + atlas.b * 0.45, 0.0, 1.0),
                                          uMakeupShimmer * 0.45, pearlC, vec3(1.0, 0.92, 0.98));
        } else if (pal == 5) {
            // Y2K Frost: icy silver-lavender iridescent shimmer!
            col = applySatinScreen(col, vec3(0.84, 0.88, 1.0), (atlas.b * 0.32 + innerSpark * 0.32 + aegyoCushion * 0.22) * uMakeupShimmer);
            col = applyMicroGlitterScreen(col, uv, clamp(atlas.b + aegyoCushion * 0.75 + innerSpark, 0.0, 1.0),
                                          uMakeupShimmer * 0.90, vec3(0.82, 0.92, 1.0), vec3(0.95, 0.86, 1.0));
        } else if (pal == 3) {
            col = applySatinScreen(col, vec3(0.88, 0.92, 0.98), atlas.b * 0.24 * uMakeupShimmer);
            col = applyMicroGlitterScreen(col, uv, atlas.b * 1.0, uMakeupShimmer * 0.85,
                                          vec3(0.86, 0.94, 1.0), vec3(1.0, 0.94, 0.98));
        } else if (pal == 6) {
            col = applyMicroGlitterScreen(col, uv, atlas.b * 0.80, uMakeupShimmer * 0.55,
                                          vec3(0.84, 0.80, 1.0), vec3(0.96, 0.78, 0.92));
        } else {
            col = applySatinScreen(col, vec3(0.98, 0.92, 0.92), atlas.b * 0.15 * uMakeupShimmer);
            col = applyMicroGlitterScreen(col, uv, atlas.b * 0.65, uMakeupShimmer * 0.45,
                                          vec3(1.0, 0.92, 0.88), vec3(1.0, 0.88, 0.94));
        }
    }

    // 5. SEPARATE LIP TINT (Presets + Personalized Custom Lip Color; zero-lag teeth protection!)
    if (uMakeupLip > 0.005) {
        vec3 outerLip = vec3(0.88, 0.44, 0.50);
        vec3 innerLip = vec3(0.72, 0.24, 0.32);
        float baseA = 0.38, innerA = 0.26, depthW = 0.22, innerDepth = 0.18;
        if (pal == 9) {
            outerLip = uCustomLipColor;
            innerLip = uCustomLipColor * 0.72;
            baseA = 0.48; innerA = 0.28; depthW = 0.30; innerDepth = 0.20;
        } else if (pal == 1) {
            outerLip = vec3(0.92, 0.28, 0.46); innerLip = vec3(0.74, 0.12, 0.28);
            baseA = 0.46; innerA = 0.30; depthW = 0.28; innerDepth = 0.22;
        } else if (pal == 4) {
            // Coquette Pink: soft petal-pink doll lip gradient
            outerLip = vec3(0.98, 0.54, 0.68); innerLip = vec3(0.88, 0.32, 0.50);
            baseA = 0.44; innerA = 0.26; depthW = 0.20; innerDepth = 0.18;
        } else if (pal == 5) {
            // Y2K Frost: cool berry-mauve lip
            outerLip = vec3(0.82, 0.38, 0.64); innerLip = vec3(0.58, 0.18, 0.44);
            baseA = 0.46; innerA = 0.26; depthW = 0.28; innerDepth = 0.18;
        } else if (pal == 3) {
            outerLip = vec3(0.90, 0.46, 0.54); innerLip = vec3(0.74, 0.26, 0.38);
        } else if (pal == 6) {
            outerLip = vec3(0.58, 0.16, 0.26); innerLip = vec3(0.28, 0.06, 0.14);
            baseA = 0.50; innerA = 0.28; depthW = 0.42; innerDepth = 0.22;
        } else if (pal == 7) {
            outerLip = vec3(0.92, 0.46, 0.44); innerLip = vec3(0.78, 0.28, 0.30);
            baseA = 0.36; innerA = 0.22; depthW = 0.26; innerDepth = 0.0;
        } else if (pal == 8) {
            outerLip = vec3(0.94, 0.48, 0.44); innerLip = vec3(0.78, 0.26, 0.26);
            baseA = 0.38; innerA = 0.24; depthW = 0.24; innerDepth = 0.0;
        }
        vec3 lipCol = mix(outerLip, innerLip, innerW);
        col = applyCosmetic(col, lipCol, lipMask * (baseA + innerA * innerW) * uMakeupLip, depthW + innerDepth * innerW);
    }

    // 6. OPTIONAL SUBTLE SATIN LIP BALM SHEEN (OFF by default at 0.00 — subtle natural hydration, zero fake white blobs!)
    if (uMakeupLipGloss > 0.005) {
        float softBalm = exp(-pow((sym.x) / 0.055, 2.0) - pow((sym.y - 0.287) / 0.018, 2.0));
        col = applySatinScreen(col, vec3(1.0, 0.90, 0.93), softBalm * 0.18 * lipMask * min(uMakeupLipGloss, 1.2));
    }

    // 7. SEPARATE WARM SKIN-TONE CINNAMON FRECKLES (customizable tint in Custom mode!)
    if (uMakeupFreckles > 0.005) {
        float freck = computeOrganicSunFreckles(uv, sym);
        vec3 freckMul = (pal == 9) ? clamp(uCustomFreckleColor, vec3(0.20), vec3(1.0)) : vec3(0.76, 0.50, 0.36);
        vec3 warmCinnamon = col * freckMul + vec3(0.055, 0.016, 0.004);
        col = mix(col, warmCinnamon, clamp(freck * 0.88 * uMakeupFreckles, 0.0, 0.86));
    }

    FragColor = vec4(clamp(col, 0.0, 1.0), vis);
}

// =========================================================================
// PASS 1: INDEPENDENT 3D FACE-MESH ACCESSORY LAYER (ZERO forced makeup!)
// =========================================================================
void runAccessoryPass(vec2 uv, float vis) {
    vec2 sym = vec2(abs(uv.x - 0.5), uv.y);
    vec4 acc = vec4(0.0);
    float s = clamp(uAccessoryScale, 0.35, 1.35);

    if (uAccessoryType == 1) {
        // Pure 3D Face-Mesh-Wrapped Nose Band-Aid (no forced blush or freckles!)
        vec2 center = vec2(0.500, 0.524);
        float halfW = 0.138 * (0.85 + 0.22 * s);
        float halfH = halfW / max(0.35, uBandAidAspect);

        vec2 shP = rot2D(uv - (center - vec2(0.0, 0.008)), -0.055);
        vec2 shUV = vec2(shP.x / (halfW * 2.0) + 0.5, 0.5 - shP.y / (halfH * 2.0));
        if (shUV.x >= 0.0 && shUV.x <= 1.0 && shUV.y >= 0.0 && shUV.y <= 1.0) {
            acc = alphaOver(acc, vec4(0.10, 0.05, 0.06, texture(uEyelashMap, shUV).a * 0.24));
        }

        vec2 p = rot2D(uv - center, -0.055);
        vec2 bUV = vec2(p.x / (halfW * 2.0) + 0.5, 0.5 - p.y / (halfH * 2.0));
        if (bUV.x >= 0.0 && bUV.x <= 1.0 && bUV.y >= 0.0 && bUV.y <= 1.0) {
            vec4 tex = texture(uEyelashMap, bUV);
            float shade3D = 0.82 + 0.18 * clamp(vFacing, 0.0, 1.0);
            acc = alphaOver(acc, vec4(tex.rgb * shade3D, tex.a * 0.97));
        }
    }
    else if (uAccessoryType == 4) {
        // 3D Skin-Wrapped Soft Kawaii Kitty & Sakura Decals
        acc = alphaOver(acc, drawKawaiiKittyDecal(uv, vec2(0.500, 0.795), 0.036 * s,  0.04, vec3(0.96, 0.30, 0.46)));
        acc = alphaOver(acc, drawSakuraDecal     (uv, vec2(0.605, 0.785), 0.024 * s,  0.30, vec3(1.00, 0.64, 0.78)));
        acc = alphaOver(acc, drawSakuraDecal     (uv, vec2(0.395, 0.788), 0.020 * s, -0.40, vec3(0.92, 0.70, 1.00)));
        acc = alphaOver(acc, drawKawaiiKittyDecal(uv, vec2(0.500, 0.545), 0.032 * s, -0.05, vec3(0.96, 0.28, 0.42)));
        acc = alphaOver(acc, drawSakuraDecal     (uv, vec2(0.462, 0.608), 0.022 * s,  0.20, vec3(0.86, 0.62, 1.00)));
        acc = alphaOver(acc, drawKawaiiKittyDecal(uv, vec2(0.315, 0.470), 0.042 * s,  0.14, vec3(1.00, 0.42, 0.62)));
        acc = alphaOver(acc, drawKawaiiKittyDecal(uv, vec2(0.685, 0.470), 0.042 * s, -0.14, vec3(0.95, 0.28, 0.44)));
        acc = alphaOver(acc, drawSakuraDecal     (uv, vec2(0.248, 0.542), 0.022 * s,  0.50, vec3(1.00, 0.62, 0.80)));
        acc = alphaOver(acc, drawKawaiiKittyDecal(uv, vec2(0.340, 0.285), 0.030 * s,  0.22, vec3(1.00, 0.52, 0.72)));
        acc = alphaOver(acc, drawKawaiiKittyDecal(uv, vec2(0.660, 0.285), 0.030 * s, -0.22, vec3(0.52, 0.78, 1.00)));
        acc = alphaOver(acc, drawKawaiiKittyDecal(uv, vec2(0.500, 0.145), 0.029 * s,  0.02, vec3(0.96, 0.34, 0.52)));
    }
    else if (uAccessoryType == 9) {
        // 3D Iridescent Cheek Pearls (paired with Butterfly Fairy)
        const vec2 pearls[4] = vec2[4](
            vec2(0.228, 0.578), vec2(0.258, 0.556), vec2(0.276, 0.525), vec2(0.252, 0.658)
        );
        const float radii[4] = float[4](0.0095, 0.0076, 0.0062, 0.0068);
        for (int i = 0; i < 4; ++i) {
            vec2 p = sym - pearls[i];
            float r = radii[i] * s;
            float body = 1.0 - smoothstep(r * 0.78, r, length(p));
            if (body > 0.01) {
                float shine = 1.0 - smoothstep(0.0, r * 0.55, length(p - vec2(-r * 0.28, r * 0.28)));
                vec3 pearlCol = mix(vec3(0.88, 0.84, 0.96), vec3(1.0, 0.99, 1.0), clamp(0.35 + shine * 0.85, 0.0, 1.0));
                acc = alphaOver(acc, vec4(pearlCol, body * 0.92));
            }
        }
    }
    else if (uAccessoryType == 10) {
        // 3D Golden Twinkling Cheek Stars
        float twinkle1 = 0.85 + 0.15 * sin(uTime * 4.5);
        float twinkle2 = 0.85 + 0.15 * cos(uTime * 5.2 + 1.2);
        float s1 = 1.0 - smoothstep(0.0, 0.005, sdStar4(sym - vec2(0.215, 0.520), 0.017 * s * twinkle1));
        float s2 = 1.0 - smoothstep(0.0, 0.004, sdStar4(sym - vec2(0.165, 0.478), 0.011 * s * twinkle2));
        float s3 = 1.0 - smoothstep(0.0, 0.004, sdStar4(sym - vec2(0.255, 0.472), 0.009 * s * twinkle1));
        float starMask = clamp(s1 + s2 + s3, 0.0, 1.0) * (0.78 + 0.22 * uSmile);
        vec3 starCol = mix(vec3(1.0, 0.94, 0.58), vec3(1.0, 0.98, 0.90), starMask);
        acc = alphaOver(acc, vec4(starCol, starMask * 0.88));
    }
    else if (uAccessoryType == 12) {
        // 3D Glowing Cyberpunk Face Circuits
        float d = 10.0;
        d = min(d, sdSegment(sym, vec2(0.12, 0.54), vec2(0.24, 0.51)));
        d = min(d, sdSegment(sym, vec2(0.24, 0.51), vec2(0.32, 0.44)));
        d = min(d, sdSegment(sym, vec2(0.32, 0.44), vec2(0.30, 0.31)));
        d = min(d, sdSegment(sym, vec2(0.24, 0.51), vec2(0.21, 0.41)));
        d = min(d, sdSegment(sym, vec2(0.21, 0.41), vec2(0.14, 0.37)));
        d = min(d, sdSegment(sym, vec2(0.11, 0.72), vec2(0.22, 0.74)));
        d = min(d, sdSegment(sym, vec2(0.22, 0.74), vec2(0.29, 0.67)));
        d = min(d, sdSegment(sym, vec2(0.0, 0.65), vec2(0.0, 0.50)));
        d = min(d, sdSegment(sym, vec2(0.0, 0.14), vec2(0.09, 0.16)));

        float core = 1.0 - smoothstep(0.0022, 0.0062, d);
        float glow = 1.0 - smoothstep(0.0040, 0.0220, d);
        const vec2 nodes[5] = vec2[5](
            vec2(0.12, 0.54), vec2(0.24, 0.51), vec2(0.14, 0.37), vec2(0.22, 0.74), vec2(0.0, 0.65)
        );
        float nodeGlow = 0.0;
        for (int i = 0; i < 5; ++i) nodeGlow = max(nodeGlow, 1.0 - smoothstep(0.005, 0.013, length(sym - nodes[i])));
        float wave = 0.55 + 0.45 * sin(uv.y * 16.0 - uTime * 5.0 + sym.x * 10.0);
        float surge = clamp(uMouthOpen * 0.85 + uWinkActive, 0.0, 1.0);
        vec3 neonCol = mix(vec3(0.08, 0.95, 1.0), vec3(1.0, 0.18, 0.78), clamp(wave * 0.45 + surge * 0.85, 0.0, 1.0));
        vec3 finalCol = mix(neonCol, vec3(0.95, 0.99, 1.0), clamp(core * 0.65 + nodeGlow * 0.75, 0.0, 1.0));
        float alpha = clamp((glow * 0.45 + core * 0.85 + nodeGlow * 0.90) * (0.78 + 0.35 * surge) * s, 0.0, 0.96);
        acc = vec4(finalCol, alpha);
    }

    acc.a *= vis;
    if (acc.a < 0.005) discard;
    FragColor = acc;
}

void main() {
    if (uPass < 0) {
        FragColor = vec4(0.0);
        return;
    }

    float vis = smoothstep(0.06, 0.34, vFacing);
    vec2 maskUV = (uMirrorX == 1) ? vec2(1.0 - vScreenUV.x, vScreenUV.y) : vScreenUV;
    vec2 occ = texture(uFaceMask, clamp(maskUV, vec2(0.002), vec2(0.998))).rg;
    // In the lip zone, guard against 256x256 dark-lip-crease segmentation jitter while STILL cleanly hiding behind hands/cups!
    vec2 symM = vec2(abs(vCanonUV.x - 0.5), vCanonUV.y);
    float inLipZone = (1.0 - smoothstep(0.115, 0.145, symM.x))
                    * smoothstep(0.245, 0.265, symM.y)
                    * (1.0 - smoothstep(0.355, 0.378, symM.y));
    float lipSafeOcc = mix(occ.r, max(occ.r, 0.92 * (1.0 - occ.g)), inLipZone);
    vis *= lipSafeOcc * (1.0 - occ.g);

    if (uPass == 0) {
        runMakeupPass(vCanonUV, vis);
    } else {
        runAccessoryPass(vCanonUV, vis);
    }
}
