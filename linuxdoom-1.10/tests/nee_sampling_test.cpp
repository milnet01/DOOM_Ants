// nee_sampling_test.cpp — DOOM-0009 path tracer, build step 3c-3 (INV-6 part 1).
//
// Proves the build-step-3c-2 power-importance emitter sampling is UNBIASED: that
// the (cdf, pdf) table built by nee_build_cdf + the shader's own static pick
// (light_pick.glsl, compiled as C++ by nee_glsl.h) select emitter k with frequency
// equal to its stored pdf[k], and that the next-event estimator g(k)/pdf(k) has
// the same expected value as uniform sampling — i.e. power sampling only cut
// variance, it did not move the answer.
//
// This is the direct, deterministic proof of the one property 3c-2 put at risk.
// The geometry term (cos/cos/dist^2, area, shadow occlusion) is unchanged from
// 3c-1 and was verified on-screen; this test isolates the new selection+weight.
// The full GPU image rel-MSE regression vs a brute-force Cornell reference (the
// rest of spec INV-6) lands at build step 4, when the integrator is complete and
// a high-precision off-screen render target exists.
//
// DOOM-0653 (spec docs/specs/DOOM-0653-cell-light-pick.md): the per-cell mixture pick
// (labels begin "DOOM-0653"): INV-1 the estimate is unbiased, INV-2 every emitter keeps
// its global share, INV-3 the mixture pdf sums to 1 and matches the realised picks,
// INV-4 no list picks as today.
//
// It also holds DOOM-0377: the static-light draw must be renormalised over the
// static prefix of a merged (static + sprite) table (labels begin "DOOM-0377").
//
// DOOM-0722: the sprite lights' list-plus-tail estimate is unbiased: the cell's listed
// lights counted outright, plus one tail draw (neePickOmni) that counts only an unlisted
// light, over its chance, has the expected value of every sprite light summed (labels
// begin "DOOM-0722").
//
// Build/run: `make test` (from linuxdoom-1.10/) runs this with the rest of the
// suite; `make nee-test` builds and runs just this one for a fast iteration
// loop. No WAD or GPU needed.
#include "../nee_sampling.h"

// The shaders read these slots by number (pt_common.glsl), so they are fixed.
static_assert(NEE_EMIT_CDF == 12 && NEE_EMIT_PDF == 13, "pt_common.glsl reads the cdf at 12 and the pdf at 13");
#include "../light_grid.h"
#include "nee_glsl.h"
#include "check_util.h"

#include <algorithm>
#include <cstdio>
#include <climits>
#include <cstdint>
#include <cmath>
#include <vector>

// --- the shader's PRNG, ported verbatim from pathtrace.comp -------------------
// Using the real GPU uniform source makes the CPU test faithful to the device.
static uint32_t pcgHash(uint32_t x)
{
    uint32_t state = x * 747796405u + 2891336453u;
    uint32_t word  = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}
static float rnd(uint32_t& s) { s = pcgHash(s); return (float)(s >> 8u) * (1.0f / 16777216.0f); }

// A (cdf, pdf) table as the shader's emitter buffer: its records hold them in the last
// two of NEE_EMIT_STRIDE floats.
struct EmitBuf
{
    std::vector<float> e;
    float cdfMax;               // the static prefix's top cdf, as shadeSurface reads it
    EmitBuf(const std::vector<float>& cdf, const std::vector<float>& pdf, int omniStart)
        : e(cdf.size() * NEE_EMIT_STRIDE, 0.0f), cdfMax(cdf[(size_t)omniStart - 1])
    {
        for (size_t i = 0; i < cdf.size(); i++)
        {
            e[i * NEE_EMIT_STRIDE + NEE_EMIT_CDF] = cdf[i];
            e[i * NEE_EMIT_STRIDE + NEE_EMIT_PDF] = pdf[i];
        }
    }
    nee_glsl::Emitters emit() const { return { e.data() }; }
};

// The shader's static pick for the hit in `cell` (-1: no cell), drawing u0 and u1.
static int pick_cell(const EmitBuf& t, int omniStart, const uint32_t* nee, int cell,
                     float u0, float u1, float* pdfSel)
{
    const nee_glsl::NeeLists lists = { nee };
    uint32_t first = 0;
    const uint32_t count = nee_glsl::neeCellList(lists, cell, (uint32_t)omniStart, first);
    const float u[2] = { u0, u1 };
    uint32_t seed = 0;
    nee_glsl::feed = u;
    const int k = (int)nee_glsl::neePickStatic(t.emit(), (uint32_t)omniStart, t.cdfMax, lists,
                                               first, count, seed, *pdfSel);
    nee_glsl::feed = nullptr;
    return k;
}

// The static global draw alone: no lists.
static int pick_static(const EmitBuf& t, int omniStart, float u, float* pdfSel)
{
    return pick_cell(t, omniStart, nullptr, -1, u, 0.0f, pdfSel);
}

// The mixture pdf of static emitter k for a hit whose list is (first, count), worked from
// the spec apart from the shader: the oracle its pick is held to. `pg` is k's global pdf
// over the static prefix (pdf[k] / cdfMax).
static float ref_mixture_pdf(const uint32_t* nee, uint32_t first, uint32_t count, int k, float pg)
{
    if (count == 0)
        return pg;
    const uint32_t* em = nee + nee[NEE_HDR_EMIT_AT] + 2u * (uint32_t)k;
    const uint32_t* en = nee + nee[NEE_HDR_ENTRY_AT];
    float pc = 0.0f;
    for (uint32_t i = first; i < first + count; i++)
        if (em[0] != NEE_NO_CLUSTER && en[i * NEE_ENTRY_WORDS] == em[0])
            pc = nee_word_float(en[i * NEE_ENTRY_WORDS + 2]) * nee_word_float(em[1]);
    return NEE_GLOBAL_FRAC * pg + (1.0f - NEE_GLOBAL_FRAC) * pc;
}

