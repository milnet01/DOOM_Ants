// light_pick.glsl — DOOM-0798: the traced view's light picks: a cell's static list, the
// mixture pick of one static emitter, and the sprite lights' tail draw and list search.
// pt_common.glsl includes it, and tests/nee_glsl.h compiles this same file as C++.
//
// The includer declares, before it: the Emitters, NeeLists and EmitSec buffers, and
// rnd(seed). Keep to what that C++ shim holds; its stand-ins grow with this file.
#ifndef NEE_OUT
#define NEE_OUT(T)   out T
#define NEE_INOUT(T) inout T
#endif

// DOOM-0722: the sprite lights' cell lists, after the emitCount sector words in EmitSec.
// Layout and reasoning: nee_sampling.h (each name MUST equal its, shader_mirror_test.cpp).
const uint  NEE_SPR_HDR_CELLS  = 0u;
const uint  NEE_SPR_HDR_LIGHTS = 1u;
const uint  NEE_SPR_HDR_WORDS  = 2u;
const float NEE_GLOBAL_FRAC    = 0.1;
const uint  NEE_HDR_CELLS      = 0u;
const uint  NEE_HDR_EMITTERS   = 1u;
const uint  NEE_HDR_CELL_AT    = 2u;
const uint  NEE_HDR_ENTRY_AT   = 3u;
const uint  NEE_HDR_CLUSTER_AT = 4u;
const uint  NEE_HDR_TRI_AT     = 5u;
const uint  NEE_HDR_EMIT_AT    = 6u;
const uint  NEE_ENTRY_WORDS    = 3u;
const uint  NEE_NO_CLUSTER     = 0xFFFFFFFFu;

// The hit cell's list: its first entry and its count.
// No lists (a null nee), neeCell < 0 (the bake), or lists built for another static set,
// give count 0. Read once per hit, not per sample: each read is a trip to memory.
uint neeCellList(NeeLists nee, int neeCell, uint omniStart, NEE_OUT(uint) first)
{
    first = 0u;
    if (neeCell < 0 || all(equal(uvec2(nee), uvec2(0u))) || nee.w[NEE_HDR_EMITTERS] != omniStart
        || uint(neeCell) >= nee.w[NEE_HDR_CELLS])
        return 0u;
    uint c = nee.w[NEE_HDR_CELL_AT] + 2u * uint(neeCell);
    first = nee.w[c];
    return nee.w[c + 1u];
}

