// fix_wiring_test.cpp — single fixes whose wiring no unit test can reach: the
// engine or a shader must still make the call or comparison the fix added.
// Method as bounds_wiring_test.cpp: strip comments and string literals, cut out
// the named function's body, then require the call or text in it. Each clause's
// comment names its roadmap item and why it exists.
//
// DOOM-0479 (labels begin "DOOM-0479"): pathtrace.comp's primary ray loop caps its
// candidates with kMaxPrimaryCandidates and ends traversal with rayQueryTerminateEXT.
//
// DOOM-0433: D_DoomMain prints the modified-game banner without a getchar().
//
// DOOM-0428: W_AddFile tests reloadname only against this file's own name.
//
// DOOM-0389: pathtrace.comp's primaryHitSurface takes the emission weight before
// applyGrime darkens the albedo, and nowhere else.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include "wiring_util.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// The ';'-ended statements of `c`.
static std::vector<std::string> statements(const std::string& c)
{
    std::vector<std::string> v;
    for (size_t st = 0; st < c.size();)
    {
        size_t semi = c.find(';', st);
        if (semi == std::string::npos) semi = c.size();
        v.push_back(c.substr(st, semi - st));
        st = semi + 1;
    }
    return v;
}

// The statement (up to ';') that starts at the first `lhs` token followed by
// a single '='. Returns false if there is none.
static bool assign_stmt(const std::string& src, const char* lhs, std::string* out)
{
    const std::string key(lhs);
    for (size_t at = 0; (at = src.find(key, at)) != std::string::npos; at += 1)
    {
        if (at > 0 && (scrape_is_ident(src[at - 1]) || src[at - 1] == '.')) continue;
        const size_t eq = scrape_skipws(src, at + key.size());
        if (eq >= src.size() || src[eq] != '=' || (eq + 1 < src.size() && src[eq + 1] == '='))
            continue;
        const size_t semi = src.find(';', eq);
        *out = src.substr(eq + 1, semi == std::string::npos ? std::string::npos : semi - eq - 1);
        return true;
    }
    return false;
}

// =====================================================================
// DOOM-0479: the ray-traced view's primary ray loop caps its candidates.
// Why this exists: `while (rayQueryProceedEXT(rq))` in pathtrace.comp had
// nothing bounding the candidates per ray, so thousands of stacked
// see-through sprites or walls on one sight line made a frame cost seconds
// (4000 trees = 365 ms) and, long enough, a device timeout.
// =====================================================================
static void doom_0479()
{
    const std::string pt = scrape_strip_code(slurp("shaders/pathtrace.comp"));

    // ---- Clause 1: `const uint kMaxPrimaryCandidates = N`, 64 <= N <= 4096.
    {
        const char* const nm = "kMaxPrimaryCandidates";
        bool declared = false;
        unsigned long val = 0;
        for (size_t at = 0; (at = pt.find(nm, at)) != std::string::npos; at += 1)
        {
            const size_t end = at + std::string(nm).size();
            if ((at > 0 && scrape_is_ident(pt[at - 1])) || (end < pt.size() && scrape_is_ident(pt[end]))) continue;
            size_t ls = pt.find_last_of(";{}\n", at);
            ls = (ls == std::string::npos) ? 0 : ls + 1;
            const std::string lead = pt.substr(ls, at - ls);
            const size_t eq = scrape_skipws(pt, end);
            if (whole_tok(lead, "const") == std::string::npos ||
                whole_tok(lead, "uint") == std::string::npos ||
                eq >= pt.size() || pt[eq] != '=' || (eq + 1 < pt.size() && pt[eq + 1] == '='))
                continue;
            const size_t num = scrape_skipws(pt, eq + 1);
            if (num < pt.size() && std::isdigit((unsigned char)pt[num]))
            {
                declared = true;
                val = std::strtoul(pt.c_str() + num, nullptr, 0);
                break;
            }
        }
        check(declared,
              "DOOM-0479: pathtrace.comp declares `const uint kMaxPrimaryCandidates = <literal>`");
        check(declared && val >= 64 && val <= 4096,
              "DOOM-0479: kMaxPrimaryCandidates is within [64, 4096] (clear of real content, still a cap)");
        if (declared && (val < 64 || val > 4096))
            std::printf("    expected 64..4096, actual %lu\n", val);
    }

    // ---- Clauses 2 and 3: the loop on `rq` (not the empty shadow loops on `sq`).
    std::string lb;
    {
        const std::string key = "rayQueryProceedEXT(rq)";
        const size_t at = pt.find(key);
        bool found = false;
        if (at != std::string::npos)
        {
            size_t i = scrape_skipws(pt, at + key.size());
            if (i < pt.size() && pt[i] == ')')      // the `while (` closing paren
            {
                i = scrape_skipws(pt, i + 1);
                if (i < pt.size() && pt[i] == '{')
                {
                    const size_t open = i;
                    int depth = 0;
                    for (; i < pt.size(); i++)
                    {
                        if (pt[i] == '{') depth++;
                        else if (pt[i] == '}' && --depth == 0)
                        { lb = pt.substr(open + 1, i - open - 1); found = true; break; }
                    }
                }
            }
        }
        if (!found)
        {
            std::printf("  FAIL: DOOM-0479: cannot find the body of `while (rayQueryProceedEXT(rq))` in pathtrace.comp\n");
            g_failures++;
        }
    }
    const char* const kCap = "kMaxPrimaryCandidates";
    const size_t cap = whole_tok(lb, kCap);
    check(cap != std::string::npos,
          "DOOM-0479: the primary candidate loop names kMaxPrimaryCandidates");
    check(scrape_call_pos(lb, "rayQueryTerminateEXT") != std::string::npos &&
          lb.find("rayQueryTerminateEXT(rq)") != std::string::npos,
          "DOOM-0479: the primary candidate loop calls rayQueryTerminateEXT(rq)");

    bool cmp = false;
    if (cap != std::string::npos)
    {
        const size_t after = scrape_skipws(lb, cap + std::strlen(kCap));
        size_t before = cap;
        while (before > 0 && std::isspace((unsigned char)lb[before - 1])) before--;
        const char a = after < lb.size() ? lb[after] : 0;
        const char p = before > 0 ? lb[before - 1] : 0;
        cmp = a == '<' || a == '>' || a == '=' || a == '!' || p == '<' || p == '>' || p == '=';
    }
    size_t tex = std::min(whole_tok(lb, "spriteCandidateOpaque"), whole_tok(lb, "worldCandidateOpaque"));
    check(cap != std::string::npos && cmp && tex != std::string::npos && cap < tex,
          "DOOM-0479: the kMaxPrimaryCandidates comparison comes before the first spriteCandidateOpaque/worldCandidateOpaque call in the loop");
}

