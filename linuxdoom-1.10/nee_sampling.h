// nee_sampling.h — DOOM-0009 path tracer, build step 3c-2.
//
// The host side of power-importance emitter sampling: the tables r_vulkan.cpp and
// light_grid.h write for the shaders, and the layout of the per-cell light lists. The
// picks that read them are the shader's own, shaders/formulas/light_pick.glsl; the tests
// compile that file as C++ (tests/nee_glsl.h).
//
// Next-event estimation picks emitter k with probability pdf[k] and weights its
// contribution by 1/pdf[k]. E[g(k)/pdf(k)] = sum_k g(k) holds for any pdf with pdf[k] > 0
// wherever g[k] is non-zero, so power sampling has the same expected value as uniform
// sampling, with lower variance. It biases the image only if the selection frequency
// differs from the stored pdf, or the pdf is not a normalised distribution; the tests
// check both.
//
// DOOM-0653 adds the traced view's per-cell mixture pick of the static set (below).
#ifndef NEE_SAMPLING_H
#define NEE_SAMPLING_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <vector>

// Floats per emitter record in the GPU buffer: v0[3] v1[3] v2[3] Le[3] cdf pdf.
static const int NEE_EMIT_STRIDE = 14;
// Where a record's Le[3] starts.
static const int NEE_EMIT_LE = 9;
// Where a record's power-sampling table starts: its cdf, then its pdf.
static const int NEE_EMIT_CDF = 12;
static const int NEE_EMIT_PDF = 13;

// Whether a triangle of this power weight can be a light: the one rule for wall, flat,
// sprite and model lights (DOOM-0746). A zero weight gets pdf 0, which the shader divides
// by (DOOM-0407); an infinite or NaN one spoils the whole table (DOOM-0547).
static inline bool nee_weight_ok(float w)
{
    return w > 0.0f && std::isfinite(w);
}

// Build the cumulative (cdf) + per-item (pdf) power-sampling table from a set of
// non-negative weights (weight = luminance(Le) * triangle area). cdf[i] is the
// inclusive upper edge of item i's interval in [0,1]; pdf[i] = cdf[i]-cdf[i-1].
// If every weight is zero (degenerate geometry), falls back to a uniform table
// so the shader's 1/pdf divide is always finite. cdf/pdf must hold `count` floats.
//
// pdf is the width of the rounded float interval, not w/total: the draw lands in
// that interval, so the width is the item's real chance (DOOM-0721). A weight under
// one float step of its edge gets an empty interval and pdf 0 -- never drawn, and
// its pdf says so.
static inline void nee_build_cdf(const float* w, int count, float* cdf, float* pdf)
{
    double total = 0.0;
    for (int i = 0; i < count; i++) total += (double)w[i];

    double acc = 0.0;
    for (int i = 0; i < count; i++)
    {
        acc += total > 0.0 ? (double)w[i] / total : 1.0 / (double)count;
        cdf[i] = (float)acc;
    }
    if (count > 0)
        cdf[count - 1] = 1.0f;   // exact upper edge so a u just below 1 still lands
    for (int i = 0; i < count; i++)
        pdf[i] = cdf[i] - (i > 0 ? cdf[i - 1] : 0.0f);
}

