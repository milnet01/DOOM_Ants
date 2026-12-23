#version 450
//
// DOOM-0170 L2a — composite/tone-map pass fragment stage. Samples the off-screen HDR
// scene target (16-bit float, kSceneFormat) and writes the tone-mapped result to the
// 8-bit swapchain. This is the seam where the raster path's highlights roll off softly
// instead of clipping to flat white at the store.
//
layout(location = 0) in  vec2 vUV;
layout(location = 0) out vec4 outColor;

// DOOM-0170 L2b — the scene is now TWO HDR targets: AMBIENT (sector light + baked bounce)
// and DIRECT (flashlight + point lights + sprite/sky colour). The composite recombines them
// with the SSAO factor in formulas/scene_recombine.glsl: AO darkens AMBIENT fully and DIRECT
// only at AO_DIRECT_WEIGHT, so contact shadows read on lit floors without dimming lamp beams.
layout(set = 0, binding = 0) uniform sampler2D ambientTex;
layout(set = 0, binding = 1) uniform sampler2D directTex;
// DOOM-0170 L2b — the half-res SSAO factor (§4.3). 1 = open, ->0 in corners/contacts. It maps
// [0,1] over the WHOLE frame (unlike the scene targets, which fill only the render-scaled
// corner), so it is sampled at vUV directly, not vUV*uvScale.
layout(set = 0, binding = 2) uniform sampler2D aoTex;
// DOOM-0331 L3 (§4.4) — the blurred bloom, quarter-display. It maps [0,1] over the WHOLE
// frame like the AO factor does, so it is sampled at vUV directly, not vUV*uvScale.
layout(set = 0, binding = 3) uniform sampler2D bloomTex;

// DOOM-0170 L2a step 2: the world is drawn into the [0,uvScale] corner of a
// full-size scene target (render-scale sub-rectangle). Sample that corner and let
// the linear+clamp sampler upscale it to the full swapchain. uvScale = (1,1) at
// 100% render scale, so the picture is byte-identical to the full-res path.
// DOOM-0170 L2b: aoEnable gates the SSAO multiply (0 -> ambient un-occluded) so the rb_ssao
// toggle needs no separate pipeline; the SSAO pass is simply skipped and AO reads as 1.
// DOOM-0331 L3 (§5): the block's layout does not change — the unused `pad` that was already
// reserved here becomes bloomIntensity, which is 0 whenever no bloom was recorded this frame.
// fixedMode: DOOM-0455's RB_FIXED_* (formulas/fixed_colormap.glsl).
layout(push_constant) uniform Push { vec2 uvScale; float aoEnable; float bloomIntensity; uint fixedMode; } pc;

// DOOM-0170 L2a step 3: the SAME Khronos PBR-Neutral tone operator the RT denoiser uses
// (svgf_composite.comp), so Solid and Ultra stay tone-matched. Below its knee
// (startCompression) it only lowers each channel by a small offset, so DOOM's palette and
// midtones barely change — only true highlights (muzzle
// flash, explosions, stacked point lights) pull toward white. Unlike the RT path we do
// NOT sRGB-encode after: the raster scene is already display-referred paletted colour and
// the swapchain is a plain UNORM target, so the tone-mapped value is the final pixel.
#include "formulas/pbr_neutral_tonemap.glsl"

// DOOM-0331 L2 — the recombination (AMBIENT/DIRECT/AO -> the pre-tone-map HDR value) moved
// wholesale into this include, because the bloom bright pass has to threshold exactly the
// value this shader tone-maps. Nothing of it is computed here any more: a second copy of
// the AO blur or the AO_DIRECT_WEIGHT mix is how the two drift apart (spec 5).
#include "formulas/scene_recombine.glsl"
#include "formulas/fixed_colormap.glsl"   // DOOM-0455: invulnerability + visor

#include "formulas/spectre_bend.glsl"   // DOOM-0508: the Spectre's bend and darkening

void main()
{
    vec2  suv = vUV * pc.uvScale;
    vec2  srcSz = vec2(textureSize(ambientTex, 0));
    float spectreTint = 1.0;
    float spectreMask = texelFetch(ambientTex, min(ivec2(suv * srcSz),
                                   max(ivec2(pc.uvScale * srcSz) - 1, ivec2(0))), 0).a;
    // bloom_extract_raster.comp's Spectre block is this one's twin, in texels where this works
    // in uv: change the clamp or the tint in both, or the bloom parts from the screen.
    if (spectreMasked(spectreMask))
    {
        // Kept inside the rendered [0, uvScale] corner: below 100% render scale the target
        // past it holds texels no world pass wrote this frame.
        vec2 hp = 0.5 / srcSz;
        suv = clamp(suv + spectreBend(vUV, spectreMask) * pc.uvScale, hp, pc.uvScale - hp);
        spectreTint = kSpectreTint;
    }
    // DOOM-0455: the parts rather than the sum, for the sky's far depth (viewZ) that
    // invulnerability's invert below must skip. sceneRecombine is this same call, summed.
    // DIRECT's colour is filtered; its alpha, the viewZ tag, is a sentinel (sky, sprite,
    // weapon) and comes from one texel, as in ssao.frag: a blend of two tags is neither.
    vec4 directS = textureLod(directTex, suv, 0.0);
    directS.a = texelFetch(directTex, min(ivec2(suv * srcSz),
                           max(ivec2(pc.uvScale * srcSz) - 1, ivec2(0))), 0).a;
    SceneParts sp  = sceneRecombineParts(textureLod(ambientTex, suv, 0.0).rgb,
                                         directS, aoTex, vUV, pc.aoEnable);
    vec3 hdr = (sp.direct + sp.ambient) * spectreTint;

    // DOOM-0331 L3 (§4.4) — one additive term, BEFORE the tone-map so the halo rolls off with
    // the highlight it came from. A branch and not a multiply by zero: `hdr + bloom * 0.0` is
    // exact for finite bloom, but a NaN or Inf would survive the multiply and poison the frame,
    // and the RT chain already guards against non-finite radiance, which says such values do
    // occur here. With the branch, bloom Off cannot reach the add at all -- that is what makes
    // INV-2 structural rather than a floating-point argument. (The dial being ON is guarded
    // separately: sceneRecombineParts zeroes non-finite terms before the extract reads them,
    // since one bad texel becomes a 16-pixel halo. The same guard covers `hdr` above.)
    // DOOM-0331 INV-3: the weapon is never bloomed OVER either, so a halo from a lamp
    // behind it stops at its outline. The extract keeps it from generating one.
    if (pc.bloomIntensity > 0.0 && !sceneIsWeapon(sp.viewZ))
        hdr += texture(bloomTex, vUV).rgb * pc.bloomIntensity;

    vec3 toned = pbrNeutralToneMapping(hdr);
    // DOOM-0455: invulnerability's grey negative, on the display-referred value after
    // the bloom add (an inverted halo is a dark smudge). Never the sky: mesh.frag tags it
    // with a far depth, the same VIEWZ_SKY_MIN test ssao.frag and the bloom extract use.
    if (pc.fixedMode == RB_FIXED_INVERT && sp.viewZ < VIEWZ_SKY_MIN)
        toned = fixedInvert(toned);
    outColor = vec4(toned, 1.0);
}
