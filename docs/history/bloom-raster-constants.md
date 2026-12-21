# Raster bloom constants — measurement history

Genre: record

Why `kBloomRasterScale` and `kBloomRasterGain` in `linuxdoom-1.10/r_vulkan.cpp`
hold the values they do: the measurements behind them. Nothing here is a rule; the
code's comment states what is true now.

This is the comment as it stood above the two constants before DOOM-0772 moved it
here, verbatim.

```cpp
// DOOM-0331 10 Q3 -- the named per-chain scale (DOOM-0345 INV-8), answering the user's
// 2026-08-20 look call: the traced view glowed and the rasterised one did not, and the
// cause measured as the CHAIN rather than the HD art. The two chains carry different
// radiance ranges, so one threshold means two different things; this carries the raster
// chain's peak into the traced chain's units for the threshold test alone. The RT chain
// is the reference and needs no constant of its own -- a second one fixed at 1.0 would be
// a knob nobody may turn.
// It takes TWO numbers, not one, and that is a measured result rather than a design
// preference. INV-8 anticipated "a named per-chain scale constant"; one constant cannot
// do it, because the chains differ in two independent ways. kBloomRasterScale decides
// WHAT counts as a light -- it carries the raster peak into the traced chain's units for
// the threshold test alone -- and kBloomRasterGain decides how BRIGHT the resulting halo
// is. Measured at E1M1 1056 -3616 270, Solid, bloom 2 vs 0, against the traced view's own
// block map: at scale 1.5 the rasterised view reproduces the traced view's SHAPE exactly
// (the same six centre blocks stay at 0.0 while the side blocks glow), and the gain then
// sets the magnitude -- scale alone left it ~10x too dim, since the weight it produces is
// unitless and the extracted colour stays in the raster chain's own low-ranged units.
// Pushing the scale instead of the gain is the natural misreading and it is strictly
// worse: 1.2/15 measured DIMMER than 1.5/10 (mean 1.66 vs 4.05) because a smaller scale
// shrinks every pixel's weight as well as the population, and 2.5 lit the six centre
// blocks the traced view leaves dark.
//
// What no pair of numbers fixes, so do not chase it: the rasterised halo is BROADER and
// flatter -- 34% of pixels move against the traced view's 7% at matched magnitude. The
// raster chain has a wide population of mid-bright surfaces just under the threshold
// where the traced chain has a few very bright emitters, and that is the chains' own
// dynamic range showing rather than a tuning miss.
//
// The gain was 10.0 from 2026-08-20 to 2026-08-25 and that value belonged to the
// arithmetic 23791db replaced. It was measured against `peak = (direct + ambient) *
// chainScale`; moving the scale onto DIRECT alone shrinks the peak, which shrinks the
// unitless weight, which dims the halo -- and 23791db re-measured the false positive it
// set out to kill without re-measuring the true positive. The user could no longer see
// the effect at all. Measured 2026-08-25 at the same E1M1 1056 -3616 270 the pair above
// was tuned at, Solid raster, bloom 2 vs 0, each against its own same-build control and
// restricted to the light-strip region so the retired false positive cannot flatter the
// figure: gain 10 gives 2.28/255 where the pre-23791db build gave 7.03 and the traced
// view gives 11.74. 50.0 restores 6.54 -- the magnitude that shipped before the fix --
// with the plain far wall still at 0.00, because the gain scales the extracted halo and
// never the threshold that decides what is extracted.
//
// Response to the gain is SUB-LINEAR (3x gain bought 2.2x glow: 10 -> 2.28, 30 -> 4.92,
// 50 -> 6.54, 110 -> 9.43), because the halo lands on already-bright texels and clips.
// So do not solve a dim halo by extrapolating linearly, and do not reach for parity with
// the traced view's 11.74 by winding this to ~110: measured there, the glow eats the dark
// bars BETWEEN the strips and still does not reach into the room. What limits the reach is
// bloom_blur.comp -- one 9-tap Gaussian, sigma 2 texels at quarter res, about +-26 display
// pixels -- where the reference implementations (CoD:AW, Unreal) run a 5-6 level mip
// pyramid. That is a chain change and it is DOOM-0360, not a constant to turn here.
```
