// spectre_bend.glsl — DOOM-0508: the rasterised Spectre, the trace's refraction faked. Waves
// in screen space bend where a pixel reads the scene, and the air inside darkens a little.
// The one copy: composite.frag shows it and bloom_extract_raster.comp thresholds the same
// bent, darkened value, so a halo glows only where the screen shows light (DOOM-0550).
//
// mesh.frag's mask pass marks the shape: ambient alpha is 2 plus the wave phase in [0,1),
// above any other alpha that target holds (sky 0, a lamp below 1, everything else 1:
// lamp_gain.glsl). It covers a lamp's own mark, so a lamp seen through a Spectre keeps its glow
// and loses its halo there. Read it with
// texelFetch: a filtered read blends the phase with the outline's neighbours.
#ifndef SPECTRE_BEND_GLSL
#define SPECTRE_BEND_GLSL

const float kSpectreBendUV = 0.0035;   // screen fractions; the waves' largest single offset
const float kSpectreTint   = 0.7;    // lighter than pathtrace.comp's traced one on purpose:
                                     // each view's tint is tuned to its own look

// Whether a mask texel's ambient alpha marks a Spectre.
bool spectreMasked(float maskA) { return maskA > 1.5; }

// The bend at full-frame coordinate uv, for a mask alpha that spectreMasked accepts.
vec2 spectreBend(vec2 uv, float maskA)
{
    float t = (maskA - 2.0) * 6.2831853;
    return kSpectreBendUV * vec2(sin(uv.y * 90.0 + t)  + 0.5 * sin(uv.y * 197.0 + uv.x * 60.0 - 2.0 * t),
                                 sin(uv.x * 70.0 - t)  + 0.5 * sin(uv.x * 153.0 + uv.y * 40.0 + 2.0 * t));
}

#endif