// ---------------------------------------------------------------------------------------
// DOOM-0653: the traced view's per-cell pick of the static set, a MIXTURE of two draws.
// With probability a = NEE_GLOBAL_FRAC a sample makes the global draw above; otherwise it
// draws a light cluster from the hit's cell list (by its estimate at the cell), then a
// triangle in that cluster (by power). Either way it is weighted by
//     p(t) = a * pg(t) + (1 - a) * pc(cluster(t)) * pin(t)
// so the estimate stays unbiased whatever a list leaves out: a light missing from the
// list is still reached through the global share (spec INV-1, INV-2). A cell with no
// list, or no cell (the GI bake), sets a = 1, which is the global draw alone (INV-4).
//
// The lists' buffer, which lgrid::BuildNeeCellLists (light_grid.h) writes and
// light_pick.glsl's neePickStatic reads, is uint32 words end to end, floats bit-cast:
//   header   NEE_HDR_WORDS words, named below
//   cells    two per cell: first entry, count
//   entries  NEE_ENTRY_WORDS each: cluster id, cdf, pdf; a cell's sorted by cluster id
//   clusters two per cluster: first triangle, count
//   tris     two per triangle, grouped by cluster: emitter index, in-cluster cdf
//   emit     two per static emitter: cluster id (NEE_NO_CLUSTER for none), in-cluster pdf
// Each name below MUST equal pt_common.glsl's (shader_mirror_test.cpp).
static const float    NEE_GLOBAL_FRAC    = 0.1f;
static const uint32_t NEE_HDR_CELLS      = 0;   // cell count (the seep grid's)
static const uint32_t NEE_HDR_EMITTERS   = 1;   // the static emitter count the lists index
static const uint32_t NEE_HDR_CELL_AT    = 2;   // word offsets of each section
static const uint32_t NEE_HDR_ENTRY_AT   = 3;
static const uint32_t NEE_HDR_CLUSTER_AT = 4;
static const uint32_t NEE_HDR_TRI_AT     = 5;
static const uint32_t NEE_HDR_EMIT_AT    = 6;
static const uint32_t NEE_HDR_CLUSTERS   = 7;   // cluster count
static const uint32_t NEE_HDR_WORDS      = 8;
static const uint32_t NEE_ENTRY_WORDS    = 3;
static const uint32_t NEE_NO_CLUSTER     = 0xFFFFFFFFu;

static inline float nee_word_float(uint32_t u) { float f; std::memcpy(&f, &u, sizeof f); return f; }

// Merge the cached STATIC emitter records with this frame's DYNAMIC (sprite) records
// into the GPU emitter buffer `out`, filling each record's power-sampling (cdf,pdf)
// table (NEE_EMIT_CDF, NEE_EMIT_PDF) from its weight (luminance(Le)*area, precomputed by the caller).
//
// The ordering is load-bearing: STATIC records occupy [0, staticN) and DYNAMIC records
// occupy [staticN, n). That boundary IS the shader's `omniStart` (pathtrace.comp treats
// index >= omniStart as an omnidirectional sprite light, index < omniStart as an
// oriented wall/flat light), so this split and the host's misc4.y MUST agree — if they
// drift, sprites get mislabelled and lamps stop casting. n = min(staticN + dynN, cap).
//
// Overflow past the cap is dropped DYNAMIC-FIRST, because the static records are
// copied first and the copy stops at n. That is the intended policy and holds
// whenever staticN <= cap. It does NOT hold when staticN alone exceeds cap: n is
// then cap, the static copy itself stops short, and STATIC lights are dropped too
// -- lamps, which is the worst thing to lose (DOOM-0406). Nothing reports either drop.
//
// `out` must hold cap*NEE_EMIT_STRIDE floats. Returns n (the emitter count the
// shader iterates).
//
// Pure (no GPU state) precisely so r_vulkan.cpp's FinalizeEmitters and the unit test
// in tests/nee_sampling_test.cpp share this one implementation — the ordering can't
// silently rot without the test going red.
static inline int nee_merge_emitters(const float* staticRec, const float* staticWgt, int staticN,
                                     const float* dynRec,    const float* dynWgt,    int dynN,
                                     int cap, float* out)
{
    if (staticN < 0) staticN = 0;
    if (dynN    < 0) dynN    = 0;
    int n = staticN + dynN;
    if (n > cap) n = cap;                 // drop excess sprites past the buffer cap
    if (n <= 0) return 0;

    // Kept between calls so a frame's merge allocates nothing (DOOM-0679).
    static std::vector<float> wgt, cdf, pdf;
    wgt.assign((size_t)n, 0.0f); cdf.assign((size_t)n, 0.0f); pdf.assign((size_t)n, 0.0f);
    for (int i = 0; i < staticN && i < n; i++)        wgt[i]            = staticWgt[i];
    for (int i = 0; i < dynN && staticN + i < n; i++) wgt[staticN + i]  = dynWgt[i];
    nee_build_cdf(wgt.data(), n, cdf.data(), pdf.data());

    int w = 0;
    for (int i = 0; i < staticN && w < n; i++, w++)
        for (int f = 0; f < NEE_EMIT_STRIDE; f++) out[w * NEE_EMIT_STRIDE + f] = staticRec[i * NEE_EMIT_STRIDE + f];
    for (int i = 0; i < dynN && w < n; i++, w++)
        for (int f = 0; f < NEE_EMIT_STRIDE; f++) out[w * NEE_EMIT_STRIDE + f] = dynRec[i * NEE_EMIT_STRIDE + f];
    for (int i = 0; i < n; i++) { out[i * NEE_EMIT_STRIDE + NEE_EMIT_CDF] = cdf[i]; out[i * NEE_EMIT_STRIDE + NEE_EMIT_PDF] = pdf[i]; }
    return n;
}

