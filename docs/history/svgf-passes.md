# SVGF passes — history

Genre: record

Why some comments in the SVGF denoiser shaders (`linuxdoom-1.10/shaders/svgf_*.comp`)
read as they do. Nothing here is a rule; the code's comments state what is true now.

## The emission weight in svgf_composite.comp (DOOM-0302)

This is the comment as it stood above the `spec` load in
`linuxdoom-1.10/shaders/svgf_composite.comp` before DOOM-0773 cut it to the rule, verbatim.

```glsl
// DOOM-0302: ga.a is the emission WEIGHT, computed once in pathtrace.comp
// (emisWeight): the enable — 0 for a non-light sprite, pickup or monster —
// times DOOM-0084's per-texel value mask, which localises a lamp's glow to its
// lit top rather than its dark stand. This pass used to recompute that mask from
// the albedo, so the same smoothstep lived in two shaders that had to agree, and
// it sat where the material flags are invisible — which is why liquids could not
// be excepted from it and a nukage pool glowed only in the bright patches of its
// own mottled texture. The decision moved to the one place that can see MatCtrl.
// DOOM-0511: its sign marks a liquid, which shownEmission reads.
```
