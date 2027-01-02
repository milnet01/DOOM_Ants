// shader_mirror_test.cpp — DOOM-0408. Shader constants that must equal a C++ twin.
//
// C++ cannot read a GLSL constant, so a few values live twice: once in mesh.frag,
// once in r_vulkan.cpp. This test makes an edit to one side fail until the other
// follows.
//
//   - the shadow map's size: mesh.frag's PCF texel step against kShadowDim, the
//     size the shadow image is created at. A mismatch smears or gaps the PCF taps.
//   - the torch's offset from the eye: FLASH_OFF_RIGHT/UP against kFlashOffRight/Up,
//     which place the shadow pass's viewpoint. A mismatch detaches every flashlight
//     shadow from the beam that casts it.
//   - the words per light record: RASTER_LIGHT_FLOATS on both sides (DOOM-0482).
//     A mismatch reads every light after the first from the wrong offset.
//   - DOOM-0652: the raster light grid's header words, r_vulkan.cpp's RG_* enum in
//     order against raster_lights.glsl's RG_* constants. A mismatch reads the grid's
//     shape or its lists from the wrong word. And the half-bright radius,
//     raster_lights.glsl's RASTER_LIGHT_RADIUS against light_grid.h's RASTER_LIGHT_RADIUS, which each light's
//     range is derived from: a mismatch ends lights where they are still bright.
//     And the polar wall map's RASTER_POLAR_BINS, _NBIAS and _SOFT (B2): a bin-count
//     mismatch reads every wall map at the wrong angle. And the step map's (DOOM-0869).
//   - DOOM-0642 B6: the muzzle flash's place, MUZZLE_FORWARD and MUZZLE_DROP in
//     pathtrace.comp and r_vulkan.cpp. A mismatch lights the rasterised room from a
//     different point than the traced one.
//   - the powerup mode codes, RB_FIXED_* in fixed_colormap.h and
//     formulas/fixed_colormap.glsl, and RB_INVERSECOLORMAP against p_user.c's
//     INVERSECOLORMAP (DOOM-0455 INV-2). A mismatch shows the wrong powerup, or
//     none, in the 3D views.
//   - the fog torch list's lights per cell, pt_common.glsl's kFogLightsPerCell
//     against RB_FOG_LIGHTS_PER_CELL in r_vulkan.cpp. A mismatch reads every cell
//     after the first from the wrong offset.
//   - DOOM-0785: r_mesh.h's copies of pt_common.glsl's fog constants. RB_SEEP_FALLOFF
//     against kSeepFalloff, and RB_SEEP_DMAX against dMax: both are written as a
//     number times the falloff; the scrape reads that number and checks the second
//     factor by name. A mismatch stops a sealed room reading as sealed. RB_SUN_DIR_X/Y/Z against kSunDir: a mismatch
//     points the sun's shafts and their shadows in different directions.
//   - DOOM-0273 INV-10: the members of the RT push block (pathtrace.comp's PC
//     against r_vulkan.cpp's RtPushConstants) end misc6, misc7 on both sides, and
//     SceneUbo (mesh.frag) and SceneUboData (r_vulkan.cpp) are lightVP, flags, hd, misc, emis,
//     and the setting's on value, SURF_DETAIL_ON against kSurfaceDetailOn.
//     A field moved on one side alone shifts every lane after it.
//
// Source-scraping, like bloom_threshold_test.cpp: each value is found by its
// constant's name, never by line position.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU, no display.
#include "check_util.h"
#include "scrape_util.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifndef DOOM_TESTS_ROOT
#error "DOOM_TESTS_ROOT must be defined (the Makefile passes it)"
#endif

// The value assigned at the first place `name` appears as a whole token followed by
// a single `=`: a declaration, not a use or a comparison.
static bool assigned(const std::string& src, const char* name, double* out)
{
    const std::string key(name);
    for (size_t p = src.find(key); p != std::string::npos; p = src.find(key, p + 1))
    {
        if (p > 0 && scrape_is_ident(src[p - 1])) continue;
        size_t q = p + key.size();
        if (q < src.size() && scrape_is_ident(src[q])) continue;
        while (q < src.size() && (src[q] == ' ' || src[q] == '\t')) ++q;
        if (q >= src.size() || src[q] != '=' || (q + 1 < src.size() && src[q + 1] == '='))
            continue;
        char* end = nullptr;
        *out = std::strtod(src.c_str() + q + 1, &end);
        return end != src.c_str() + q + 1;
    }
    return false;
}

