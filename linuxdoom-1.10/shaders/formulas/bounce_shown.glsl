// bounce_shown.glsl — DOOM-0474: the raster view's sector light is a display value, and the
// baked bounce is linear light, so the two are added in linear light and shown again.
// Added as they stand, a faint bounce in a dark room was all but lost.
// tests/light_glsl_test.cpp compiles this file as C++.
#ifndef BOUNCE_SHOWN_GLSL
#define BOUNCE_SHOWN_GLSL

// What the bounce gi adds to a surface lit at sect, in display terms; multiply by albedo.
// Needs srgbToLinear and linearToSrgb (formulas.glsl) included first.
vec3 bounceShown(float sect, vec3 gi)
{
    const float s = srgbToLinear(sect);
    return vec3(linearToSrgb(s + gi.x), linearToSrgb(s + gi.y), linearToSrgb(s + gi.z)) - vec3(sect);
}

#endif // BOUNCE_SHOWN_GLSL
