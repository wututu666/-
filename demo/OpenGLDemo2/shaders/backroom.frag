#version 330 core
in vec3  vPos;
in vec3  vN;
in vec2  vUV;
in float vMat;
out vec4 FragColor;

uniform vec3  uCamPos;
uniform vec3  uLightPos[8];
uniform vec3  uLightColor[8];
uniform int   uNumLights;
uniform float uTime;
uniform vec3  uFogColor;
uniform float uFogDensity;

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}
float valueNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
float fbm(vec2 p) {
    float s = 0.0, a = 0.5;
    for (int i = 0; i < 4; ++i) {
        s += a * valueNoise(p);
        p *= 2.03;
        a *= 0.5;
    }
    return s;
}

vec3 wallpaper(vec2 uv) {
    float stripe = 0.5 + 0.5 * sin(uv.x * 10.0);
    float n = fbm(uv * vec2(0.85, 0.55));
    vec3 c = mix(vec3(0.58, 0.53, 0.33), vec3(0.76, 0.71, 0.47), 0.30 + 0.35 * stripe);
    c *= 0.76 + 0.40 * n;
    float seam = smoothstep(0.485, 0.5, abs(fract(uv.x / 1.15) - 0.5));
    c *= 1.0 - 0.16 * seam;
    float stain = smoothstep(0.60, 0.80, fbm(uv * 0.22 + vec2(4.7, 9.1)));
    c = mix(c, vec3(0.30, 0.29, 0.19), stain * 0.60);
    c *= 0.80 + 0.20 * smoothstep(0.0, 1.1, mod(uv.y, 3.0));
    return c;
}
vec3 carpet(vec2 uv) {
    vec2 p = uv * 2.6;
    float n = fbm(p * 0.9);
    float weave = 0.5 + 0.5 * sin(p.x * 38.0) * sin(p.y * 38.0);
    vec3 c = mix(vec3(0.26, 0.22, 0.15), vec3(0.40, 0.34, 0.22), n);
    c *= 0.86 + 0.14 * weave;
    float damp = smoothstep(0.58, 0.83, fbm(p * 0.30 + vec2(11.3, 3.7)));
    return mix(c, vec3(0.15, 0.15, 0.12), damp * 0.65);
}
vec3 ceiling(vec2 uv) {
    vec2 p = uv / 0.62;
    vec2 g = abs(fract(p) - 0.5);
    float grid = smoothstep(0.455, 0.5, max(g.x, g.y));
    float n = fbm(p * 0.75);
    vec3 c = mix(vec3(0.60, 0.59, 0.51), vec3(0.75, 0.74, 0.64), n);
    c *= 1.0 - 0.38 * grid;
    float yellow = smoothstep(0.62, 0.84, fbm(p * 0.20 + vec2(7.1, 2.3)));
    return mix(c, vec3(0.50, 0.47, 0.33), yellow * 0.55);
}

void main() {
    int m = int(vMat + 0.5);
    vec3 base;
    bool emissive = false;
    if      (m == 0) base = wallpaper(vUV);
    else if (m == 1) base = carpet(vUV);
    else if (m == 2) base = ceiling(vUV);
    else { base = vec3(1.0, 0.95, 0.78) * 1.35; emissive = true; }

    vec3 N = normalize(vN);
    vec3 V = normalize(uCamPos - vPos);
    vec3 color;
    if (emissive) {
        base *= 0.96 + 0.04 * sin(uTime * 1.6 + vUV.y * 12.0);
        color = base;
    } else {
        vec3 lit = base * 0.13;
        for (int i = 0; i < 8; ++i) {
            if (i >= uNumLights) break;
            vec3 L = uLightPos[i] - vPos;
            float d = length(L);
            L /= max(d, 0.001);
            float att  = 1.0 / (1.0 + 0.09 * d + 0.035 * d * d);
            float diff = max(dot(N, L), 0.0) * 0.82 + 0.18;
            vec3  H    = normalize(L + V);
            float spec = pow(max(dot(N, H), 0.0), 22.0) * 0.16;
            lit += (base * diff + spec) * uLightColor[i] * att;
        }
        color = lit;
    }

    // ---- fog: exp2 for distance + smoothstep for near field ----
    float dist    = length(vPos - uCamPos);
    vec3  viewDir = (vPos - uCamPos) / max(dist, 0.001);

    float d      = uFogDensity * dist * 1.6;
    float fogExp = 1.0 - exp(-d * d);
    float fogLin = smoothstep(0.0, 26.0, dist) * 0.55;
    float fog    = max(fogExp, fogLin);

    // low areas are slightly foggier (works with the ramp)
    float heightFade = clamp((vPos.y - 0.15) / 3.6, 0.0, 1.0);
    fog *= mix(1.06, 0.88, heightFade);

    // lamp halos scattered inside the fog
    vec3 fogCol = uFogColor;
    for (int i = 0; i < 8; ++i) {
        if (i >= uNumLights) break;
        vec3  toL   = uLightPos[i] - uCamPos;
        float along = clamp(dot(toL, viewDir), 0.0, dist);
        vec3  nearP = uCamPos + viewDir * along;
        float sep   = length(uLightPos[i] - nearP);
        float halo  = exp(-sep * sep * 0.085);
        fogCol += uLightColor[i] * (halo * 0.075 * smoothstep(2.0, 12.0, dist));
    }
    fogCol = min(fogCol, vec3(0.55));

    float fogMax = 0.92;
    if (emissive) fogMax = 0.55;
    fog = clamp(fog, 0.0, fogMax);
    FragColor = vec4(mix(color, fogCol, fog), 1.0);
}
