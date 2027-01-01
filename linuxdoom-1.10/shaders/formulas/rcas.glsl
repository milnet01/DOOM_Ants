// rcas.glsl — robust contrast-adaptive sharpening (RCAS, DOOM-0599), in ONE place: sharpen.frag
// draws it to the screen, and rcas.comp writes it to an image where the frame needs one.
//
// Hand-written, not exported from the Vestige Formula Workbench. Our own GLSL of the
// algorithm AMD published as FsrRcasF in FidelityFX ffx_fsr1.h (MIT).
//
// For a pixel e with cross neighbours b, d, f, h it solves for the largest negative
// lobe that keeps e's result inside [0,1] given the cross's min and max (the halo
// limit), caps it at kRcasLimit, scales it by `scale`, and halves it where
// e differs from its cross average by most of the local range (isolated noise).
// A scale of 0 returns e.
#ifndef RCAS_GLSL
#define RCAS_GLSL

const float kRcasLimit = 0.25 - 1.0 / 16.0;

vec3 doom_rcas(vec3 e, vec3 b, vec3 d, vec3 f, vec3 h, float scale)
{
    // Luma times 2, as FSR's noise detector uses it.
    float bL = b.b * 0.5 + (b.r * 0.5 + b.g), dL = d.b * 0.5 + (d.r * 0.5 + d.g);
    float eL = e.b * 0.5 + (e.r * 0.5 + e.g), fL = f.b * 0.5 + (f.r * 0.5 + f.g);
    float hL = h.b * 0.5 + (h.r * 0.5 + h.g);
    float nz = 0.25 * (bL + dL + fL + hL) - eL;
    float range = max(max(max(bL, dL), max(eL, fL)), hL) - min(min(min(bL, dL), min(eL, fL)), hL);
    nz = clamp(abs(nz) / max(range, 1e-5), 0.0, 1.0);
    nz = -0.5 * nz + 1.0;

    vec3 mn4 = min(min(b, d), min(f, h));
    vec3 mx4 = max(max(b, d), max(f, h));
    vec3 hitMin = min(mn4, e) / max(4.0 * mx4, vec3(1e-5));
    vec3 hitMax = (1.0 - max(mx4, e)) / min(4.0 * mn4 - 4.0, vec3(-1e-5));
    vec3 lobeRGB = max(-hitMin, hitMax);
    float lobe = max(-kRcasLimit, min(max(lobeRGB.x, max(lobeRGB.y, lobeRGB.z)), 0.0)) * scale * nz;

    vec3 c = (lobe * (b + d + f + h) + e) / (4.0 * lobe + 1.0);
    return any(isnan(c)) ? e : c;
}

#endif
