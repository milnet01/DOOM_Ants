// liquid.glsl — DOOM-0183 / DOOM-0538: how nukage, lava and goo puddles look, in ONE place.
// pathtrace.comp and mesh.frag include it, so both views ripple and gleam alike.
//
// Which flats are liquids is decided by name on the CPU (surface_derive.h kLiquidFlats).
#ifndef LIQUID_GLSL
#define LIQUID_GLSL

const uint LIQUID_NUKAGE = 8u;    // MatCtrl.flags bit3, RB_FLAG_LIQUID_NUKAGE (rb_materials.h)
const uint LIQUID_LAVA   = 16u;   // bit4, RB_FLAG_LIQUID_LAVA: glows, but no ripple and no highlight

// How smooth a wet surface is to the highlight: nukage, and a floor as far as a goo puddle
// covers it. As smooth as formulas/specular.glsl's kSpecRoughMin allows.
const float kWetRoughness = 0.35;

const float kRippleScale = 1.0 / 48.0;  // 1/world-units: ripple field wavelength
const float kRippleSpeed = 2.2;         // radians/second scroll (frame-rate independent)
const float kRippleAmp   = 0.11;        // normal-tilt amplitude (shallow shimmer, not surf)

const float kPuddleGlow  = 0.35;        // additive goo-puddle glow, times kGooColour

// The light a liquid gives off, linear, for the rasterised view; the trace reads the same
// values from its emission table. Both MUST equal r_vulkan.cpp's kNukageLe and kLavaLe
// (shader_guards_test checks).
const vec3 kNukageGlow = vec3(0.05, 0.19, 0.02);
const vec3 kLavaGlow   = vec3(0.55, 0.19, 0.03);
// How much of it either view SHOWS on the liquid itself. All of it is a plain sheet of colour
// that hides the art, so the art is lit instead, with this much of the glow on top (compared
// in game, 2026-12-29). The light a pool casts on the room is not scaled by it.
const float kLiquidGlowShare = 0.15;

// What a liquid shows by its own light: its art, litArt, linear, and a share of its light Le.
vec3 liquidGlowShown(vec3 Le, vec3 litArt) { return litArt + kLiquidGlowShare * Le; }

// Perturb a floor normal with a shallow scrolling wave gradient (§4.5). Two layers at
// different world scales + directions; the analytic gradient of sin() tilts n in world XY
// (nukage flats are up-facing, so a world-XY tilt IS the tangent-plane tilt). World-XY keyed
// (wp = hitP.xy) so the pattern is continuous across a pool and does not swim with the camera.
vec3 rippleNormal(vec3 n, vec2 wp, float t) {
    const vec2 d1 = vec2( 0.80,  0.60);
    const vec2 d2 = vec2(-0.55,  0.83);
    float p1 = dot(wp, d1) * kRippleScale        + t * kRippleSpeed;
    float p2 = dot(wp, d2) * kRippleScale * 1.7  - t * kRippleSpeed * 0.8;
    vec2  grad = kRippleAmp * (d1 * cos(p1) + d2 * cos(p2));
    return normalize(n + vec3(grad, 0.0));
}

#endif // LIQUID_GLSL