// Structural invariants of the table: pdf is a normalised distribution, cdf is its
// monotone running sum reaching exactly 1, and pdf[i] = cdf[i] - cdf[i-1].
static void check_table(const std::vector<float>& w)
{
    const int n = (int)w.size();
    std::vector<float> cdf(n), pdf(n);
    nee_build_cdf(w.data(), n, cdf.data(), pdf.data());

    double sum = 0.0;
    bool monotone = true, pdf_nonneg = true, pdf_matches_cdf = true;
    for (int i = 0; i < n; i++)
    {
        sum += pdf[i];
        if (pdf[i] < 0.0f) pdf_nonneg = false;
        if (i > 0 && cdf[i] < cdf[i - 1]) monotone = false;
        float edge = (i == 0) ? cdf[0] : (cdf[i] - cdf[i - 1]);
        if (std::fabs(edge - pdf[i]) > 1e-5f) pdf_matches_cdf = false;
    }
    check(pdf_nonneg, "pdf entries are non-negative");
    check(monotone, "cdf is monotone non-decreasing");
    check_near(sum, 1.0, 1e-4, "pdf sums to 1");
    check_near(cdf[n - 1], 1.0f, 1e-6f, "cdf upper edge is exactly 1");
    check(pdf_matches_cdf, "pdf[i] == cdf[i] - cdf[i-1]");
}

// Draw N picks through the static pick and confirm the realised frequency of each index
// matches its pdf to within Monte-Carlo error — the core unbiasedness condition
// (sample k with probability pdf[k]). Also confirms the importance-sampling
// estimator mean(g[k]/pdf[k]) equals sum(g) (and so equals the uniform-sampling
// estimate count*mean_uniform(g)), for two integrands: g==w (matched -> near zero
// variance: every sample equals the total) and a g uncorrelated with w (general).
static void check_distribution(const std::vector<float>& w, const char* label)
{
    const int n = (int)w.size();
    std::vector<float> cdf(n), pdf(n);
    nee_build_cdf(w.data(), n, cdf.data(), pdf.data());

    // A general integrand, deliberately NOT proportional to the weights.
    std::vector<float> g(n);
    double trueSumG = 0.0, trueSumW = 0.0;
    for (int i = 0; i < n; i++)
    {
        g[i] = (float)((i * 37 + 11) % 100 + 1) * 0.1f;   // arbitrary, positive
        trueSumG += g[i];
        trueSumW += w[i];
    }

    const long N = 16000000;

    // Exact standard error of the importance-sampling estimator X = g[k]/pdf[k]:
    //   Var(X) = sum_i g[i]^2 / pdf[i] - (sum g)^2,  SE = sqrt(Var/N)
    // Computed from the table, not from the samples, so the bound below is a
    // property of the distribution rather than of this run. The 2026-07-26 test
    // audit measured the old flat 0.5% tolerance at only ~3.9 SE for the
    // "dominant" weight set and ~4.1 SE for "skewed" — far short of the 6 sigma
    // the frequency check above advertises, and a bound that would silently
    // tighten further if a future edit changed N, the weights, or g.
    double varG = 0.0;
    for (int i = 0; i < n; i++)
        if (pdf[i] > 0.0f) varG += (double)g[i] * (double)g[i] / (double)pdf[i];
    varG -= trueSumG * trueSumG;
    const double seG = std::sqrt(std::fmax(varG, 0.0) / (double)N);

    const EmitBuf table(cdf, pdf, n);
    std::vector<long> hist(n, 0);
    double estG = 0.0, estW = 0.0;   // power-sampled estimators of sum(g), sum(w)
    uint32_t seed = 0x1234567u;
    for (long s = 0; s < N; s++)
    {
        float u = rnd(seed);
        float ps = 0.0f;
        const int k = pick_static(table, n, u, &ps);
        if (k < 0 || k >= n) { check(false, "the static pick returned an out-of-range index"); return; }
        hist[k]++;
        double p = (double)pdf[k];
        if (p > 0.0) { estG += (double)g[k] / p; estW += (double)w[k] / p; }
    }
    estG /= (double)N;
    estW /= (double)N;

    // 1) Realised frequency matches pdf within 6 sigma (binomial), for every index.
    bool freqOk = true;
    for (int i = 0; i < n; i++)
    {
        double freq = (double)hist[i] / (double)N;
        double sigma = std::sqrt(std::fmax(pdf[i] * (1.0 - pdf[i]) / (double)N, 1e-18));
        if (std::fabs(freq - pdf[i]) > 6.0 * sigma + 1e-7) freqOk = false;
    }
    check(freqOk, "selection frequency matches pdf (<=6 sigma) for all indices");

    // 2) Estimator is unbiased: power-sampled mean(g/pdf) -> sum(g) within the
    //    6-sigma Monte-Carlo error derived above (1e-9 floor for the n==1 case,
    //    where the estimator is exact and SE is 0).
    if (trueSumG > 0.0)
        check_near(estG, trueSumG, 6.0 * seG + 1e-9,
              "power-sampled estimator of sum(g) within 6 sigma (unbiased)");

    // 3) Matched integrand g==w is the importance-sampling sweet spot: each sample
    //    of w/pdf equals the total, so the estimate hits sum(w) to float precision.
    if (trueSumW > 0.0)
        check(std::fabs(estW - trueSumW) / trueSumW < 1e-3,
              "matched estimator of sum(w) is near-exact (variance ~0)");

    std::printf("  [%s] n=%d  est sum(g)=%.4f (true %.4f, %.2f sigma out)  est sum(w)=%.4f (true %.4f)\n",
                label, n, estG, trueSumG,
                seG > 0.0 ? std::fabs(estG - trueSumG) / seG : 0.0, estW, trueSumW);
}

