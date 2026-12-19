#version 450
// the spiders' webs in the bushes and on the trunks: src/flora.c says where (Flora.web), sock.frag draws them
layout(set = 1, binding = 0) uniform S { mat4 vp; vec4 cam; vec4 rt, up; vec4 sun, sunc, amb; vec4 box; vec4 wind; vec4 hp; vec4 can0, can1; } u;      // = sock.vert's
layout(set = 1, binding = 1) uniform W { vec4 w[32]; } l;      // xyz: the middle, w: which way it faces + 10 times its size in cm
layout(location = 0) out vec2 v_q;
layout(location = 1) out vec4 v_c;
layout(location = 2) out vec3 v_s;
layout(location = 3) out vec3 v_wp;
layout(location = 4) flat out ivec2 v_k;
void main() {
    vec4 w = l.w[gl_InstanceIndex]; float cm = floor(w.w / 10.0), a = w.w - cm * 10.0, size = cm * 0.01; const vec2 T[3] = vec2[3](vec2(-1.7320508, -1.0), vec2(1.7320508, -1.0), vec2(0.0, 2.0));
    vec2 q = T[gl_VertexIndex]; vec3 ax = vec3(cos(a), 0.0, sin(a)), ay = normalize(vec3(-0.2 * sin(a), 1.0, 0.2 * cos(a))), C = w.xyz + vec3(u.wind.x, 0.0, u.wind.y) * 0.012 * u.wind.z * sin(u.cam.w * 1.9 + a * 7.0);
    float d = length(C - u.cam.xyz), mu = dot((C - u.cam.xyz) / d, u.sun.xyz), dew = u.box.x; vec3 P = C + (ax * q.x + ay * q.y) * size;
    v_q = q; v_k = ivec2(1, int(a * 1000.0)); v_wp = P;
    v_c = vec4(u.amb.rgb * 0.9 * u.sunc.w, (0.16 + 0.84 * dew) * smoothstep(5.0, 9.0, 2.0 * size / d * u.rt.w)); v_s = u.sunc.rgb * (0.12 + 2.4 * smoothstep(0.55, 0.95, mu) * max(dew, 0.25)) * u.sunc.w;
    gl_Position = u.vp * vec4(P, 1.0);
}
