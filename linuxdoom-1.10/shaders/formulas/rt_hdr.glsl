// rt_hdr.glsl — the alpha of rtHdrImage, the traced chain's linear image when bloom splits
// the composite. svgf_composite.comp writes it; rt_tonemap.comp and bloom_extract_rt.comp
// read it. RT_HDR_SKY_ALPHA marks a sky pixel, whose colour is already display-encoded.
// Anything else is radiance, and the alpha is the glow gain (>= 1).
#ifndef RT_HDR_GLSL
#define RT_HDR_GLSL

const float RT_HDR_SKY_ALPHA = 0.0;
const float RT_HDR_SKY_BELOW = 0.5;   // a reader takes an alpha below this as sky

#endif // RT_HDR_GLSL