// Which sprite lights to keep when there are more than the emitter buffer has room for
// (DOOM-0842). Both rules fill `keep` with the kept records' indices, ascending; with room
// for all n they keep them all. A record is placed by its first corner, which the two
// halves of a billboard share, so a lamp is kept or dropped whole, except that the one at
// the limit may lose a half.
template <class Before>
static inline void nee_keep_first(int n, int room, Before before, std::vector<int>& keep)
{
    keep.resize((size_t)(n > 0 ? n : 0));
    std::iota(keep.begin(), keep.end(), 0);
    if (room < 0) room = 0;
    if (room >= n) return;
    std::nth_element(keep.begin(), keep.begin() + room, keep.end(), before);
    keep.resize((size_t)room);
    std::sort(keep.begin(), keep.end());
}

// A frame's rule: the lights nearest the eye across the map.
static inline void nee_keep_nearest(const float* rec, int n, int room, float eyeX, float eyeY,
                                    std::vector<int>& keep)
{
    static std::vector<float> d2;   // kept between calls so a frame allocates nothing
    d2.resize((size_t)(n > 0 ? n : 0));
    for (int i = 0; i < n; i++)
    {
        const float dx = rec[i * NEE_EMIT_STRIDE] - eyeX, dy = rec[i * NEE_EMIT_STRIDE + 1] - eyeY;
        d2[(size_t)i] = dx * dx + dy * dy;
    }
    nee_keep_first(n, room, [](int a, int b) {
        return d2[(size_t)a] != d2[(size_t)b] ? d2[(size_t)a] < d2[(size_t)b] : a < b;
    }, keep);
}

// The bake's rule, which has no eye: the strongest lights. Lights within a factor of two
// count as equal, and those are thinned evenly over the map by a number made from where
// each stands. Taken in list order instead, a run of rooms at the end would go dark.
static inline void nee_keep_strongest(const float* rec, const float* wgt, int n, int room,
                                      std::vector<int>& keep)
{
    std::vector<uint32_t> place((size_t)(n > 0 ? n : 0));
    for (int i = 0; i < n; i++)
    {
        uint32_t x, y;
        std::memcpy(&x, &rec[i * NEE_EMIT_STRIDE],     sizeof x);
        std::memcpy(&y, &rec[i * NEE_EMIT_STRIDE + 1], sizeof y);
        uint32_t h = x * 2654435761u ^ (y + 0x9e3779b9u) * 0x85ebca6bu;
        h ^= h >> 16;  h *= 0x85ebca6bu;       // MurmurHash3's last steps: a float's low
        h ^= h >> 13;  h *= 0xc2b2ae35u;       // bits are mostly zero, so mix the high ones in
        place[(size_t)i] = h ^ (h >> 16);
    }
    nee_keep_first(n, room, [&](int a, int b) {
        const int pa = std::ilogb(wgt[a]), pb = std::ilogb(wgt[b]);
        if (pa != pb) return pa > pb;
        return place[(size_t)a] != place[(size_t)b] ? place[(size_t)a] < place[(size_t)b] : a < b;
    }, keep);
}

// Shorten an array of `stride` values per light to the kept lights, in their order.
template <class T>
static inline void nee_keep_records(std::vector<T>& v, size_t stride, const std::vector<int>& keep)
{
    for (size_t k = 0; k < keep.size(); k++)
        for (size_t f = 0; f < stride; f++)
            v[k * stride + f] = v[(size_t)keep[k] * stride + f];
    v.resize(keep.size() * stride);
}

