#version 330 core
in vec2 vSceneUV;
in vec2 vDisplayUV;

out vec4 FragColor;

uniform sampler2D uSceneTex; // Complete composited scene (skin + makeup + eyeliner + 3D lashes + 3D props!)
uniform int uColorFilter;    // 0=None, 1=SnowMilky, 2=StrawberryMilk, 3=VintageFilm, 4=SoftProMist,
                             // 5=SakuraDream, 6=FujiClassic, 7=CoolEditorial, 8=CyberNeon, 9=ComicInk,
                             // 10=MangaTone, 11=PopArtComic, 12=AnimePainterly, 13=NeonSketch
uniform float uFilterStrength;
uniform float uFilmGrain;    // Standalone Film Grain (works over EVERY filter, including None!)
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

// Standalone organic 35mm film grain (compositable over ANY filter!)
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

// Sobel edge magnitude for crisp comic/manga/anime lineart
float computeSobelEdge(vec2 uv, vec2 texel, float radius) {
    vec2 d = texel * radius;
    vec3 tl = sampleScene(uv + vec2(-d.x,  d.y));
    vec3 tc = sampleScene(uv + vec2( 0.0,  d.y));
    vec3 tr = sampleScene(uv + vec2( d.x,  d.y));
    vec3 ml = sampleScene(uv + vec2(-d.x,  0.0));
    vec3 mr = sampleScene(uv + vec2( d.x,  0.0));
    vec3 bl = sampleScene(uv + vec2(-d.x, -d.y));
    vec3 bc = sampleScene(uv + vec2( 0.0, -d.y));
    vec3 br = sampleScene(uv + vec2( d.x, -d.y));
    vec3 gx = -tl - 2.0 * ml - bl + tr + 2.0 * mr + br;
    vec3 gy = -tl - 2.0 * tc - tr + bl + 2.0 * bc + br;
    return length(gx) + length(gy);
}

// Rotated Ben-Day / Manga halftone dot pattern [0..1]
float halftoneDots(vec2 fragPx, float cellSize, float angleRad, float dotFill) {
    float c = cos(angleRad), s = sin(angleRad);
    vec2 rot = vec2(fragPx.x * c - fragPx.y * s, fragPx.x * s + fragPx.y * c);
    vec2 cell = fract(rot / cellSize) - 0.5;
    float d = length(cell);
    float r = clamp(dotFill, 0.0, 0.68) * 0.68;
    return 1.0 - smoothstep(r - 0.06, r + 0.06, d);
}

