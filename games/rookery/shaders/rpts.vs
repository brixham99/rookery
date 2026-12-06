layout(location = 0) in vec4 aP;
layout(location = 1) in vec4 aC;
out vec4 vC; out float vS;
void main() {
    vec4 c = uVP * vec4(aP.xyz, 1.0);
    gl_Position = c;
    float px = aP.w * uRes.z * uRes.y * 0.5 / max(c.w, 0.05);
    float k = uRes.y / 270.0;
    gl_PointSize = clamp(px, 1.0 * k, 16.0 * k);
    vS = px;
    vec3 col = aC.rgb;
#ifdef LDR
    col = mix(col, uFog.rgb, 1.0 - exp(-c.w * uFog.w)) * 1.25;
    col = pow(clamp((col * (2.51 * col + 0.03)) / (col * (2.43 * col + 0.59) + 0.14), 0.0, 1.0), vec3(0.4545));
#endif
    vC = vec4(col, aC.a * min(1.0, max(px * px, 0.4)) * smoothstep(1.0, 2.5, c.w));
}
