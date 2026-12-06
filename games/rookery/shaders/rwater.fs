in vec3 vP;
layout(location = 0) out vec4 oC;
void main() {
    vec2 q = vP.xz;
    float gh = texture(uMap, muv(q)).r;
    if (gh > 0.05) discard;
    float depth = max(-gh, 0.0), t = uCam.w;
    vec3 V = uCam.xyz - vP; float dist = length(V); V /= dist;
    vec2 g = vec2(n2(q * 0.07 + t * vec2(0.02, 0.012)) - n2(q * 0.07 + vec2(0.37, 0.11) - t * vec2(0.014, 0.02)),
                  n2(q * 0.17 + 0.5 + t * 0.03) - n2(q * 0.17 + vec2(0.15, 0.8) - t * 0.026));
    float k = 0.7 * (1.0 - smoothstep(30.0, 700.0, dist)) + 0.08;
    vec3 N = normalize(vec3(g.x * k, 1.0, g.y * k));
    vec3 R = reflect(-V, N); R.y = abs(R.y);
    float F = 0.02 + 0.98 * pow(1.0 - max(dot(N, V), 0.0), 5.0);
    float sh = cookie(vP);
    vec3 H = normalize(V + uSun.xyz);
    float nh = max(dot(N, H), 0.0);
    vec3 glint = uSunCol.rgb * sh * (pow(nh, 500.0) * 70.0 + pow(nh, 50.0) * 0.8);
    vec3 deep = mix(vec3(0.03, 0.20, 0.24), vec3(0.008, 0.04, 0.10), clamp(depth / 7.0, 0.0, 1.0));
    vec3 body = deep * (uAmb.rgb + uSunCol.rgb * 0.25 * sh);
    float opac = clamp(depth * 0.45 + 0.25, 0.0, 1.0);
    vec3 c = body * (1.0 - F) * opac + sky(R, 0.0) * F + glint;
    float a = F + (1.0 - F) * opac;
    /* brash ice drifting offshore and foam along the ice edge */
    float brash = smoothstep(0.64, 0.70, n2(q * 0.035 + t * 0.0012)) * smoothstep(0.42, 0.6, n2(q * 0.19)) * (1.0 - smoothstep(30.0, 900.0, dist));
    float foam = smoothstep(0.3, 0.0, depth) * smoothstep(0.4, 0.7, n2(q * 0.5 + t * 0.06)) * 0.8;
    float ice = max(brash, foam);
    vec3 icec = (uAmb.rgb * 0.75 + uSunCol.rgb * sh * 0.22) * 0.8;
    c = mix(c, icec, ice); a = mix(a, 1.0, ice);
    oC = vec4(c, a);
}
