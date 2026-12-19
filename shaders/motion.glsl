// motion.glsl: how far a pixel's thing has moved by itself since the last frame (the camera's own move is left out: the resolve knows that one). The plants write it where the others write their albedo, which they
// do not have: red is 0 there, and never 0 in an albedo (prop.frag, terrain.glsl). x, y: a signed root of the way in the picture (clip space), so a hundredth of a pixel still counts. 1 is 0.1: 16 pixels of 320
vec4 mo_put(vec2 d) { vec2 a = clamp(d * 10.0, -1.0, 1.0); return vec4(0.0, (sign(a) * sqrt(abs(a)) * 127.0 + 128.0) / 255.0, 1.0); }
vec2 mo_get(vec4 a) { if (a.r > 0.001 || a.a < 0.99 || a.g < 0.001) return vec2(0.0); vec2 q = (floor(a.gb * 255.0 + 0.5) - 128.0) / 127.0; return sign(q) * q * q * 0.1; }
