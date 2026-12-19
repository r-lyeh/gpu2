// a rainbow's light in the direction d (unit, away from the eye) where the sun (toward it: L) shines on drops: the first bow at 42 degrees round the point opposite the sun, red outside; the faint second one at 51, red
// inside; a little more light within the first. 1 is about as much light as the drops send back at the first bow's brightest
vec3 rainbow(vec3 d, vec3 L) {
    float a = degrees(acos(clamp(-dot(d, L), -1.0, 1.0))); vec3 p = (vec3(a) - vec3(42.2, 41.3, 40.3)) / vec3(0.62, 0.62, 0.70), s = (vec3(a) - vec3(50.6, 51.9, 53.3)) / vec3(1.0, 1.0, 1.1);
    return exp(-p * p) + 0.22 * exp(-s * s) + 0.10 * (1.0 - smoothstep(38.5, 42.0, a));
}