// =====================================================================
// DOOM-0433: the modified-game banner does not wait for Enter.
// Why this exists: vanilla's getchar() after the banner blocked every -file
// boot forever when stdin was open with nothing to type into it.
// =====================================================================
static void doom_0433()
{
    const std::string dm = scrape_strip_code(slurp("d_main.c"));
    std::string mb;
    if (get_body("d_main.c", dm, "D_CheckModifiedGame", &mb))
        check(scrape_call_pos(mb, "getchar") == std::string::npos,
              "DOOM-0433: D_CheckModifiedGame does not call getchar()");
}

// =====================================================================
// DOOM-0428: only the reload file itself is read through reloadname.
// Why this exists: W_AddFile tested the GLOBAL reloadname, so every -file
// after a `~` one stored handle -1 too, and W_ReadLump then read its lumps
// out of the reload file. Inside W_AddFile, each use of reloadname must be
// the registering assignment or a comparison with this file's name.
// =====================================================================
static void doom_0428()
{
    const std::string wad = scrape_strip_code(slurp("w_wad.c"));
    std::string ab;
    if (get_body("w_wad.c", wad, "W_AddFile", &ab))
    {
        int uses = 0, bare = 0;
        const std::string key = "reloadname", own = "filename";
        for (size_t base = 0, r; (r = whole_tok(ab.substr(base), key.c_str())) != std::string::npos; base += r + 1)
        {
            const size_t i = scrape_skipws(ab, base + r + key.size());
            const bool assign = i + 1 < ab.size() && ab[i] == '=' && ab[i + 1] != '=';
            const bool cmp = ab.compare(i, 2, "==") == 0 &&
                             ab.compare(scrape_skipws(ab, i + 2), own.size(), own) == 0;
            uses++;
            if (!assign && !cmp) bare++;
        }
        check(uses > 0, "DOOM-0428: W_AddFile names reloadname");
        check_eq_int(bare, 0, "DOOM-0428: every reloadname test in W_AddFile compares it with this file (reloadname == filename)");
        if (bare != 0) std::printf("    expected 0 bare uses, actual %d\n", bare);
    }
}

// =====================================================================
// DOOM-0389: the emission weight reads the albedo BEFORE grime darkens it.
// Why this exists: applyGrime scales the albedo by as little as 0.35, and
// emissiveMask is a smoothstep on that albedo, so grime applied first raised
// the threshold out of reach and switched dirty lamps off.
// =====================================================================
static void doom_0389()
{
    const std::string pt = scrape_strip_code(slurp("shaders/pathtrace.comp"));
    std::string hb;
    if (get_body("shaders/pathtrace.comp", pt, "primaryHitSurface", &hb))
    {
        const size_t w = scrape_call_pos(hb, "emisWeight");
        const size_t g = scrape_call_pos(hb, "applyGrime");
        check(w != std::string::npos && g != std::string::npos && w < g,
              "DOOM-0389: primaryHitSurface calls emisWeight before applyGrime");
    }
    // The definition plus the one call above: nothing else recomputes the
    // weight from an albedo that may already carry the grime.
    int calls = 0;
    for (size_t base = 0, r; (r = scrape_call_pos(pt.substr(base), "emisWeight")) != std::string::npos; base += r + 1)
        calls++;
    check_eq_int(calls, 2, "DOOM-0389: emisWeight( appears exactly twice in pathtrace.comp (definition + primaryHitSurface)");
    if (calls != 2) std::printf("    expected 2, actual %d\n", calls);
}