void main() {
    vec2 uv = vSceneUV;
    vec2 texel = 1.0 / max(uResolution, vec2(1.0));
    float aspect = uResolution.x / max(uResolution.y, 1.0);
    vec2 fragPx = vSceneUV * uResolution;
    vec3 col = sampleScene(uv);
    float fStr = clamp(uFilterStrength, 0.0, 1.2);
    float str01 = clamp(fStr, 0.0, 1.0);

    if (uColorFilter > 0 && fStr > 0.005) {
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
        // 2. BERRY MILK (StrawberryMilk) — Creamy Korean/Douyin pink-peach pastel aesthetic
        else if (uColorFilter == 2) {
            vec3 bloom = sampleSoftBloom(uv, texel, 2.6, 5.4);
            vec3 creamy = mix(col, bloom, 0.24 * str01);
            creamy = pow(max(creamy, vec3(0.001)), vec3(0.90, 0.95, 0.94));
            vec3 shadowTint = vec3(0.068, 0.026, 0.044);
            vec3 hiTint     = vec3(1.035, 0.980, 1.005);
            creamy = creamy * 0.91 * hiTint + shadowTint * (1.0 - luma * 0.65);
            float cLuma = dot(creamy, vec3(0.299, 0.587, 0.114));
            creamy = mix(vec3(cLuma), creamy, 1.12);
            col = mix(col, clamp(creamy, 0.0, 1.0), str01);
        }
        // 3. VINTAGE 35MM — Warm Kodak Gold 35mm color curve (grain now controlled independently!)
        else if (uColorFilter == 3) {
            vec3 film = pow(safeCol, vec3(1.18, 1.26, 1.32)) * vec3(1.03, 1.00, 0.96);
            float hiW = smoothstep(0.58, 0.94, luma);
            film = mix(film, col * vec3(0.94, 0.93, 0.90), hiW * 0.42);
            film = film * 0.95 + vec3(0.028, 0.020, 0.015);
            float fLuma = dot(film, vec3(0.299, 0.587, 0.114));
            film = mix(vec3(fLuma), film, 1.16);
            col = mix(col, clamp(film, 0.0, 1.0), str01);
        }
        // 4. SOFT PRO-MIST — Dreamy Tiffen Black Pro-Mist cinematic pastel halation
        else if (uColorFilter == 4) {
            vec3 bloom = sampleSoftBloom(uv, texel, 3.0, 6.2);
            vec3 dreamy = mix(col, bloom, 0.36 * min(fStr, 1.1));
            dreamy = pow(max(dreamy, vec3(0.001)), vec3(1.03, 1.05, 1.09)) * vec3(1.028, 0.996, 0.972);
            dreamy = dreamy * 0.94 + vec3(0.036, 0.028, 0.028);
            col = mix(col, clamp(dreamy, 0.0, 1.0), str01);
        }
        // 5. SAKURA DREAM — Japanese cherry-blossom rose-lilac airy pastel halo
        else if (uColorFilter == 5) {
            vec3 bloom = sampleSoftBloom(uv, texel, 3.0, 6.4);
            vec3 sak = mix(col, bloom, 0.30 * str01);
            sak = pow(max(sak, vec3(0.001)), vec3(0.92, 0.97, 0.91));
            vec3 shLilac = vec3(0.048, 0.024, 0.068) * (1.0 - smoothstep(0.10, 0.72, luma));
            vec3 hiPink  = vec3(1.045, 0.975, 1.035);
            sak = sak * 0.93 * hiPink + shLilac;
            col = mix(col, clamp(sak, 0.0, 1.0), str01);
        }
        // 6. FUJI CLASSIC — Fujifilm Classic Chrome (cool emerald-teal shadows, creamy warm skin!)
        else if (uColorFilter == 6) {
            vec3 sCurve = col * col * (3.0 - 2.0 * col);
            vec3 fuji = mix(col, sCurve, 0.30);
            float shMask = 1.0 - smoothstep(0.08, 0.55, luma);
            float hiMask = smoothstep(0.48, 0.92, luma);
            fuji += vec3(-0.015, 0.022, 0.032) * shMask;
            fuji *= mix(vec3(1.0), vec3(1.035, 1.015, 0.955), hiMask);
            float fLuma = dot(fuji, vec3(0.299, 0.587, 0.114));
            fuji = mix(vec3(fLuma), fuji, 1.08);
            col = mix(col, clamp(fuji, 0.0, 1.0), str01);
        }
        // 7. COOL EDITORIAL — Crisp cool magazine fashion grade
        else if (uColorFilter == 7) {
            vec3 cool = mix(vec3(luma), col, 0.78) * vec3(0.96, 0.985, 1.05);
            cool = cool * 0.97 + vec3(0.012, 0.016, 0.028) * (1.0 - luma);
            col = mix(col, clamp(cool, 0.0, 1.0), 0.72 * str01);
        }
        // 8. CYBER NEON — Electric cyan/magenta RGB chromatic split + wink glitch scanlines
        else if (uColorFilter == 8) {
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
        // 9. COMIC INK — Bold vibrant cel-shaded comic ink
        else if (uColorFilter == 9) {
            float edge = computeSobelEdge(uv, texel, 1.0);
            float levels = mix(10.0, 4.5, str01);
            vec3 vivid = mix(vec3(luma), col, 1.24);
            vec3 quant = floor(clamp(vivid, 0.0, 1.0) * levels + 0.5) / levels;
            float ink = smoothstep(0.62, 1.15, edge * (0.7 + fStr));
            col = mix(col, mix(quant, vec3(0.06, 0.05, 0.09), ink), str01);
        }
        // 10. MANGA SCREENTONE — Shojo pastel-rose/cream manga ink + authentic angled Ben-Day screentone shadows!
        else if (uColorFilter == 10) {
            vec3 soft = sampleSoftBloom(uv, texel, 1.4, 2.8);
            float sLuma = dot(soft, vec3(0.299, 0.587, 0.114));
            // Soft shojo pastel cel bands (warm creamy rose/blush highlights, soft plum-rose shadows — colorful, NOT B&W!)
            float levels = mix(9.0, 5.0, str01);
            vec3 pastel = pow(max(soft, vec3(0.001)), vec3(0.88, 0.94, 0.92)) * vec3(1.04, 0.98, 1.01);
            pastel = mix(vec3(sLuma), pastel, 0.92);
            vec3 cel = floor(clamp(pastel, 0.0, 1.0) * levels + 0.5) / levels;
            // Subtle angled manga screentone dots in mid-shadows
            float shadowAmt = smoothstep(0.62, 0.16, sLuma);
            float dots = halftoneDots(fragPx, 5.2, 0.785, shadowAmt * 0.78);
            cel = mix(cel, cel * vec3(0.76, 0.66, 0.78), dots * shadowAmt * 0.55);
            // Crisp dark-plum Japanese manga ink contours
            float edge = computeSobelEdge(uv, texel, 1.05);
            float ink = smoothstep(0.54, 1.05, edge * (0.85 + 0.85 * fStr));
            vec3 manga = mix(cel, vec3(0.14, 0.08, 0.15), ink * 0.92);
            col = mix(col, clamp(manga, 0.0, 1.0), str01);
        }
        // 11. POP ART COMIC — Vibrant Spider-Verse / graphic-novel pop colors + halftone dots & bold ink!
        else if (uColorFilter == 11) {
            vec3 smoothBase = sampleSoftBloom(uv, texel, 1.2, 2.4);
            float bLuma = dot(smoothBase, vec3(0.299, 0.587, 0.114));
            // Punchy saturated Pop Art color quantization
            vec3 punch = mix(vec3(bLuma), smoothBase, 1.52);
            punch = (punch - 0.5) * 1.18 + 0.52;
            float levels = mix(8.0, 4.0, str01);
            vec3 pop = floor(clamp(punch, 0.0, 1.0) * levels + 0.5) / levels;
            // Spider-Verse stylized dual-angle halftone dots (magenta/cyan accent dots in shadows + white dots on bright highlights!)
            float shDot = halftoneDots(fragPx, 6.4, 0.52, smoothstep(0.52, 0.12, bLuma) * 0.80);
            float hiDot = halftoneDots(fragPx, 5.8, -0.52, smoothstep(0.76, 0.98, bLuma) * 0.55);
            pop = mix(pop, pop * vec3(0.65, 0.55, 0.85), shDot * 0.45);
            pop = mix(pop, vec3(1.0, 0.98, 0.94), hiDot * 0.35);
            // Bold comic book ink linework
            float edge = computeSobelEdge(uv, texel, 1.15);
            float ink = smoothstep(0.58, 1.02, edge * (0.9 + fStr));
            vec3 outPop = mix(pop, vec3(0.05, 0.03, 0.08), ink);
            col = mix(col, clamp(outPop, 0.0, 1.0), str01);
        }
        // 12. ANIME WATERCOLOR — Soft Studio Ghibli / Shinkai painterly cel-wash + delicate warm-brown anime lineart!
        else if (uColorFilter == 12) {
            vec3 paint = sampleSoftBloom(uv, texel, 2.2, 4.6);
            float pLuma = dot(paint, vec3(0.299, 0.587, 0.114));
            vec3 vibrant = mix(vec3(pLuma), paint, 1.22);
            // Soft painterly luminance quantization (smooth steps — dreamy anime film, not harsh blocks!)
            float steppedLuma = floor(pLuma * 6.5 + 0.5) / 6.5;
            float softLuma = mix(pLuma, steppedLuma, 0.52);
            vec3 anime = vibrant * (softLuma / max(0.04, pLuma));
            // Luminous sunlit Shinkai sky/highlight bloom
            anime = mix(anime, anime * vec3(1.06, 1.03, 1.02) + vec3(0.035, 0.028, 0.045), smoothstep(0.55, 0.95, pLuma) * 0.45);
            // Delicate warm-espresso hand-drawn anime lineart
            float edge = computeSobelEdge(uv, texel, 1.0);
            float ink = smoothstep(0.62, 1.22, edge * (0.8 + 0.8 * fStr));
            anime = mix(anime, vec3(0.22, 0.14, 0.18), ink * 0.78);
            col = mix(col, clamp(anime, 0.0, 1.0), str01);
        }
        // 13. NEON SKETCH — Glowing cyan/magenta electric sketch contours over stylized dark-velvet scene!
        else if (uColorFilter == 13) {
            float edge = computeSobelEdge(uv, texel, 1.15);
            float glowEdge = smoothstep(0.32, 1.15, edge * (0.9 + fStr));
            float coreEdge = smoothstep(0.68, 1.35, edge * (0.9 + fStr));
            // Dark moody velvet underlayer preserving stylized colors & makeup
            vec3 velvet = pow(safeCol, vec3(1.38)) * vec3(0.58, 0.50, 0.72);
            float grad = clamp(vDisplayUV.x * 0.65 + vDisplayUV.y * 0.35 + 0.15 * sin(uTime * 1.8), 0.0, 1.0);
            vec3 neonCol = mix(vec3(0.10, 0.95, 1.00), vec3(1.00, 0.22, 0.76), grad);
            vec3 sketched = velvet + neonCol * glowEdge * 0.95 + vec3(1.0, 0.95, 1.0) * coreEdge * 0.45;
            col = mix(col, clamp(sketched, 0.0, 1.0), str01);
        }
    }

    // STANDALONE ORGANIC FILM GRAIN — applies cleanly on top of ANY active filter (or Raw HD)!
    if (uFilmGrain > 0.005) {
        col = applyOrganicGrain(col, 0.068 * clamp(uFilmGrain, 0.0, 1.3));
    }

    FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
