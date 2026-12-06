layout(location = 0) in vec3 aP;
layout(location = 1) in vec3 aN;
layout(location = 2) in vec2 aUV;
layout(location = 3) in vec4 aC;
out vec3 vP; out vec3 vN; out vec2 vUV; flat out int vMat;
void main() {
    vP = aP; vN = aN; vUV = aUV; vMat = int(aC.a * 255.0 + 0.5);
#ifdef SHADOW
    gl_Position = uLVP * vec4(aP, 1.0);
#else
    gl_Position = uVP * vec4(aP, 1.0);
#endif
}