// ---- DOOM-0225: the device pick goes through the shared rule.
static void doom_0225()
{
    const std::string vkRaw = slurp("r_vulkan.cpp");
    const std::string vk = scrape_strip_code(vkRaw);
    std::string b;

    check(has_include(vkRaw, "device_pick.h"), "DOOM-0225: r_vulkan.cpp includes device_pick.h");
    if (get_body("r_vulkan.cpp", vk, "PickPhysicalAndDevice", &b))
        check(scrape_call_pos(b, "RB_PickDevice") != std::string::npos,
              "DOOM-0225: PickPhysicalAndDevice calls RB_PickDevice");
}

// ---- DOOM-0338: the fog strength pushed to the shader is clamped.
static void doom_0338()
{
    std::string st;
    const std::string vk = scrape_strip_code(slurp("r_vulkan.cpp"));
    std::string b;

    if (!assign_stmt(vk, "pc.misc6[2]", &st))
    {
        std::printf("  FAIL: DOOM-0338: no assignment to pc.misc6[2] found in r_vulkan.cpp\n");
        g_failures++;
    }
    else
        check(scrape_call_pos(st, "FogStrength") != std::string::npos &&
              whole_tok(st, "rb_fog") == std::string::npos,
              "DOOM-0338: pc.misc6[2] is assigned from FogStrength(), not a bare rb_fog");
    if (get_body("r_vulkan.cpp", vk, "FogStrength", &b))
        check(nows(b).find("rb_fog<0?0") != std::string::npos &&
                  nows(b).find("rb_fog>3?3") != std::string::npos,
              "DOOM-0338: FogStrength clamps rb_fog below at 0 and above at 3");
}

// ---- DOOM-0232: the response file's buffer has room for a terminator.
static void doom_0232()
{
    std::string b;

    const std::string dmain = scrape_strip_code(slurp("d_main.c"));
    if (get_body("d_main.c", dmain, "D_ReadResponseFile", &b))
    {
        bool seen = false, ok = false;
        const std::string key = "malloc";
        for (size_t at = 0; (at = b.find(key, at)) != std::string::npos; at += key.size())
        {
            size_t ls = b.find_last_of(";{}", at);
            ls = ls == std::string::npos ? 0 : ls + 1;
            const std::string lead = b.substr(ls, at - ls);
            if (whole_tok(lead, "file") == std::string::npos) continue;
            seen = true;
            const size_t semi = b.find(';', at);
            const std::string args = b.substr(at, semi == std::string::npos ? std::string::npos : semi - at);
            if (args.find("size + 1") != std::string::npos || args.find("size+1") != std::string::npos)
                ok = true;
        }
        check(seen, "DOOM-0232: found the malloc that assigns D_ReadResponseFile's `file`");
        check(ok, "DOOM-0232: that malloc allocates size + 1 (room for the terminator)");
    }
}

// ---- DOOM-0227: the distance-light table follows the projection's width.
// Why: zlight was built from SCREENWIDTH/2 while the world is projected with
// the 4:3-equivalent half-width, so floors/ceilings darkened at a different
// rate from walls on a wide display.
static void doom_0227()
{
    std::string b;

    const std::string rmain = scrape_strip_code(slurp("r_main.c"));
    if (get_body("r_main.c", rmain, "R_InitLightTables", &b))
    {
        check(whole_tok(b, "SCREENWIDTH") == std::string::npos,
              "DOOM-0227: R_InitLightTables does not use SCREENWIDTH");
        check(whole_tok(b, "NONWIDEWIDTH") != std::string::npos,
              "DOOM-0227: R_InitLightTables is keyed off NONWIDEWIDTH");
    }
}

// ---- DOOM-0233: sound handles carry a generation; each user resolves it first.
static void doom_0233()
{
    std::string b;

    const std::string snd_raw = slurp("i_sound.c");
    const std::string snd = scrape_strip_code(snd_raw);
    check(has_include(snd_raw, "snd_handle.h"), "DOOM-0233: i_sound.c includes snd_handle.h");
    if (get_body("i_sound.c", snd, "I_StartSound", &b))
        check(scrape_call_pos(b, "SndHandleOpen") != std::string::npos,
              "DOOM-0233: I_StartSound issues its handle with SndHandleOpen");
    if (get_body("i_sound.c", snd, "I_StopSound", &b))
        require_call_before(b, "I_StopSound", "SndHandleChannel", "Mix_HaltChannel",
                            "DOOM-0233: I_StopSound resolves the handle first");
    if (get_body("i_sound.c", snd, "I_SoundIsPlaying", &b))
        require_call_before(b, "I_SoundIsPlaying", "SndHandleChannel", "Mix_Playing",
                            "DOOM-0233: I_SoundIsPlaying resolves the handle first");
    if (get_body("i_sound.c", snd, "I_UpdateSoundParams", &b))
        require_call_before(b, "I_UpdateSoundParams", "SndHandleChannel", "I_SetChanVolPan",
                            "DOOM-0233: I_UpdateSoundParams resolves the handle first");
}

