in vec3 vP; in vec3 vN; in vec2 vUV; flat in int vMat;
layout(location = 0) out vec4 oC;
#ifdef SHADOW
void main() { oC = vec4(1.0); }
#else
void main() {
    int m = vMat;
    vec3 N = normalize(vN);
    if (!gl_FrontFacing) N = -N;
    vec3 V = normalize(uCam.xyz - vP);
    vec3 blk = vec3(0.07, 0.08, 0.11);
    vec3 alb = blk; float spec = 0.12, sp = 24.0, rimk = 0.7;
    vec2 uv = vUV;
    if (m == 1) {           /* body: u = height (feet..crown), v = cos(angle), 1 = belly */
        float u = uv.x, fr = uv.y, sd = sqrt(max(1.0 - fr * fr, 0.0));
        float edge = mix(-0.05, 0.30, smoothstep(0.45, 0.74, u));
        float white = smoothstep(edge - 0.08, edge + 0.08, fr) * (1.0 - smoothstep(0.74, 0.78, u));
        vec3 belly = mix(vec3(0.84, 0.85, 0.84), vec3(0.99, 0.86, 0.50), smoothstep(0.56, 0.75, u) * 0.75);
        float ear = smoothstep(0.73, 0.77, u) * smoothstep(0.90, 0.84, u) * smoothstep(0.45, 0.75, sd) * smoothstep(-0.45, -0.05, fr);
        alb = mix(blk, belly, white);
        alb = mix(alb, vec3(1.0, 0.70, 0.16), ear);
        alb *= 0.95 + 0.05 * n2(vec2(u * 5.0, fr * 1.3) + vP.xz * 0.01);
        spec = mix(0.25, 0.05, white);
    } else if (m == 2) {    /* flipper: black outside, white inside with a black rim */
        float outer = smoothstep(-0.25, 0.25, uv.y);
        alb = mix(mix(vec3(0.9, 0.9, 0.88), blk, smoothstep(0.82, 1.0, uv.x)), blk, outer);
    } else if (m == 3) {    /* beak: black, orange-pink stripe on the lower mandible */
        float lower = smoothstep(0.1, -0.2, uv.y);
        alb = mix(vec3(0.05, 0.05, 0.06), vec3(1.0, 0.45, 0.22), lower * smoothstep(0.85, 0.6, uv.x));
        spec = 0.5; sp = 60.0;
    } else if (m == 4) {    /* eye */
        alb = vec3(0.05, 0.03, 0.02); spec = 1.0; sp = 90.0; rimk = 0.0;
    } else if (m == 5) {    /* feet */
        alb = vec3(0.16, 0.15, 0.16);
    }
    alb = alb * alb;
    float sh = min(shadowAt(vP, N), cookie(vP));
    vec3 c = shade(alb, N, sh, 1.0, 0.0);
    c += alb * (uAmb.rgb * 0.6 + uSunCol.rgb * 0.12) * (0.5 - 0.5 * N.y) * vec3(0.85, 0.92, 1.0);
    vec3 H = normalize(V + uSun.xyz);
    c += uSunCol.rgb * sh * spec * pow(max(dot(N, H), 0.0), sp) * (m == 4 ? 3.0 : 0.6);
    if (m == 4) c += vec3(0.7) * pow(max(dot(N, normalize(V + vec3(0.0, 0.6, 0.0))), 0.0), 60.0);
    float rim = pow(1.0 - max(dot(N, V), 0.0), 3.0);
    c += rim * rimk * (uSunCol.rgb * (0.1 + 0.4 * sh) * 0.25 + uAmb.rgb * 0.5) * max(alb, vec3(0.02)) * 2.0;
    oC = vec4(c, 1.0);
}
#endif
