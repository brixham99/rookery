out vec3 vP;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)) * 2.0 - 1.0;
    vec3 P = vec3(uCam.x + p.x * 3000.0, 0.0, uCam.z + p.y * 3000.0);
    vP = P;
    gl_Position = uVP * vec4(P, 1.0);
}
