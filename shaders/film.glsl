// film.glsl: the way a colour travels from the light to the screen. The scene's shaders write exposed, linear light through hdr_enc (a reversible curve: 0..infinity in 0..1, close to the eye's
// steps, so 10 bits a channel hold it), the resolve works on that, and only the last step (grade.frag) takes it back to light and puts it on film. One curve in one place.
vec3 hdr_enc(vec3 c) { c = max(c, vec3(0.0)); return pow(c / (1.0 + c), vec3(1.0 / 2.2)); }
vec3 hdr_dec(vec3 e) { vec3 x = min(pow(clamp(e, 0.0, 1.0), vec3(2.2)), vec3(0.998)); return x / (1.0 - x); }
// the look's sky colours are given as they should appear: the light that the old curve (ACES, Narkowicz) showed as this colour
vec3 sky_light(vec3 shown) {
    vec3 q = pow(clamp(shown, 0.0, 0.985), vec3(2.2));
    vec3 a = 2.51 - 2.43 * q, b = 0.03 - 0.59 * q, c = -0.14 * q;
    return (-b + sqrt(b * b - 4.0 * a * c)) / (2.0 * a);
}
