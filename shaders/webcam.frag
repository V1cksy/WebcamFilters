#version 330 core

in vec2 vTexCoord;
out vec4 FragColor;

uniform sampler2D uTexture;
uniform sampler2D uFaceMask; // R = unobstructed face skin, G = foreground hand blocker
uniform int uColorFilter;    // 0=None, 1=SnowMilky, 2=VintageFilm, 3=SoftProMist, 4=CoolEditorial, 5=CyberNeon, 6=ComicInk
uniform float uFilterStrength;
uniform int uWarpType;       // 0=None, 1=AnimeEyes, 2=BigHead, 3=TinyFace, 4=Swirl, 5=Mirror
uniform float uWarpStrength;
uniform float uRadius;
uniform float uTime;
uniform vec2 uFocusPoint;
uniform vec2 uResolution;
uniform int uMirrorX;

// Live AI Face Tracking uniforms (display UV space [0..1])
uniform int uFaceDetected;
uniform vec2 uFaceCenter;
uniform vec2 uLeftEye;
uniform vec2 uRightEye;
uniform vec2 uNoseTip;
uniform vec2 uNoseBridgeMid;
uniform vec2 uMouthCenter;
uniform vec2 uChinTip;
uniform vec2 uLeftJaw;
uniform vec2 uRightJaw;
uniform vec2 uLeftOuterCheek;
uniform vec2 uRightOuterCheek;
uniform vec2 uLeftCheek;
uniform vec2 uRightCheek;
uniform float uFaceWidth;
uniform float uFaceHeight;
uniform float uEyeDistance;
uniform float uLeftEyeWidth;
uniform float uRightEyeWidth;
uniform float uLeftEyeOpen;
uniform float uRightEyeOpen;
uniform float uMouthOpen;
uniform float uWinkActive;

// Independent Beauty controls
uniform float uBeautySmooth;
uniform float uBeautyEyeScale;
uniform float uBeautyFaceSlim;

vec2 applyMirrorInput(vec2 uv) {
    return (uMirrorX == 1) ? vec2(1.0 - uv.x, uv.y) : uv;
}

vec3 sampleSafe(vec2 uv) {
    vec2 clamped = clamp(uv, vec2(0.001), vec2(0.999));
    return texture(uTexture, applyMirrorInput(clamped)).rgb;
}

vec3 sampleOcclusion(vec2 uv) {
    vec2 clamped = clamp(uv, vec2(0.002), vec2(0.998));
    return texture(uFaceMask, applyMirrorInput(clamped)).rgb;
}

vec2 radialEnlarge(vec2 uv, vec2 center, float radius, float strength, float aspect) {
    vec2 delta = uv - center;
    vec2 deltaA = vec2(delta.x * aspect, delta.y);
    float dist = length(deltaA);
    if (dist < radius && radius > 0.001) {
        float t = dist / radius;
        float k = 1.0 - strength * (1.0 - t * t);
        return center + delta * max(0.55, k);
    }
    return uv;
}

// Ultra-Clean Single C2-Smooth Harmonic Lower-Face Contouring (ZERO lagging mask, ZERO dimples, ZERO wavy jaw!)
// Uses ONE unified smooth elliptical field along the lower face so the chin shortens softly and evenly
// without creating dents between multiple overlapping circles or jelly waves during head motion!
vec2 applyCleanFaceSlim(vec2 uv, float strength, float aspect) {
    if (uFaceDetected == 0 || strength <= 0.001) return uv;
    float s = clamp(strength, 0.0, 1.0);

    // Local face-aligned frame (axis from noseTip down to chinTip)
    vec2 axis = vec2((uChinTip.x - uNoseTip.x) * aspect, uChinTip.y - uNoseTip.y);
    float axisLen = max(0.03, length(axis));
    vec2 downDir = axis / axisLen;
    vec2 rightDir = vec2(-downDir.y, downDir.x);

    // Express pixel in normalized local chin-box coords (rx = horizontal across jaw, ry = vertical from mouth to chin)
    vec2 rel = vec2((uv.x - uChinTip.x) * aspect, uv.y - uChinTip.y);
    float lx = dot(rel, rightDir);
    float ly = dot(rel, downDir); // 0 at chinTip, negative upward toward mouth/cheeks

    // 1. Single smooth elliptical bottom chin lift (centered cleanly at chinTip, fading to 0 BEFORE lower lip!)
    float chinToMouth = length(vec2((uChinTip.x - uMouthCenter.x) * aspect, uChinTip.y - uMouthCenter.y));
    float rx = max(0.04, uFaceWidth * 0.42);
    float ry = max(0.03, chinToMouth * 0.88);
    float rEll = length(vec2(lx / rx, ly / ry));
    vec2 dispMetric = vec2(0.0);
    if (rEll < 1.0) {
        // C2 quintic smooth falloff: zero sharp ridge, zero dimples!
        float q = 1.0 - rEll;
        float w = q * q * q * (q * (q * 6.0 - 15.0) + 10.0);
        // Lift gently upward along downDir (reverse lookup adds +downDir)
        dispMetric += downDir * (w * s * chinToMouth * 0.12);
    }

    // 2. Single ultra-gentle inward horizontal taper strictly inside lower cheeks/jaw
    //    (vanishes cleanly well before reaching headset earcups!)
    vec2 midLow = mix(uNoseTip, uChinTip, 0.62);
    vec2 relM = vec2((uv.x - midLow.x) * aspect, uv.y - midLow.y);
    float mx = dot(relM, rightDir);
    float my = dot(relM, downDir);
    float halfJaw = max(0.04, uFaceWidth * 0.44);
    float halfH   = max(0.04, uFaceHeight * 0.34);
    float rOval = length(vec2(mx / halfJaw, my / halfH));
    if (rOval < 1.0) {
        float q = 1.0 - rOval;
        float w = q * q * (3.0 - 2.0 * q);
        // Zero pull at centerline (mx=0), peaking gently near outer cheek/jaw and dying to 0 at rOval=1!
        float sideFactor = clamp(mx / halfJaw, -1.0, 1.0);
        dispMetric += rightDir * (sideFactor * w * s * uFaceWidth * 0.032);
    }

    return uv + vec2(dispMetric.x / aspect, dispMetric.y);
}

