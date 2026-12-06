in vec4 vC; in float vS;
layout(location = 0) out vec4 oC;
#ifdef LDR
layout(binding = 3) uniform highp sampler2D uDepth;
#endif
void main() {
#ifdef LDR
    if (gl_FragCoord.z > texelFetch(uDepth, ivec2(gl_FragCoord.xy), 0).r) discard;
#endif
    vec2 d = gl_PointCoord * 2.0 - 1.0;
    float r = dot(d, d);
    if (r > 1.0) discard;
    float f = mix(1.0, (1.0 - r) * (1.0 - r), smoothstep(2.0, 7.0, vS));
    oC = vec4(vC.rgb * vC.a * f, vC.a * f);
}
