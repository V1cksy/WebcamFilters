#version 330 core
in vec4 vColor;
in vec2 vLocal;
in vec2 vScreenUV;

uniform sampler2D uFaceMask;
uniform int uMirrorX;
uniform float uIsLensGlass; // 1.0 = translucent tinted glass with glossy reflections, 0.0 = metallic rim/arm
uniform float uYaw;

out vec4 FragColor;

void main() {
    vec2 maskUV = (uMirrorX == 1) ? vec2(1.0 - vScreenUV.x, vScreenUV.y) : vScreenUV;
    float handBlock = texture(uFaceMask, clamp(maskUV, vec2(0.002), vec2(0.998))).g;
    float vis = 1.0 - handBlock;
    if (vis < 0.01) discard;

    if (uIsLensGlass > 0.5) {
        // Real translucent rose-tinted glass lens: lets your real eyes show clearly underneath!
        vec2 p = vLocal;
        // Soft glossy diagonal glass reflection streaks that shift subtly as you rotate your head!
        float shift = uYaw * 0.35;
        float diag1 = abs((p.x + p.y * 0.85) + 0.28 - shift);
        float diag2 = abs((p.x + p.y * 0.85) - 0.12 - shift);
        float shine1 = (1.0 - smoothstep(0.04, 0.20, diag1)) * 0.28;
        float shine2 = (1.0 - smoothstep(0.02, 0.09, diag2)) * 0.14;

        // Subtle glass thickness gradient (slightly richer rose near top/rim, crystal clear in center over pupil!)
        float edge = clamp(length(p), 0.0, 1.0);
        float centerClear = mix(0.68, 1.08, edge * edge);
        vec3 col = mix(vColor.rgb, vec3(1.0, 0.96, 0.99), clamp(shine1 + shine2, 0.0, 0.72));
        float alpha = clamp(vColor.a * centerClear + shine1 * 0.55 + shine2 * 0.45, 0.0, 0.72) * vis;
        FragColor = vec4(col, alpha);
    } else {
        // Sleek satin rose-gold / metallic frame rim & 3D temple arm with subtle cylindrical sheen
        float sheen = 0.86 + 0.22 * (1.0 - abs(vLocal.y));
        FragColor = vec4(clamp(vColor.rgb * sheen, 0.0, 1.0), vColor.a * vis);
    }
}