// Lock the static|sprite emitter split (DOOM-0084). nee_merge_emitters() — the exact
// merge r_vulkan.cpp's FinalizeEmitters runs — must place every STATIC record before
// every DYNAMIC (sprite) record, because that boundary IS the shader's omniStart
// (index >= omniStart -> omnidirectional sprite light). If a future edit reorders or
// interleaves them, sprites get mislabelled and lamps stop casting (the exact bug this
// guards). Also checks the cap drops sprites, never static lights, and the cdf is built.
static void check_merge_ordering()
{
    const int S = NEE_EMIT_STRIDE;
    const int staticN = 3, dynN = 2;
    // Tag slot 0 of each record with a unique id (static 10x, sprite 20x) so the
    // post-merge order is checkable; give sprites a smaller weight than statics.
    std::vector<float> sRec(staticN * S, 0.0f), sWgt(staticN);
    std::vector<float> dRec(dynN * S, 0.0f),    dWgt(dynN);
    for (int i = 0; i < staticN; i++) { sRec[i * S + 0] = 100.0f + (float)i; sWgt[i] = 1.0f + (float)i; }
    for (int i = 0; i < dynN;    i++) { dRec[i * S + 0] = 200.0f + (float)i; dWgt[i] = 0.5f; }

    std::vector<float> out((staticN + dynN) * S, -1.0f);
    int n = nee_merge_emitters(sRec.data(), sWgt.data(), staticN,
                               dRec.data(), dWgt.data(), dynN,
                               staticN + dynN, out.data());
    check_eq_int(n, staticN + dynN, "merge returns staticN + dynN when under cap");

    bool orderOk = (n == staticN + dynN);
    for (int i = 0; i < staticN; i++) if (out[i * S + 0] != 100.0f + (float)i) orderOk = false;
    for (int i = 0; i < dynN;    i++) if (out[(staticN + i) * S + 0] != 200.0f + (float)i) orderOk = false;
    check(orderOk, "static records fill [0,staticN), sprites fill [staticN,n) (omniStart split)");

    bool cdfOk = (n > 0) && std::fabs(out[(n - 1) * S + NEE_EMIT_CDF] - 1.0f) < 1e-6f;
    for (int i = 1; i < n; i++) if (out[i * S + NEE_EMIT_CDF] < out[(i - 1) * S + NEE_EMIT_CDF]) cdfOk = false;
    check(cdfOk, "merged cdf (slot NEE_EMIT_CDF) is monotone and ends at exactly 1");

    // Cap below the total: n is capped and the STATIC set survives intact — overflow
    // only ever drops sprites, never a static wall/flat light.
    std::vector<float> out2(staticN * S, -1.0f);
    int n2 = nee_merge_emitters(sRec.data(), sWgt.data(), staticN,
                                dRec.data(), dWgt.data(), dynN,
                                staticN, out2.data());   // cap = staticN
    bool capOk = (n2 == staticN);
    for (int i = 0; i < staticN; i++) if (out2[i * S + 0] != 100.0f + (float)i) capOk = false;
    check(capOk, "cap drops excess sprites, keeps every static emitter");

    std::printf("  [merge] n=%d (%d static + %d sprite), capped n=%d (sprites dropped)\n",
                n, staticN, dynN, n2);
}

// nee_omni_start (security review F-D). r_vulkan.cpp pushed g.staticWgt.size() as
// omniStart, which the shader binary-searches as the record count [0, omniStart).
// nee_merge_emitters clamps the MERGED count to the buffer cap, so once the static
// set outgrew the cap omniStart exceeded the records written and the shader read
// past the buffer.
static void check_omni_start()
{
    // INV-1: within range, the static count passes through unchanged.
    check_eq_int(nee_omni_start(5, 10), 5, "INV-1: static 5 of 10 merged");
    check_eq_int(nee_omni_start(10, 10), 10, "INV-1: static == merged (no sprites)");
    check_eq_int(nee_omni_start(0, 10), 0, "INV-1: no static emitters");
    check_eq_int(nee_omni_start(0, 0), 0, "INV-1: nothing at all");

    // INV-2: never above the merged count (the F-D case).
    check_eq_int(nee_omni_start(11, 10), 10, "INV-2: one static past the merged count");
    check_eq_int(nee_omni_start(100, 3), 3, "INV-2: static set far past the cap");
    check_eq_int(nee_omni_start(INT_MAX, 7), 7, "INV-2: INT_MAX static");
    check_eq_int(nee_omni_start(INT_MAX, INT_MAX), INT_MAX, "INV-2: both INT_MAX");

    // INV-3: never negative; a negative merged count counts as zero.
    check_eq_int(nee_omni_start(-1, 10), 0, "INV-3: negative static");
    check_eq_int(nee_omni_start(INT_MIN, 10), 0, "INV-3: INT_MIN static");
    check_eq_int(nee_omni_start(5, -3), 0, "INV-3: negative merged");
    check_eq_int(nee_omni_start(-4, -4), 0, "INV-3: both negative");
    check_eq_int(nee_omni_start(5, INT_MIN), 0, "INV-3: INT_MIN merged");

    // INV-4: fed the count nee_merge_emitters really returns, omniStart never
    // exceeds the records written -- the property the shader depends on. Swept
    // across static counts below, at and above the cap.
    const int S = NEE_EMIT_STRIDE;
    const int dynN = 3, cap = 8;
    for (int staticN = 0; staticN <= 12; staticN++)
    {
        std::vector<float> sRec((size_t)staticN * S + 1, 0.0f), sWgt(staticN + 1, 1.0f);
        std::vector<float> dRec(dynN * S, 0.0f), dWgt(dynN, 0.5f);
        std::vector<float> out((size_t)cap * S, 0.0f);
        int n = nee_merge_emitters(sRec.data(), sWgt.data(), staticN,
                                   dRec.data(), dWgt.data(), dynN, cap, out.data());
        int o = nee_omni_start(staticN, n);
        char msg[128];
        std::snprintf(msg, sizeof msg,
                      "INV-4: static %d, cap %d: omniStart %d must not exceed merged %d",
                      staticN, cap, o, n);
        check(o >= 0 && o <= n, msg);
    }
}