// ---- DOOM-0280: the remembered IWAD path is absolute.
// Why: D_WriteLastGame wrote the path as named, so a relative one did not
// resolve from another working directory and the launch fell back to a
// different game.
static void doom_0280()
{
    std::string b;

    const std::string dm = scrape_strip_code(slurp("d_iwad.c"));
    if (get_body("d_iwad.c", dm, "D_WriteLastGame", &b))
        check(scrape_call_pos(b, "D_AbsolutePath") != std::string::npos,
              "DOOM-0280: D_WriteLastGame calls D_AbsolutePath");
    if (get_body("d_iwad.c", dm, "D_AbsolutePath", &b))
    {
        check(whole_tok(b, "realpath") != std::string::npos,
              "DOOM-0280: D_AbsolutePath uses realpath (POSIX)");
        check(whole_tok(b, "_fullpath") != std::string::npos,
              "DOOM-0280: D_AbsolutePath uses _fullpath (Windows)");
    }
}

// ---- DOOM-0257: running out of video memory while uploading the Ultra HD set
// must fall back to paletted art, not quit. Why: UploadImageBatch's big
// allocations were fatal although EnsureHdMaterials promises a valid hdSet.
static void doom_0257()
{
    const std::string vk = scrape_strip_code(slurp("r_vulkan.cpp"));
    std::string b;

    auto has_return_false = [](const std::string& body) {
        const std::string key = "return", no = "false";
        for (size_t at = 0; (at = body.find(key, at)) != std::string::npos; at += key.size())
        {
            if ((at > 0 && scrape_is_ident(body[at - 1])) || scrape_is_ident(body[at + key.size()])) continue;
            const size_t f = scrape_skipws(body, at + key.size());
            if (body.compare(f, no.size(), no) == 0 && !(f + no.size() < body.size() && scrape_is_ident(body[f + no.size()])))
                return true;
        }
        return false;
    };

    // 1. the DEFINITION of BuildHdSet is declared `static bool`.
    {
        bool found = false, isBool = false;
        const std::string key = "BuildHdSet";
        for (size_t at = 0; (at = vk.find(key, at)) != std::string::npos; at += key.size())
        {
            const size_t end = at + key.size();
            if ((at > 0 && scrape_is_ident(vk[at - 1])) || scrape_is_ident(vk[end])) continue;
            size_t i = scrape_skipws(vk, end);
            if (i >= vk.size() || vk[i] != '(') continue;
            int depth = 0;
            for (; i < vk.size(); i++)
            {
                if (vk[i] == '(') depth++;
                else if (vk[i] == ')' && --depth == 0) { i++; break; }
            }
            i = scrape_skipws(vk, i);
            if (i >= vk.size() || vk[i] != '{') continue;   // a call or a prototype
            found = true;
            size_t ls = vk.find_last_of(";{}", at);
            ls = ls == std::string::npos ? 0 : ls + 1;
            const std::string lead = vk.substr(ls, at - ls);
            isBool = whole_tok(lead, "static") != std::string::npos &&
                     whole_tok(lead, "bool") != std::string::npos;
            break;
        }
        check(found, "DOOM-0257: found the definition of BuildHdSet in r_vulkan.cpp");
        check(found && isBool, "DOOM-0257: BuildHdSet is defined `static bool` (it can fail)");
    }
    // 2. LoadHdMaterials, the load EnsureHdMaterials runs (DOOM-0632), tests
    //    BuildHdSet's result.
    if (get_body("r_vulkan.cpp", vk, "LoadHdMaterials", &b))
    {
        bool negated = false;
        const std::string key = "BuildHdSet";
        for (size_t at = 0; (at = b.find(key, at)) != std::string::npos; at += key.size())
        {
            if (at > 0 && scrape_is_ident(b[at - 1])) continue;
            size_t before = at;
            while (before > 0 && std::isspace((unsigned char)b[before - 1])) before--;
            if (before > 0 && b[before - 1] == '!') negated = true;
        }
        check(negated, "DOOM-0257: LoadHdMaterials tests `!BuildHdSet(` to fall back to paletted art");
    }
    // 3 and 4. the two upload functions can fail.
    if (get_body("r_vulkan.cpp", vk, "UploadImageBatch", &b))
        check(has_return_false(b), "DOOM-0257: UploadImageBatch can `return false` on a failed allocation");
    if (get_body("r_vulkan.cpp", vk, "BuildHdSet", &b))
        check(has_return_false(b), "DOOM-0257: BuildHdSet can `return false`");
}

