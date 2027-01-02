// bloom_threshold_test.cpp — DOOM-0331 §10 Q2. The floor INV-4 and INV-9 both rest on.
//
// Both invariants break on the same condition, and they say so in the same words:
// "a preset's ramp start (threshold − knee) drops below 1.0". Below paper-white,
// ordinary lit art starts extracting — INV-4's "only genuinely over-white light
// blooms" fails on a plain wall, and INV-9's sky begins GENERATING its own halo
// instead of merely receiving a neighbour's.
//
// INV-4's own written test surface checks that floor by reading kBloomPresets. That
// check was true and blind on 2026-08-20, and this test exists because of the gap:
// DOOM-0345 added kBloomRasterScale, a sixth push constant that multiplied the raster
// chain's peak BEFORE the threshold comparison. Multiplying the peak by 1.5 is
// arithmetically a DIVISION of every ramp start by 1.5, so Medium's 1.15 became 0.767
// on that chain while the preset table it is read from never moved. Measured
// 2026-08-21: a plain STARTAN3 wall at sector light 255 with no emitter in frame and
// the flashlight off bloomed across 15.9 % of pixels on the raster chain, while both
// traced arms read 0.0 %. Nothing in tests/ could see it.
//
// So this test asks the question in the units the breach actually occurred in — what
// is the ramp start AFTER every per-chain factor the threshold test applies — rather
// than reading the table and stopping.
//
// §4.2 is what makes the DIRECT/AMBIENT split the right repair rather than a smaller
// constant: the ramp start bounds AMBIENT, which is sector light plus a GI bounce and
// tops out near paper-white, while DIRECT is unbounded BY DESIGN — INV-4 states
// outright that a heavily point-lit wall is expected to bloom. A per-chain scale
// therefore belongs on the term whose units genuinely differ between the chains, and
// on that term alone.
//
// Source-scraping, deliberately: the arithmetic under test is GLSL and no C++ test can
// execute it. Every claim below is anchored on a token that carries meaning (a
// constant's name, an operand pairing), never on a line's position or its whitespace,
// which is normalised away first — so reformatting the shader cannot redden this, and a
// factor added anywhere from the preset to the knee (the push site, the peak, the knee
// call, on either chain) turns it red.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU, no display.
#include "check_util.h"
#include "scrape_util.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

// DOOM-0867's lamp gain, the shipped GLSL compiled as C++.
namespace lampglsl {
static float min(float a, float b) { return a < b ? a : b; }
static float max(float a, float b) { return a > b ? a : b; }
static float clamp(float v, float lo, float hi) { return min(max(v, lo), hi); }
#include "../shaders/formulas/lamp_gain.glsl"
}

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

// The floor both invariants name. A ramp start at exactly 1.0 is legal — High sits
// there on purpose ("on the floor", kBloomPresets) — so the comparison is >=.
static const float kRampFloor = 1.0f;

// Collapse every run of whitespace to one space, so an assertion about WHAT multiplies
// WHAT survives a reflow of the line it lives on.
static std::string squeeze(const std::string& in)
{
    std::string out;
    bool ws = false;
    for (char c : in)
    {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { ws = true; continue; }
        if (ws && !out.empty()) out.push_back(' ');
        ws = false;
        out.push_back(c);
    }
    return out;
}

static bool has(const std::string& hay, const char* needle)
{
    return hay.find(needle) != std::string::npos;
}

// Pull the float initialiser of `float <name> = <v>`, in C++ or GLSL. It takes the first
// match, so pass comment-stripped text.
static bool scalar(const std::string& src, const char* name, float* out)
{
    std::string key = std::string("float ") + name;
    size_t p = src.find(key);
    if (p == std::string::npos) return false;
    p = src.find('=', p);
    if (p == std::string::npos) return false;
    *out = std::strtof(src.c_str() + p + 1, nullptr);
    return true;
}