// The grid integrations' tighter check. A light whose u01 interval is pdfSel wide holds
// N * pdfSel of the N grid midpoints, give or take one (a float step moves an edge by a
// small part of a cell; 0.1 covers it). So each light's realised share is checked
// against its pdfSel, light by light: a pdfSel off by more than one midpoint shows.
// dev[k] is the estimate's value when light k is drawn, less its value for a drawn
// light it does not depend on. Returns the bound the grid then puts on the mean's error:
// each light's count, off by at most one, moves the mean by at most |dev[k]| / N.
static double check_grid_shares(const char* label, const std::vector<int>& hits,
                                const std::vector<float>& selPdf, const std::vector<double>& dev,
                                int N)
{
    double bound = 0.0, worst = 0.0;
    int off = 0;
    for (size_t k = 0; k < hits.size(); k++)
    {
        if (!(selPdf[k] > 0.0f)) continue;
        const double miss = std::fabs((double)hits[k] - (double)N * selPdf[k]);
        worst = miss > worst ? miss : worst;
        if (miss > 1.1) off++;
        bound += std::fabs(dev[k]) * 1.1 / N;
    }
    char msg[256];
    std::snprintf(msg, sizeof msg,
                  "%s: %d light(s) drawn more than one grid point away from N * pdfSel (worst %.2f)",
                  label, off, worst);
    check_eq_int(off, 0, msg);
    return bound;
}

// DOOM-0377: the static draw keeps u within the static prefix's cdf and divides by the
// prefix's share. Otherwise the sprite lights' part of [0,1) lands on the last static
// emitter and biases the estimate high.
//
// Integrates g(k)/pdfSel over a fine uniform grid of u01. The mean must equal
// sum_{k<omniStart} g(k). Also: indices stay in the prefix, and the selection
// probabilities over the prefix form a normalised distribution.
static void check_static_prefix(const char* name, const std::vector<float>& w, int omniStart,
                                const std::vector<double>& g)
{
    const int n = (int)w.size();
    std::vector<float> cdf(n), pdf(n);
    nee_build_cdf(w.data(), n, cdf.data(), pdf.data());

    double want = 0.0;
    for (int k = 0; k < omniStart; k++) want += g[k];

    const EmitBuf table(cdf, pdf, omniStart);
    const int N = 200000;
    double sum = 0.0;
    int outOfRange = 0;
    std::vector<float> selPdf(omniStart, -1.0f);
    std::vector<int> hits(omniStart, 0);
    for (int i = 0; i < N; i++)
    {
        const float u = ((float)i + 0.5f) / (float)N;
        float ps = 0.0f;
        const int k = pick_static(table, omniStart, u, &ps);
        if (k < 0 || k >= omniStart) { outOfRange++; continue; }
        selPdf[k] = ps;
        hits[k]++;
        sum += g[k] / (double)ps;
    }
    const double mean = sum / N;
    char msg[256];
    std::snprintf(msg, sizeof msg, "DOOM-0377 [%s]", name);
    std::vector<double> dev(omniStart, 0.0);
    for (int k = 0; k < omniStart; k++) dev[k] = selPdf[k] > 0.0f ? g[k] / selPdf[k] : 0.0;
    // The grid's own bound, never looser than the 0.5% this check held before it.
    const double tol = std::min(check_grid_shares(msg, hits, selPdf, dev, N) + 1e-6 * want,
                                0.005 * want);
    std::snprintf(msg, sizeof msg,
                  "DOOM-0377 [%s]: mean of g(k)/pdfSel = %.6f, expected %.6f (sum of g over the static set)",
                  name, mean, want);
    std::printf("  [%s] mean off by %.2e, allowed %.2e\n", name, std::fabs(mean - want), tol);
    check_near(mean, want, tol, msg);

    // Indices for u near both ends, including the largest float below 1.
    const float edges[] = { 0.0f, 1e-9f, 0.5f, 0.99999f, std::nextafter(1.0f, 0.0f) };
    for (float u : edges)
    {
        float ps = 0.0f;
        const int k = pick_static(table, omniStart, u, &ps);
        if (k < 0 || k >= omniStart) outOfRange++;
        if (!(ps > 0.0f)) outOfRange++;                // a zero pdf would divide by zero
    }
    std::snprintf(msg, sizeof msg,
                  "DOOM-0377 [%s]: %d picks fell outside [0, omniStart) or had pdfSel <= 0", name, outOfRange);
    check_eq_int(outOfRange, 0, msg);

    double psum = 0.0;
    for (int k = 0; k < omniStart; k++) psum += selPdf[k] > 0.0f ? selPdf[k] : 0.0f;
    std::snprintf(msg, sizeof msg,
                  "DOOM-0377 [%s]: selection probabilities over the static set sum to %.4f, expected 1",
                  name, psum);
    check_near(psum, 1.0, 1e-4, msg);
}