// ---- DOOM-0377: the static-light draw is renormalised over the static prefix.
// Why: u was drawn over [0,1) but only the prefix [0, omniStart) was searched,
// and the pick was divided by the full-set pdf, over-counting one emitter.
static void doom_0377()
{
    std::string b;

    const std::string ptc = scrape_strip_code(slurp("shaders/pt_common.glsl"));
    if (get_body("pt_common.glsl", ptc, "shadeSurface", &b))
    {
        const std::string compact = nows(b);       // whitespace removed: spacing-proof
        bool cdfMaxRead = false, named = false, passed = false;
        for (const std::string& stmt : statements(compact))
        {
            if (stmt.find("cdfMax") != std::string::npos) named = true;
            if (stmt.find("cdfMax=") != std::string::npos &&
                stmt.find("omniStart-1u") != std::string::npos &&
                stmt.find("12u") != std::string::npos)
                cdfMaxRead = true;
            if (stmt.find("neePickStatic(") != std::string::npos &&
                stmt.find("cdfMax") != std::string::npos)
                passed = true;
        }
        check(named, "DOOM-0377: shadeSurface names cdfMax");
        check(cdfMaxRead,
              "DOOM-0377: cdfMax is read from slot 12 of record omniStart - 1u");
        check(passed, "DOOM-0377: shadeSurface hands cdfMax to its static pick (neePickStatic)");
    }
    // DOOM-0653 moved the draw itself into neePickStatic: its global draw scales u
    // by cdfMax and divides the slot-13 pdf by it.
    const std::string lp = scrape_strip_code(slurp("shaders/formulas/light_pick.glsl"));
    if (get_body("light_pick.glsl", lp, "neePickStatic", &b))
    {
        const std::string compact = nows(b);
        bool uDraw = false, pdfDiv = false;
        for (const std::string& stmt : statements(compact))
        {
            if (stmt.find("u=(u0/a)*cdfMax") != std::string::npos)
                uDraw = true;
            if (stmt.find("pg=") != std::string::npos &&
                stmt.find("13u") != std::string::npos &&
                stmt.find("cdfMax") != std::string::npos)
                pdfDiv = true;
        }
        check(uDraw, "DOOM-0377: the static draw of u is scaled by cdfMax");
        check(pdfDiv, "DOOM-0377: the pdf read from slot 13u is divided by cdfMax");
    }
    else
        check(false, "DOOM-0377: light_pick.glsl still defines neePickStatic");
}