// Frequency-preserving natural skin evening (preserves natural pores!)
vec3 naturalSkinEven(vec2 uv, vec2 texel, float strength) {
    vec3 center = sampleSafe(uv);
    float s = clamp(strength, 0.0, 1.0);
    if (s <= 0.01) return center;

    float spread = 1.30 + 1.10 * s;
    float sigmaColor = 0.055 + 0.030 * s;
    vec3 sum = center;
    float wSum = 1.0;

    const vec2 offsets[8] = vec2[8](
        vec2(-1.0,  0.0), vec2( 1.0,  0.0),
        vec2( 0.0, -1.0), vec2( 0.0,  1.0),
        vec2(-0.7, -0.7), vec2( 0.7, -0.7),
        vec2(-0.7,  0.7), vec2( 0.7,  0.7)
    );

    for (int i = 0; i < 8; ++i) {
        vec3 smp = sampleSafe(uv + offsets[i] * texel * spread);
        vec3 diff = smp - center;
        float w = exp(-dot(diff, diff) / (2.0 * sigmaColor * sigmaColor));
        sum += smp * w;
        wSum += w;
    }

    vec3 smoothed = sum / wSum;
    vec3 detail = center - smoothed;
    return mix(center, smoothed + detail * 0.38, s * 0.70);
}

float computeFaceSkinMask(vec2 uv, float aspect) {
    if (uFaceDetected == 0) return 0.0;
    vec2 dFace = uv - uFaceCenter;
    float rx = max(0.05, uFaceWidth * 0.55);
    float ry = max(0.05, uFaceHeight * 0.55);
    float ellipse = length(vec2((dFace.x * aspect) / rx, dFace.y / ry));
    float mask = 1.0 - smoothstep(0.68, 1.06, ellipse);

    float dLE = length(vec2((uv.x - uLeftEye.x) * aspect, uv.y - uLeftEye.y));
    float dRE = length(vec2((uv.x - uRightEye.x) * aspect, uv.y - uRightEye.y));
    float dMo = length(vec2((uv.x - uMouthCenter.x) * aspect, uv.y - uMouthCenter.y));
    mask *= smoothstep(uLeftEyeWidth * 0.48, uLeftEyeWidth * 0.96, dLE);
    mask *= smoothstep(uRightEyeWidth * 0.48, uRightEyeWidth * 0.96, dRE);
    mask *= smoothstep(uEyeDistance * 0.18, uEyeDistance * 0.36, dMo);
    mask *= sampleOcclusion(uv).r;
    return mask;
}