// The value of `#define <name> <value>`, which assigned() cannot read: a define
// has no `=`, so its value is the token after the name, past any opening bracket.
static bool defined(const std::string& src, const char* name, double* out)
{
    const std::string key(name);
    for (size_t p = src.find("#define"); p != std::string::npos; p = src.find("#define", p + 1))
    {
        size_t q = p + 7;
        while (q < src.size() && (src[q] == ' ' || src[q] == '\t')) ++q;
        if (src.compare(q, key.size(), key) != 0) continue;
        q += key.size();
        if (q < src.size() && scrape_is_ident(src[q])) continue;
        while (q < src.size() && (src[q] == ' ' || src[q] == '\t' || src[q] == '(')) ++q;
        char* end = nullptr;
        *out = std::strtod(src.c_str() + q, &end);
        return end != src.c_str() + q;
    }
    return false;
}

// r_mesh.h's `#define <name>` holds the value `want`, which `from` in the shader gives.
static void define_is(const std::string& src, const char* name, double want, const char* from)
{
    double v = 0.0;
    const bool have = defined(src, name, &v);
    char what[200];
    std::snprintf(what, sizeof what, "r_mesh.h's %s equals pt_common.glsl's %s (%g vs %g)",
                  name, from, v, want);
    check(have && v == want, what);
}

static void same(const std::string& a, const char* aName,
                 const std::string& b, const char* bName)
{
    double va = 0.0, vb = 0.0;
    const bool ha = assigned(a, aName, &va);
    const bool hb = assigned(b, bName, &vb);
    char what[200];
    std::snprintf(what, sizeof what, "%s is still an assigned constant", aName);
    check(ha, what);
    std::snprintf(what, sizeof what, "%s is still an assigned constant", bName);
    check(hb, what);
    if (ha && hb)
    {
        std::snprintf(what, sizeof what, "%s equals %s (%g vs %g)", aName, bName, va, vb);
        check(va == vb, what);
    }
}

// The member names of the first block opened after `opener`, in order: each
// statement's last identifier, with an array's [N] dropped. Read stripped source.
static std::vector<std::string> members(const std::string& src, const char* opener)
{
    std::vector<std::string> out;
    const size_t at = src.find(opener);
    if (at == std::string::npos) return out;
    size_t p = src.find('{', at);
    if (p == std::string::npos) return out;
    std::string stmt;
    for (++p; p < src.size() && src[p] != '}'; ++p)
    {
        if (src[p] != ';') { stmt += src[p]; continue; }
        const size_t br = stmt.find('[');
        if (br != std::string::npos) stmt.resize(br);
        size_t e = stmt.size();
        while (e > 0 && !scrape_is_ident(stmt[e - 1])) --e;
        size_t b = e;
        while (b > 0 && scrape_is_ident(stmt[b - 1])) --b;
        out.push_back(stmt.substr(b, e - b));
        stmt.clear();
    }
    return out;
}

static std::string tail(const std::vector<std::string>& m, size_t n)
{
    std::string s;
    for (size_t i = m.size() > n ? m.size() - n : 0; i < m.size(); ++i) s += m[i] + " ";
    return s;
}