// DOOM-0722. Integrates the shader's sprite estimate over a fine uniform grid of the tail's
// u01: the listed lights' g counted outright, plus g(i)/pdfSel for the drawn light i where
// the list lacks it. The tail draws from the sprite lights' own table (nee_spr_table, then
// the shader's neePickOmni). The mean must equal g summed over every sprite
// light, whatever the list holds. Also: the draw stays among the sprite lights, every
// light with weight can be drawn, its chances sum to 1, and the list search finds exactly
// the listed lights.
static void check_sprite_tail(const char* name, const std::vector<float>& w,
                              const std::vector<double>& g, const std::vector<uint32_t>& list)
{
    const int n = (int)w.size();
    std::vector<float> cdf, pdf;
    std::vector<uint32_t> tab(2u * (size_t)n);
    nee_spr_table(w.data(), n, cdf, pdf, tab.data());

    const nee_glsl::EmitSec sec = { tab.data() }, cells = { list.data() };
    const auto listed = [&](uint32_t i) {
        return nee_glsl::sprListHas(cells, 0u, (uint32_t)list.size(), i);
    };
    double want = 0.0, listedSum = 0.0;
    int searchWrong = 0;
    for (int i = 0; i < n; i++)
    {
        want += g[i];
        bool inList = false;
        for (uint32_t l : list) inList = inList || l == (uint32_t)i;
        if (inList) listedSum += g[i];
        if (listed((uint32_t)i) != inList) searchWrong++;
    }
    char msg[256];
    std::snprintf(msg, sizeof msg, "DOOM-0722 [%s]: the list search misjudged %d light(s)", name, searchWrong);
    check_eq_int(searchWrong, 0, msg);

    const int N = 200000;
    double sum = 0.0;
    int outOfRange = 0;
    std::vector<float> selPdf(n, -1.0f);
    std::vector<int> hits(n, 0);
    for (int s = 0; s < N; s++)
    {
        const float u = ((float)s + 0.5f) / (float)N;
        float ps = 0.0f;
        const int i = (int)nee_glsl::neePickOmni(sec, 0u, (uint32_t)n, u, ps);
        if (i < 0 || i >= n) { outOfRange++; continue; }
        selPdf[i] = ps;
        hits[i]++;
        double est = listedSum;
        if (ps > 0.0f && !listed((uint32_t)i))
            est += g[i] / (double)ps;
        sum += est;
    }
    const double mean = sum / N;
    // A listed light adds nothing beyond listedSum, which every draw counts.
    std::vector<double> dev(n, 0.0);
    for (int i = 0; i < n; i++)
        if (selPdf[i] > 0.0f && !listed((uint32_t)i))
            dev[i] = g[i] / selPdf[i];
    std::snprintf(msg, sizeof msg, "DOOM-0722 [%s]", name);
    // The grid's own bound, never looser than the 0.5% this check held before it.
    const double tol = std::min(check_grid_shares(msg, hits, selPdf, dev, N) + 1e-6 * want,
                                0.005 * want);
    std::snprintf(msg, sizeof msg,
                  "DOOM-0722 [%s]: mean of the list-plus-tail estimate = %.6f, expected %.6f (every sprite light)",
                  name, mean, want);
    std::printf("  [%s] mean off by %.2e, allowed %.2e\n", name, std::fabs(mean - want), tol);
    check_near(mean, want, tol, msg);
    std::snprintf(msg, sizeof msg, "DOOM-0722 [%s]: %d tail draws fell outside the sprite lights", name, outOfRange);
    check_eq_int(outOfRange, 0, msg);

    double psum = 0.0;
    int unreached = 0;
    for (int i = 0; i < n; i++)
    {
        psum += selPdf[i] > 0.0f ? selPdf[i] : 0.0f;
        if (w[i] > 0.0f && !(selPdf[i] > 0.0f)) unreached++;
    }
    std::snprintf(msg, sizeof msg, "DOOM-0722 [%s]: the tail's chances sum to %.4f, expected 1", name, psum);
    check_near(psum, 1.0, 1e-4, msg);
    std::snprintf(msg, sizeof msg, "DOOM-0722 [%s]: %d light(s) with weight the tail never drew", name, unreached);
    check_eq_int(unreached, 0, msg);
}

