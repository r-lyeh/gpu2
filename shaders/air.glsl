// air.glsl: the light of the sky. One closed form for every place that asks (the background, the haze, reflections, the sky cube; src/lightlist.c lt_air is the same in C, for the sky's light on
// surfaces), so they always agree. The air is flat and thins out with height: the sun's light scattered once on the way to the eye then has an exact answer, with no texture and no loop, and
// it does by itself what a painted gradient has to be told: a deep blue zenith, a pale horizon, a yellow then red low sun, blue shadows after sunset. What was scattered more than once
// comes as one colour (a1.rgb). Radiance in the renderer's unit: a white surface facing the sun outside the air is a0.rgb.
//   a0: the sun above the air (rgb), the haze's optical depth (w)      a1: the light scattered many times (rgb), 1 when this sky is on (w; 0: the look's painted gradient)
const vec3 AIR_R = vec3(0.046, 0.108, 0.265), AIR_O = vec3(0.012, 0.036, 0.002);      // optical depths straight up: the air's molecules, the ozone
float air_mass(float y) { y = max(y, 0.0); return 1.0 / (y + 0.025 * exp(-11.0 * y)); }      // how much more air a slanted ray crosses (Rozenberg; 40 at the horizon)
float air_sun_mass(float y) { return y >= 0.0 ? air_mass(y) : 40.0 * (1.0 - y * 14.0); }      // (below the horizon only the high, thin air is still lit)
vec3 air_sky(vec3 d, vec3 to_sun, vec4 a0, vec4 a1) {
    float mv = air_mass(d.y), ms = air_sun_mass(to_sun.y), mu = dot(d, to_sun);
    const float g = 0.76;
    float pr = 0.75 * (1.0 + mu * mu), pm = (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * mu, 1.5);
    vec3 ts = AIR_R * pr + vec3(a0.w * 0.9 * pm), t = AIR_R + vec3(a0.w * 1.05);
    float dm = mv - ms;
    vec3 f = abs(dm) < 0.02 ? mv * exp(-t * ms) : mv * (exp(-t * ms) - exp(-t * mv)) / (t * dm);
    return a0.rgb * 0.25 * ts * f * exp(-AIR_O * min(ms, 14.0)) + a1.rgb * (1.0 - exp(-t * mv));
}
// the look's sky: the physical one, or the painted gradient (horizon to zenith and a glow round the sun; k: its brightness at this hour) taken back to light
vec3 sky_radiance(vec3 d, vec3 to_sun, vec3 sun_rgb, float k, vec4 sky_h, vec4 sky_z, vec4 sky_g, vec4 a0, vec4 a1) {
    if (a1.w > 0.5) return air_sky(d, to_sun, a0, a1);
    float h = clamp(d.y, 0.0, 1.0);
    vec3 c = mix(sky_h.rgb, sky_z.rgb, pow(h, sky_z.w)) * k;
    return sky_light(c + sun_rgb * (sky_g.x * pow(max(dot(d, to_sun), 0.0), sky_g.y) * (1.0 - 0.5 * h)));
}
