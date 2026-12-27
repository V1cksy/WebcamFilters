#version 330 core
in vec2 vSceneUV;
in vec2 vDisplayUV;

out vec4 FragColor;

uniform sampler2D uSceneTex; // Complete composited scene (skin + makeup + eyeliner + 3D lashes + 3D props!)
uniform int uColorFilter;    // 0=None, 1=SnowMilky, 2=VintageFilm, 3=SoftProMist, 4=StrawberryMilk, 5=GoldenHour,
                             // 6=FujiClassic, 7=SakuraDream, 8=MatchaCream, 9=MidnightBlue, 10=CoolEditorial,
                             // 11=CyberNeon, 12=ComicInk
uniform float uFilterStrength;
uniform float uFilmGrain;
uniform float uTime;
uniform vec2 uResolution;
uniform float uWinkActive;
uniform int uFaceDetected;
uniform vec2 uFaceCenter;
uniform float uFaceWidth;
uniform float uFaceHeight;

vec3 sampleScene(vec2 uv) {
    return texture(uSceneTex, clamp(uv, vec2(0.001), vec2(0.999))).rgb;
}

vec3 sampleSoftBloom(vec2 uv, vec2 texel, float r1, float r2) {
    vec3 b = sampleScene(uv);
    b += sampleScene(uv + vec2( r1,  0.0) * texel) * 0.72;
    b += sampleScene(uv + vec2(-r1,  0.0) * texel) * 0.72;
    b += sampleScene(uv + vec2( 0.0,  r1) * texel) * 0.72;
    b += sampleScene(uv + vec2( 0.0, -r1) * texel) * 0.72;
    b += sampleScene(uv + vec2( r2,  r2) * texel) * 0.45;
    b += sampleScene(uv + vec2(-r2,  r2) * texel) * 0.45;
    b += sampleScene(uv + vec2( r2, -r2) * texel) * 0.45;
    b += sampleScene(uv + vec2(-r2, -r2) * texel) * 0.45;
    return b / 5.68;
}

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

vec3 applyOrganicGrain(vec3 col, float amount) {
    if (amount <= 0.001) return col;
    float tSeed = fract(floor(uTime * 24.0) * 0.381966);
    vec2 px = floor(vSceneUV * uResolution * 0.85);
    float n1 = hash12(px + vec2(tSeed * 173.1, tSeed * 291.7));
    float n2 = hash12(px * 0.5 + vec2(tSeed * 97.3 + 41.0, tSeed * 131.9 + 17.0));
    float g = ((n1 * 0.65 + n2 * 0.35) - 0.5) * 2.0;
    float luma = dot(col, vec3(0.299, 0.587, 0.114));
    float midMask = 0.55 + 0.45 * (1.0 - abs(luma * 2.0 - 1.0));
    return clamp(col + vec3(g * amount * midMask), 0.0, 1.0);
}

float computeSoftFaceHalo(float aspect) {
    if (uFaceDetected == 0) return 0.0;
    vec2 d = vDisplayUV - uFaceCenter;
    float rx = max(0.06, uFaceWidth * 0.65);
    float ry = max(0.06, uFaceHeight * 0.65);
    float e = length(vec2((d.x * aspect) / rx, d.y / ry));
    return 1.0 - smoothstep(0.45, 1.25, e);
}

