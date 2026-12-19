#version 450
#extension GL_GOOGLE_include_directive : require
// the plants' depth alone, before their light (tree.frag): the pixels between the leaves are thrown away here. In a crown ten leaves lie behind each other
layout(location = 0) in vec3 v_wp;
layout(location = 2) in vec3 v_uv;
layout(location = 3) in vec4 v_col;
layout(location = 6) in vec3 v_view;
layout(location = 9) flat in vec4 v_fade;
layout(location = 11) flat in vec2 v_pic;
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_alb;
layout(set = 2, binding = 0) uniform sampler2DArray s_tile;
layout(set = 2, binding = 1) uniform sampler2DArray s_pic;
void main() {
    o_col = o_alb = vec4(0.0);
    if (v_fade.x > 0.02) {                              // between two levels: the new one comes in over the old, then the old one goes from behind it, so there are never holes to the sky. Other pixels every frame: the TAA blends them
        float d = fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy) + 5.588238 * floor(v_fade.y), vec2(0.06711056, 0.00583715))));
        if (v_fade.x < 1.0 ? d < v_fade.x * 2.0 - 1.0 : d >= v_fade.x * 2.0 - 2.0) discard;
    }
    float leaf = v_col.a; if (leaf <= 0.5) return;
    float cut = v_fade.z > 9.5 && v_fade.z < 10.5 ? 0.06 + 0.88 * fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy), vec2(0.06711056, 0.00583715))) + 0.61803399 * floor(v_fade.y)) : 0.42;
    const bool rough_ = v_col.a > 1.5 || fract(v_uv.z) > 0.1; const vec3 V = normalize(v_view);
    if (leaf > 1.5) {
        float rnd_ = fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy) + 5.588238 * floor(v_fade.y), vec2(0.06711056, 0.00583715))) + 0.37);
        vec3 at_ = vec3(v_uv.xy, rnd_ < smoothstep(0.12, 0.88, v_pic.y) ? v_pic.x : v_uv.z);
        if (texture(s_pic, at_).a < cut) discard;
    } else {
        float al = texture(s_tile, v_uv).a;
        vec3 fn = cross(dFdx(v_wp), dFdy(v_wp)); float facing = abs(dot(fn, V)) / max(length(fn), 1e-9);
        if (leaf > 0.5 && al < cut + 0.55 * (1.0 - smoothstep(0.08, 0.38, facing)) * step(0.5, v_fade.z) * step(v_fade.z, 9.5) * (rough_ ? 0.4 : 1.0)) discard;      // (a card seen nearly edge on is a smear of its leaves: only the middles of the leaves are left of it)
    }
}