// The mixture pick of one static emitter (the lists' layout: nee_sampling.h). With
// probability NEE_GLOBAL_FRAC, the global draw over [0, omniStart); otherwise a cluster from
// the hit's cell list (first, count; neeCellList), then a triangle in it. `pdf` is the mixture's, so the sample is unbiased whichever draw made it (spec
// INV-1). An empty list gives the global draw alone, exactly as before DOOM-0653 (INV-4).
// cdfMax is the static prefix's top cdf: sprite lights follow the prefix in the table, so
// its cdf stops short of 1, and u and the pdf are both renormalised by cdfMax (DOOM-0377).
// PRECONDITION: omniStart >= 1.
// Its three searches and directNEEVerify's are one lower-bound binary search (first index
// whose key is not below the target), each over its own array and stride.
uint neePickStatic(Emitters emit, uint omniStart, float cdfMax, NeeLists nee, uint first,
                   uint count, NEE_INOUT(uint) seed, NEE_OUT(float) pdf)
{
    float a  = count > 0u ? NEE_GLOBAL_FRAC : 1.0;
    float u0 = rnd(seed);
    uint  k;
    uint  entry = NEE_NO_CLUSTER;       // the list entry the cluster draw took, if it ran
    // An empty list must take the global draw, which reads no NeeLists; u0 < a alone
    // would leave that to rnd never returning 1.0.
    if (count == 0u || u0 < a)
    {
        float u  = (u0 / a) * cdfMax;
        uint  lo = 0u, hi = omniStart - 1u;
        while (lo < hi)                         // lower bound: global cdf
        {
            uint mid = (lo + hi) >> 1u;
            if (emit.e[mid * 14u + 12u] < u) lo = mid + 1u;
            else                             hi = mid;
        }
        k = lo;
    }
    else
    {
        float u  = (u0 - a) / (1.0 - a);
        uint  en = nee.w[NEE_HDR_ENTRY_AT];
        uint  lo = first, hi = first + count - 1u;
        while (lo < hi)                         // lower bound: the cell's cluster cdf
        {
            uint mid = (lo + hi) >> 1u;
            if (uintBitsToFloat(nee.w[en + mid * NEE_ENTRY_WORDS + 1u]) < u) lo = mid + 1u;
            else                                                             hi = mid;
        }
        entry = lo;
        uint cl = nee.w[NEE_HDR_CLUSTER_AT] + 2u * nee.w[en + lo * NEE_ENTRY_WORDS];
        uint tr = nee.w[NEE_HDR_TRI_AT];
        float u1 = rnd(seed);
        uint tlo = nee.w[cl], thi = nee.w[cl] + nee.w[cl + 1u] - 1u;
        while (tlo < thi)                       // lower bound: the cluster's triangle cdf
        {
            uint mid = (tlo + thi) >> 1u;
            if (uintBitsToFloat(nee.w[tr + 2u * mid + 1u]) < u1) tlo = mid + 1u;
            else                                                  thi = mid;
        }
        k = nee.w[tr + 2u * tlo];
    }
    float pg = emit.e[k * 14u + 13u] / max(cdfMax, 1e-8);
    pdf = pg;
    if (count > 0u)
    {
        // The cell's share of k's cluster. The cluster draw knows its entry; after the
        // global draw, a binary search on cluster id finds it (ids are unique in a list).
        uint  em = nee.w[NEE_HDR_EMIT_AT] + 2u * k;
        uint  ck = nee.w[em];
        float cellShare = 0.0;
        if (entry != NEE_NO_CLUSTER)
            cellShare = uintBitsToFloat(nee.w[nee.w[NEE_HDR_ENTRY_AT] + entry * NEE_ENTRY_WORDS + 2u])
                      * uintBitsToFloat(nee.w[em + 1u]);
        else if (ck != NEE_NO_CLUSTER)
        {
            uint en = nee.w[NEE_HDR_ENTRY_AT];
            uint lo = first, hi = first + count;
            while (lo < hi)                     // lower bound: cluster id in the list
            {
                uint mid = (lo + hi) >> 1u;
                if (nee.w[en + mid * NEE_ENTRY_WORDS] < ck) lo = mid + 1u;
                else                                        hi = mid;
            }
            if (lo < first + count && nee.w[en + lo * NEE_ENTRY_WORDS] == ck)
                cellShare = uintBitsToFloat(nee.w[en + lo * NEE_ENTRY_WORDS + 2u])
                          * uintBitsToFloat(nee.w[em + 1u]);
        }
        pdf = NEE_GLOBAL_FRAC * pg + (1.0 - NEE_GLOBAL_FRAC) * cellShare;
    }
    return k;
}

// DOOM-0722: the tail's draw from the sprite lights' table at s[tab, tab + 2n): a sprite light
// (counted from omniStart) by power, pdfSel its chance. The search is a lower bound, as
// neePickStatic's are.
uint neePickOmni(EmitSec emitSec, uint tab, uint n, float u01, NEE_OUT(float) pdfSel)
{
    uint a = 0u, b = n - 1u;
    while (a < b)
    {
        uint mid = (a + b) >> 1;
        if (uintBitsToFloat(emitSec.s[tab + 2u * mid]) < u01) a = mid + 1u;
        else                                                  b = mid;
    }
    pdfSel = uintBitsToFloat(emitSec.s[tab + 2u * a + 1u]);
    return a;
}

// DOOM-0722: whether a cell's ascending sprite list s[at, at + count) holds light i, by a
// lower bound as neePickStatic's searches.
bool sprListHas(EmitSec emitSec, uint at, uint count, uint i)
{
    uint a = 0u, b = count;
    while (a < b)
    {
        uint m = (a + b) >> 1;
        if (emitSec.s[at + m] < i) a = m + 1u;
        else                       b = m;
    }
    return a < count && emitSec.s[at + a] == i;
}
