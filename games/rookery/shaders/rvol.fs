/* low-res volumetrics: polar haze with height falloff, the sun's glare, and snow blowing low across the ground */
in vec2 vUV;
layout(binding = 3) uniform highp sampler2D uDepth;
layout(location = 0) out vec4 oC;
const float bayer[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
const float HB = 0.025;
void main() {
    float d = texture(uDepth, vUV).r;
    vec4 wp4 = uInvVP * vec4(vUV * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    vec3 ro = uCam.xyz, rd = wp4.xyz / wp4.w - ro;
    float dist = d >= 1.0 ? 6000.0 : length(rd);
    rd = normalize(rd);
    float maxd = min(dist, 110.0);
    float mu = dot(rd, uSunD.xyz);
    float ph = 0.0329 / pow(1.3844 - 1.24 * mu, 1.5) + 0.05;
    vec3 sunIn = uSunCol.rgb * ph * 1.4;
    ivec2 ip = ivec2(gl_FragCoord.xy) & 3;
    float j = fract((bayer[ip.y * 4 + ip.x] + 0.5) / 16.0 + uShadow.z * 0.618);
    vec2 wn = normalize(uWind.xy), wc = vec2(-wn.y, wn.x);
    float ws = length(uWind.xy), t = uCam.w;
    const float NS = 8.0;
    vec3 Ls = vec3(0.0); float T = 1.0, f0 = 0.0;
    for (float i = 0.0; i < NS; i += 1.0) {
        float f1 = (i + 1.0) / NS; f1 *= f1;
        float f = mix(f0, f1, j);
        vec3 p = ro + rd * maxd * f;
        float st = maxd * (f1 - f0); f0 = f1;
        float g = max(texture(uMap, muv(p.xz)).r, 0.0);
        vec2 sq = vec2(dot(p.xz, wn), dot(p.xz, wc));
        float streak = smoothstep(0.45, 0.85, n2(sq * vec2(0.004, 0.035) - vec2(t * ws * 0.004, 0.0)) * 0.65 + n2(sq * vec2(0.015, 0.1) - vec2(t * ws * 0.015, 0.0)) * 0.35);
        float drift = uSunCol.w * exp(-max(p.y - g, 0.0) * 2.5) * streak * 0.025;
        float dens = uFog.w * exp(-max(p.y, 0.0) * HB) + drift;
        float e = dens * st;
        Ls += T * e * (sunIn * cookie(p) + uFog.rgb + uAmb.rgb * 2.0 * drift / max(dens, 1e-4));
        T *= exp(-e);
    }
    /* the rest of the ray, analytically (height-falling haze; reaches the sky as well) */
    float y0 = max(ro.y + rd.y * maxd, 0.0), L = dist - maxd, k = HB * rd.y;
    float od = uFog.w * exp(-y0 * HB) * (abs(k) > 1e-5 ? (1.0 - exp(-k * L)) / k : L);
    float Tr = exp(-max(od, 0.0));
    Ls += T * (1.0 - Tr) * (uFog.rgb + sunIn * 0.3);
    T *= Tr;
    oC = vec4(Ls, T);
}
