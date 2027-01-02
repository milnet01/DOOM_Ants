# Review loop log — DOOM-0652 shared light grid

Genre: record

No automatic review is owed: nothing in the spec is hard to undo (rule 14). An empty log means
nobody has reviewed it.

## Cold-eyes loop log

| Loop | Date | Lanes | Q1 | Q2 | Q3 | Q4 | Outcome |
|------|------|-------|----|----|----|----|---------|
| impl (B2) | 2026-11-22 | none: no reviewer dispatched | - | - | - | - | Amended to what B2 built: § 4.4 polar maps drawn on the CPU, front-facing one-sided rule, normal-offset test, flip-only redraw, wall-map cell cull; § 5 storage; § 7 B2 line |
| impl (B3) | 2026-11-22 | none: no reviewer dispatched | - | - | - | - | Amended to what B3 built: § 4.5 layers within one spacing move into a low room's air, the bake's inside-solid flag, the reach slack and the unmasked fallback; § 5 probe storage |
| impl (B4) | 2026-11-22 | none: no reviewer dispatched | - | - | - | - | Amended to what B4 built: § 4.5 void columns dropped by the seep field, back-hit early stop, bounce passes reuse pass 1's direct light; § 5 light and probe buffers in the card's memory, check reads a cached copy; § 6 MAP24 bake time |
| impl (B5) | 2026-11-22 | none: no reviewer dispatched | - | - | - | - | Amended for B5: § 4.5 per-probe polar maps across (centre rays only, slack square to the wall for relief recesses, two-sided lines judged at the probe's height), ±z reach kept, void columns moved to a clear air sample; § 5 map storage and the float-index limit; § 7 B5; INV-9 and INV-10; § 10 open points |
| impl (DOOM-0679) | 2026-12-07 | none: no reviewer dispatched | - | - | - | - | Amended to what DOOM-0679 built: § 4.3 and § 4.4 moving lights' lists and wall maps redrawn only on a frame where the lights, the lines or the static lists changed |
| impl (DOOM-0476) | 2027-01-01 | none: no reviewer dispatched | - | - | - | - | Amended to what DOOM-0476 built: § 4.5 a corner fades out instead of dropping, and the unmasked blend fades in; INV-6 reworded, INV-11 |
| impl (DOOM-0865, DOOM-0866) | 2027-01-01 | none: no reviewer dispatched | - | - | - | - | Amended to what was built: § 4.1 a light faces as its mesh face does; § 4.5 a probe column standing on a wall moves off it |
| impl (DOOM-0869) | 2027-01-02 | none: no reviewer dispatched | - | - | - | - | Amended to what DOOM-0869 built: § 4.4 and § 5 the step map, for ledges, sills and lintels; INV-12; § 10 drops the two open points it answers and adds its own two |
