# -rtverify's pass conditions: measurement history

Genre: record

DOOM-0009 INV-6 as it stood before DOOM-0419 restated it on 2026-12-29, verbatim: the
sample counts chosen under DOOM-0297, the readings behind them, and a bias-extrapolation
gate that was measured and failed. Nothing here is a rule; INV-6 states what is true now.

## What DOOM-0419 measured (2026-12-29)

MAP01's start failed at 1.3594%, and 98.5% of the error sat in ten pixels beside a wall
light. The reference was the side that had not settled there. It passed the doubling check
at 0.0909% all the same.

| Light-picking spp | Reference spp | rel-MSE |
|---|---|---|
| 262144 | 16384 | 1.3594% |
| 1048576 | 16384 | 0.8108% |
| 262144 | 65536 | 0.6243% |
| 262144 | 131072 | 0.2571% |
| 1048576 | 131072 | 0.0705% |

E3M6's start fell from 32.5984% to 4.5803% when both counts rose eight times, so its error
is noise. E1M8's start passed at 0.1252% while 204 of its 64000 pixels had any direct
light.

## INV-6 before that

- **INV-6 (unbiased):** the integrator is unbiased up to Russian-roulette/clamp;
  converged accumulation matches a brute-force reference within a small relative-
  MSE tolerance. **Acceptance bar (spec-chosen, not a research-doc figure): ≤ 0.5%
  rel-MSE** on the white-furnace + a reference Cornell-style DOOM room (a small
  test scene this spec's implementer authors), measured against a **brute-force reference at that `gamemode`'s
  spp (see the DOOM-0297 table below; it was a flat 4096 spp until then)** (the offline convergence point the 1-spp + temporal
  result is compared to). The reference counts as converged only when **doubling it
  to 8192 spp shifts the image by < 0.5% rel-MSE** (the same bar); if that self-
  consistency check fails, raise the reference spp until it holds — an objective
  test, not a "looks noisy" judgement. This is the threshold DOOM-0008 INV-6
  explicitly defers here. *(Known coverage gap: the shipped verify exercises the
  static light-selection path only — `omniStart == emitCount` — so the
  omnidirectional sprite-light NEE path is not yet covered by this bar; DOOM-0122.)*
  *Test:* `-rtverify`, at the invocations in the table below, prints
  `[rtverify] VERDICT: PASS`.

  **Amended 2026-08-02 (DOOM-0297) — the SAMPLE COUNT is per-`gamemode`; the BAR is not.**
  The shipped gate ran one configuration against whichever IWAD was loaded and
  deterministically failed on DOOM 2 (3.4993% rel-MSE) while passing on DOOM 1 (0.1091%)
  **on the same build** — `git stash` to an untouched tree reproduced it to four decimals.
  That is consistent with an under-sampled gate rather than a renderer defect — no bias is
  detected above the model's ~0.8% resolution (below) — and the fix is more samples rather
  than a looser bar:

  | `gamemode` | NEE spp | reference spp | bar | measured | wall clock | invocation |
  |---|---|---|---|---|---|---|
  | any non-`commercial` (`shareware` / `registered` / `retail`, and `indetermined`) | 16384 | 4096 | **≤ 0.50%** | 0.1091% | 10.2 s | `-iwad doom.wad -warp 1 1 -noinput -rtverify` |
  | `commercial` | 262144 | 16384 | **≤ 0.50%** | 0.3665% | 38.7 s | `-iwad doom2.wad -warp 1 -noinput -rtverify` |

  ⚠ **The score is a property of a map AND a camera, not of an IWAD.** `RB_RtVerify` builds
  its view from `g.lastView` at the first ready present, so a different `-warp` gives a
  different number. The rows above are defined **only** at the invocations quoted; running
  `-rtverify` elsewhere is a diagnostic, not this gate. The `gamemode` key selects the
  sample count, and `gamemode` is what the engine actually has — `plutonia.wad`, `tnt.wad`
  and any PWAD loaded over DOOM 2 are all `commercial` and inherit the higher count.
  **That is safe precisely because the bar did not move:** more samples can only tighten a
  variance-limited gate, whereas an inherited *bar* would have hidden a real defect. It is
  the reason the bar is left alone rather than raised to fit.

  **Evidence that DOOM 2's residual is variance.** Holding the reference fixed at 16384 spp
  and quadrupling NEE: **0.7330% → 0.3665%**. An earlier reading suggested a floor near
  0.72%, and this disproves it — that apparent plateau came from a third point which
  quadrupled only the *reference* (0.7330% → 0.7245%) and so could not move the NEE term at
  all. Decomposing with `E = a/N_nee + c/N_ref + b²`:

  - **From the NEE pair** (reference fixed): `a/65536 = (4/3)(0.7330 − 0.3665) = 0.489%`,
    leaving a remainder of **0.244%**.
  - **From the reference pair** (NEE fixed at 16384 spp, reference 4096 → 65536 spp, a
    **16×** step so the factor is `16/15`, not the `4/3` above):
    `c/4096 = (16/15)(3.4993 − 2.9124) = 0.626%`, hence `c/16384 ≈ 0.157%`. That would
    split the remainder into the reference's own variance and `b² ≈ +0.088%`.

  ⚠ **That `b²` figure does not survive checking, and is withdrawn.** Fitting those
  parameters and evaluating them at *every* DOOM 2 reading shows the model reproduces
  exactly the two points it was fitted to — inevitable, two points determine two parameters
  — and **under-predicts every other reading, by up to +0.83%**:

  | NEE spp | ref spp | measured | model | residual |
  |---|---|---|---|---|
  | 16384 | 4096 | 3.4993% | 2.6686% | **+0.8307%** |
  | 16384 | 65536 | 2.9124% | 2.0817% | **+0.8307%** |
  | 65536 | 16384 | 0.7330% | 0.7330% | +0.0000% *(fitted)* |
  | 65536 | 65536 | 0.7245% | 0.6156% | +0.1089% |
  | 262144 | 16384 | 0.3665% | 0.3665% | +0.0000% *(fitted)* |
  | 262144 | 65536 | 0.3419% | 0.2491% | +0.0928% |

  Every residual is positive, i.e. **systematic**, and the largest is ~9× the `b²` being
  estimated. `1/N` is therefore a local linearisation near the high-sample end, not a global
  description, and **`b²` is not estimable from these data at all** — neither as 0.088% nor
  as any bound. An earlier draft quoted `b² = 0.088% ± ~0.09%` from a single residual; that
  is withdrawn.

  ⚠ **A 2.0× fall is what this predicts, and is NOT a shortfall.** Only the NEE term
  quarters when the reference is held; `0.489/4 + 0.244 = 0.366%` against a measured
  **0.3665%**. An earlier draft of this amendment read that 2.0× as falling short of a 4.0×
  prediction and cited it as a caveat — wrong, and recorded because it is an easy misread:
  4.0× applies only when *both* counts rise. Nor is the exact fit evidence, since two points
  determine a two-parameter model exactly.

  ⚠ **So no bias claim is made, in either direction, and the gate does not rest on one.**
  What the measurements establish is weaker and sufficient: the score **falls monotonically
  with NEE spp and shows no plateau** — 3.4993% → 0.7330% → 0.3665% at a fixed reference —
  and the apparent 0.72% floor was an artefact of a step that moved only the reference. The
  gate's safety rests on **headroom and determinism**, not on a bias bound: 0.3665% against
  a 0.50% bar is 27% of the bar in hand (36% of the measured value), and on a fixed build
  and invocation the figure is **reproducible to four decimals** — `RB_RtVerify` seeds
  deterministically, and doom1's 0.1091% repeated exactly across three runs of this build.
  (The 0.0796% recorded for doom1 in earlier notes predates this build and is **not**
  run-to-run scatter; treating it as such compares two different binaries.) `commercial`'s
  own repeat scatter is unmeasured. Raising the reference as well reaches only 0.3419%,
  which is why the extra 4× is not spent.

  > **Provenance of the six readings above.** Only the two table rows are producible by the
  > shipped binary. The rest come from a throwaway `-rtdisp <neeDispatches>
  > <bruteDispatches>` override of the two dispatch constants, built and reverted; named
  > here because otherwise the figures cannot be reproduced from the tree.

  **Cost.** `commercial` issues ~13× the dispatches, and each is its own one-time submit
  that waits the queue idle — but end to end the gate goes **10.2 s → 38.7 s**, not 13×,
  because level and asset load dominate the shorter run. Measured on the reference RX 6600
  with `/usr/bin/time` around the invocations above. Headless gate only; nothing in play
  changes.

  **Triage rule for the next FAIL, so this is not re-diagnosed from scratch.** Quadruple
  that row's NEE spp **and nothing else**, then re-run. Holding the reference, a 4× fall is
  unreachable by construction — only the NEE term moves — so the test is simply **does it
  fall at all**: a fall of **1.5× or more** means under-sampling, and the fix is to raise
  that row's count. A fall under **1.1×** means the residual is not NEE variance, and the
  integrator is the suspect. Between the two, quadruple again before concluding anything.
  DOOM-0208 spent months treating one such number as a transient environmental blip when it
  was simply the other IWAD.

  ⚠ **A bias-extrapolation gate was derived and MEASURED before this was chosen, and it
  failed.** Model `E = a/N_nee + c/N_ref + b²` — the constant is **b²**, not `b`, because
  rel-MSE is a squared metric, and it is a negative *b²* that is unphysical. Quadrupling
  both counts quarters both variance terms, giving `b² = (4·E_4x − E_1x)/3` from two runs.
  Measured: **+0.0135% on DOOM 1** (0.1091% → 0.0374%) and **−0.1891% on DOOM 2**
  (3.4993% → 0.7330%). The negative is impossible, so the figure is slop of the same order
  as the bar it would replace, and the 4.00× fall it tests for came out **2.92× and 4.77×**.
  Recorded so it is not re-proposed: it is the obvious next idea and it is worse than what
  it replaces at these counts.

  **Scope.** This amendment governs the **NEE-vs-reference rel-MSE gate only**. Three
  neighbouring clauses need their wording corrected by it rather than left standing:
  - The base paragraph's reference-convergence check says "doubling it to **8192 spp**",
    which is now arithmetically impossible for `commercial` (its reference is 16384 spp).
    Read it as **doubling that gamemode's own reference spp**, which is what `RB_RtVerify`
    does (DOOM-0306): it prints the shift and fails the verdict when the shift reaches the bar.
  - The white-furnace bar is **`max |mean − 1.0| < 1e-3`**, a per-pixel deviation, *not* a
    rel-MSE — so the base paragraph's "≤ 0.5% rel-MSE on the white-furnace + …" states the
    wrong metric for that half. The ≤ 0.5% figure governs the NEE-vs-reference gate alone.
    The furnace bar is analytic and scene-independent and is genuinely unchanged here.
  - The **authored Cornell-style test scene** named in the base paragraph **has never been
    built** — the shipped gate has always measured a game map at the spawn view — so that
    clause describes intended future coverage, not what `-rtverify` implements today. Filed
    with the missing reference-doubling pass as **DOOM-0306**, rather than left to read as
    a contradiction.