// ---- DOOM-0378: the packed view depth (DIRECT alpha) tells sprites, the weapon
// and empty pixels apart. Why: the weapon wrote +1.0 (AO treated it as the
// nearest occluder), bloom scaled sprites' sector shade as if it were light,
// and the DIRECT clear left an uncovered pixel reading as a surface 1 unit away.
static void doom_0378()
{
    const std::string vk = scrape_strip_code(slurp("r_vulkan.cpp"));

    // 1. mesh.frag: the weapon's viewZ is a negative tag, and +1.0 is gone.
    {
        const std::string mf = nows(scrape_strip_code(slurp("shaders/mesh.frag")));
        bool found = false, negative = false;
        const std::string key = "FLAG_PSPRITE)!=0)";
        for (size_t at = 0; (at = mf.find(key, at)) != std::string::npos; at += key.size())
        {
            size_t i = at + key.size();
            if (i < mf.size() && mf[i] == '{') i++;
            if (mf.compare(i, 6, "viewZ=") != 0) continue;
            found = true;
            const size_t semi = mf.find(';', i);
            negative = mf.substr(i, semi == std::string::npos ? std::string::npos : semi - i) == "viewZ=VIEWZ_WEAPON";
        }
        const std::string vd = nows(scrape_strip_code(slurp("shaders/formulas/view_depth.glsl")));
        negative = negative && vd.find("constfloatVIEWZ_WEAPON=-0.5;") != std::string::npos;
        check(found, "DOOM-0378: mesh.frag assigns viewZ under the FLAG_PSPRITE test");
        check(found && negative, "DOOM-0378: the weapon overlay writes viewZ=-0.5 (a negative tag), not a positive depth");
        check(mf.find("viewZ=1.0;") == std::string::npos,
              "DOOM-0378: no `viewZ = 1.0;` remains in mesh.frag");
    }

    // 2 and 3. bloom_extract_raster.comp.
    {
        const std::string bc = nows(scrape_strip_code(slurp("shaders/bloom_extract_raster.comp")));
        const std::vector<std::string> sts = statements(bc);
        bool pkFound = false, pkOk = false, spriteDecl = false;
        for (const std::string& st : sts)
            if (st.find("sprite=sp.viewZ<0.0") != std::string::npos) spriteDecl = true;
        for (const std::string& st : sts)
        {
            if (st.find("vec3pk=") == std::string::npos) continue;
            pkFound = true;
            if (st.find("viewZ") != std::string::npos ||
                (st.find("sprite") != std::string::npos && spriteDecl))
                pkOk = true;
        }
        check(pkFound, "DOOM-0378: bloom_extract_raster.comp declares vec3 pk");
        check(pkFound && pkOk,
              "DOOM-0378: the chain scale in `vec3 pk` is conditioned on the sprite test (sp.viewZ < 0.0)");

        std::string conds;
        for (size_t at = 0; (at = bc.find(")w=0.0;", at)) != std::string::npos; at += 1)
        {
            int depth = 0;
            size_t i = at + 1;
            while (i > 0)
            {
                i--;
                if (bc[i] == ')') depth++;
                else if (bc[i] == '(' && --depth == 0) break;
            }
            if (i >= 2 && bc.compare(i - 2, 2, "if") == 0)
                conds += bc.substr(i, at - i + 1);
        }
        check(conds.find("sp.viewZ>=VIEWZ_SKY_MIN") != std::string::npos,
              "DOOM-0378: the sky test (sp.viewZ >= VIEWZ_SKY_MIN) still gives w = 0.0");
        // The weapon band lives in scene_recombine.glsl's sceneIsWeapon, which
        // the raster combine shares (DOOM-0666).
        check(conds.find("sceneIsWeapon(sp.viewZ)") != std::string::npos,
              "DOOM-0378: the weapon test (sceneIsWeapon) gives w = 0.0");
        const std::string rc = nows(scrape_strip_code(slurp("shaders/formulas/scene_recombine.glsl")));
        const std::string vdc = nows(scrape_strip_code(slurp("shaders/formulas/view_depth.glsl")));
        check(rc.find("returnviewZ>VIEWZ_SPRITE_MAX&&viewZ<0.0;") != std::string::npos
                  && vdc.find("constfloatVIEWZ_SPRITE_MAX=-1.0;") != std::string::npos,
              "DOOM-0378: sceneIsWeapon is the weapon band (-1.0, 0.0)");
    }

    // 4. r_vulkan.cpp: DIRECT clears to the far/sky tag.
    {
        const std::string vc = nows(vk);
        const std::string key = "clears[1].color=";
        bool ok = false, found = false;
        for (size_t at = 0; (at = vc.find(key, at)) != std::string::npos; at += key.size())
        {
            const size_t semi = vc.find(';', at);
            std::string init = vc.substr(at + key.size(), semi == std::string::npos ? std::string::npos : semi - at - key.size());
            if (init.find('{') == std::string::npos) continue;   // not an initialiser
            found = true;
            std::string flat;
            for (char ch : init) if (ch != '{' && ch != '}') flat += ch;
            std::vector<std::string> parts;
            size_t st = 0;
            while (st <= flat.size())
            {
                size_t c = flat.find(',', st);
                if (c == std::string::npos) c = flat.size();
                parts.push_back(flat.substr(st, c - st));
                st = c + 1;
            }
            ok = parts.size() == 4 && parts[3] == "60000.0f";
        }
        check(found, "DOOM-0378: found the `clears[1].color = { ... }` initialiser in r_vulkan.cpp");
        check(found && ok, "DOOM-0378: the DIRECT target clears to alpha 60000.0f (far/sky tag), not 1.0f");
    }
}