vec3 applySnowMilkyGrade(vec3 col, vec2 uv, vec2 texel, float faceMask, float airyAmount, float coolRoseShift) {
    vec3 safeCol = max(col, vec3(0.001));
    vec3 lifted = pow(safeCol, vec3(0.92)) * vec3(1.018 + 0.014 * coolRoseShift, 1.00, 1.012 + 0.022 * coolRoseShift);
    vec3 b = (sampleSafe(uv + vec2( 2.4,  0.0) * texel)
            + sampleSafe(uv + vec2(-2.4,  0.0) * texel)
            + sampleSafe(uv + vec2( 0.0,  2.4) * texel)
            + sampleSafe(uv + vec2( 0.0, -2.4) * texel)) * 0.25;
    vec3 airy = mix(lifted, max(lifted, b * 1.025), 0.14 * airyAmount);
    airy = airy * (1.0 - 0.025 * airyAmount) + vec3(0.028, 0.024, 0.027) * airyAmount;
    vec3 faceBright = mix(airy, pow(max(airy, vec3(0.001)), vec3(0.95)) * vec3(1.018, 1.004, 1.012), faceMask * 0.32 * airyAmount);
    return mix(col, clamp(faceBright, 0.0, 1.0), clamp(airyAmount, 0.0, 1.0));
}

void main() {
    vec2 uv = vTexCoord;
    float aspect = uResolution.x / max(uResolution.y, 1.0);
    vec2 texel = 1.0 / max(uResolution, vec2(1.0));

    // =========================================================================
    // LAYER A: OPTIONAL BEAUTY SCULPTING & FUN WARPS
    // =========================================================================
    vec2 workUV = uv;
    if (uFaceDetected == 1) {
        if (uBeautyFaceSlim > 0.005) {
            workUV = applyCleanFaceSlim(workUV, uBeautyFaceSlim, aspect);
        }
        if (uBeautyEyeScale > 0.005) {
            workUV = radialEnlarge(workUV, uLeftEye,  uLeftEyeWidth * 1.18,  uBeautyEyeScale * 0.13 * uLeftEyeOpen,  aspect);
            workUV = radialEnlarge(workUV, uRightEye, uRightEyeWidth * 1.18, uBeautyEyeScale * 0.13 * uRightEyeOpen, aspect);
        }
    }

    if (uWarpType == 1 && uFaceDetected == 1) { // Anime Eyes
        float eyeStr = 0.18 + 0.22 * clamp(uWarpStrength, 0.0, 1.4);
        workUV = radialEnlarge(workUV, uLeftEye,  uLeftEyeWidth * 1.38,  eyeStr * uLeftEyeOpen,  aspect);
        workUV = radialEnlarge(workUV, uRightEye, uRightEyeWidth * 1.38, eyeStr * uRightEyeOpen, aspect);
    } else if (uWarpType == 2) { // Big Head
        vec2 delta = workUV - uFocusPoint;
        vec2 deltaA = vec2(delta.x * aspect, delta.y);
        float dist = length(deltaA);
        if (dist < uRadius && uRadius > 0.001) {
            float p = dist / uRadius;
            float f = pow(p, 1.0 + uWarpStrength * 1.35);
            workUV = uFocusPoint + ((dist > 0.0001) ? (delta * (f / p)) : delta);
        }
    } else if (uWarpType == 3) { // Tiny Face
        vec2 delta = workUV - uFocusPoint;
        vec2 deltaA = vec2(delta.x * aspect, delta.y);
        float dist = length(deltaA);
        if (dist < uRadius && uRadius > 0.001) {
            float p = dist / uRadius;
            float f = pow(p, max(0.16, 1.0 - uWarpStrength * 0.72));
            workUV = uFocusPoint + ((dist > 0.0001) ? (delta * (f / p)) : delta);
        }
    } else if (uWarpType == 4) { // Swirl
        vec2 delta = workUV - uFocusPoint;
        vec2 deltaA = vec2(delta.x * aspect, delta.y);
        float dist = length(deltaA);
        if (dist < uRadius && uRadius > 0.001) {
            float p = (uRadius - dist) / uRadius;
            float ang = p * p * uWarpStrength * 6.0;
            float s = sin(ang), c = cos(ang);
            vec2 rot = vec2(deltaA.x * c - deltaA.y * s, deltaA.x * s + deltaA.y * c);
            workUV = uFocusPoint + vec2(rot.x / aspect, rot.y);
        }
    } else if (uWarpType == 5) { // Mirror Symmetry
        if (workUV.x > uFocusPoint.x) workUV.x = uFocusPoint.x - (workUV.x - uFocusPoint.x);
    }

    // =========================================================================
    // LAYER B: PORE-PRESERVING SKIN SMOOTHING (strictly on visible face skin!)
    // Note: Color Grade & Atmosphere Filters now run in Pass 3 (post_filter.frag)
    // ABOVE Makeup & 3D Props so makeup integrates seamlessly with every filter!
    // =========================================================================
    float faceMask = computeFaceSkinMask(uv, aspect);
    vec3 col = (uBeautySmooth > 0.01)
                   ? naturalSkinEven(workUV, texel, uBeautySmooth * faceMask)
                   : sampleSafe(workUV);

    FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
