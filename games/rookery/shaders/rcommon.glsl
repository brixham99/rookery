precision highp float;
precision highp int;
precision highp sampler2DShadow;
layout(std140, binding = 0) uniform Frame {
    mat4 uVP; mat4 uLVP; mat4 uInvVP;
    vec4 uCam;      /* xyz eye, w time */
    vec4 uSun;      /* xyz toward the sun, w 0 */
    vec4 uSunCol;   /* rgb sun radiance, w blowing-snow amount */
    vec4 uAmb;      /* rgb sky ambient (blue), w 0 */
    vec4 uFog;      /* rgb haze radiance, w haze density */
    vec4 uShadow;   /* x 1/size, y half box, z frame, w 0 */
    vec4 uWind;     /* xy wind (x, z) m/s, zw 0 */
    vec4 uRes;      /* xy internal res, z proj[1][1], w half world size */
    vec4 uSkyT;     /* rgb zenith */
    vec4 uSkyH;     /* rgb horizon */
    vec4 uSunD;     /* xyz toward the sun, w sun strength */
};
layout(binding = 1) uniform highp sampler2DShadow uShadowMap;
layout(binding = 4) uniform highp sampler2D uMap;      /* r height, g sun visibility, b meltwater, a blue ice */
layout(binding = 7) uniform highp sampler2D uNoise2;
float n2(vec2 p) { return texture(uNoise2, p).r; }
float ign(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }
vec2 muv(vec2 xz) { return (xz + uRes.w) / (2.0 * uRes.w) * (256.0 / 257.0) + 0.5 / 257.0; }
bool inGrid(vec2 xz) { return max(abs(xz.x), abs(xz.y)) < uRes.w; }
/* sun beyond the shadow map: the snowfield's own ridge and nunatak shadows (the sun never moves) */
float cookie(vec3 wp) {
    if (!inGrid(wp.xz)) return 1.0;
    return clamp((texture(uMap, muv(wp.xz)).g - 0.5) * 2.0, 0.0, 1.0);
}
vec3 sky(vec3 rd, float disc) {
    float e = rd.y;
    vec3 c = pow(e < 0.0 ? uSkyH.rgb * mix(1.0, 0.85, clamp(-e * 4.0, 0.0, 1.0)) : mix(uSkyH.rgb, uSkyT.rgb, pow(clamp(e, 0.0, 1.0), 0.5)), vec3(2.2)) * uSkyT.w;
    float mu = dot(rd, uSunD.xyz);
    vec2 sh = normalize(uSunD.xz);
    float hz = max(dot(normalize(rd.xz + 1e-5), sh), 0.0);
    c = mix(c, vec3(1.15, 0.62, 0.32), exp(-abs(e) * 7.0) * pow(hz, 3.0) * 0.55);
    c += vec3(0.5, 0.18, 0.25) * exp(-abs(e - 0.08) * 9.0) * pow(hz, 6.0) * 0.25;
    c += vec3(1.0, 0.8, 0.58) * uSunD.w * (pow(max(mu, 0.0), 12.0) * 0.3 + pow(max(mu, 0.0), 160.0) * 2.5);
    c += vec3(40.0, 34.0, 26.0) * smoothstep(0.99955, 0.9997, mu) * disc;
    if (rd.y > 0.01) {
        vec2 p = rd.xz / (rd.y + 0.1) * 0.06 + uCam.w * vec2(0.0007, 0.0003);
        float ci = smoothstep(0.5, 0.85, n2(p * vec2(0.6, 3.0)) * 0.7 + n2(p * 2.3 + 0.4) * 0.3);
        vec3 cc = uSunCol.rgb * 0.22 * (1.0 + 3.0 * pow(max(mu, 0.0), 5.0)) + uAmb.rgb * 0.9;
        c = mix(c, cc, ci * 0.35 * smoothstep(0.01, 0.2, rd.y));
    }
    return c;
}