// DOOM-0653: a synthetic static set of 7 emitters in 3 clusters (one emitter has none)
// plus one sprite light, on a 3x1 grid. Cell 0 cannot see cluster 2, cell 1 sees all,
// cell 2 sees none (an empty list).
static void check_mixture()
{
    const std::vector<float> w = { 1.0f, 3.0f, 0.5f, 2.0f, 4.0f, 6.0f, 0.25f, 5.0f };
    const int omniStart = 7, n = (int)w.size();
    std::vector<float> cdf(n), pdf(n);
    nee_build_cdf(w.data(), n, cdf.data(), pdf.data());
    const float cdfMax = cdf[omniStart - 1];

    const int32_t emitCluster[7] = { 0, 0, 1, 1, 1, 2, -1 };
    const float   cx[3] = { 0.0f, 200.0f, 400.0f }, cy[3] = { 0.0f, 0.0f, 0.0f };
    lgrid::Grid g;
    g.ox = 0.0f; g.oy = 0.0f; g.cell = 128.0f; g.w = 3; g.h = 1;
    std::vector<uint32_t> nee;
    lgrid::BuildNeeCellLists(g, cx, cy, 3, emitCluster, w.data(), omniStart,
                             lgrid::NEE_CELL_LIGHTS, nee,
                             [](size_t cell, uint32_t c) { return cell == 1 || (cell == 0 && c != 2); });

    const EmitBuf table(cdf, pdf, omniStart);

    // A general integrand, not proportional to the weights.
    const double gfun[7] = { 1.3, 0.7, 2.9, 0.4, 1.1, 3.3, 0.9 };
    double want = 0.0;
    for (int k = 0; k < omniStart; k++) want += gfun[k];

    for (int cell = 0; cell < 3; cell++)
    {
        uint32_t first;
        const uint32_t count = nee_glsl::neeCellList({ nee.data() }, cell, omniStart, first);
        char msg[256];
        std::snprintf(msg, sizeof msg, "DOOM-0653 cell %d lists %u clusters (expected %d)",
                      cell, count, cell == 0 ? 2 : cell == 1 ? 3 : 0);
        check_eq_int(count, (uint32_t)(cell == 0 ? 2 : cell == 1 ? 3 : 0), msg);

        // INV-2 and INV-3's sum: the pdf the pick reports for each emitter.
        double psum = 0.0;
        bool keepsGlobal = true;
        std::vector<double> p(omniStart);
        for (int k = 0; k < omniStart; k++)
        {
            const float pg = pdf[k] / cdfMax;
            p[k] = ref_mixture_pdf(nee.data(), first, count, k, pg);
            psum += p[k];
            const float a = count ? NEE_GLOBAL_FRAC : 1.0f;
            if (pg > 0.0f && p[k] < a * pg * (1.0 - 1e-6)) keepsGlobal = false;
        }
        std::snprintf(msg, sizeof msg, "DOOM-0653 INV-2 cell %d: every emitter keeps a * pg", cell);
        check(keepsGlobal, msg);
        std::snprintf(msg, sizeof msg, "DOOM-0653 INV-3 cell %d: the mixture pdf sums to %.6f, expected 1",
                      cell, psum);
        check_near(psum, 1.0, 1e-5, msg);

        // INV-3: realised frequencies match p and the pick's own pdf agrees. INV-1: the
        // estimator mean(g / p) is sum(g).
        const long N = 1000000;
        std::vector<long> hist(omniStart, 0);
        uint32_t seed = 0xC0FFEEu + (uint32_t)cell;
        bool pdfAgrees = true, inRange = true;
        double est = 0.0, var = 0.0;
        for (long s = 0; s < N; s++)
        {
            const float u0 = rnd(seed), u1 = rnd(seed);
            float ps = 0.0f;
            const int k = pick_cell(table, omniStart, nee.data(), cell, u0, u1, &ps);
            if (k < 0 || k >= omniStart) { inRange = false; continue; }
            hist[k]++;
            if (std::fabs(ps - p[k]) > 1e-6 * p[k]) pdfAgrees = false;
            est += gfun[k] / ps;
        }
        est /= (double)N;
        for (int k = 0; k < omniStart; k++)
            if (p[k] > 0.0) var += gfun[k] * gfun[k] / p[k];
        const double se = std::sqrt(std::fmax(var - want * want, 0.0) / (double)N);
        bool freqOk = true;
        for (int k = 0; k < omniStart; k++)
        {
            const double f = (double)hist[k] / (double)N;
            const double sigma = std::sqrt(std::fmax(p[k] * (1.0 - p[k]) / (double)N, 1e-18));
            if (std::fabs(f - p[k]) > 6.0 * sigma + 1e-7) freqOk = false;
        }
        std::snprintf(msg, sizeof msg, "DOOM-0653 INV-3 cell %d: picks in range, pdf as reported", cell);
        check(inRange && pdfAgrees, msg);
        std::snprintf(msg, sizeof msg, "DOOM-0653 INV-3 cell %d: pick frequency matches p (<=6 sigma)", cell);
        check(freqOk, msg);
        std::snprintf(msg, sizeof msg, "DOOM-0653 INV-1 cell %d: mean g/p = %.4f, expected %.4f (6 sigma %.4f)",
                      cell, est, want, 6.0 * se);
        check_near(est, want, 6.0 * se + 1e-9, msg);
    }

    // INV-4: no cell, a cell outside the grid, an empty list and lists built for another
    // static set all pick as the global draw alone does: the first cdf entry at or above
    // u0 * cdfMax, with its pdf over the prefix.
    const int cells[4] = { -1, 3, 2, 0 };
    for (int ci = 0; ci < 4; ci++)
    {
        std::vector<uint32_t> buf = nee;
        if (ci == 3) buf[NEE_HDR_EMITTERS] = omniStart + 1;
        bool same = true;
        uint32_t seed = 0xBEEFu;
        // u0 = 1.0 first: rnd no longer returns it (DOOM-0663), but an empty list must
        // take the global draw whatever u0 is.
        for (int s = 0; s <= 100000; s++)
        {
            const float u0 = s ? rnd(seed) : 1.0f, u1 = s ? rnd(seed) : 1.0f;
            float ps = 0.0f;
            const int k = pick_cell(table, omniStart, buf.data(), cells[ci], u0, u1, &ps);
            const int want4 = (int)(std::lower_bound(cdf.begin(), cdf.begin() + omniStart - 1,
                                                     u0 * cdfMax) - cdf.begin());
            if (k != want4 || ps != pdf[want4] / cdfMax) same = false;
        }
        const char* what[4] = { "no cell", "a cell outside the grid", "an empty list",
                                "lists for another static set" };
        char msg[160];
        std::snprintf(msg, sizeof msg, "DOOM-0653 INV-4 %s: picks and pdfs equal the global draw's", what[ci]);
        check(same, msg);
    }
}

