// weather.glsl: what the weather does to a surface: wet, under snow, in autumn. Needs the block l (sh[6..8].w: how wet, how much snow lies, how far autumn is; src/gpu.c)
#define WET fract(l.sh[6].w)
#define WATER_Y (floor(l.sh[6].w) - 1000.0)        // (the water's level rides along, in whole metres)
#define FROST (floor(l.sh[7].w * 0.5) / 15.0)
#define FROZEN mod(floor(l.sh[7].w), 2.0)                // (the lakes are)
#define LYING (fract(l.sh[7].w) / 0.99)
#define AUTUMN (fract(max(l.sh[8].w, 0.0)) / 0.99)
#define BARE (floor(max(l.sh[8].w, 0.0)) / 15.0)        // how many trees have lost their leaves
#define SPRING max(-l.sh[8].w, 0.0)      // (never both)
#define WIND vec3(cos(float(l.counts.y / 1000) * 0.0174532925), sin(float(l.counts.y / 1000) * 0.0174532925), float(l.counts.y % 1000) * 0.01)      // where it blows (unit), how strong
uint we_h(ivec2 c) { uint x = uint(c.x) * 0x9E3779B1u ^ (uint(c.y) + 0x85ebca6bu) * 0xC2B2AE35u; x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; return x ^ (x >> 16); }
// the rings that raindrops make on water: the slope they add. One drop at a time in each cell, somewhere else every time
vec2 rain_rings(vec2 p, float t, float rain) {
    vec2 g = vec2(0.0);
    for (int k = 0; k < 2; k++) {
        vec2 q = p * (k == 0 ? 2.2 : 3.1) + float(k) * 17.3, c = floor(q); uint h = we_h(ivec2(c)); float f = t * 1.6 + float(h & 1023u) / 1024.0, n = floor(f); f -= n;
        uint h2 = we_h(ivec2(c) + ivec2(int(n) * 7, int(n) * 13)); if (float(h2 >> 20) / 4096.0 > rain) continue;
        vec2 o = c + 0.3 + 0.4 * vec2(float(h2 & 1023u), float(h2 >> 10 & 1023u)) / 1024.0, d = q - o; float r = length(d), w = r - f * 0.62;
        g += d / max(r, 1e-3) * sin(w * 42.0) * exp(-w * w * 260.0) * (1.0 - f) * (1.0 - f);
    }
    return g;
}
// the colour of the light that has come through the crowns: green under leaves, nearly none of it in winter, when it comes past bare twigs (c: what it is in summer)
vec3 through(vec3 c) { return mix(c, vec3(dot(c, vec3(0.33)) * 1.05), 0.88 * BARE); }