// The static|omni split the shader is told (its `omniStart`): emitter records
// [0, omniStart) are the oriented static set it binary-searches, and
// [omniStart, mergedN) the omnidirectional sprite lights.
//
// It is the static count -- but never more than the records nee_merge_emitters
// actually wrote. The static set is rebuilt on a texture change and can grow past
// the buffer's cap; the merge then writes `cap` records, and a split pushed as the
// raw static count sent the shader's search past the end of the buffer (DOOM-0093).
// `mergedN` is nee_merge_emitters' return value.
static inline int nee_omni_start(int staticN, int mergedN)
{
    if (mergedN < 0) mergedN = 0;
    if (staticN < 0) staticN = 0;
    return staticN < mergedN ? staticN : mergedN;
}

// ---------------------------------------------------------------------------------------
// DOOM-0722: the traced view's sprite-light cell lists. shadeSurface's RIS weighed every
// sprite light at every pixel. With a list for the hit's cell it weighs the cell's lights,
// then ONE tail candidate: a sprite light drawn by power over all of them (neePickOmni),
// which counts only where the cell's list lacks it, scaled by 1 / its chance. The tail's
// expected value is the sum over the unlisted lights, so the estimate is unbiased whatever
// a list leaves out: a light past its range, or cut from a full cell, costs noise, never
// light. No list (the GI bake, or a frame whose lists did not fit) weighs every light.
//
// The lists follow the emitCount sector words in the per-emitter sector buffer (EmitSec):
//   header   NEE_SPR_HDR_WORDS words, named below
//   table    two per sprite light, floats bit-cast: the tail's cdf and pdf (nee_spr_table)
//   cells    two per cell of the seep grid: first entry, count
//   entries  sprite-light index counted from omniStart, ascending within a cell
// The tail draws from a table over the sprite lights alone, not from the merged one: there
// a weak sprite light's interval can round to nothing next to the static set's.
// Each NEE_SPR_HDR_* name MUST equal light_pick.glsl's (shader_mirror_test.cpp).
static const uint32_t NEE_SPR_HDR_CELLS  = 0;   // cell count; 0 = no lists this frame
static const uint32_t NEE_SPR_HDR_LIGHTS = 1;   // the sprite-light count the lists index
static const uint32_t NEE_SPR_HDR_WORDS  = 2;
// A sprite light is listed where its brightest possible reflection, its brightest channel
// times its area over pi d^2, is at least this, and no further than the cap.
static const float    NEE_SPR_CUTOFF     = 0.01f;
static const float    NEE_SPR_MAXRANGE   = 1024.0f;
// Lights listed per cell; a fuller cell keeps the nearest and the tail reaches the rest.
static const uint32_t NEE_SPR_CELL_LIGHTS = 64;

// How far a sprite light is listed (world units), before its own size; w is its brightest
// channel times its area, the RIS target's convention.
static inline float nee_sprite_range(float w)
{
    if (!(w > 0.0f)) return 0.0f;
    const float R = std::sqrt(w / (3.14159265f * NEE_SPR_CUTOFF));
    return R < NEE_SPR_MAXRANGE ? R : NEE_SPR_MAXRANGE;
}

// The tail's table: the sprite lights' power weights w[0..n) as 2n words, each light's cdf
// and pdf bit-cast (nee_build_cdf's, so pdf is the width its draw really has).
static inline void nee_spr_table(const float* w, int n, std::vector<float>& cdf,
                                 std::vector<float>& pdf, uint32_t* out)
{
    cdf.assign((size_t)n, 0.0f);
    pdf.assign((size_t)n, 0.0f);
    nee_build_cdf(w, n, cdf.data(), pdf.data());
    for (int i = 0; i < n; i++)
    {
        std::memcpy(&out[2 * i],     &cdf[(size_t)i], sizeof(float));
        std::memcpy(&out[2 * i + 1], &pdf[(size_t)i], sizeof(float));
    }
}

#endif // NEE_SAMPLING_H
