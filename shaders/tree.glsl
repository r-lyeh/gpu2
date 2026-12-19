// tree.glsl: what the plants' two stages share: how far the sun's light goes through a crown. q: the point in the crown's own space (the crown is the unit ball), ir: 1 / the crown's radius and half
// height; L: toward the sun. The way through the leaves in metres, then the share that comes through (r: the crown's radius: a big crown is no denser than a small one, only deeper).
float crown_sun(vec3 q, vec2 ir, vec3 L) {
    vec3 d = vec3(L.x * ir.x, L.y * ir.y, L.z * ir.x);
    float a = dot(d, d), b = dot(q, d), c = dot(q, q) - 1.0, k = b * b - a * c;
    if (k <= 0.0) return 1.0;
    k = sqrt(k);
    float t1 = (-b + k) / a, t0 = max((-b - k) / a, 0.0);
    return exp(-max(t1 - t0, 0.0) * ir.x * 2.0);
}
