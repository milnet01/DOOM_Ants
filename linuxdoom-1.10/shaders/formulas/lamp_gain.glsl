// lamp_gain.glsl — DOOM-0867: how a lamp in the rasterised view tells the bloom pass how much
// brighter it is than the screen can show. The traced view carries the same number in
// rtHdrImage's alpha (DOOM-0666). mesh.frag writes it, bloom_extract_raster.comp reads it.
//
// It rides in AMBIENT's alpha as 1 / gain, so a lamp is below 1 and every other surface is
// 1, a gain of 1. Two other values share that channel: the sky's 0, which the reader
// drops by its depth tag, and the Spectre's mark, 2 and up (spectre_bend.glsl).
#ifndef LAMP_GAIN_GLSL
#define LAMP_GAIN_GLSL

// The traced view's default exposure: mesh.frag's target is the finished picture, not light.
const float kLampExposure = 1.4;

// How much of a lamp's light its halo takes. kBloomRasterGain (r_vulkan.cpp) multiplies every
// halo and was tuned on ordinary lit walls, which carry no gain. A look call.
const float kLampBloomShare = 0.012;

// peak is the finished pixel's brightest channel and held, above zero, the lamp light it could
// not show. The reader gets peak + held back whatever else lit the pixel, as the trace's split
// does (svgf_composite.comp), so a lamp's dim rim never outblooms its core.
float lampGainPack(float peak, float held) { return peak / (peak + held); }
float lampGain(float ambientAlpha) { return 1.0 / clamp(ambientAlpha, 1e-3, 1.0); }

// How much of its halo a light keeps at `dist` map units, in both views. A halo is a fixed width
// on the screen and a light is not, so far off the halos of a panel's strips ran together into one
// white block. It falls with the light's area on the screen. A look call.
const float kHaloFullRange = 512.0;
float haloAtDistance(float dist)
{
    float s = kHaloFullRange / max(dist, kHaloFullRange);
    return s * s;
}

#endif // LAMP_GAIN_GLSL