void main() {
    vec2 uv = vSceneUV;
    vec2 texel = 1.0 / max(uResolution, vec2(1.0));
    float aspect = uResolution.x / max(uResolution.y, 1.0);
    vec3 col = sampleScene(uv);
    float fStr = clamp(uFilterStrength, 0.0, 1.2);
    float str01 = clamp(fStr, 0.0, 1.0);

    if (uColorFilter == 0 || fStr <= 0.005) {
        FragColor = vec4(col, 1.0);
        return;
    }

    float faceHalo = computeSoftFaceHalo(aspect);
    float luma = dot(col, vec3(0.299, 0.587, 0.114));
    vec3 safeCol = max(col, vec3(0.001));

    // 1. SNOW MILKY — Airy porcelain clarity & soft rosy-white highlight veil
    if (uColorFilter == 1) {
        vec3 lifted = pow(safeCol, vec3(0.92)) * vec3(1.028, 1.004, 1.026);
        vec3 b = sampleSoftBloom(uv, texel, 2.2, 4.5);
        vec3 airy = mix(lifted, max(lifted, b * 1.02), 0.16 * str01);
        airy = airy * (1.0 - 0.025 * str01) + vec3(0.030, 0.025, 0.030) * str01;
        airy = mix(airy, pow(max(airy, vec3(0.001)), vec3(0.95)) * vec3(1.018, 1.005, 1.012), faceHalo * 0.28 * str01);
        col = mix(col, clamp(airy, 0.0, 1.0), str01 * 0.85);
    }
    // 2. VINTAGE 35MM — Warm Kodak Gold film curve + adjustable organic 35mm grain
    else if (uColorFilter == 2) {
        vec3 film = pow(safeCol, vec3(1.18, 1.26, 1.32)) * vec3(1.03, 1.00, 0.96);
        float hiW = smoothstep(0.58, 0.94, luma);
        film = mix(film, col * vec3(0.94, 0.93, 0.90), hiW * 0.42);
        // Gentle warm matte shadow lift
        film = film * 0.95 + vec3(0.028, 0.020, 0.015);
        float fLuma = dot(film, vec3(0.299, 0.587, 0.114));
        film = mix(vec3(fLuma), film, 1.16);
        col = mix(col, clamp(film, 0.0, 1.0), str01);
        col = applyOrganicGrain(col, 0.052 * clamp(uFilmGrain, 0.0, 1.3) * str01);
    }
    // 3. SOFT PRO-MIST — Dreamy Tiffen Black Pro-Mist cinematic pastel halation
    else if (uColorFilter == 3) {
        vec3 bloom = sampleSoftBloom(uv, texel, 3.0, 6.2);
        vec3 dreamy = mix(col, bloom, 0.36 * min(fStr, 1.1));
        dreamy = pow(max(dreamy, vec3(0.001)), vec3(1.03, 1.05, 1.09)) * vec3(1.028, 0.996, 0.972);
        dreamy = dreamy * 0.94 + vec3(0.036, 0.028, 0.028);
        col = mix(col, clamp(dreamy, 0.0, 1.0), str01);
        col = applyOrganicGrain(col, 0.018 * str01);
    }
    // 4. STRAWBERRY MILK — Creamy Korean/Douyin pink-peach pastel milk aesthetic
    else if (uColorFilter == 4) {
        vec3 bloom = sampleSoftBloom(uv, texel, 2.6, 5.4);
        vec3 creamy = mix(col, bloom, 0.24 * str01);
        creamy = pow(max(creamy, vec3(0.001)), vec3(0.90, 0.95, 0.94));
        // Rosy-strawberry pastel shadows + soft warm cream highlights
        vec3 shadowTint = vec3(0.068, 0.026, 0.044);
        vec3 hiTint     = vec3(1.035, 0.980, 1.005);
        creamy = creamy * 0.91 * hiTint + shadowTint * (1.0 - luma * 0.65);
        float cLuma = dot(creamy, vec3(0.299, 0.587, 0.114));
        creamy = mix(vec3(cLuma), creamy, 1.12);
        col = mix(col, clamp(creamy, 0.0, 1.0), str01);
    }
    // 5. GOLDEN HOUR — Warm sunlit honey-amber sunset radiance + soft warm glow
    else if (uColorFilter == 5) {
        vec3 bloom = sampleSoftBloom(uv, texel, 2.8, 6.0);
        float hi = smoothstep(0.42, 0.92, luma);
        vec3 gold = mix(col, bloom * vec3(1.08, 0.97, 0.84), 0.28 * hi * str01);
        gold = pow(max(gold, vec3(0.001)), vec3(0.94, 1.01, 1.16)) * vec3(1.06, 1.00, 0.90);
        // Subtle warm golden sunlight wash from upper edge
        float sunGrad = smoothstep(1.0, 0.0, vDisplayUV.y * 0.85 + abs(vDisplayUV.x - 0.5) * 0.35);
        gold += vec3(0.065, 0.036, 0.008) * sunGrad * str01;
        float gLuma = dot(gold, vec3(0.299, 0.587, 0.114));
        gold = mix(vec3(gLuma), gold, 1.14);
        col = mix(col, clamp(gold, 0.0, 1.0), str01);
    }
    // 6. FUJI CLASSIC — Fujifilm Classic Chrome / Superia (teal-emerald shadows, creamy warm skin!)
    else if (uColorFilter == 6) {
        // Classic Chrome S-curve + cool cyan-emerald shadows + rich warm midtones/highlights
        vec3 sCurve = col * col * (3.0 - 2.0 * col);
        vec3 fuji = mix(col, sCurve, 0.30);
        float shMask = 1.0 - smoothstep(0.08, 0.55, luma);
        float hiMask = smoothstep(0.48, 0.92, luma);
        fuji += vec3(-0.015, 0.022, 0.032) * shMask;   // Signature Fuji cool emerald-teal shadows
        fuji *= mix(vec3(1.0), vec3(1.035, 1.015, 0.955), hiMask); // Creamy warm highlights
        float fLuma = dot(fuji, vec3(0.299, 0.587, 0.114));
        fuji = mix(vec3(fLuma), fuji, 1.08);
        col = mix(col, clamp(fuji, 0.0, 1.0), str01);
        col = applyOrganicGrain(col, 0.024 * str01);
    }
    // 7. SAKURA DREAM — Japanese cherry-blossom rose-lilac airy pastel halo
    else if (uColorFilter == 7) {
        vec3 bloom = sampleSoftBloom(uv, texel, 3.0, 6.4);
        vec3 sak = mix(col, bloom, 0.30 * str01);
        sak = pow(max(sak, vec3(0.001)), vec3(0.92, 0.97, 0.91));
        vec3 shLilac = vec3(0.048, 0.024, 0.068) * (1.0 - smoothstep(0.10, 0.72, luma));
        vec3 hiPink  = vec3(1.045, 0.975, 1.035);
        sak = sak * 0.93 * hiPink + shLilac;
        col = mix(col, clamp(sak, 0.0, 1.0), str01);
    }
    // 8. MATCHA CREAM — Soft Seoul cafe sage-cream low-contrast velvety matte aesthetic
    else if (uColorFilter == 8) {
        vec3 mat = pow(safeCol, vec3(1.02, 0.97, 1.05));
        float sh = 1.0 - smoothstep(0.05, 0.55, luma);
        // Gentle matcha-sage shadow tone + velvety warm oat-cream lift
        mat = mat * 0.90 + vec3(0.038, 0.048, 0.036) * (0.65 + 0.55 * sh);
        mat *= vec3(1.005, 1.020, 0.965);
        float mLuma = dot(mat, vec3(0.299, 0.587, 0.114));
        mat = mix(vec3(mLuma), mat, 0.90);
        col = mix(col, clamp(mat, 0.0, 1.0), str01);
        col = applyOrganicGrain(col, 0.016 * str01);
    }
    // 9. MIDNIGHT BLUE — Moody twilight sapphire-indigo shadows with glowing porcelain highlights
    else if (uColorFilter == 9) {
        float sh = 1.0 - smoothstep(0.08, 0.62, luma);
        float hi = smoothstep(0.52, 0.95, luma);
        vec3 mid = pow(safeCol, vec3(1.10, 1.05, 0.94));
        mid += vec3(0.012, 0.028, 0.082) * sh;           // Deep cinematic twilight indigo shadows
        mid *= mix(vec3(1.0), vec3(1.02, 1.01, 1.06), hi);
        // Preserve natural flattering warmth softly around the face!
        mid = mix(mid, mid * vec3(1.05, 1.01, 0.96), faceHalo * 0.40);
        float nLuma = dot(mid, vec3(0.299, 0.587, 0.114));
        mid = mix(vec3(nLuma), mid, 1.08);
        col = mix(col, clamp(mid, 0.0, 1.0), str01);
    }
    // 10. COOL EDITORIAL — Crisp cool fashion magazine tone (pairs great with Goth Glam!)
    else if (uColorFilter == 10) {
        vec3 cool = mix(vec3(luma), col, 0.78) * vec3(0.96, 0.985, 1.05);
        cool = cool * 0.97 + vec3(0.012, 0.016, 0.028) * (1.0 - luma);
        col = mix(col, clamp(cool, 0.0, 1.0), 0.72 * str01);
    }
    // 11. CYBER NEON — Electric cyan/magenta chromatic split + wink glitch scanlines (OVER makeup & props!)
    else if (uColorFilter == 11) {
        float glitchAmt = 0.16 * fStr + 0.95 * uWinkActive;
        float jitter = sin(uTime * 22.0 + floor(vDisplayUV.y * 30.0)) * 0.5 + 0.5;
        float band = step(0.86 - 0.20 * uWinkActive, jitter) * (0.020 * glitchAmt);
        vec2 uvG = vec2(uv.x + band * sin(uTime * 45.0), uv.y);
        float shift = (0.0024 + 0.011 * uWinkActive) * (0.7 + 0.3 * sin(uTime * 11.0));
        vec3 neon = vec3(sampleScene(uvG + vec2(shift, 0.0)).r * 1.02,
                         sampleScene(uvG).g * 0.96,
                         sampleScene(uvG - vec2(shift, 0.0)).b * 1.16);
        float scan = 0.94 + 0.06 * sin(vDisplayUV.y * uResolution.y * 1.2);
        col = mix(col, clamp(neon * scan, 0.0, 1.0), str01);
    }
    // 12. COMIC INK — Bold vibrant cel-shaded anime/comic ink outlines (OVER makeup & props!)
    else if (uColorFilter == 12) {
        vec3 tl = sampleScene(uv + vec2(-texel.x,  texel.y));
        vec3 tr = sampleScene(uv + vec2( texel.x,  texel.y));
        vec3 bl = sampleScene(uv + vec2(-texel.x, -texel.y));
        vec3 br = sampleScene(uv + vec2( texel.x, -texel.y));
        float edge = length(-tl - bl + tr + br) + length(-tl - tr + bl + br);
        float levels = mix(10.0, 4.5, str01);
        vec3 vivid = mix(vec3(luma), col, 1.24);
        vec3 quant = floor(clamp(vivid, 0.0, 1.0) * levels + 0.5) / levels;
        float ink = smoothstep(0.30, 0.54, edge * (0.7 + fStr));
        col = mix(col, mix(quant, vec3(0.06, 0.05, 0.09), ink), str01);
    }

    FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