// ---- DOOM-0142: an untextured wall step is filled with the neighbouring
// sector's flat instead of left as a hole. Why: emit_wall returns on texture
// "-", so a height step the map left untextured was a hole in Solid and Ultra.
static void doom_0142()
{
    const std::string mesh = scrape_strip_code(slurp("r_mesh.c"));
    std::string b;

    const std::string mh = scrape_strip_code(slurp("r_mesh.h"));
    // 1. two new texture-slot defines, distinct from the wall slots 0, 1, 2.
    for (const char* nm : { "RB_TEXSLOT_FLOORPIC", "RB_TEXSLOT_CEILPIC" })
    {
        bool found = false, distinct = false;
        const std::string define = "define", name = nm;
        for (size_t at = 0; (at = mh.find('#', at)) != std::string::npos; at += 1)
        {
            size_t i = scrape_skipws(mh, at + 1);
            if (mh.compare(i, define.size(), define) != 0) continue;
            i = scrape_skipws(mh, i + define.size());
            if (mh.compare(i, name.size(), nm) != 0 ||
                scrape_is_ident(mh[i + name.size()])) continue;
            i = scrape_skipws(mh, i + name.size());
            if (i < mh.size() && (std::isdigit((unsigned char)mh[i]) || mh[i] == '-'))
            {
                found = true;
                const long v = std::strtol(mh.c_str() + i, nullptr, 0);
                distinct = v != 0 && v != 1 && v != 2;
            }
            break;
        }
        check(found, (std::string("DOOM-0142: r_mesh.h defines ") + nm + " as a number").c_str());
        check(found && distinct,
              (std::string("DOOM-0142: ") + nm + " is not one of the wall slots 0, 1, 2").c_str());
    }

    // 2. emit_flat_wall tags its quad.
    if (get_body("r_mesh.c", mesh, "emit_flat_wall", &b))
    {
        check(whole_tok(b, "vtexslot") != std::string::npos, "DOOM-0142: emit_flat_wall sets vtexslot");
        check(whole_tok(b, "vtexsec") != std::string::npos, "DOOM-0142: emit_flat_wall sets vtexsec");
        check(whole_tok(b, "RB_MESH_FLAT") != std::string::npos, "DOOM-0142: emit_flat_wall marks the quad RB_MESH_FLAT");
    }

    // 3. the per-seg walls fill both a lower and an upper untextured step.
    if (get_body("r_mesh.c", mesh, "emit_seg_walls", &b))
    {
        int calls = 0;
        const std::string key = "emit_flat_wall";
        for (size_t at = 0; (at = b.find(key, at)) != std::string::npos; at += key.size())
        {
            const size_t end = at + key.size();
            if ((at > 0 && scrape_is_ident(b[at - 1])) || scrape_is_ident(b[end])) continue;
            const size_t p = scrape_skipws(b, end);
            if (p < b.size() && b[p] == '(') calls++;
        }
        check(calls >= 2, "DOOM-0142: emit_seg_walls calls emit_flat_wall at least twice (lower and upper step)");
    }

    // 4. the live height update follows the recorded picture sector.
    if (get_body("r_mesh.c", mesh, "RB_UpdateMeshHeights", &b))
    {
        const size_t fl = whole_tok(b, "RB_TEXSLOT_FLOORPIC");
        const size_t ce = whole_tok(b, "RB_TEXSLOT_CEILPIC");
        const size_t ft = whole_tok(b, "RB_MESH_FLAT");
        check(fl != std::string::npos, "DOOM-0142: RB_UpdateMeshHeights names RB_TEXSLOT_FLOORPIC");
        check(ce != std::string::npos, "DOOM-0142: RB_UpdateMeshHeights names RB_TEXSLOT_CEILPIC");
        check(fl != std::string::npos && ft != std::string::npos && fl > ft,
              "DOOM-0142: RB_TEXSLOT_FLOORPIC is handled after the RB_MESH_FLAT test in RB_UpdateMeshHeights");
    }

    // DOOM-0813: the scan asks the mesh as well as the copy's last values. A light that
    // flickers on and off between one copy's two scans leaves that copy right and the mesh,
    // which the other copy's scan wrote, wrong.
    body_has("r_mesh.c", "refresh_tex_light", "||newtex!=v->texnum", "0813: a stale mesh texture is caught");
    body_has("r_mesh.c", "refresh_tex_light", "||float_bits_differ(v->light,newlight)", "0813: ...and light");
    body_has("r_mesh.c", "update_cap_run", "||v->z!=newz", "0813: ...and a floor's or ceiling's height");
    body_has("r_mesh.c", "RB_UpdateMeshHeights", "||v->z!=newz", "0813: ...and a wall corner's");
    body_has("r_mesh.c", "RB_UpdateMeshHeights", "||float_bits_differ(v->v,newv)", "0813: ...and its texture row");

    // 5. emit_wall itself is unchanged: an untextured step is still not drawn as a wall.
    if (get_body("r_mesh.c", mesh, "emit_wall", &b))
    {
        const std::string c = nows(b);
        check(c.find("texnum<=0") != std::string::npos,
              "DOOM-0142: emit_wall still returns on texnum <= 0 (the fill is a separate function)");
    }
}

// ---- DOOM-0364: the 3D camera takes a ceiling-clamped eye height; Classic's
// P_CalcHeight keeps id's behaviour. Why: P_CalcHeight's airborne branch sets
// viewz with no ceiling clamp, letting the camera rise through a low ceiling;
// Classic keeps that and Solid/Ultra clamp in RenderEyeZ.
static void doom_0364()
{
    std::string b;

    const std::string beRaw = slurp("r_backend.c");
    check(has_include(beRaw, "render_bounds.h"), "DOOM-0364: r_backend.c includes render_bounds.h");
    const std::string be = nows(scrape_strip_code(beRaw));
    int reads = 0, wrapped = 0;
    const std::string read = "p->viewz";
    for (size_t at = 0; (at = be.find(read, at)) != std::string::npos; at += read.size())
    {
        if (at > 0 && scrape_is_ident(be[at - 1])) continue;       // not e.g. sp->viewz
        reads++;
    }
    const std::string wrap = "RenderEyeZ(p->viewz";
    for (size_t at = 0; (at = be.find(wrap, at)) != std::string::npos; at += wrap.size())
        wrapped++;
    char msg[200];
    std::snprintf(msg, sizeof msg,
                  "DOOM-0364: every p->viewz in r_backend.c is an argument of RenderEyeZ (reads %d, wrapped %d, need equal and >= 3)",
                  reads, wrapped);
    check(reads >= 3 && reads == wrapped, msg);

    if (get_body("p_user.c", scrape_strip_code(slurp("p_user.c")), "P_CalcHeight", &b))
    {
        const std::string c = nows(b);
        check(c.find("player->viewz=player->mo->z+player->viewheight;return;") != std::string::npos,
              "DOOM-0364: P_CalcHeight's airborne branch still sets viewz unclamped (Classic unchanged)");
    }
}