// DOOM-0722: a sprite light's reach. r_vulkan.cpp lists a light in the cells within
// nee_sprite_range(brightest channel * area) of it: the distance where its brightest
// possible reflection, w / (pi d^2), falls to NEE_SPR_CUTOFF, capped at NEE_SPR_MAXRANGE.
static void check_sprite_range()
{
    for (float w : { 0.0f, -1.0f, std::nanf("") })
    {
        char msg[96];
        std::snprintf(msg, sizeof msg, "DOOM-0722: a light of weight %g reaches nowhere", w);
        check_eq_dbl(nee_sprite_range(w), 0.0, msg);
    }
    check_near(nee_sprite_range(3.14159265f * NEE_SPR_CUTOFF * 100.0f * 100.0f), 100.0, 1e-3,
               "DOOM-0722: weight pi * cutoff * 100^2 reaches 100 units");
    float prev = 0.0f;
    int short_or_long = 0, backwards = 0;
    for (float w = 1e-3f; w < 1e5f; w *= 1.7f)
    {
        const float R = nee_sprite_range(w);
        const double atEdge = w / (3.14159265 * (double)R * R);
        if (R < NEE_SPR_MAXRANGE && std::fabs(atEdge - NEE_SPR_CUTOFF) > 1e-5 * NEE_SPR_CUTOFF)
            short_or_long++;
        if (R < prev) backwards++;
        prev = R;
    }
    check_eq_int(short_or_long, 0, "DOOM-0722: below the cap, a light's reflection at its range is the cutoff");
    check_eq_int(backwards, 0, "DOOM-0722: a brighter light never reaches less far");
    for (float w : { 1e5f, 1e9f, INFINITY })
    {
        char msg[96];
        std::snprintf(msg, sizeof msg, "DOOM-0722: a light of weight %g stops at NEE_SPR_MAXRANGE", w);
        check_eq_dbl(nee_sprite_range(w), NEE_SPR_MAXRANGE, msg);
    }
}

// DOOM-0721: the stored pdf must be the width of the float interval the draw lands
// in, exactly, or 1/pdf weights a pick by a chance it does not have. A weight under
// one float step of 1 rounds to an empty interval: w/total is 1e-9 there, the real
// chance 0.
static void check_rounded_widths()
{
    const std::vector<std::vector<float>> sets = {
        { 1.0f, 1e-9f },                   // the second light's interval is empty
        { 1e-9f, 1.0f, 1e-9f, 3.0f },      // tiny ones at both ends and between
        { 0.3f, 0.3f, 0.3f },              // thirds: the last edge is forced to 1
    };
    for (const auto& w : sets)
    {
        const int n = (int)w.size();
        std::vector<float> cdf(n), pdf(n);
        nee_build_cdf(w.data(), n, cdf.data(), pdf.data());
        bool exact = true;
        for (int i = 0; i < n; i++)
            if (pdf[i] != cdf[i] - (i > 0 ? cdf[i - 1] : 0.0f)) exact = false;
        check(exact, "DOOM-0721: pdf[i] is exactly the float width cdf[i] - cdf[i-1]");
    }
}

// One emitter record whose first corner is (x, y); a billboard's two halves share it.
static void push_light(std::vector<float>& rec, float x, float y)
{
    float r[NEE_EMIT_STRIDE] = {};
    r[0] = x; r[1] = y;
    rec.insert(rec.end(), r, r + NEE_EMIT_STRIDE);
}

// DOOM-0842: with more sprite lights than room, a frame keeps the nearest and a bake the
// strongest, whatever order they come in.
static void check_keep_lights()
{
    std::vector<int> keep;

    // 1000 lamps of two halves along x, listed far end first; the eye is at x = 0.
    std::vector<float> rec, wgt;
    for (int i = 999; i >= 0; i--)
        for (int half = 0; half < 2; half++)
        {
            push_light(rec, i * 10.0f, 0.0f);
            wgt.push_back(i == 990 ? 80.0f : 10.0f);   // one strong lamp, far away
        }
    const int n = (int)wgt.size();

    nee_keep_nearest(rec.data(), n, 200, 0.0f, 0.0f, keep);
    float far = 0.0f;
    for (int k : keep) far = std::max(far, rec[(size_t)k * NEE_EMIT_STRIDE]);
    check_eq_int((int)keep.size(), 200, "DOOM-0842: the frame fills the room it has");
    check(far == 990.0f, "DOOM-0842: the frame keeps the nearest lamps, both halves of each");
    check(std::is_sorted(keep.begin(), keep.end()), "DOOM-0842: the kept lights stay in order");

    nee_keep_nearest(rec.data(), n, n, 0.0f, 0.0f, keep);
    check_eq_int((int)keep.size(), n, "DOOM-0842: with room for all, all are kept");
    nee_keep_nearest(rec.data(), n, -5, 0.0f, 0.0f, keep);
    check(keep.empty(), "DOOM-0842: no room keeps none");

    nee_keep_strongest(rec.data(), wgt.data(), n, 1000, keep);
    int strong = 0, quarter[4] = {}, halves = 0;
    for (size_t k = 0; k < keep.size(); k++)
    {
        strong += wgt[(size_t)keep[k]] > 50.0f;
        quarter[keep[k] * 4 / n]++;
        halves += (keep[k] & 1) == 0 && k + 1 < keep.size() && keep[k + 1] == keep[k] + 1;
    }
    check_eq_int(strong, 2, "DOOM-0842: the bake keeps the strong lamp");
    check_eq_int(halves, 500, "DOOM-0842: the bake keeps lamps whole");
    check(*std::min_element(quarter, quarter + 4) >= 150,
          "DOOM-0842: equal lamps are thinned over the whole map, not cut at one end");

    // The same lamps listed the other way round: the bake must choose the same ones.
    std::vector<float> recB, wgtB;
    for (int i = n - 1; i >= 0; i--)
    {
        push_light(recB, rec[(size_t)i * NEE_EMIT_STRIDE], 0.0f);
        wgtB.push_back(wgt[(size_t)i]);
    }
    std::vector<int> keepB;
    nee_keep_strongest(recB.data(), wgtB.data(), n, 1000, keepB);
    std::vector<float> xa, xb;
    for (int k : keep)  xa.push_back(rec[(size_t)k * NEE_EMIT_STRIDE]);
    for (int k : keepB) xb.push_back(recB[(size_t)k * NEE_EMIT_STRIDE]);
    std::sort(xa.begin(), xa.end());
    std::sort(xb.begin(), xb.end());
    check(xa == xb, "DOOM-0842: the bake's choice does not depend on the list's order");

    nee_keep_records(wgt, 1, keep);
    nee_keep_records(rec, NEE_EMIT_STRIDE, keep);
    bool moved = wgt.size() == keep.size() && rec.size() == keep.size() * NEE_EMIT_STRIDE;
    std::vector<float> xc;
    for (size_t k = 0; moved && k < keep.size(); k++) xc.push_back(rec[k * NEE_EMIT_STRIDE]);
    std::sort(xc.begin(), xc.end());
    check(moved && xc == xa, "DOOM-0842: the kept records move down together");
}

