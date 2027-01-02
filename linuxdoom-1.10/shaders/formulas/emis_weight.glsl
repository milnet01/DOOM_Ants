// emis_weight.glsl — which texels of a light's art glow. The one copy: pathtrace.comp, through
// pt_common.glsl, and mesh.frag include it, so both views light the same texels.
// Needs linearToSrgb (formulas.glsl) included first.
#ifndef EMIS_WEIGHT_GLSL
#define EMIS_WEIGHT_GLSL

const uint GLOW_WHOLE = 128u;      // rb_materials.h RB_FLAG_GLOW_WHOLE

// DOOM-0084: self-emission is LOCALISED to a surface's bright texels — a lamp glows
// from its lit top, a computer from its screen, not the whole sprite/face evenly.
// The per-material Le (a tile-averaged value) is scaled by how bright THIS hit texel
// is, so dark texels (a lamp's metal stand) stop glowing while bright ones keep the
// tuned Le. The weight rides galbedo.a, so the raw and denoised views agree.
// DOOM-0407: the thresholds are ENCODED (palette-space) values, so the mask does not
// move when the decode curve does. They are the encoded points the old pow(2.2)
// thresholds 0.30/0.60 sat at. Hand-picked, pending a labelled set to fit against.
const float EMIS_MASK_LO = 0.5785; // encoded VALUE below this: no self-glow
const float EMIS_MASK_HI = 0.7928; // at/above this: the full material Le
// Brightness as VALUE (max channel), not luminance — so a saturated red/blue light
// glows by its intensity instead of being suppressed by luma weighting (matches
// ComputeMaterialEmissive's emis::value on the C++ side).
float emissiveMaskShown(vec3 albedoShown) {   // display-encoded
    return smoothstep(EMIS_MASK_LO, EMIS_MASK_HI, max(albedoShown.r, max(albedoShown.g, albedoShown.b)));
}
// Max commutes with the monotone per-channel encode, so encoding the max equals the max
// of the encoded.
float emissiveMask(vec3 albedoLinear) {
    return emissiveMaskShown(vec3(linearToSrgb(max(albedoLinear.r, max(albedoLinear.g, albedoLinear.b)))));
}

#endif // EMIS_WEIGHT_GLSL