// ---- DOOM-0229: the box-filter accumulator is wider than 32 bits.
static void doom_0229()
{
    const std::string img = scrape_strip_code(slurp("rb_image.c"));
    const size_t at = img.find("acc[4]");
    check(at != std::string::npos, "DOOM-0229: rb_image.c declares acc[4]");
    if (at != std::string::npos)
    {
        size_t ls = img.find_last_of(";{}", at);
        ls = ls == std::string::npos ? 0 : ls + 1;
        const size_t semi = img.find(';', at);
        const std::string decl = img.substr(ls, semi == std::string::npos ? std::string::npos : semi - ls);
        check(decl.find("uint64_t") != std::string::npos ||
              decl.find("unsigned long long") != std::string::npos,
              "DOOM-0229: the acc[4] accumulator is 64-bit (uint64_t or unsigned long long)");
    }
}

// ---- DOOM-0806: the cap path bakes the fog lights in slices. A mover that never
// settles re-arms every tic, so that bake must hold the map state it began with and
// must not be dropped for the movement.
static void doom_0806()
{
    const std::string vk = scrape_read_stripped(DOOM_TESTS_ROOT "/r_vulkan.cpp");
    std::string b;
    if (get_body("r_vulkan.cpp", vk, "RecordSeepRefresh", &b))
    {
        const std::string c = nows(b);
        check(c.find("StartFogLightBake(dt,true);") != std::string::npos,
              "DOOM-0806: the cap path starts a sliced bake that holds the map state");
        check(c.find("BuildFogLightGrid();") == std::string::npos,
              "DOOM-0806: no whole bake runs inside a played frame");
    }
    if (get_body("r_vulkan.cpp", vk, "ServiceFogLightBake", &b))
        check(nows(b).find("g.fogTimer.armed&&!s_fogBake.held") != std::string::npos,
              "DOOM-0806: a moving plane does not drop a held bake");
}

// ---- DOOM-0842: a map's bounce light is baked from its own lamps. Baked before Ultra's
// lamp models loaded, it used the last level's, or none on the first. Past the emitter
// buffer's room, the frame and the bake each choose which lights to keep.
static void doom_0842()
{
    // BuildProbes ends in the bake. The empty map's own BuildProbes call bakes nothing, so
    // the level's is the last one.
    std::string b;
    if (body_nows("r_vulkan.cpp", "RB_Vulkan_BuildLevel", &b))
    {
        const size_t art = b.find("EnsureHdMaterials();"), bake = b.rfind("BuildProbes();");
        check(art != std::string::npos && bake != std::string::npos && art < bake,
              "DOOM-0842: the level's HD art and models load before its light bake");
    }
    body_has("r_vulkan.cpp", "RB_Vulkan_TierChanged",
             "if(g.levelMesh&&(RB_WallReliefLoaded()||RB_Vulkan_HdArtFound()))",
             "DOOM-0842: a switch to or from Ultra bakes the light again");
    in_order("r_vulkan.cpp", "BuildDynamicEmitters", "nee_keep_nearest(", "FinalizeEmitters(&emit",
             "DOOM-0842: a frame with too many sprite lights keeps the nearest");
    in_order("r_vulkan.cpp", "RunGiBake", "nee_keep_strongest(", "FinalizeEmitters(&thingEmit",
             "DOOM-0842: a bake with too many lights keeps the strongest");
    if (body_nows("r_mesh.c", "RB_BuildBakeLights", &b))
        check(b.find("returnn;") != std::string::npos && b.find("returnn;") == b.rfind("returnn;"),
              "DOOM-0842: the bake is told how many light vertices the level needs");
}

// ---- DOOM-0746: wall and flat lights and sprite lights are accepted by one rule. The
// static test let an infinite weight in.
static void doom_0746()
{
    body_has("r_vulkan.cpp", "StaticTriLe", "returnnee_weight_ok(*w)?le:nullptr;",
             "DOOM-0746: a wall or flat light passes the shared weight rule");
    body_has("r_vulkan.cpp", "AppendSpriteEmitter", "if(!nee_weight_ok(w))returnfalse;",
             "DOOM-0746: a sprite or model light passes the shared weight rule");
}

// ---- DOOM-0558: the message about HD materials dropped for memory names the ceiling
// they were held to, which is the budget less the overlays' share.
static void doom_0558()
{
    body_has("r_vulkan.cpp", "LoadHdMaterials", "wanted-nLoaded,ceilingMB,kHdBudgetMB);",
             "DOOM-0558: the over-budget message names the ceiling applied");
}

int main()
{
    doom_0479();
    doom_0433();
    doom_0428();
    doom_0389();
    doom_0225();
    doom_0338();
    doom_0232();
    doom_0227();
    doom_0233();
    doom_0280();
    doom_0257();
    doom_0377();
    doom_0378();
    doom_0142();
    doom_0364();
    doom_0229();
    doom_0806();
    doom_0842();
    doom_0746();
    doom_0558();

    return check_summary("fix_wiring");
}