int main()
{
    const std::string vk = scrape_read_stripped(DOOM_TESTS_ROOT "/r_vulkan.cpp");
    const std::string ms = scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/mesh.frag");
    check(!vk.empty() && !ms.empty(), "both sources are readable");

    // The PCF step is written `texel = 1.0 / <size>`, so the size is the divisor.
    double shadowDim = 0.0;
    check(assigned(vk, "kShadowDim", &shadowDim), "kShadowDim is still an assigned constant");
    const char* const kStep = "texel = 1.0 /";
    const size_t t = ms.find(kStep);
    check(t != std::string::npos, "mesh.frag still writes its PCF step as texel = 1.0 / <size>");
    if (t != std::string::npos && shadowDim > 0.0)
    {
        const double divisor = std::strtod(ms.c_str() + t + std::strlen(kStep), nullptr);
        char what[160];
        std::snprintf(what, sizeof what,
                      "mesh.frag's PCF texel step matches kShadowDim (1/%g vs 1/%g)",
                      divisor, shadowDim);
        check(divisor == shadowDim, what);
    }

    same(ms, "FLASH_OFF_RIGHT", vk, "kFlashOffRight");
    same(ms, "FLASH_OFF_UP",    vk, "kFlashOffUp");
    // DOOM-0642 B5: the light grid's read side moved to raster_lights.glsl, which both
    // mesh.frag and mesh.vert include.
    const std::string rl = scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/formulas/raster_lights.glsl");
    check(!rl.empty(), "raster_lights.glsl is readable");
    same(rl, "RASTER_LIGHT_FLOATS", vk, "RASTER_LIGHT_FLOATS");

    const std::string lg = scrape_read_stripped(DOOM_TESTS_ROOT "/light_grid.h");
    check(!lg.empty(), "light_grid.h is readable");
    same(rl, "RASTER_LIGHT_RADIUS", lg, "RASTER_LIGHT_RADIUS");
    same(rl, "RASTER_LIGHT_PLANE", lg, "RASTER_LIGHT_PLANE");
    // DOOM-0652 B2: the polar wall map's bins and its two distances.
    same(rl, "RASTER_POLAR_BINS",  lg, "RASTER_POLAR_BINS");
    same(rl, "RASTER_POLAR_NBIAS", lg, "RASTER_POLAR_NBIAS");
    same(rl, "RASTER_POLAR_SOFT",  lg, "RASTER_POLAR_SOFT");
    // DOOM-0869: the step map's edges per direction and its slack.
    same(rl, "RASTER_STEP_SLOTS",  lg, "RASTER_STEP_SLOTS");
    same(rl, "RASTER_STEP_SOFT",   lg, "RASTER_STEP_SOFT");
    // DOOM-0652 B3: the probe lattice's buffer layout and its two distances, which
    // light_grid.h's ProbeBlendSH and gi_probe.glsl's giIrradianceAt both use.
    {
        const std::string gp = scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/formulas/gi_probe.glsl");
        check(!gp.empty(), "gi_probe.glsl is readable");
        same(gp, "GI_PROBE_HDR",   lg, "PROBE_HDR");
        same(gp, "GI_PROBE_REC",   lg, "PROBE_REC");
        same(gp, "GI_PROBE_NBIAS", lg, "RB_PROBE_NBIAS");
        same(gp, "GI_PROBE_SLACK", lg, "RB_PROBE_SLACK");
        same(gp, "GI_PROBE_FADE_XY", lg, "RB_PROBE_FADE_XY");
        same(gp, "GI_PROBE_FADE_Z",  lg, "RB_PROBE_FADE_Z");
        same(gp, "GI_PROBE_MIN_W",   lg, "RB_PROBE_MIN_W");
        // B5: where a record keeps its polar map, and the map's bin count.
        same(gp, "GI_PROBE_MAP",   lg, "PROBE_MAP");
        same(gp, "GI_PROBE_BINS",  lg, "RB_PROBE_POLAR_BINS");
    }
    // DOOM-0652: the grid header. The C side is an enum counting from 0, so its order
    // gives each word; raster_lights.glsl assigns each name its word.
    {
        const size_t at = vk.find("RG_ORIGIN_X, RG_ORIGIN_Y");
        check(at != std::string::npos, "r_vulkan.cpp still declares the RG_* header enum");
        const size_t end = at == std::string::npos ? at : vk.find('}', at);
        int word = 0, seen = 0;
        for (size_t p = at; at != std::string::npos && p < end; )
        {
            while (p < end && !scrape_is_ident(vk[p])) ++p;
            size_t q = p;
            while (q < end && scrape_is_ident(vk[q])) ++q;
            if (q == p) break;
            const std::string name = vk.substr(p, q - p);
            double v = -1.0;
            char what[160];
            std::snprintf(what, sizeof what, "raster_lights.glsl's %s is word %d, as in r_vulkan.cpp", name.c_str(), word);
            check(assigned(rl, name.c_str(), &v) && v == word, what);
            ++word; ++seen;
            p = q;
        }
        check_eq_int(seen, 17, "the RG_* header has 17 words on the C side");
    }

    // DOOM-0653: the NEE cell lists' global share and buffer layout, which
    // light_grid.h writes (by nee_sampling.h's names) and light_pick.glsl reads.
    {
        const std::string ns = scrape_read_stripped(DOOM_TESTS_ROOT "/nee_sampling.h");
        const std::string pc = scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/formulas/light_pick.glsl");
        check(!ns.empty() && !pc.empty(), "nee_sampling.h and light_pick.glsl are readable");
        const char* names[] = { "NEE_GLOBAL_FRAC", "NEE_HDR_CELLS", "NEE_HDR_EMITTERS",
                                "NEE_HDR_CELL_AT", "NEE_HDR_ENTRY_AT", "NEE_HDR_CLUSTER_AT",
                                "NEE_HDR_TRI_AT", "NEE_HDR_EMIT_AT", "NEE_ENTRY_WORDS",
                                // DOOM-0722: the sprite lights' cell lists in EmitSec
                                "NEE_SPR_HDR_CELLS", "NEE_SPR_HDR_LIGHTS", "NEE_SPR_HDR_WORDS" };
        for (const char* n : names) same(pc, n, ns, n);
    }

    // DOOM-0455 INV-2: the powerup mode codes, C header against GLSL include.
    const std::string fh = scrape_read_stripped(DOOM_TESTS_ROOT "/fixed_colormap.h");
    const std::string fg = scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/formulas/fixed_colormap.glsl");
    const std::string pu = scrape_read_stripped(DOOM_TESTS_ROOT "/p_user.c");
    check(!fh.empty() && !fg.empty() && !pu.empty(), "the fixed-colormap sources are readable");
    same(fh, "RB_FIXED_NONE",   fg, "RB_FIXED_NONE");
    same(fh, "RB_FIXED_VISOR",  fg, "RB_FIXED_VISOR");
    same(fh, "RB_FIXED_INVERT", fg, "RB_FIXED_INVERT");
    double inv = 0.0, rbInv = 0.0;
    check(defined(pu, "INVERSECOLORMAP", &inv), "p_user.c still #defines INVERSECOLORMAP");
    check(assigned(fh, "RB_INVERSECOLORMAP", &rbInv), "RB_INVERSECOLORMAP is still an assigned constant");
    char what[160];
    std::snprintf(what, sizeof what, "RB_INVERSECOLORMAP equals p_user.c's INVERSECOLORMAP (%g vs %g)",
                  rbInv, inv);
    check(inv == rbInv && inv != 0.0, what);

    const std::string pt = scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/pathtrace.comp");
    check(!pt.empty(), "pathtrace.comp is readable");
    // DOOM-0642 B6: the rasterised muzzle flash stands where the traced one does.
    same(pt, "MUZZLE_FORWARD", vk, "MUZZLE_FORWARD");
    same(pt, "MUZZLE_DROP",    vk, "MUZZLE_DROP");
    {
        const std::string ptc = scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/pt_common.glsl");
        // The fog torch list's stride, on both sides of the buffer.
        same(ptc, "kFogLightsPerCell", vk, "RB_FOG_LIGHTS_PER_CELL");

        // DOOM-0785: r_mesh.h's copies of the seep and sun constants.
        const std::string mh = scrape_read_stripped(DOOM_TESTS_ROOT "/r_mesh.h");
        double falloff = 0.0, dmaxFactor = 0.0, sun[3] = { 0.0, 0.0, 0.0 };
        check(assigned(ptc, "kSeepFalloff", &falloff), "kSeepFalloff is still an assigned constant");
        check(assigned(ptc, "dMax", &dmaxFactor), "dMax is still an assigned constant");
        define_is(mh, "RB_SEEP_FALLOFF", falloff, "kSeepFalloff");
        define_is(mh, "RB_SEEP_DMAX", dmaxFactor, "dMax, in falloffs,");
        check(ptc.find("* kSeepFalloff;", ptc.find("float dMax")) < ptc.find(';', ptc.find("float dMax")),
              "dMax is still a number times kSeepFalloff");
        check(mh.find("* RB_SEEP_FALLOFF)", mh.find("define RB_SEEP_DMAX")) < mh.find('\n', mh.find("define RB_SEEP_DMAX")),
              "RB_SEEP_DMAX is still a number times RB_SEEP_FALLOFF");
        const char* const kVec = "normalize(vec3(";
        const size_t at = ptc.find(kVec, ptc.find("kSunDir"));
        check(at != std::string::npos
              && std::sscanf(ptc.c_str() + at + std::strlen(kVec), "%lf, %lf, %lf",
                             &sun[0], &sun[1], &sun[2]) == 3,
              "kSunDir is still written normalize(vec3(x, y, z))");
        define_is(mh, "RB_SUN_DIR_X", sun[0], "kSunDir.x");
        define_is(mh, "RB_SUN_DIR_Y", sun[1], "kSunDir.y");
        define_is(mh, "RB_SUN_DIR_Z", sun[2], "kSunDir.z");
    }
    // DOOM-0273 INV-10: the misc7 lane and the SceneUbo flags, by member order.
    const auto glslPc = members(pt, "layout(push_constant) uniform PC");
    const auto cPc    = members(vk, "struct RtPushConstants");
    std::printf("  [INV-10] PC tail: glsl \"%s\" c \"%s\"\n",
                tail(glslPc, 2).c_str(), tail(cPc, 2).c_str());
    check_eq_str(tail(glslPc, 2), "misc6 misc7 ", "pathtrace.comp's PC block ends misc6, misc7");
    check_eq_str(tail(cPc, 2), "misc6 misc7 ", "RtPushConstants ends misc6, misc7");
    // tail() is asked for more members than the block has, so a member added anywhere
    // shows in the text it returns.
    const auto glslUbo = members(ms, "uniform SceneUbo");
    const auto cUbo    = members(vk, "struct SceneUboData");
    check_eq_str(tail(glslUbo, 9), "lightVP flags hd misc emis ", "mesh.frag's SceneUbo is lightVP, flags, hd, misc, emis");
    check_eq_str(tail(cUbo, 9), "lightVP flags hd misc emis ", "r_vulkan.cpp's SceneUboData is lightVP, flags, hd, misc, emis");
    const std::string sd = scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/formulas/surface_detail.glsl");
    check(!sd.empty(), "surface_detail.glsl is readable");
    same(sd, "SURF_DETAIL_ON", vk, "kSurfaceDetailOn");

    return check_summary("shader_mirror_test");
}
