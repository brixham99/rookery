in vec3 vP; in vec3 vN; in vec2 vM;
layout(location = 0) out vec4 oC;
void main() {
    vec4 mp = inGrid(vP.xz) ? texture(uMap, muv(vP.xz)) : vec4(vP.y, 1.0, 0.0, 0.0);
    vec3 N = normalize(vN);
    vec2 q = vP.xz;
    vec3 V = uCam.xyz - vP; float d = length(V); V /= d;
    float rock = vM.x * (1.0 - 0.75 * smoothstep(0.78, 0.92, N.y));
    /* sastrugi: wind-carved ripples, long along the wind, tilting the normal across it */
    vec2 wn = normalize(uWind.xy), wc = vec2(-wn.y, wn.x);
    vec2 sq = vec2(dot(q, wn), dot(q, wc)) * vec2(0.012, 0.08);
    float g = n2(sq) * (1.0 - rock);
    float nb = n2(q * 0.013), nf = n2(q * 0.11 + 0.3);
    vec3 alb = mix(vec3(0.88, 0.91, 0.97), vec3(0.97, 0.98, 1.0), nb * 0.6 + nf * 0.4);
    float slope = 1.0 - normalize(vN).y;
    alb *= 0.96 + 0.05 * g;
    alb = mix(alb, vec3(0.60, 0.80, 0.92), smoothstep(0.45, 0.85, slope) * (1.0 - rock) * 0.5);
    alb = mix(alb, vec3(0.56, 0.80, 0.92), mp.a * 0.5);
    float pw = smoothstep(0.3, 0.8, mp.b); pw *= pw;
    alb = mix(alb, vec3(0.12, 0.60, 0.70), pw);
    alb = mix(alb, mix(vec3(0.26, 0.23, 0.22), vec3(0.42, 0.37, 0.33), nf), rock);
    if (vP.y < -0.15) alb = mix(vec3(0.45, 0.66, 0.70), vec3(0.06, 0.20, 0.36), clamp(-vP.y / 8.0, 0.0, 1.0));
    alb *= alb;
    float sh = min(shadowAt(vP, N), cookie(vP));
    vec3 c = shade(alb, N, sh, 1.0, 0.0);
    float snow = (1.0 - rock) * (1.0 - pw);
    vec3 H = normalize(V + uSun.xyz);
    c += uSunCol.rgb * sh * pow(max(dot(N, H), 0.0), 24.0) * 0.22 * snow;
    if (pw > 0.01) {
        vec3 R = reflect(-V, vec3(0.0, 1.0, 0.0));
        float F = 0.03 + 0.97 * pow(1.0 - max(V.y, 0.0), 5.0);
        c = mix(c, sky(R, 0.0), F * pw * 0.85);
        c += uSunCol.rgb * sh * pow(max(H.y, 0.0), 600.0) * 30.0 * pw;
    }
    /* sun sparkle: ice grains catching the low sun, they twinkle as the view moves */
    uvec2 ic = uvec2(ivec2(floor(q * 24.0)) + 65536);
    uint u = ic.x * 1664525u ^ ic.y * 1013904223u;
    u ^= u >> 16; u *= 0x7feb352du; u ^= u >> 15; u *= 0x846ca68bu; u ^= u >> 16;
    vec3 fn = normalize(vec3(float(u & 255u) / 255.0 - 0.5, 0.9, float((u >> 8) & 255u) / 255.0 - 0.5));
    float gl = smoothstep(0.9965, 0.9995, dot(fn, H)) * step(0.55, float(u >> 24) / 255.0);
    c += uSunCol.rgb * sh * gl * 0.45 * snow * (1.0 - smoothstep(6.0, 26.0, d));
    oC = vec4(c, 1.0);
}