int main()
{
    const std::string vk  = scrape_read_stripped(DOOM_TESTS_ROOT "/r_vulkan.cpp");
    const std::string ex  = scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/bloom_extract_raster.comp");
    check(!vk.empty(), "r_vulkan.cpp is readable");
    check(!ex.empty(), "bloom_extract_raster.comp is readable");

    // ---- 1. Every preset's ramp start clears the floor (INV-4's own clause). ----
    size_t tp = vk.find("kBloomPresets[4]");
    check(tp != std::string::npos, "the kBloomPresets[4] table is still declared");
    std::vector<float> starts;
    if (tp != std::string::npos)
    {
        size_t end = vk.find("};", tp);
        size_t p   = vk.find('{', tp);          // the initialiser's own brace
        while (p != std::string::npos && end != std::string::npos)
        {
            p = vk.find('{', p + 1);
            if (p == std::string::npos || p > end) break;
            float thr = std::strtof(vk.c_str() + p + 1, nullptr);
            size_t c1 = vk.find(',', p);
            float knee = (c1 == std::string::npos) ? 0.0f : std::strtof(vk.c_str() + c1 + 1, nullptr);
            starts.push_back(thr - knee);
        }
        check_eq_int((long)starts.size(), 4, "the preset table still has four rows");
    }
    static const char* kName[4] = { "Off", "Low", "Medium", "High" };
    for (size_t i = 0; i < starts.size() && i < 4; ++i)
    {
        char what[160];
        std::snprintf(what, sizeof what,
                      "preset %s starts extracting at or above paper-white "
                      "(threshold - knee = %.3f, floor %.2f)",
                      kName[i], (double)starts[i], (double)kRampFloor);
        check(starts[i] >= kRampFloor, what);
    }

    // ---- 2. The raster chain's per-chain scale does not divide that floor. ----
    // kBloomRasterScale is a unit conversion for the threshold test. Applied to the
    // recombined colour it divides every ramp start above; applied to DIRECT alone it
    // leaves AMBIENT — the term §4.2's floor actually bounds — measured against the
    // table's own numbers.
    float chainScale = 0.0f;
    const bool haveScale = scalar(vk, "kBloomRasterScale", &chainScale);
    check(haveScale, "kBloomRasterScale is still a named constant in r_vulkan.cpp");
    check(chainScale > 0.0f, "kBloomRasterScale is positive");

    const std::string exq = squeeze(ex);

    // The operand pairing IS the invariant: chainScale multiplies the DIRECT term,
    // and that is its only use. Any second use -- on the recombined colour, the
    // peak, AMBIENT, or a copy of chainScale in a local -- puts the division back,
    // so the count is checked rather than a list of forbidden spellings.
    check(has(exq, "sp.direct * pc.chainScale"),
          "the raster extract scales the DIRECT term by chainScale");
    int uses = 0;
    for (size_t at = 0; (at = exq.find("pc.chainScale", at)) != std::string::npos; at += 13)
        if (at + 13 >= exq.size() || !scrape_is_ident(exq[at + 13])) uses++;
    check_eq_int(uses, 1, "the raster extract uses pc.chainScale once, on the DIRECT term");

    // The rest of the path from preset to knee, whole, so a factor on AMBIENT, on the
    // peak, on the threshold in the knee call or at the push site cannot slip in.
    check(has(exq, "vec3 pk = (sprite ? sp.direct : sp.direct * pc.chainScale) + sp.ambient;"),
          "the raster peak sums DIRECT (scaled) and AMBIENT (unscaled), nothing more");
    check(has(exq, "float peak = max(pk.r, max(pk.g, pk.b));"),
          "the raster peak is max(r, g, b) of that sum, unscaled");
    check(has(exq, "float w = bloomKneeQuadratic(peak, pc.threshold, pc.knee);"),
          "the raster knee reads the pushed threshold and knee as they are");
    const std::string vkq = squeeze(vk);
    check(has(vkq, "float bpush[6] = { uvScale[0], uvScale[1], rb_ssao ? 1.0f : 0.0f, bp.threshold, bp.knee, kBloomRasterScale };"),
          "the raster extract is pushed the preset's threshold and knee unscaled");

    // The traced extract thresholds the same preset: no chain factor, the same knee.
    const std::string rtq = squeeze(scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/bloom_extract_rt.comp"));
    check(!rtq.empty(), "bloom_extract_rt.comp is readable");
    check(has(vkq, "epush = { { w, h }, bp.threshold, bp.knee };"),
          "the traced extract is pushed the preset's threshold and knee unscaled");
    const std::string hdq = squeeze(scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/formulas/rt_hdr.glsl"));
    check(has(hdq, "const float RT_HDR_SKY_ALPHA = 0.0;") && has(hdq, "const float RT_HDR_SKY_BELOW = 0.5;"),
          "the sky's alpha is below the sky test and a glow gain (>= 1) is above it");
    check(has(rtq, "vec3 c = s.rgb * (s.a >= RT_HDR_SKY_BELOW ? s.a : 0.0);")
              && has(rtq, "float peak = max(c.r, max(c.g, c.b));"),
          "the traced peak is max(r, g, b) of the radiance, sky zeroed, unscaled");
    check(has(rtq, "float w = bloomKneeQuadratic(peak, pc.threshold, pc.knee);"),
          "the traced knee reads the pushed threshold and knee as they are");

    // DOOM-0861: each view has its own strength, and the menu row changes the one in view.
    check(has(vkq, "const bool bloomActive = denoise && rb_bloom_rt > 0"),
          "the traced view's own dial turns its bloom on");
    check(has(vkq, "tmpc.bloomIntensity = bloomRt ? BloomPresetFor(rb_bloom_rt).intensity : 0.0f;"),
          "the traced halo takes the traced dial's strength");
    check(has(vkq, "bloomRecorded ? BloomPresetFor(rb_bloom).intensity * kBloomRasterGain : 0.0f"),
          "the raster halo takes the raster dial's strength");
    check(has(vkq, "const BloomPreset& bp = BloomPresetFor(rb_bloom_rt); struct { uint32_t renderExtent[2]; float threshold, knee; } epush"),
          "the traced extract thresholds by the traced dial");
    check(has(vkq, "const BloomPreset& bp = BloomPresetFor(rb_bloom); float bpush[6]")
              && has(vkq, "const bool rasterBloomWanted = (rb_bloom > 0);"),
          "the raster chain runs and thresholds by the raster dial");
    const std::string mv = squeeze(scrape_read_stripped(DOOM_TESTS_ROOT "/m_menu_video.c"));
    check(has(mv, "return M_TracedView () ? &rb_bloom_rt : &rb_bloom;")
              && has(mv, "return rb_rtdebug && RB_RtCapable ();"),
          "the Bloom row's dial is the view's own, and the raster one where nothing can trace");
    check(has(mv, "const int bloom = *M_BloomDial();") && has(mv, "int* bloom = M_BloomDial(); *bloom = (*bloom + 1) % 4;"),
          "the row shows and steps that dial");
    const std::string mm = squeeze(scrape_read_stripped(DOOM_TESTS_ROOT "/m_misc.c"));
    check(has(mm, "rb_bloom_rt = -1; if (!ConfigLoadFile (defaultfile, M_SetDefault))")
              && has(mm, "if (rb_bloom_rt < 0 && !rb_bloom) rb_bloom_rt = 0;"),
          "a player who had bloom off keeps it off in the traced view");

    // Report the counterfactual, so a failure above explains itself rather than
    // merely firing: this is the number the 2026-08-21 breach actually ran at.
    if (haveScale && starts.size() > 2)
        std::printf("  note: were chainScale (%.2f) applied to the sum, Medium's ramp "
                    "start would be %.3f (floor %.2f)\n",
                    (double)chainScale, (double)(starts[2] / chainScale), (double)kRampFloor);

    // ---- 2b. The non-finite guard covers every term the threshold reads. ----
    // §4.4 puts the NaN/Inf guard in this pass because one bad texel becomes a
    // ±16-pixel hole. It used to zero the recombined colour alone, which was
    // sufficient while the threshold was built from that colour. It no longer is:
    // peak now comes from sp.direct and sp.ambient, and `c * w` is NaN even with c
    // zeroed if either term is left non-finite.
    // DOOM-0408 moved the guard into sceneRecombineParts, so composite.frag's tone
    // map inherits it too. The extract is covered only while it still takes its
    // terms from that function, so both halves are checked.
    const std::string rcq = squeeze(scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/formulas/scene_recombine.glsl"));
    check(has(rcq, "any(isnan(dOut)) || any(isinf(dOut)) || any(isnan(aOut)) || any(isinf(aOut))"),
          "the non-finite guard tests both recombination terms");
    check(has(rcq, "dOut = vec3(0.0); aOut = vec3(0.0);"),
          "the non-finite guard zeroes both recombination terms, not just the bad one");
    check(has(rcq, "return SceneParts(dOut, aOut,"),
          "sceneRecombineParts returns the guarded terms");
    // ts is the texel the composite shows there: t, or t bent inside a Spectre (DOOM-0550).
    check(has(exq, "const vec4 amb = texelFetch(ambientTex, ts, 0);")
              && has(exq, "SceneParts sp = sceneRecombineParts(amb.rgb, texelFetch(directTex, ts, 0),"),
          "the raster extract reads its terms through the guarded function");

    // ---- 2c. A lamp blooms at its full brightness, and nothing else gains any (DOOM-0867). ----
    // The gain rides in AMBIENT's alpha: 1 on every ordinary surface, 2 and up on a Spectre.
    {
        using namespace lampglsl;
        check(lampGain(1.0f) == 1.0f && lampGain(2.0f) == 1.0f && lampGain(2.99f) == 1.0f,
              "an ordinary surface and a Spectre's mark carry no gain");
        // The extract's c is the pixel times the gain: what it shows plus what it held back, as
        // the trace's L + emisExcess, for a bright core, a dark texel and a faint rim in a lit room.
        for (const float peak : { 0.92f, 0.1f, 0.75f })
            for (const float held : { 18.0f, 0.05f })
                check_near(peak * lampGain(lampGainPack(peak, held)), peak + held, 1e-3,
                           "a lamp texel blooms at what it shows plus what it held back");
        check(lampGainPack(0.6f, 1e6f) < 1.5f && std::isfinite(lampGain(0.0f)),
              "no light is taken for a Spectre, and the sky's 0 divides nothing by zero");
        // Both views, or a far light panel's strips run together in one of them.
        check(haloAtDistance(0.0f) == 1.0f && haloAtDistance(kHaloFullRange) == 1.0f,
              "a near light keeps its whole halo");
        check(haloAtDistance(2.0f * kHaloFullRange) == 0.25f && haloAtDistance(1e5f) > 0.0f,
              "a far light's halo falls with the light's area on the screen");
    }
    check(has(exq, "w = kLampBloomShare * haloAtDistance(abs(sp.viewZ))"),
          "the raster extract dims a far lamp's halo");
    check(has(squeeze(scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/svgf_composite.comp")),
              "if (ga.a > 0.0) emisExcess *= haloAtDistance(distance(gp.xyz, pc.curPos.xyz));"),
          "and the traced view does too, a liquid aside");
    check(has(exq, "if (gain > 1.0) { c *= gain;") && exq.find("if (gain > 1.0)") < exq.find("sp.viewZ >= VIEWZ_SKY_MIN"),
          "the lamp's weight is set before the sky and the weapon drop theirs");

    // ---- 3. The sky never GENERATES bloom on this chain (INV-9). ----
    // mesh.frag writes the sky as outDirect = vec4(skyOut, VIEWZ_SKY); ssao.frag reads
    // the same far depth at >= VIEWZ_SKY_MIN to skip it (formulas/view_depth.glsl). Before this guard INV-9 held only
    // because a sky texel's DIRECT could not reach a ramp start of 1.15 — which a
    // per-chain scale on that term reaches at 1.5, so the invariant rode on whatever
    // chainScale happened to be. Generation only: INV-9 keeps the COMBINE free of any
    // sky test, so a lamp beside a sky edge still bleeds its halo onto the backdrop.
    const std::string vdq = squeeze(scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/formulas/view_depth.glsl"));
    check(has(vdq, "const float VIEWZ_SKY = 60000.0;") && has(vdq, "const float VIEWZ_SKY_MIN = 50000.0;"),
          "the sky's tag is past the readers' far guard");
    check(has(exq, "sp.viewZ >= VIEWZ_SKY_MIN"),
          "the raster extract tests the sky's far depth before generating");
    check(has(exq, "sp.viewZ >= VIEWZ_SKY_MIN) w = 0.0;"),
          "a sky texel contributes exactly zero weight to the extract");

    // ---- 3b. The weapon is never bloomed, nor bloomed over (INV-3). ----
    // mesh.frag tags the weapon psprite viewZ = -0.5. The extract skipping it stops
    // the weapon GENERATING a halo; until 2026-11-28 the combine still laid a nearby
    // lamp's halo over it. Both now ask the one shared test.
    check(has(vdq, "const float VIEWZ_WEAPON = -0.5;") && has(vdq, "const float VIEWZ_SPRITE_MAX = -1.0;")
              && has(rcq, "bool sceneIsWeapon(float viewZ) { return viewZ > VIEWZ_SPRITE_MAX && viewZ < 0.0; }"),
          "sceneIsWeapon matches mesh.frag's -0.5 weapon tag and no world sprite");
    check(has(exq, "if (sceneIsWeapon(sp.viewZ)) w = 0.0;"),
          "a weapon texel contributes exactly zero weight to the extract");
    const std::string cq = squeeze(scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/composite.frag"));
    check(has(cq, "if (pc.bloomIntensity > 0.0 && !sceneIsWeapon(sp.viewZ)) hdr += texture(bloomTex"),
          "the raster combine adds no bloom over the weapon");

    // ---- 4. The AMBIENT ceiling's sector half is not a stale copy (§10 Q5). ----
    // RunGiBake prints the map's AMBIENT bound, AmbientBound of max giIrradiance, and INV-4's floor is read against that number. The sector half MIRRORS mesh.frag's
    // BASE_SECTOR_DIM, because C++ cannot read a GLSL constant. Q2's breach was a factor
    // applied in one place invalidating a check that read another, so the mirror gets a
    // check of its own rather than a comment asking the next reader to keep them in step.
    const std::string ms = scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/mesh.frag");
    check(!ms.empty(), "mesh.frag is readable");
    float sectorMax = 0.0f, baseDim = 0.0f;
    const bool haveMirror = scalar(vk, "kAmbientSectorMax", &sectorMax);
    const bool haveBase   = !ms.empty() && scalar(ms, "BASE_SECTOR_DIM", &baseDim);
    check(haveMirror, "kAmbientSectorMax is still a named constant in r_vulkan.cpp");
    check(haveBase,   "BASE_SECTOR_DIM is still a named constant in mesh.frag");
    if (haveMirror && haveBase)
    {
        char what[160];
        std::snprintf(what, sizeof what,
                      "the AMBIENT ceiling's sector half still equals mesh.frag's "
                      "BASE_SECTOR_DIM (%.3f vs %.3f)", (double)sectorMax, (double)baseDim);
        check(sectorMax == baseDim, what);
    }
    // Equal constants prove nothing if the sector term gains a factor: the true ceiling
    // would rise past the printed bound. So pin the term to the one factor the mirror copies.
    check(has(squeeze(ms), "float sect = horrorSectorShade(vLight) * distLight * BASE_SECTOR_DIM;"),
          "mesh.frag's sector term scales by BASE_SECTOR_DIM and no other constant");

    // ---- 4b. ...and its bounce half carries mesh.frag's dial (DOOM-0408). ----
    // mesh.frag scales the bounce by GI_BOUNCE_STRENGTH and calls it the tuning dial.
    // Raised to 2.0 with the print unscaled, the true ceiling passes Low's ramp start
    // while the printed bound does not move: the kBloomRasterScale shape again.
    float bounceMirror = 0.0f, bounceDial = 0.0f;
    const bool haveBMirror = scalar(vk, "kGiBounceStrength", &bounceMirror);
    const bool haveBDial   = !ms.empty() && scalar(ms, "GI_BOUNCE_STRENGTH", &bounceDial);
    check(haveBMirror, "kGiBounceStrength is still a named constant in r_vulkan.cpp");
    check(haveBDial,   "GI_BOUNCE_STRENGTH is still a named constant in mesh.frag");
    if (haveBMirror && haveBDial)
    {
        char what[160];
        std::snprintf(what, sizeof what,
                      "the AMBIENT ceiling's bounce factor still equals mesh.frag's "
                      "GI_BOUNCE_STRENGTH (%.3f vs %.3f)", (double)bounceMirror, (double)bounceDial);
        check(bounceMirror == bounceDial, what);
    }
    check(has(squeeze(vk), "powf((kAmbientSectorMax + 0.055f) / 1.055f, 2.4f) + kGiBounceStrength * giMax;"),
          "the printed AMBIENT bound scales the bounce by the mirrored dial");
    check(has(squeeze(vk), "AmbientBound(giMax), kAmbientSectorMax);"), "and that bound is the one printed");

    return check_summary("bloom_threshold_test");
}
