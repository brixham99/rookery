in vec2 vUV;
layout(location = 0) out vec4 oC;
void main() {
    vec4 w = uInvVP * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);
    oC = vec4(sky(normalize(w.xyz / w.w - uCam.xyz), 1.0), 1.0);
}