int main()
{
    std::printf("nee_sampling_test (DOOM-0009 step 3c-3): power-importance NEE is unbiased\n");

    // A spread of weight distributions an emitter list can produce.
    std::vector<std::vector<float>> sets = {
        {1.0f},                                            // single emitter
        {1.0f, 1.0f, 1.0f, 1.0f},                          // uniform weights
        {100.0f, 1.0f, 1.0f, 1.0f, 1.0f},                  // one dominant light
        {0.0f, 0.0f, 0.0f},                                // all-zero -> uniform fallback
        {0.01f, 0.5f, 3.0f, 12.0f, 40.0f, 0.2f, 7.0f, 1.0f},  // realistic skew
    };
    const char* names[] = { "single", "uniform", "dominant", "all-zero", "skewed" };

    for (size_t i = 0; i < sets.size(); i++)
    {
        std::printf("- weight set: %s\n", names[i]);
        check_table(sets[i]);
        check_distribution(sets[i], names[i]);
    }

    std::printf("- static|sprite emitter split (DOOM-0084)\n");
    check_merge_ordering();

    std::printf("- omniStart clamp (security review F-D)\n");
    check_omni_start();

    std::printf("- static prefix renormalised (DOOM-0377)\n");
    {
        const std::vector<double> g = { 10.0, 20.0, 30.0 };
        // static {1,2,3} then one sprite light {4}: P_omni = 0.4. A draw not renormalised
        // to the prefix counts the last static emitter extra (100 instead of 60).
        check_static_prefix("static{1,2,3} + omni{4}", { 1.0f, 2.0f, 3.0f, 4.0f }, 3, g);
        // no sprite light: the prefix is the whole table. A regression guard:
        // renormalising changes nothing here.
        check_static_prefix("static{1,2,3}, no omni (regression guard)", { 1.0f, 2.0f, 3.0f }, 3, g);
        // tiny static share: the over-count factor is huge here.
        check_static_prefix("static{1,1} + omni{998}", { 1.0f, 1.0f, 998.0f }, 2, { 5.0, 7.0 });
    }

    std::printf("- sprite lights: listed plus one tail draw (DOOM-0722)\n");
    {
        // Five sprite lights; g is uncorrelated with the power.
        const std::vector<float>  w = { 4.0f, 1.0f, 8.0f, 2.0f, 5.0f };
        const std::vector<double> g = { 3.0, 9.0, 1.0, 7.0, 2.0 };
        check_sprite_tail("some listed", w, g, { 1u, 3u });
        check_sprite_tail("none listed", w, g, {});
        check_sprite_tail("all but one listed", w, g, { 0u, 1u, 2u, 4u });
        // A weak light beside strong ones: in the merged table its interval could round
        // to nothing; in the sprite lights' own it keeps a chance.
        check_sprite_tail("one weak light", { 1000.0f, 0.01f, 1000.0f }, { 1.0, 0.5, 1.0 }, { 0u });
    }

    std::printf("- sprite light range (DOOM-0722)\n");
    check_sprite_range();

    std::printf("- which weights make a light (DOOM-0746)\n");
    check(nee_weight_ok(1e-30f) && nee_weight_ok(1e30f), "DOOM-0746: any positive finite weight is a light");
    check(!nee_weight_ok(0.0f) && !nee_weight_ok(-1.0f), "DOOM-0746: a zero or negative weight is not");
    check(!nee_weight_ok(INFINITY) && !nee_weight_ok(NAN), "DOOM-0746: a non-finite weight is not");

    std::printf("- sprite lights past the limit (DOOM-0842)\n");
    check_keep_lights();

    std::printf("- per-cell mixture pick (DOOM-0653)\n");
    check_mixture();

    std::printf("- pdf is the rounded interval's width (DOOM-0721)\n");
    check_rounded_widths();

    return check_summary("nee_sampling");
}
