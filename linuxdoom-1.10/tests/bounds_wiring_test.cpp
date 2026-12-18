// bounds_wiring_test.cpp — security review F-A..F-D: the engine must actually
// CALL the bounds decisions the pure headers make.
//
// Why this exists: atlas_bounds.h, PatchHasHeader, LevelBspIsTree and
// nee_omni_start are each unit-tested on their own, and each unit test passes
// while the engine ignores the function -- the exact failure a bounds header
// invites. This scrapes the call sites, on the model of
// gamemode_predicate_test.cpp and shader_mirror_test.cpp. C sources cannot be
// linked into a test (they want the zone, the WAD and Vulkan), so a source
// scrape is the only route.
//
// Method: strip comments and string literals, cut out the named function's
// body by brace matching, then require the call to be in that body and, where
// order matters, BEFORE the read it guards. Anchors are function names and the
// bounds functions' own names, never line numbers.
//
// INV-2's R_InitSpriteLumps clause is superseded by DOOM-0432 INV-3: that reader
// now asks W_PatchLumpOk (whose rule refuses a lump under 8 bytes) ahead of its
// first ->width, instead of calling PatchHasHeader. tile_size and
// ensure_sprite_heights still call PatchHasHeader.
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
// A call whose result is discarded is caught too: verdict_refuses holds that
// each reader's bounds call is the negated test of an if whose branch refuses
// (INV-3 holds the same for LevelBspIsTree's I_Error). The unit tests hold the
// decision; this holds that the decision is consulted and obeyed.
//
// It also holds DOOM-0432's wiring clauses (INV-3, INV-4's wiring half, INV-6
// to INV-10): every patch reader asks W_PatchOk / W_PatchLumpOk before it
// follows columnofs. Their labels begin "DOOM-0432 INV-n".
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include "check_util.h"
#include "scrape_util.h"

#include <cctype>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <regex>
#include <string>
#include <vector>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

static std::string slurp(const std::string& name)
{
    return scrape_read(std::string(DOOM_TESTS_ROOT) + "/" + name);
}

static size_t tok_pos(const std::string& s, const char* tok)
{
    return s.find(tok);
}

static bool has_include(const std::string& raw, const char* header)
{
    return raw.find(std::string("#include \"") + header + "\"") != std::string::npos;
}

static bool get_body(const std::string& file, const std::string& stripped,
                     const char* fn, std::string* body)
{
    if (!scrape_body_of(stripped, fn, body))
    {
        std::printf("  FAIL: cannot find the definition of %s in %s\n", fn, file.c_str());
        g_failures++;
        return false;
    }
    return true;
}

// The call must exist in `body`, and precede the first occurrence of `guarded`
// (a read it is meant to guard) when one is given. A missing guard FAILs, so the
// order check cannot shrink into a presence check.
static void require_call_before(const std::string& body, const char* fn, const char* call,
                                const char* guarded, const char* what)
{
    const size_t c = scrape_call_pos(body, call);
    if (c == std::string::npos)
    {
        std::printf("  FAIL: %s: %s() does not call %s\n", what, fn, call);
        g_failures++;
        return;
    }
    if (guarded)
    {
        const size_t r = tok_pos(body, guarded);
        if (r == std::string::npos)
        {
            std::printf("  FAIL: %s: %s() has no \"%s\" to guard (test out of date?)\n",
                        what, fn, guarded);
            g_failures++;
        }
        else if (r < c)
        {
            std::printf("  FAIL: %s: %s() reads \"%s\" before it calls %s\n",
                        what, fn, guarded, call);
            g_failures++;
        }
    }
}

// Bounds of the DEFINITION of `name` (same match rule as body_of): [*lo, *hi) is
// the text between its braces.
static bool body_span(const std::string& src, const char* name, size_t* lo, size_t* hi)
{
    const std::string key(name);
    size_t at = 0;
    while ((at = src.find(key, at)) != std::string::npos)
    {
        const size_t end = at + key.size();
        const bool whole = (at == 0 || !scrape_is_ident(src[at - 1])) &&
                           (end >= src.size() || !scrape_is_ident(src[end]));
        at = end;
        if (!whole) continue;
        size_t i = scrape_skipws(src, end);
        if (i >= src.size() || src[i] != '(') continue;
        int depth = 0;
        for (; i < src.size(); i++)
        {
            if (src[i] == '(') depth++;
            else if (src[i] == ')' && --depth == 0) { i++; break; }
        }
        i = scrape_skipws(src, i);
        if (i >= src.size() || src[i] != '{') continue;
        const size_t open = i;
        depth = 0;
        for (; i < src.size(); i++)
        {
            if (src[i] == '{') depth++;
            else if (src[i] == '}' && --depth == 0) { *lo = open + 1; *hi = i; return true; }
        }
    }
    return false;
}

// `x` with every whitespace character removed, so a check can match an
// expression however it is spaced.
static std::string nows(const std::string& x)
{
    std::string c;
    for (char ch : x) if (!std::isspace((unsigned char)ch)) c += ch;
    return c;
}

// `name` as a whole token anywhere (call or not), or npos.
static size_t whole_tok(const std::string& s, const char* name)
{
    const std::string key(name);
    size_t at = 0;
    while ((at = s.find(key, at)) != std::string::npos)
    {
        const size_t end = at + key.size();
        if ((at == 0 || !scrape_is_ident(s[at - 1])) && (end >= s.size() || !scrape_is_ident(s[end]))) return at;
        at = end;
    }
    return std::string::npos;
}

// The call at `c` must be the negated test of an if whose branch refuses:
// `if (... !CALL (...) ...) return;`, or continue, break, goto or I_Error, or a
// braced branch holding one. A verdict that is stored, discarded or joined to
// another test with && does not count.
static bool verdict_refuses(const std::string& body, size_t c)
{
    if (c == std::string::npos) return false;
    size_t i = c;
    while (i > 0 && std::isspace((unsigned char)body[i - 1])) i--;
    if (i == 0 || body[i - 1] != '!') return false;
    size_t open = std::string::npos;
    int depth = 0;
    for (size_t k = i - 1; k-- > 0;)
    {
        const char ch = body[k];
        if (ch == ';' || ch == '{' || ch == '}') return false;
        if (ch == ')') depth++;
        else if (ch == '(' && depth-- == 0) { open = k; break; }
    }
    if (open == std::string::npos) return false;
    size_t kw = open;
    while (kw > 0 && std::isspace((unsigned char)body[kw - 1])) kw--;
    if (kw < 2 || body.compare(kw - 2, 2, "if") != 0 || (kw > 2 && scrape_is_ident(body[kw - 3])))
        return false;
    size_t close = std::string::npos;
    depth = 0;
    for (size_t k = open; k < body.size(); k++)
    {
        if (body[k] == '(') depth++;
        else if (body[k] == ')' && --depth == 0) { close = k; break; }
    }
    if (close == std::string::npos || body.substr(open, close - open).find("&&") != std::string::npos)
        return false;
    const size_t s = scrape_skipws(body, close + 1);
    size_t e = body.find(';', s);
    if (s < body.size() && body[s] == '{')
    {
        depth = 0;
        for (e = s; e < body.size(); e++)
        {
            if (body[e] == '{') depth++;
            else if (body[e] == '}' && --depth == 0) break;
        }
    }
    const std::string branch = body.substr(s, e == std::string::npos ? std::string::npos : e - s);
    for (const char* r : { "return", "continue", "break", "goto", "I_Error" })
        if (whole_tok(branch, r) != std::string::npos) return true;
    return false;
}

// DOOM-0432: `fn` in `src` must call `c1` (or `c2`, when given) before the first
// `guard` in its body, and a no from it must refuse. A missing body, a missing
// call, a missing guard, a call after the guard or an ignored verdict each FAIL,
// so an unwritten function reports rather than passes.
static void reader_asks(const char* file, const std::string& src, const char* fn,
                        const char* c1, const char* c2, const char* guard, const char* what)
{
    std::string b;
    if (!get_body(file, src, fn, &b)) return;
    size_t c = scrape_call_pos(b, c1);
    if (c2) c = std::min(c, scrape_call_pos(b, c2));
    if (c == std::string::npos)
    {
        std::printf("  FAIL: %s: %s() never calls %s%s%s\n", what, fn, c1, c2 ? " or " : "", c2 ? c2 : "");
        g_failures++;
        return;
    }
    const size_t r = tok_pos(b, guard);
    if (r == std::string::npos)
    {
        std::printf("  FAIL: %s: %s() has no \"%s\" to guard (test out of date?)\n", what, fn, guard);
        g_failures++;
    }
    else if (r < c)
    {
        std::printf("  FAIL: %s: %s() reads \"%s\" before it asks %s\n", what, fn, guard, c1);
        g_failures++;
    }
    if (!verdict_refuses(b, c))
    {
        std::printf("  FAIL: %s: %s() does not refuse when %s says no\n", what, fn, c1);
        g_failures++;
    }
}

int main()
{
    const std::string meshRaw = slurp("r_mesh.c");
    const std::string dataRaw = slurp("r_data.c");
    const std::string setupRaw = slurp("p_setup.c");
    const std::string vkRaw = slurp("r_vulkan.cpp");
    const std::string mesh = scrape_strip_code(meshRaw), data = scrape_strip_code(dataRaw),
                      setup = scrape_strip_code(setupRaw), vk = scrape_strip_code(vkRaw);
    std::string b;

    // ---- INV-1 (F-A): the atlas builder consults atlas_bounds.h.
    check(has_include(meshRaw, "atlas_bounds.h"), "INV-1: r_mesh.c includes atlas_bounds.h");
    if (get_body("r_mesh.c", mesh, "tile_size", &b))
        require_call_before(b, "tile_size", "AtlasClampTile", nullptr,
                            "INV-1: tile height is clamped by the shared decision");
    if (get_body("r_mesh.c", mesh, "RB_BuildAtlas", &b))
    {
        require_call_before(b, "RB_BuildAtlas", "AtlasRowsFit", "calloc",
                            "INV-1: the running row total is checked before the atlas is allocated");
        check(verdict_refuses(b, scrape_call_pos(b, "AtlasRowsFit")),
              "INV-1: a row total AtlasRowsFit refuses stops the build");
    }

    // ---- INV-2 (F-B): every sprite header read is preceded by PatchHasHeader.
    check(has_include(meshRaw, "patch_bounds.h"), "INV-2: r_mesh.c includes patch_bounds.h");
    check(has_include(dataRaw, "patch_bounds.h"), "INV-2: r_data.c includes patch_bounds.h");
    if (get_body("r_mesh.c", mesh, "tile_size", &b))
        require_call_before(b, "tile_size", "PatchHasHeader", "->width",
                            "INV-2: the sprite branch checks the lump holds a header");
    if (get_body("r_mesh.c", mesh, "ensure_sprite_heights", &b))
        // It reads the height through tile_size (the atlas clamp, checked above).
        require_call_before(b, "ensure_sprite_heights", "PatchHasHeader", "tile_size",
                            "INV-2: the sprite-height cache checks the lump holds a header");
    // R_InitSpriteLumps's header-length test moved into W_PatchLumpOk (DOOM-0432
    // spec 4.4); its ordering clause is DOOM-0432 INV-3 (header reader) below.

    // ---- INV-3 (F-C): P_LoadNodes verifies the nodes form a tree, and reacts.
    if (get_body("p_setup.c", setup, "P_LoadNodes", &b))
        require_call_before(b, "P_LoadNodes", "P_CheckNodeTree", nullptr,
                            "INV-3: P_LoadNodes runs the tree check");
    if (get_body("p_setup.c", setup, "P_CheckNodeTree", &b))
    {
        require_call_before(b, "P_CheckNodeTree", "LevelBspIsTree", nullptr,
                            "INV-3: the node list is checked to be a tree");
        // The verdict is either tested in place, `if (!LevelBspIsTree (`, or stored,
        // `x = LevelBspIsTree (` and then `if (!x)`; the statement that if governs
        // must be the I_Error. Any later I_Error in the function does not count.
        std::smatch m;
        std::string cond;
        if (std::regex_search(b, m, std::regex("\\b(\\w+)\\s*=\\s*LevelBspIsTree\\s*\\(")))
            cond = "if\\s*\\(\\s*!\\s*" + m[1].str() + "\\s*\\)";
        else
            cond = "if\\s*\\(\\s*!\\s*LevelBspIsTree\\s*\\([^;{]*\\)\\s*\\)";
        check(std::regex_search(b, std::regex(cond + "\\s*\\{?\\s*I_Error\\s*\\(")),
              "INV-3: a failed LevelBspIsTree reaches I_Error");
    }

    // ---- INV-4 (F-D): r_vulkan.cpp derives every omniStart push constant
    // (misc4[1]) through nee_omni_start and never from the static count alone.
    check(has_include(vkRaw, "nee_sampling.h"), "INV-4: r_vulkan.cpp includes nee_sampling.h");
    {
        int sites = 0;
        size_t at = 0;
        const std::string key = "misc4[1]";
        while ((at = vk.find(key, at)) != std::string::npos)
        {
            size_t i = scrape_skipws(vk, at + key.size());
            at += key.size();
            if (i >= vk.size() || vk[i] != '=' || (i + 1 < vk.size() && vk[i + 1] == '='))
                continue;                                   // a read or comparison
            const size_t semi = vk.find(';', i);
            const std::string rhs = vk.substr(i, semi == std::string::npos ? 0 : semi - i);
            sites++;
            if (scrape_call_pos(rhs, "nee_omni_start") == std::string::npos)
            {
                std::printf("  FAIL: INV-4: an omniStart push constant is assigned without "
                            "nee_omni_start: pc.misc4[1] =%s\n", rhs.c_str());
                g_failures++;
            }
        }
        check(sites >= 2, "INV-4: found both omniStart assignments (display path and rtverify path)");
    }

    // =====================================================================
    // DOOM-0432: a patch lump is validated once; every reader asks.
    // Why this exists: readers followed a crafted lump's columnofs[] and post
    // lengths with no idea of the lump's length. The pure rule is unit-tested
    // (patch_bounds_test, wad_bounds_test); these clauses hold that each reader
    // consults it BEFORE its first read. The implementation names are pinned by
    // the spec: W_PatchLumpOk, W_PatchOk, R_TexPatchOk, R_GetPostColumn,
    // Z_BlockUser, lumppatchok.
    // =====================================================================
    {
        const std::string wad    = scrape_strip_code(slurp("w_wad.c"));
        const std::string video  = scrape_strip_code(slurp("v_video.c"));
        const std::string finale = scrape_strip_code(slurp("f_finale.c"));
        const std::string things = scrape_strip_code(slurp("r_things.c"));
        const std::string menu   = scrape_strip_code(slurp("m_menu.c"));
        const std::string segs   = scrape_strip_code(slurp("r_segs.c"));
        const char* const kCol = "->columnofs[";

        // ---- INV-3: each reader asks ahead of its first ->columnofs[ .
        reader_asks("v_video.c", video, "V_BlitPatch", "W_PatchOk", "W_PatchLumpOk", kCol,
                    "DOOM-0432 INV-3");
        reader_asks("f_finale.c", finale, "F_DrawPatchCol", "W_PatchOk", "W_PatchLumpOk", kCol,
                    "DOOM-0432 INV-3");
        reader_asks("r_things.c", things, "R_DrawVisSprite", "W_PatchOk", "W_PatchLumpOk", kCol,
                    "DOOM-0432 INV-3");
        reader_asks("r_mesh.c", mesh, "blit_sprite_patch", "W_PatchOk", "W_PatchLumpOk", kCol,
                    "DOOM-0432 INV-3");
        reader_asks("m_menu.c", menu, "M_DecodePatchRGBA", "W_PatchLumpOk", nullptr, kCol,
                    "DOOM-0432 INV-3");
        reader_asks("r_data.c", data, "R_GenerateLookup", "R_TexPatchOk", nullptr, kCol,
                    "DOOM-0432 INV-3 / INV-6");
        reader_asks("r_data.c", data, "R_GenerateComposite", "R_TexPatchOk", nullptr, kCol,
                    "DOOM-0432 INV-3 / INV-6");
        reader_asks("r_data.c", data, "R_RenderTextureToAtlas", "R_TexPatchOk", nullptr, kCol,
                    "DOOM-0432 INV-3 / INV-6");
        reader_asks("r_data.c", data, "R_InitSpriteLumps", "W_PatchLumpOk", nullptr, "->width",
                    "DOOM-0432 INV-3 (header reader)");
        if (get_body("r_data.c", data, "R_TexPatchOk", &b))
            check(scrape_call_pos(b, "W_PatchLumpOk") != std::string::npos,
                  "DOOM-0432 INV-3: R_TexPatchOk asks W_PatchLumpOk");

        // ---- INV-3, second half: every ->columnofs[ in the engine sources sits in
        // one of the eight readers. The directory is LISTED, so a new file is seen.
        {
            static const char* const kReaders[] = {
                "V_BlitPatch", "F_DrawPatchCol", "M_DecodePatchRGBA", "R_GenerateLookup",
                "R_GenerateComposite", "R_RenderTextureToAtlas", "R_DrawVisSprite", "blit_sprite_patch" };
            std::vector<std::string> files;
            std::error_code ec;
            for (const auto& e : std::filesystem::directory_iterator(DOOM_TESTS_ROOT, ec))
            {
                const std::string ext = e.path().extension().string();
                if (e.is_regular_file() && (ext == ".c" || ext == ".cpp" || ext == ".h"))
                    files.push_back(e.path().filename().string());
            }
            check(!ec && !files.empty(),
                  "DOOM-0432 INV-3: the engine directory can be listed for source files");
            std::sort(files.begin(), files.end());
            int sites = 0;
            for (const std::string& f : files)
            {
                const std::string src = scrape_strip_code(slurp(f));
                std::vector<std::pair<size_t, size_t>> spans;
                for (const char* r : kReaders)
                {
                    size_t lo, hi;
                    if (body_span(src, r, &lo, &hi)) spans.push_back({lo, hi});
                }
                size_t at = 0;
                while ((at = src.find(kCol, at)) != std::string::npos)
                {
                    sites++;
                    bool in = false;
                    for (const auto& sp : spans) if (at >= sp.first && at < sp.second) in = true;
                    if (!in)
                    {
                        const int line = 1 + (int)std::count(src.begin(), src.begin() + at, '\n');
                        std::printf("  FAIL: DOOM-0432 INV-3: %s:%d reads %s outside the eight "
                                    "validated readers\n", f.c_str(), line, kCol);
                        g_failures++;
                    }
                    at += 1;
                }
            }
            check(sites >= 8,
                  "DOOM-0432 INV-3: the scan found the readers' columnofs reads (else it is blind)");
        }

        // ---- INV-4 (wiring half).
        if (get_body("w_wad.c", wad, "W_PatchOk", &b))
        {
            check(b.find("W_CacheLump") == std::string::npos,
                  "DOOM-0432 INV-4: W_PatchOk does not go through W_CacheLump* (it would re-tag a block)");
            check(whole_tok(b, "Z_ChangeTag") == std::string::npos,
                  "DOOM-0432 INV-4: W_PatchOk does not call Z_ChangeTag");
            check(scrape_call_pos(b, "WadLumpOfUser") != std::string::npos,
                  "DOOM-0432 INV-4: W_PatchOk finds the lump with WadLumpOfUser");
            check(scrape_call_pos(b, "Z_BlockUser") != std::string::npos,
                  "DOOM-0432 INV-4: W_PatchOk reads the block's user with Z_BlockUser");
        }
        if (get_body("w_wad.c", wad, "W_PatchLumpOk", &b))
        {
            const size_t t = tok_pos(b, "lumpcache[");
            const size_t c = scrape_call_pos(b, "W_CacheLumpNum");
            check(t != std::string::npos && (c == std::string::npos || t < c),
                  "DOOM-0432 INV-4: W_PatchLumpOk tests lumpcache[ ahead of any W_CacheLumpNum call");
        }
        {
            std::string zb;
            check(get_body("z_zone.c", scrape_strip_code(slurp("z_zone.c")), "Z_BlockUser", &zb),
                  "DOOM-0432 INV-4: z_zone.c defines Z_BlockUser");
        }

        // ---- INV-6: the three texture readers use one helper and no words of their own.
        for (const char* fn : { "R_GenerateLookup", "R_GenerateComposite", "R_RenderTextureToAtlas" })
        {
            std::string fb;
            const bool ok = scrape_body_of(data, fn, &fb);
            check(ok && scrape_call_pos(fb, "R_TexPatchOk") != std::string::npos,
                  (std::string("DOOM-0432 INV-6: ") + fn + " asks through R_TexPatchOk").c_str());
            check(ok && whole_tok(fb, "W_PatchLumpOk") == std::string::npos &&
                  whole_tok(fb, "W_PatchOk") == std::string::npos,
                  (std::string("DOOM-0432 INV-6: ") + fn + " does not ask the verdict in its own words").c_str());
        }

        // ---- INV-7: W_Reload resets the verdict.
        if (get_body("w_wad.c", wad, "W_Reload", &b))
            check(b.find("lumppatchok[") != std::string::npos,
                  "DOOM-0432 INV-7: W_Reload resets lumppatchok[ for a reloaded lump");

        // ---- INV-8: F_DrawPatchCol compares col with the width ahead of the read.
        if (get_body("f_finale.c", finale, "F_DrawPatchCol", &b))
        {
            const size_t rd = tok_pos(b, kCol);
            const std::string pre = rd == std::string::npos ? b : b.substr(0, rd);
            check(rd != std::string::npos && pre.find("->width") != std::string::npos,
                  "DOOM-0432 INV-8: F_DrawPatchCol reads the patch width ahead of ->columnofs[");
            bool cmp = false;
            for (size_t at = 0; (at = pre.find("col", at)) != std::string::npos; at += 3)
            {
                if ((at > 0 && scrape_is_ident(pre[at - 1])) || scrape_is_ident(pre[at + 3])) continue;
                const size_t after = scrape_skipws(pre, at + 3);
                size_t before = at;
                while (before > 0 && std::isspace((unsigned char)pre[before - 1])) before--;
                const char a = after < pre.size() ? pre[after] : 0;
                const char p = before > 0 ? pre[before - 1] : 0;
                if (a == '<' || a == '>' || p == '<' || p == '>') { cmp = true; break; }
            }
            check(cmp, "DOOM-0432 INV-8: F_DrawPatchCol compares col (< or >) ahead of ->columnofs[");
        }

        // ---- INV-9: the 16-bit offset table is widened, and its allocation sized.
        {
            int decls = 0;
            bool tableDecl = false;
            size_t at = 0;
            while ((at = data.find("colofs", at)) != std::string::npos)
            {
                const size_t end = at + 6;
                const bool whole = (at == 0 || !scrape_is_ident(data[at - 1])) && !scrape_is_ident(data[end]);
                const size_t nx = scrape_skipws(data, end);
                if (whole && nx < data.size() && data[nx] == ';')
                {
                    decls++;
                    const size_t ls = data.rfind('\n', at) + 1;
                    check(data.substr(ls, at - ls).find("short") == std::string::npos,
                          "DOOM-0432 INV-9: a colofs local is not a short");
                }
                at = end;
            }
            check(decls >= 2, "DOOM-0432 INV-9: found both colofs local declarations");
            for (at = 0; (at = data.find("texturecolumnofs", at)) != std::string::npos; at += 16)
            {
                const size_t end = at + 16;
                if (scrape_is_ident(data[end]) || (at > 0 && scrape_is_ident(data[at - 1]))) continue;
                const size_t nx = scrape_skipws(data, end);
                if (nx < data.size() && data[nx] == ';')
                {
                    tableDecl = true;
                    const size_t ls = data.rfind('\n', at) + 1;
                    check(data.substr(ls, at - ls).find("short") == std::string::npos,
                          "DOOM-0432 INV-9: texturecolumnofs is not declared with short entries");
                }
            }
            check(tableDecl, "DOOM-0432 INV-9: found the texturecolumnofs declaration");
            bool alloc = false;
            for (at = 0; (at = data.find("texturecolumnofs[i]", at)) != std::string::npos; at += 19)
            {
                const size_t nx = scrape_skipws(data, at + 19);
                if (nx + 1 < data.size() && data[nx] == '=' && data[nx + 1] != '=')
                {
                    alloc = true;
                    const size_t semi = data.find(';', nx);
                    check(data.substr(nx, semi - nx).find("sizeof") != std::string::npos,
                          "DOOM-0432 INV-9: the texturecolumnofs[i] allocation multiplies by a sizeof");
                }
            }
            check(alloc, "DOOM-0432 INV-9: found the texturecolumnofs[i] allocation");
        }

        // ---- INV-10: the see-through wall walks posts only through R_GetPostColumn.
        if (get_body("r_segs.c", segs, "R_RenderMaskedSegRange", &b))
        {
            check(whole_tok(b, "R_GetPostColumn") != std::string::npos,
                  "DOOM-0432 INV-10: R_RenderMaskedSegRange names R_GetPostColumn");
            check(whole_tok(b, "R_GetColumn") == std::string::npos,
                  "DOOM-0432 INV-10: R_RenderMaskedSegRange does not name R_GetColumn");
        }
        if (get_body("r_data.c", data, "R_GetPostColumn", &b))
        {
            const size_t t = whole_tok(b, "texturecolumnlump");
            const size_t n = whole_tok(b, "NULL");
            check(t != std::string::npos && n != std::string::npos && t < n,
                  "DOOM-0432 INV-10: R_GetPostColumn tests texturecolumnlump ahead of returning NULL");
        }
    }

    // =====================================================================
    // DOOM-0479: the ray-traced view's primary ray loop caps its candidates.
    // Why this exists: `while (rayQueryProceedEXT(rq))` in pathtrace.comp had
    // nothing bounding the candidates per ray, so thousands of stacked
    // see-through sprites or walls on one sight line made a frame cost seconds
    // (4000 trees = 365 ms) and, long enough, a device timeout.
    // =====================================================================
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
        const size_t cap = whole_tok(lb, "kMaxPrimaryCandidates");
        check(cap != std::string::npos,
              "DOOM-0479: the primary candidate loop names kMaxPrimaryCandidates");
        check(scrape_call_pos(lb, "rayQueryTerminateEXT") != std::string::npos &&
              lb.find("rayQueryTerminateEXT(rq)") != std::string::npos,
              "DOOM-0479: the primary candidate loop calls rayQueryTerminateEXT(rq)");

        bool cmp = false;
        if (cap != std::string::npos)
        {
            const size_t after = scrape_skipws(lb, cap + 21);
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
    {
        const std::string wad = scrape_strip_code(slurp("w_wad.c"));
        std::string ab;
        if (get_body("w_wad.c", wad, "W_AddFile", &ab))
        {
            int uses = 0, bare = 0;
            for (size_t base = 0, r; (r = whole_tok(ab.substr(base), "reloadname")) != std::string::npos; base += r + 1)
            {
                const size_t i = scrape_skipws(ab, base + r + 10);
                const bool assign = i + 1 < ab.size() && ab[i] == '=' && ab[i + 1] != '=';
                const bool cmp = ab.compare(i, 2, "==") == 0 &&
                                 ab.compare(scrape_skipws(ab, i + 2), 8, "filename") == 0;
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

    // =====================================================================
    // Small wiring clauses (source scrape; each fix is unit-untestable).
    // =====================================================================
    {
        // The statement (up to ';') that starts at the first `lhs` token followed by
        // a single '='. Returns false if there is none.
        auto assign_stmt = [](const std::string& src, const char* lhs, std::string* out) {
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
        };
        std::string st;

        // ---- DOOM-0225: the device pick goes through the shared rule.
        check(has_include(vkRaw, "device_pick.h"), "DOOM-0225: r_vulkan.cpp includes device_pick.h");
        if (get_body("r_vulkan.cpp", vk, "PickPhysicalAndDevice", &b))
            check(scrape_call_pos(b, "RB_PickDevice") != std::string::npos,
                  "DOOM-0225: PickPhysicalAndDevice calls RB_PickDevice");

        // ---- DOOM-0338: the fog strength pushed to the shader is clamped.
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

        // ---- DOOM-0232: FindResponseFile's file buffer has room for a terminator.
        {
            const std::string dmain = scrape_strip_code(slurp("d_main.c"));
            if (get_body("d_main.c", dmain, "FindResponseFile", &b))
            {
                bool seen = false, ok = false;
                for (size_t at = 0; (at = b.find("malloc", at)) != std::string::npos; at += 6)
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
                check(seen, "DOOM-0232: found the malloc that assigns FindResponseFile's `file`");
                check(ok, "DOOM-0232: that malloc allocates size + 1 (room for the terminator)");
            }
        }

        // ---- DOOM-0227: the distance-light table follows the projection's width.
        // Why: zlight was built from SCREENWIDTH/2 while the world is projected with
        // the 4:3-equivalent half-width, so floors/ceilings darkened at a different
        // rate from walls on a wide display.
        {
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
        {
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
        {
            const std::string dm = scrape_strip_code(slurp("d_main.c"));
            if (get_body("d_main.c", dm, "D_WriteLastGame", &b))
                check(scrape_call_pos(b, "D_AbsolutePath") != std::string::npos,
                      "DOOM-0280: D_WriteLastGame calls D_AbsolutePath");
            if (get_body("d_main.c", dm, "D_AbsolutePath", &b))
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
        {
            auto has_return_false = [](const std::string& body) {
                for (size_t at = 0; (at = body.find("return", at)) != std::string::npos; at += 6)
                {
                    if ((at > 0 && scrape_is_ident(body[at - 1])) || scrape_is_ident(body[at + 6])) continue;
                    const size_t f = scrape_skipws(body, at + 6);
                    if (body.compare(f, 5, "false") == 0 && !(f + 5 < body.size() && scrape_is_ident(body[f + 5])))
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
                for (size_t at = 0; (at = b.find("BuildHdSet", at)) != std::string::npos; at += 10)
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
        {
            const std::string ptc = scrape_strip_code(slurp("shaders/pt_common.glsl"));
            if (get_body("pt_common.glsl", ptc, "shadeSurface", &b))
            {
                std::string compact;                       // whitespace removed: spacing-proof
                for (char ch : b) if (!std::isspace((unsigned char)ch)) compact += ch;
                bool cdfMaxRead = false, named = false, passed = false;
                for (size_t st = 0; st < compact.size();)
                {
                    size_t semi = compact.find(';', st);
                    if (semi == std::string::npos) semi = compact.size();
                    const std::string stmt = compact.substr(st, semi - st);
                    st = semi + 1;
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
            if (get_body("pt_common.glsl", ptc, "neePickStatic", &b))
            {
                std::string compact;
                for (char ch : b) if (!std::isspace((unsigned char)ch)) compact += ch;
                bool uDraw = false, pdfDiv = false;
                for (size_t st = 0; st < compact.size();)
                {
                    size_t semi = compact.find(';', st);
                    if (semi == std::string::npos) semi = compact.size();
                    const std::string stmt = compact.substr(st, semi - st);
                    st = semi + 1;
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
                check(false, "DOOM-0377: pt_common.glsl still defines neePickStatic");
        }

        // ---- DOOM-0378: the packed view depth (DIRECT alpha) tells sprites, the weapon
        // and empty pixels apart. Why: the weapon wrote +1.0 (AO treated it as the
        // nearest occluder), bloom scaled sprites' sector shade as if it were light,
        // and the DIRECT clear left an uncovered pixel reading as a surface 1 unit away.
        {
            auto compact = [](const std::string& in) {
                std::string o;
                for (char ch : in) if (!std::isspace((unsigned char)ch)) o += ch;
                return o;
            };
            auto statements = [](const std::string& c) {
                std::vector<std::string> v;
                size_t st = 0;
                while (st < c.size())
                {
                    size_t semi = c.find(';', st);
                    if (semi == std::string::npos) semi = c.size();
                    v.push_back(c.substr(st, semi - st));
                    st = semi + 1;
                }
                return v;
            };

            // 1. mesh.frag: the weapon's viewZ is a negative tag, and +1.0 is gone.
            {
                const std::string mf = compact(scrape_strip_code(slurp("shaders/mesh.frag")));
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
                const std::string vd = compact(scrape_strip_code(slurp("shaders/formulas/view_depth.glsl")));
                negative = negative && vd.find("constfloatVIEWZ_WEAPON=-0.5;") != std::string::npos;
                check(found, "DOOM-0378: mesh.frag assigns viewZ under the FLAG_PSPRITE test");
                check(found && negative, "DOOM-0378: the weapon overlay writes viewZ=-0.5 (a negative tag), not a positive depth");
                check(mf.find("viewZ=1.0;") == std::string::npos,
                      "DOOM-0378: no `viewZ = 1.0;` remains in mesh.frag");
            }

            // 2 and 3. bloom_extract_raster.comp.
            {
                const std::string bc = compact(scrape_strip_code(slurp("shaders/bloom_extract_raster.comp")));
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
                const std::string rc = compact(scrape_strip_code(slurp("shaders/formulas/scene_recombine.glsl")));
                const std::string vdc = compact(scrape_strip_code(slurp("shaders/formulas/view_depth.glsl")));
                check(rc.find("returnviewZ>VIEWZ_SPRITE_MAX&&viewZ<0.0;") != std::string::npos
                          && vdc.find("constfloatVIEWZ_SPRITE_MAX=-1.0;") != std::string::npos,
                      "DOOM-0378: sceneIsWeapon is the weapon band (-1.0, 0.0)");
            }

            // 4. r_vulkan.cpp: DIRECT clears to the far/sky tag.
            {
                const std::string vc = compact(vk);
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
                    ok = parts.size() == 4 && parts[3] == "100000.0f";
                }
                check(found, "DOOM-0378: found the `clears[1].color = { ... }` initialiser in r_vulkan.cpp");
                check(found && ok, "DOOM-0378: the DIRECT target clears to alpha 100000.0f (far/sky tag), not 1.0f");
            }
        }

        // ---- DOOM-0142: an untextured wall step is filled with the neighbouring
        // sector's flat instead of left as a hole. Why: emit_wall returns on texture
        // "-", so a height step the map left untextured was a hole in Solid and Ultra.
        {
            const std::string mh = scrape_strip_code(slurp("r_mesh.h"));
            // 1. two new texture-slot defines, distinct from the wall slots 0, 1, 2.
            for (const char* nm : { "RB_TEXSLOT_FLOORPIC", "RB_TEXSLOT_CEILPIC" })
            {
                bool found = false, distinct = false;
                const std::string key = std::string("#define ") + nm;
                for (size_t at = 0; (at = mh.find("#", at)) != std::string::npos; at += 1)
                {
                    size_t i = scrape_skipws(mh, at + 1);
                    if (mh.compare(i, 6, "define") != 0) continue;
                    i = scrape_skipws(mh, i + 6);
                    if (mh.compare(i, std::string(nm).size(), nm) != 0 ||
                        scrape_is_ident(mh[i + std::string(nm).size()])) continue;
                    i = scrape_skipws(mh, i + std::string(nm).size());
                    if (i < mh.size() && (std::isdigit((unsigned char)mh[i]) || mh[i] == '-'))
                    {
                        found = true;
                        const long v = std::strtol(mh.c_str() + i, nullptr, 0);
                        distinct = v != 0 && v != 1 && v != 2;
                    }
                    break;
                }
                (void)key;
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
                for (size_t at = 0; (at = b.find("emit_flat_wall", at)) != std::string::npos; at += 14)
                {
                    const size_t end = at + 14;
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

            // 5. emit_wall itself is unchanged: an untextured step is still not drawn as a wall.
            if (get_body("r_mesh.c", mesh, "emit_wall", &b))
            {
                std::string c;
                for (char ch : b) if (!std::isspace((unsigned char)ch)) c += ch;
                check(c.find("texnum<=0") != std::string::npos,
                      "DOOM-0142: emit_wall still returns on texnum <= 0 (the fill is a separate function)");
            }
        }

        // ---- DOOM-0364: the 3D camera takes a ceiling-clamped eye height; Classic's
        // P_CalcHeight keeps id's behaviour. Why: P_CalcHeight's airborne branch sets
        // viewz with no ceiling clamp, letting the camera rise through a low ceiling;
        // Classic keeps that and Solid/Ultra clamp in RenderEyeZ.
        {
            const std::string beRaw = slurp("r_backend.c");
            check(has_include(beRaw, "render_bounds.h"), "DOOM-0364: r_backend.c includes render_bounds.h");
            std::string be;
            for (char ch : scrape_strip_code(beRaw)) if (!std::isspace((unsigned char)ch)) be += ch;
            int reads = 0, wrapped = 0;
            for (size_t at = 0; (at = be.find("p->viewz", at)) != std::string::npos; at += 8)
            {
                if (at > 0 && scrape_is_ident(be[at - 1])) continue;       // not e.g. sp->viewz
                reads++;
            }
            for (size_t at = 0; (at = be.find("RenderEyeZ(p->viewz", at)) != std::string::npos; at += 19)
                wrapped++;
            char msg[200];
            std::snprintf(msg, sizeof msg,
                          "DOOM-0364: every p->viewz in r_backend.c is an argument of RenderEyeZ (reads %d, wrapped %d, need equal and >= 3)",
                          reads, wrapped);
            check(reads >= 3 && reads == wrapped, msg);

            if (get_body("p_user.c", scrape_strip_code(slurp("p_user.c")), "P_CalcHeight", &b))
            {
                std::string c;
                for (char ch : b) if (!std::isspace((unsigned char)ch)) c += ch;
                check(c.find("player->viewz=player->mo->z+player->viewheight;return;") != std::string::npos,
                      "DOOM-0364: P_CalcHeight's airborne branch still sets viewz unclamped (Classic unchanged)");
            }
        }

        // ---- DOOM-0229: the box-filter accumulator is wider than 32 bits.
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
    }

    // ---- DOOM-0093 / DOOM-0240: the 2026-07 hardening guards are still made.
    // Each is a plain comparison inline in a function no test can link, so this
    // holds that the comparison is there and comes before the read it guards.
    {
        const std::string wad = scrape_strip_code(slurp("w_wad.c"));
        if (get_body("w_wad.c", wad, "W_ReadDirectory", &b))
        {
            const std::string q = nows(b);
            const size_t guard = q.find("if(!WadDirFits(");
            const size_t read = q.find("malloc(");
            check(guard != std::string::npos && read != std::string::npos && guard < read &&
                      q.find("I_Error(", guard) < read,
                  "DOOM-0093: W_ReadDirectory refuses a lump directory outside the file before reading it");
        }
        const char* const kWadFns[] = { "W_AddFile", "W_Reload" };
        for (const char* fn : kWadFns)
            if (get_body("w_wad.c", wad, fn, &b))
                check(nows(b).find("W_ReadDirectory(handle,") != std::string::npos,
                      (std::string("DOOM-0093: ") + fn + " reads its lump directory through W_ReadDirectory").c_str());

        const std::string net = scrape_strip_code(slurp("i_net.c"));
        if (get_body("i_net.c", net, "PacketGet", &b))
        {
            const std::string q = nows(b);
            const size_t guard = q.find("if(netbuffer->numtics>BACKUPTICS)");
            const size_t copy = q.find("NetCmdsFromWire(");
            check(guard != std::string::npos && copy != std::string::npos && guard < copy,
                  "DOOM-0093: PacketGet drops a packet declaring more than BACKUPTICS tics before copying them");
            require_call_before(b, "PacketGet", "NetPacketHoldsTics", "NetCmdsFromWire",
                                "DOOM-0093: PacketGet asks NetPacketHoldsTics before copying the tics");
            check(verdict_refuses(b, scrape_call_pos(b, "NetPacketHoldsTics")),
                  "DOOM-0093: PacketGet drops a packet NetPacketHoldsTics refuses");
            check(q.find("NetPacketHoldsTics(received,netbuffer->numtics,(int)offsetof(doomdata_t,cmds),"
                         "(int)sizeof(sw.cmds[0]))") != std::string::npos,
                  "DOOM-0093: NetPacketHoldsTics measures the bytes received against the wire layout");
        }

        // DOOM-0254 / DOOM-0371: the demo header is checked before it is read, and
        // its console-player byte is clamped.
        if (get_body("g_game.c", scrape_strip_code(slurp("g_game.c")), "G_DoPlayDemo", &b))
        {
            require_call_before(b, "G_DoPlayDemo", "DemoHeaderPlayable", "*demo_p++",
                                "DOOM-0254: G_DoPlayDemo checks the demo header before reading it");
            check(verdict_refuses(b, scrape_call_pos(b, "DemoHeaderPlayable")),
                  "DOOM-0254: a demo header DemoHeaderPlayable refuses is not played");
            check(nows(b).find("consoleplayer=DemoConsolePlayer(demobuffer,MAXPLAYERS);") != std::string::npos,
                  "DOOM-0371: the demo's console player comes through DemoConsolePlayer");
        }

        // A PWAD's COLORMAP: the block is sized by ColormapAllocBytes and cleared
        // before the lump is read into it, so a short lump's padding reads as black.
        if (get_body("r_data.c", data, "R_InitColormaps", &b))
        {
            const std::string q = nows(b);
            const size_t size = q.find("length=ColormapAllocBytes(W_LumpLength(lump));"),
                         alloc = q.find("Z_Malloc(length+255,"), clear = q.find("memset(colormaps,0,length);"),
                         read = q.find("W_ReadLump(lump,colormaps);");
            check(size != std::string::npos && alloc != std::string::npos && clear != std::string::npos &&
                      read != std::string::npos && size < alloc && alloc < clear && clear < read,
                  "R_InitColormaps sizes the block by ColormapAllocBytes and clears it before reading COLORMAP");
        }

        const std::string dnet = scrape_strip_code(slurp("d_net.c"));
        if (get_body("d_net.c", dnet, "GetPackets", &b))
        {
            const std::string q = nows(b);
            const size_t guard = q.find("if(netconsole<0||netconsole>=MAXPLAYERS)continue;");
            const size_t use = q.find("NetNodeSpeaksFor(");
            check(guard != std::string::npos && use != std::string::npos && guard < use,
                  "DOOM-0093: GetPackets drops a packet naming a player past MAXPLAYERS before using it");
        }

        const std::string snd = scrape_strip_code(slurp("s_sound.c"));
        if (get_body("s_sound.c", snd, "S_StartSoundAtVolume", &b))
        {
            const std::string q = nows(b);
            const size_t guard = q.find("if(sfx_id<1||sfx_id>=NUMSFX)I_Error(");
            const size_t use = q.find("S_sfx[sfx_id]");
            check(guard != std::string::npos && use != std::string::npos && guard < use,
                  "DOOM-0093: S_StartSoundAtVolume refuses a sound number outside S_sfx before indexing it");
        }

        const std::string dmain = scrape_strip_comments(slurp("d_main.c"));  // keeps the '0' literal
        if (get_body("d_main.c", dmain, "D_ParseStartParms", &b))
        {
            const std::string q = nows(b);
            check(q.find("elseif(p<myargc-2){startepisode=myargv[p+1][0]-'0';") != std::string::npos,
                  "DOOM-0093: -warp's episode/map form reads two arguments only when both are there");
        }
    }

    // ---- DOOM-0665: crafted maps, demos, saves and packets. Each guard below
    // is a pure decision (unit-tested in its own header's test) or a plain
    // check; this holds that the engine makes it, before the read it guards.
    {
        // `a` must appear in `body`, and before the first `b` when b is given.
        auto before = [](const std::string& body, const char* a, const char* b, const char* what) {
            const size_t pa = body.find(a);
            const size_t pb = b ? body.find(b) : std::string::npos;
            check(pa != std::string::npos && (!b || (pb != std::string::npos && pa < pb)), what);
        };

        // The BSP cap carve is a loop, not recursion (stack exhaustion).
        if (get_body("r_mesh.c", mesh, "carve_caps", &b))
            check(scrape_call_pos(b, "carve_caps") == std::string::npos,
                  "DOOM-0665: carve_caps does not call itself");

        // Every software flat reader goes through R_CacheFlat, which asks FlatFits.
        if (get_body("r_data.c", data, "R_CacheFlat", &b))
            require_call_before(b, "R_CacheFlat", "FlatFits", "W_CacheLumpNum",
                                "DOOM-0665: R_CacheFlat asks FlatFits before caching the lump");
        {
            const std::string plane = scrape_strip_code(slurp("r_plane.c"));
            if (get_body("r_plane.c", plane, "R_DrawPlanes", &b))
            {
                check(scrape_call_pos(b, "R_CacheFlat") != std::string::npos,
                      "DOOM-0665: R_DrawPlanes reads its flat through R_CacheFlat");
                check(scrape_call_pos(b, "W_CacheLumpNum") == std::string::npos,
                      "DOOM-0665: R_DrawPlanes caches no lump directly");
            }
            const std::string draw = scrape_strip_code(slurp("r_draw.c"));
            if (get_body("r_draw.c", draw, "R_FillBackScreen", &b))
            {
                check(scrape_call_pos(b, "R_CacheFlat") != std::string::npos,
                      "DOOM-0665: R_FillBackScreen reads its flat through R_CacheFlat");
                check(nows(b).find("W_CacheLumpName(name,") == std::string::npos,
                      "DOOM-0665: R_FillBackScreen caches no flat by name");
            }
            const std::string fin = scrape_strip_code(slurp("f_finale.c"));
            if (get_body("f_finale.c", fin, "F_TextWrite", &b))
            {
                check(scrape_call_pos(b, "R_CacheFlat") != std::string::npos,
                      "DOOM-0665: F_TextWrite reads its flat through R_CacheFlat");
                check(nows(b).find("W_CacheLumpName(finaleflat") == std::string::npos,
                      "DOOM-0665: F_TextWrite caches no flat by name");
            }
        }

        // A sprite replacement outside S_START..S_END is refused.
        {
            const std::string th = scrape_strip_code(slurp("r_things.c"));
            if (get_body("r_things.c", th, "R_InitSpriteDefs", &b))
                require_call_before(b, "R_InitSpriteDefs", "SpriteLumpPick", "R_InstallSpriteLump",
                                    "DOOM-0665: R_InitSpriteDefs bounds the replacement lump");
        }

        // A demo naming a later player but not an earlier one.
        {
            const std::string gg = scrape_strip_code(slurp("g_game.c"));
            if (get_body("g_game.c", gg, "G_CheckSpot", &b))
                before(nows(b), "players[i].mo&&", "players[i].mo->x",
                       "DOOM-0665: G_CheckSpot tests players[i].mo before reading its x");
            if (get_body("g_game.c", gg, "G_DoLoadGame", &b))
            {
                const size_t un = scrape_call_pos(b, "P_UnArchiveThinkers");
                const size_t fb = scrape_call_pos(b, "P_FindBrainTargets");
                check(un != std::string::npos && fb != std::string::npos && un < fb,
                      "DOOM-0665: G_DoLoadGame rebuilds the brain targets after loading the thinkers");
            }
        }

        // Netgame packets.
        {
            const std::string net = scrape_strip_code(slurp("d_net.c"));
            if (get_body("d_net.c", net, "GetPackets", &b))
                require_call_before(b, "GetPackets", "NetNodeSpeaksFor", "NCMD_EXIT",
                                    "DOOM-0665: GetPackets binds the player field to its node before acting on it");
            // NCMD_KILL was for id's external DOS driver; over UDP any peer can set it.
            if (get_body("d_net.c", net, "GetPackets", &b))
                check(scrape_call_pos(b, "I_Error") == std::string::npos,
                      "DOOM-0707: no packet a peer sends can make GetPackets end the game");
            if (get_body("d_net.c", net, "NetUpdate", &b))
                require_call_before(b, "NetUpdate", "NetResendStart", "numtics",
                                    "DOOM-0665: NetUpdate clamps the resend start before counting tics");
        }

        // Save load: the brain target list and the NULL targets it leaves.
        {
            const std::string en = scrape_strip_code(slurp("p_enemy.c"));
            const std::string st = scrape_strip_code(slurp("p_setup.c"));
            if (get_body("p_setup.c", st, "P_SetupLevel", &b))
                check(scrape_call_pos(b, "P_FindBrainTargets") != std::string::npos,
                      "DOOM-0665: P_SetupLevel rebuilds the brain target list");
            if (get_body("p_enemy.c", en, "A_BrainAwake", &b))
                check(scrape_call_pos(b, "P_FindBrainTargets") != std::string::npos,
                      "DOOM-0665: A_BrainAwake uses the shared scan");
            if (get_body("p_enemy.c", en, "A_SpawnFly", &b))
                before(nows(b), "if(!targ)", "targ->x",
                       "DOOM-0665: A_SpawnFly tests its target before reading it");
            for (const char* fn : { "A_FatAttack1", "A_FatAttack2", "A_FatAttack3" })
                if (get_body("p_enemy.c", en, fn, &b))
                    before(nows(b), "if(!actor->target)", "A_FaceTarget",
                           (std::string("DOOM-0665: ") + fn + " tests its target before aiming").c_str());
            const std::string ps = scrape_strip_code(slurp("p_pspr.c"));
            if (get_body("p_pspr.c", ps, "A_BFGSpray", &b))
                before(nows(b), "if(!mo->target)", "P_AimLineAttack",
                       "DOOM-0665: A_BFGSpray tests the shooter before aiming from it");
        }

        // Crafted maps: lowerAndChange's bound, and a door on a busy sector.
        {
            const std::string fl = scrape_strip_code(slurp("p_floor.c"));
            if (get_body("p_floor.c", fl, "EV_DoFloor", &b))
                check(nows(b).find("sec=getSector") == std::string::npos,
                      "DOOM-0665: EV_DoFloor does not move sec, the loop's bound, to a neighbour");
            const std::string dr = scrape_strip_code(slurp("p_doors.c"));
            if (get_body("p_doors.c", dr, "EV_VerticalDoor", &b))
            {
                const std::string c = nows(b);
                before(c, "!=(actionf_p1)T_VerticalDoor)return;", "door=sec->specialdata",
                       "DOOM-0665: EV_VerticalDoor returns on a sector thinker that is not a door, before casting it");
                const size_t sd = c.find("if(sec->specialdata)");
                const size_t spawn = c.find("P_SpawnSectorThinker");
                // The switch's last return, its brace, then the block's own return.
                check(sd != std::string::npos && spawn != std::string::npos &&
                      c.find("return;}return;}", sd) < spawn,
                      "DOOM-0665: EV_VerticalDoor returns on a busy sector instead of spawning a second door");
            }
        }

        // HUD titles go through HU_MapName.
        {
            const std::string hu = nows(scrape_strip_code(slurp("hu_stuff.c")));
            int n = 0;
            for (size_t at = 0; (at = hu.find("#defineHU_TITLE", at)) != std::string::npos; at++)
            {
                const size_t eol = hu.find("#define", at + 1);
                if (hu.substr(at, eol - at).find("HU_MapName(") != std::string::npos) n++;
            }
            check_eq_int(n, 4, "DOOM-0665: all four HU_TITLE macros read through HU_MapName");
        }
    }

    // DOOM-0672 (full-review batch 9): gameplay fixes, id's 1997 slips among
    // them. Each names the text that was wrong; the playsim needs a whole level
    // to run, so these read the fixed source.
    {
        std::string b;
        // `fn` in `file` contains `want` (whitespace ignored) -- or, when
        // `absent`, does not.
        auto body_has = [&](const char* file, const char* fn, const char* want,
                            bool absent, const char* what) {
            if (get_body(file, scrape_strip_code(slurp(file)), fn, &b))
                check((nows(b).find(want) == std::string::npos) == absent, what);
        };
        body_has("p_sight.c", "P_DivlineSide", "if(y==node->y)return2;", false,
                 "DOOM-0672: P_DivlineSide's horizontal case compares y, not x, with node->y");
        body_has("p_enemy.c", "A_VileTarget",
                 "P_SpawnMobj(actor->target->x,actor->target->y,", false,
                 "DOOM-0672: A_VileTarget spawns the fire at the target's y");
        body_has("p_enemy.c", "A_BrainExplode", "z=128*FRACUNIT+", false,
                 "DOOM-0672: A_BrainExplode's base height is 128 map units, not 128/65536");
        body_has("p_enemy.c", "A_PainShootSkull", "if(count>=20)return;", false,
                 "DOOM-0672: a pain elemental stops at 20 lost souls");
        body_has("p_enemy.c", "A_KeenDie", "line_tjunk={0};", false,
                 "DOOM-0672: A_KeenDie's line is zeroed");
        body_has("p_enemy.c", "P_BossDeathSpecial", "line_tjunk={0};", false,
                 "DOOM-0672: the boss-death line (P_BossDeathSpecial) is zeroed");
        body_has("p_enemy.c", "P_RecursiveSound", "P_RecursiveSound(", true,
                 "DOOM-0672: the sound flood does not recurse (stack depth on a crafted map)");
        for (const char* f : { "p_enemy.c", "p_mobj.c", "p_map.c", "p_pspr.c" })
            check(nows(scrape_strip_code(slurp(f))).find("P_Random()-P_Random()") == std::string::npos,
                  (std::string("DOOM-0672: ") + f + " draws P_Random pairs through P_SubRandom").c_str());
        body_has("m_random.c", "P_SubRandom", "intr=P_Random();returnr-P_Random();", false,
                 "DOOM-0672: P_SubRandom takes the left draw first");
        body_has("p_spec.c", "P_SpawnSpecials", "i<myargc-1", false,
                 "DOOM-0672: -timer reads its operand only when one follows");
        body_has("p_ceilng.c", "EV_DoCeiling", "if(!P_AddActiveCeiling(ceiling))rtn=0;", false,
                 "DOOM-0672: a declined ceiling does not count as activated");
        body_has("p_switch.c", "P_ChangeSwitchTexture", "buttonlist->soundorg", true,
                 "DOOM-0672: a switch sound plays from its own line, not buttonlist[0]");
        body_has("p_switch.c", "P_ChangeSwitchTexture", "soundorg=(mobj_t*)&line->frontsector->soundorg;", false,
                 "DOOM-0672: the switch sound origin is the line's own front sector");
        body_has("p_switch.c", "P_InitSwitchList", "gamemode==retail", false,
                 "DOOM-0672: The Ultimate DOOM loads the episode 2 switches");
        body_has("p_lights.c", "EV_LightTurnOn", "if(!level)", false,
                 "DOOM-0672: each tagged sector searches its own light level");
        body_has("p_doors.c", "P_SpawnDoorCloseIn30", "door->topheight=sec->ceilingheight;", false,
                 "DOOM-0672: the 30-second door knows its open height");
        body_has("p_floor.c", "EV_DoFloor", "default:sec->specialdata=NULL;P_RemoveThinker", false,
                 "DOOM-0672: EV_DoFloor undoes the spawn for a type it has no case for");
        body_has("p_setup.c", "P_LoadThings", "switch(SHORT(mt->type))", false,
                 "DOOM-0672: P_LoadThings swaps the thing type before filtering it");
        body_has("p_setup.c", "P_LoadLineDefs", "ld->flags&=~ML_TWOSIDED;", false,
                 "DOOM-0523: a line with no back sidedef loses ML_TWOSIDED");
        body_has("p_saveg.c", "P_UnArchiveWorld",
                 "if(li->sidenum[1]==-1)li->flags&=~ML_TWOSIDED;", false,
                 "DOOM-0523: a loaded save cannot put ML_TWOSIDED back on such a line");
        check(nows(scrape_strip_code(slurp("bot_play.c"))).find("staticintparent_line[") != std::string::npos,
              "DOOM-0672: the bot's parent_line holds line indices above 32767");
        const std::string mu = nows(scrape_strip_code(slurp("p_maputl.c")));
        check(mu.find("intercepts[MAXINTERCEPTS]") == std::string::npos,
              "DOOM-0522: the intercept list is not a fixed array");
        body_has("p_maputl.c", "P_NewIntercept", "if(!P_InterceptRoom())returnNULL;", false,
                 "DOOM-0522: a new intercept grows the list");
        body_has("p_maputl.c", "PIT_AddLineIntercepts", "in=P_NewIntercept(", false,
                 "DOOM-0522: line intercepts go through P_NewIntercept");
        body_has("p_maputl.c", "PIT_AddThingIntercepts", "in=P_NewIntercept(", false,
                 "DOOM-0522: thing intercepts go through P_NewIntercept");
    }

    // DOOM-0673 (full-review batch 10): software-renderer and video-output fixes.
    {
        std::string b;
        auto body_has = [&](const char* file, const char* fn, const char* want,
                            bool absent, const char* what) {
            if (get_body(file, scrape_strip_code(slurp(file)), fn, &b))
                check((nows(b).find(want) == std::string::npos) == absent, what);
        };
        const std::string rd = nows(scrape_strip_code(slurp("r_data.c")));
        check(rd.find("int**texturecolumnlump;") != std::string::npos
              && rd.find("short*collump") == std::string::npos,
              "DOOM-0673: texture column lump numbers are int, so lumps past 32767 stay positive");
        body_has("r_data.c", "R_InitTextures", "texture->width*sizeof(**texturecolumnlump)", false,
                 "DOOM-0673: the column lump table is sized by its element");
        body_has("v_video.c", "V_CopyRect", "ORIGHEIGHT", true,
                 "DOOM-0673: V_CopyRect bounds rows by each buffer's own height");
        body_has("v_video.c", "V_CopyRect", "slh=bufferheight[srcscrn]/sf;dlh=bufferheight[destscrn]/df;", false,
                 "DOOM-0673: V_CopyRect reads both buffers' heights");
        for (const char* fn : { "R_DrawSpan", "R_DrawSpanLow" })
            body_has("r_draw.c", fn, "(unsigned)ds_y>=SCREENHEIGHT", false,
                     (std::string("DOOM-0673: ") + fn + " refuses the row past the bottom").c_str());
        check(nows(scrape_strip_code(slurp("i_video.c"))).find("!key->repeat&&!menuactive&&!chat_on") != std::string::npos,
              "DOOM-0673: debug keys are dead while the menu or chat takes keys");
        for (const char* k : { "f", "BACKQUOTE", "BACKSLASH", "RIGHTBRACKET", "LEFTBRACKET",
                               "QUOTE", "SEMICOLON", "SLASH" })
            body_has("i_video.c", "I_HandleDebugKey",
                     (std::string("sdlevent->key.keysym.sym==SDLK_") + k + "&&I_HotkeyLive(&sdlevent->key)").c_str(),
                     false, (std::string("DOOM-0673: the SDLK_") + k + " debug key asks I_HotkeyLive").c_str());
        body_has("i_video.c", "I_HandleDebugKey", "lightlab&&I_HotkeyLive(&sdlevent->key)", false,
                 "DOOM-0673: the light-lab number keys ask I_HotkeyLive");
        body_has("i_video.c", "I_GetEvent", "if(I_HandleDebugKey(sdlevent))break;", false,
                 "DOOM-0673: a key press goes to the debug keys before the game");
    }

    // DOOM-0674 (full-review batch 11): game-loop, netgame and startup fixes.
    {
        std::string b;
        auto body_has = [&](const char* file, const char* fn, const char* want,
                            bool absent, const char* what, bool keep_literals = false) {
            const std::string raw = slurp(file);
            const std::string src = keep_literals ? scrape_strip_comments(raw) : scrape_strip_code(raw);
            if (get_body(file, src, fn, &b))
                check((nows(b).find(want) == std::string::npos) == absent, what);
        };
        auto in_order = [&](const char* file, const char* fn, const char* first,
                            const char* second, const char* what) {
            if (!get_body(file, scrape_strip_code(slurp(file)), fn, &b)) return;
            const std::string n = nows(b);
            const size_t a = n.find(first), z = n.find(second);
            check(a != std::string::npos && z != std::string::npos && a < z, what);
        };

        body_has("d_net.c", "NetbufferSize", "offsetof(doomdata_t,cmds)", false,
                 "DOOM-0674: NetbufferSize measures with offsetof");
        body_has("d_net.c", "NetbufferSize", "(doomdata_t*)0", true,
                 "DOOM-0674: NetbufferSize takes no member address through a null pointer");
        in_order("d_net.c", "D_QuitNetGame", "HSendPacket(", "fclose(debugfile);debugfile=NULL;",
                 "DOOM-0674: D_QuitNetGame closes the debug file after the packets it logs, and forgets it");

        body_has("g_game.c", "G_CheckDemoStatus", "written=M_WriteFile(", false,
                 "DOOM-0674: a recorded demo's write result is kept");
        body_has("g_game.c", "G_CheckDemoStatus", "if(!written)", false,
                 "DOOM-0674: a failed demo write is reported as a failure");
        body_has("g_game.c", "G_Ticker", "if(slot>=SAVEGAME_SLOTS)", false,
                 "DOOM-0674: a net save request names one of the menu's slots");
        body_has("g_game.c", "G_DoPlayDemo", "DemoVersionAccepted(", false,
                 "DOOM-0503: an asked-for demo may be id's version 109");

        in_order("d_main.c", "IdentifyVersion", "char*doomwaddir", "#ifdefNORMALUNIX",
                 "DOOM-0674: doomwaddir is set on every build, since the no-IWAD message names it");
        body_has("d_main.c", "FindResponseFile", "(unsignedchar)infile[k]>''", false,
                 "DOOM-0674: a response-file token runs over every byte above a space", true);
        body_has("d_main.c", "FindResponseFile", "'z'", true,
                 "DOOM-0674: a response file no longer splits on bytes past 'z'", true);
        check(nows(scrape_strip_code(slurp("d_main.c"))).find("setbuf(stdout,NULL)") == std::string::npos,
              "DOOM-0674: d_main.c keeps i_main's line-buffered stdout");
        body_has("d_main.c", "D_ParseStartParms", "bootsmoke_tics<=0)I_Error(", false,
                 "DOOM-0674: -bootsmoke refuses a count it would replace with 105");
        body_has("d_main.c", "D_CheckModifiedGame", "\"e3m1\",\"e3m2\",\"e3m3\"", false,
                 "DOOM-0674: the registered-IWAD check asks for e3m2", true);

        // DOOM-0449: the two startup ordering rules, held by the call order.
        in_order("d_main.c", "D_DoomMain", "D_ParseGameFlags(", "D_InitSubsystems(",
                 "DOOM-0449: the flags are read before D_InitSubsystems");
        body_has("d_main.c", "D_ParseGameFlags", "M_CheckParm(\"-nosound\")", false,
                 "DOOM-0449: -nosound is one of the flags read before init", true);
        body_has("d_main.c", "D_InitSubsystems", "I_Init()", false,
                 "DOOM-0449: I_Init, which opens the audio device, is called from D_InitSubsystems");
        in_order("d_main.c", "D_LoadSettingsAndWads", "M_LoadDefaults(", "I_InitWidescreen(",
                 "DOOM-0449: the settings load before I_InitWidescreen reads the widescreen choice");
        in_order("d_main.c", "D_RelaunchWithIwad", "D_LedgerFinish(", "execv(",
                 "DOOM-0674: the Linux relaunch closes the frame ledger first");
        in_order("d_main.c", "D_RelaunchWithIwad", "D_QuitNetGame(", "execv(",
                 "DOOM-0674: the Linux relaunch leaves the net game first");

        body_has("i_net.c", "UDPsocket", "SOCK_DGRAM|SOCK_CLOEXEC", false,
                 "DOOM-0674: the sockets close across the relaunch's exec");
        body_has("i_net.c", "BindToLocalPort", "address.sin_port=htons(port)", false,
                 "DOOM-0674: BindToLocalPort takes a port in host order");
        body_has("i_net.c", "PacketGet", "*(int*)&sw", true,
                 "DOOM-0674: the first-packet print reads only bytes that arrived");
        body_has("i_net.c", "I_InitNetwork", "ticdup=atoi(myargv[i+1])", false,
                 "DOOM-0674: -dup reads the whole number");
        body_has("i_net.c", "I_InitNetwork", "DOOMPORT<1||DOOMPORT>65535", false,
                 "DOOM-0674: -port refuses a number no port has");
        body_has("i_net.c", "I_InitNetwork", "s_addr==INADDR_NONE", false,
                 "DOOM-0674: a host address inet_addr cannot read is refused");
        body_has("i_net.c", "I_InitNetwork", "*(int*)hostentry", true,
                 "DOOM-0674: a looked-up address is copied, not read through an int");
        body_has("i_net.c", "I_InitNetwork", "FIONBIO,&nonblock)!=0", false,
                 "DOOM-0674: a socket that cannot be made non-blocking is an error");
        body_has("i_net.c", "I_InitNetwork", "BindToLocalPort(insocket,DOOMPORT)", false,
                 "DOOM-0674: the caller passes the port in host order");

        body_has("d_ledger.c", "D_LedgerInit", "ledger_frames<0)I_Error(", false,
                 "DOOM-0674: -frameledger-frames refuses a negative count");
        body_has("d_ledger.c", "D_LedgerOpen", "if(!utc||!strftime(", false,
                 "DOOM-0608: the ledger checks gmtime and strftime before using the stamp");
        in_order("run_ledger.c", "RL_Finish", "fwrite(rl.header", "fled_close(",
                 "DOOM-0662: the finished header is written before the close line");
    }

    // DOOM-0675 (full-review batch 12): config, save, WAD and sound fixes.
    {
        std::string b;
        auto body_has = [&](const char* file, const char* fn, const char* want,
                            bool absent, const char* what) {
            const std::string src = scrape_strip_code(slurp(file));
            if (get_body(file, src, fn, &b))
                check((nows(b).find(want) == std::string::npos) == absent, what);
        };
        auto in_order = [&](const char* file, const char* fn, const char* first,
                            const char* second, const char* what) {
            if (!get_body(file, scrape_strip_code(slurp(file)), fn, &b)) return;
            const std::string n = nows(b);
            const size_t a = n.find(first), z = n.find(second);
            check(a != std::string::npos && z != std::string::npos && a < z, what);
        };

        body_has("config_bounds.h", "ConfigSetDefault", "ConfigUnquote(strparm)", false,
                 "DOOM-0675: a string default strips a closing quote only when it has one");
        body_has("config_bounds.h", "ConfigSetDefault", "strparm[len-1]=0", true,
                 "DOOM-0675: a string default no longer drops its last character blind");
        body_has("m_misc.c", "M_LoadDefaults", "M_SetDefault(def,strparm)", false,
                 "DOOM-0675: each config line goes through M_SetDefault");
        body_has("m_misc.c", "M_CreateTemp", "O_EXCL", false,
                 "DOOM-0675: the temp file is created, never opened through what is there");
        body_has("m_misc.c", "M_CreateTemp", "O_NOFOLLOW", false,
                 "DOOM-0675: the temp file is not opened through a symlink");
        in_order("m_misc.c", "M_CreateTemp", "remove(tmpfile)", "open(tmpfile",
                 "DOOM-0675: a leftover temp file is removed before the exclusive create");
        for (const char* fn : { "M_WriteFileAtomic", "M_SaveDefaults" })
            body_has("m_misc.c", fn, "M_CreateTemp(tmpfile)", false,
                     (std::string("DOOM-0675: ") + fn + " creates its temp file through M_CreateTemp").c_str());
        body_has("m_misc.c", "M_ReadFile", "fileinfo.st_size>INT_MAX", false,
                 "DOOM-0675: M_ReadFile refuses a file whose size an int cannot hold");
        in_order("m_misc.c", "M_ScreenShot", "memcpy(palette,", "WritePCXfile(",
                 "DOOM-0675: the screenshot copies PLAYPAL before WritePCXfile allocates");
        body_has("m_misc.c", "M_ScreenShot", "if(WritePCXfile(", false,
                 "DOOM-0675: the screenshot message follows the write's result");
        body_has("m_misc.c", "WritePCXfile", "ok=M_WriteNewFile(", false,
                 "DOOM-0675: WritePCXfile keeps the write's result (M_WriteNewFile since DOOM-0755)");

        for (const char* t : { "mobj_t", "player_t", "ceiling_t", "vldoor_t", "floormove_t",
                               "plat_t", "lightflash_t", "strobe_t", "glow_t" })
            body_has("g_game.c", "G_SaveSignature", (std::string("sizeof(") + t + ")").c_str(), false,
                     (std::string("DOOM-0675: the save signature measures ") + t).c_str());
        body_has("g_game.c", "G_SaveSignature", "sizeof(sector_t)", true,
                 "DOOM-0675: the save signature leaves out sector_t, which is archived field by field");
        body_has("g_game.c", "G_DoLoadGame", "G_SaveSignature(scheck)", false,
                 "DOOM-0675: the load path asks the one signature function");
        body_has("g_game.c", "G_DoSaveGame", "G_SaveSignature((char*)save_p)", false,
                 "DOOM-0675: the save path asks the one signature function");
        body_has("g_game.c", "G_DoLoadGame", "P_SaveNeed(SAVESTRINGSIZE", true,
                 "DOOM-0675: a save too short for its header is refused, not I_Error'd");
        body_has("g_game.c", "G_DoLoadGame", "P_SaveNeed(3+MAXPLAYERS", true,
                 "DOOM-0675: a save too short for its skill and player bytes is refused too");
        in_order("g_game.c", "G_DoLoadGame", "if(length<SAVE_HEADER_SIZE)", "strncmp(",
                 "DOOM-0675: the header length is checked before the version is read");

        body_has("p_saveg.c", "P_ArchiveSpecials", "activeplats[i]==(plat_t*)th", false,
                 "DOOM-0675: a platform in stasis is archived");
        body_has("p_saveg.c", "P_UnArchiveThinkers", "mobj->sprite=mobj->state->sprite", false,
                 "DOOM-0675: a loaded mobj's sprite comes from its checked state");
        body_has("p_saveg.c", "P_UnArchiveThinkers", "mobj->frame=mobj->state->frame", false,
                 "DOOM-0675: a loaded mobj's frame comes from its checked state");

        {
            const std::string w = scrape_strip_code(slurp("w_wad.c"));
            const std::string h = scrape_strip_code(slurp("w_wad.h"));
            check(whole_tok(w, "W_Profile") == std::string::npos
                      && whole_tok(h, "W_Profile") == std::string::npos,
                  "DOOM-0675: the dead W_Profile, which read past its table, is gone");
        }
        in_order("w_wad.c", "W_AddFile", "read(handle,&header", "reloadname=filename",
                 "DOOM-0675: only a WAD can register as the ~ reload file");

        body_has("i_sound.c", "I_InitSound", "I_Error(", true,
                 "DOOM-0675: a failed SDL audio init leaves the game running silent");
        body_has("s_sound.c", "S_ChangeMusic", "I_Error(", true,
                 "DOOM-0675: a music number with no song is not fatal");
        body_has("s_sound.c", "S_StartMusicInfo", "W_GetNumForName(", true,
                 "DOOM-0675: a missing music lump is not fatal");
        body_has("s_sound.c", "S_StartMusicInfo", "if(!music->handle)", false,
                 "DOOM-0675: a song that cannot be registered is not retried");
        body_has("s_sound.c", "S_StartSoundAtVolume", "if(!sfx->data&&!warned_uncached)", false,
                 "DOOM-0675: the not-pre-cached warning is printed once");
        body_has("i_system.c", "I_WaitVBL", "usleep(", true,
                 "DOOM-0675: I_WaitVBL does not hand usleep a second or more");
        body_has("i_system.c", "I_Sleep", "usleep(ms*1000)", true,
                 "DOOM-0675: I_Sleep does not hand usleep a second or more");
        body_has("i_system.c", "I_Sleep", "if(ms>=1000)sleep(ms/1000);usleep((ms%1000)*1000);", false,
                 "DOOM-0675: I_Sleep sleeps whole seconds and hands usleep only the rest");
    }

    // DOOM-0676 (full-review batch 13): menu, HUD, automap and intermission fixes.
    {
        std::string b;
        auto body_has = [&](const char* file, const char* fn, const char* want,
                            bool absent, const char* what) {
            const std::string src = scrape_strip_code(slurp(file));
            if (get_body(file, src, fn, &b))
                check((nows(b).find(want) == std::string::npos) == absent, what);
        };
        auto in_order = [&](const char* file, const char* fn, const char* first,
                            const char* second, const char* what) {
            if (!get_body(file, scrape_strip_code(slurp(file)), fn, &b)) return;
            const std::string n = nows(b);
            const size_t a = n.find(first), z = n.find(second);
            check(a != std::string::npos && z != std::string::npos && a < z, what);
        };

        in_order("f_wipe.c", "wipe_initMelt", "meltcols=width/2", "Z_Malloc(meltcols*sizeof(int)",
                 "DOOM-0676: the melt allocates one entry per moving column");
        body_has("f_wipe.c", "wipe_initMelt", "i<width;", true,
                 "DOOM-0676: the melt fills only the columns it moves");

        body_has("m_menu.c", "M_DrawClassicMenu", "UI_ToDisplayX(vx", false,
                 "DOOM-0676: the Game Select skull maps through the widescreen offset");
        body_has("m_menu.c", "M_DrawClassicMenu", "vx*dW/ORIGWIDTH", true,
                 "DOOM-0676: the Game Select skull no longer scales 320 to the display blind");
        body_has("m_menu.c", "M_DrawCrispMenu", "UI_FromDisplayX(colX", false,
                 "DOOM-0676: the fallback skull maps back through the widescreen offset");
        body_has("am_map.c", "AM_drawMarks", "V_DrawPatchAbs(", false,
                 "DOOM-0676: automap marks draw in the frame's own space");
        body_has("am_map.c", "AM_drawMarks", "V_DrawPatch(", true,
                 "DOOM-0676: automap marks are not re-centred as 320-wide UI art");

        body_has("wi_stuff.c", "WI_loadData", "if(lnames)WI_unloadData();", false,
                 "DOOM-0676: an intermission left without WI_End is unloaded before the next loads");
        body_has("wi_stuff.c", "WI_unloadData", "lnames=NULL", false,
                 "DOOM-0676: WI_unloadData records that nothing is loaded");
        body_has("r_draw.c", "R_DrawColumnLow", "dc_x<<=1", true,
                 "DOOM-0727: the low-detail drawer doubles a local x, not the shared dc_x");
        body_has("r_draw.c", "R_DrawColumnLow", "constintx=dc_x<<1;", false,
                 "DOOM-0727: the low-detail drawer's x is a local copy of dc_x doubled");
        body_has("wi_stuff.c", "WI_Drawer", "if(!lnames)return;", false,
                 "DOOM-0740: the intermission is not drawn after WI_End unloaded its pictures");
        body_has("r_backend.c", "RB_Init", "if(rendermode==RB_CLASSIC&&(M_CheckParm(", false,
                 "DOOM-0747: the headless ray-traced checks stop at once under Classic");
        body_has("p_mobj.c", "P_XYMovement", "(bothSigns&&(xmove<-MAXMOVE/2||ymove<-MAXMOVE/2))", false,
                 "DOOM-0726: play splits a fast move west or south too; demos keep the 1997 rule");
        if (get_body("p_switch.c", scrape_strip_code(slurp("p_switch.c")), "P_ChangeSwitchTexture", &b))
        {
            const std::string c = nows(b);
            const size_t exit11 = c.find("line->special==11?sfx_swtchx");
            const size_t clear = c.find("line->special=0;");
            check(exit11 != std::string::npos && clear != std::string::npos && exit11 < clear,
                  "DOOM-0730: the exit switch is recognised before its special is cleared");
        }
        body_has("p_setup.c", "P_LoadThings", "if(spawn==false)continue;", false,
                 "DOOM-0738: a DOOM II monster on a DOOM 1 game skips only itself");
        body_has("st_stuff.c", "ST_createWidgets", "ammo[weaponinfo[", true,
                 "DOOM-0741: the ready-ammo widget starts on ST_readyAmmo, never past ammo[]");
        body_has("r_things.c", "R_DrawMaskedColumn", "if(frac0<0)dc_texturemid-=(fixed_t)frac0;", false,
                 "DOOM-0742: a post's first row never starts above texel 0");
        body_has("r_data.c", "R_GenerateLookup", "if(patches_on_column[x]<2)patches_on_column[x]++;", false,
                 "DOOM-0729: the per-column patch count stops at 2, so it cannot wrap");
        body_has("wi_stuff.c", "WI_unloadData", "wbs->epsd", true,
                 "DOOM-0676: WI_unloadData frees the episode it loaded, not the current one");
        body_has("wi_stuff.c", "WI_drawShowNextLoc", "WI_drawOnLnode(i,&splat,1)", false,
                 "DOOM-0676: the splat is passed as one picture, not two");
        body_has("wi_stuff.c", "WI_drawShowNextLoc", "WI_drawOnLnode(wbs->next,yah,2)", false,
                 "DOOM-0676: the you-are-here pair is passed as two pictures");

        body_has("hu_stuff.c", "HU_ReceiveChat", "unsignedcharc;", false,
                 "DOOM-0676: a chat byte at or above 0x80 is not read as a destination");

        in_order("m_menu.c", "M_MenuKey", "cd->syncRows()", "caseKEY_DOWNARROW:",
                 "DOOM-0676: hidden rows are brought up to date before a key moves the cursor");
        {
            std::string r;
            if (get_body("m_menu.c", scrape_strip_code(slurp("m_menu.c")), "M_MenuKey", &r))
            {
                const std::string n = nows(r), k = "menuitems[i].status!=-1&&currentMenu->menuitems[i].alphaKey==ch";
                const size_t a = n.find(k);
                check(a != std::string::npos && n.find(k, a + 1) != std::string::npos,
                      "DOOM-0676: both jump-key searches skip hidden rows and spacers");
            }
        }
        {
            std::string m;
            for (const char* f : { "m_menu.c", "m_menu_game.c", "m_menu_video.c", "m_menu_dev.c" })
                m += nows(scrape_strip_code(slurp(f)));
            for (const char* e : { "main_end+1<=MAXCRISPROWS", "ep_end<=MAXCRISPROWS",
                                   "newg_end<=MAXCRISPROWS", "opt_end+1<=MAXCRISPROWS",
                                   "sound_end<=MAXCRISPROWS", "vid_end<=MAXCRISPROWS",
                                   "rm_end<=MAXCRISPROWS" })
                check(m.find(e) != std::string::npos,
                      (std::string("DOOM-0676: the build refuses a crisp menu longer than its row cap: ") + e).c_str());
        }

        body_has("m_cheat.c", "cht_GetParam", "while(*(p++)!=1);", true,
                 "DOOM-0676: the parameter-marker walk is bounded by the end marker");
        body_has("m_cheat.c", "cht_GetParam", "while(*p!=1&&*p!=0xff)p++;", false,
                 "DOOM-0676: the marker walk stops at the 0xff end");
        body_has("m_cheat.c", "cht_GetParam", "while(*p!=0xff&&*p&&n<size-1)", false,
                 "DOOM-0676: the parameter copy stops at the end marker and the buffer size");
        body_has("st_stuff.c", "ST_Responder", "cht_GetParam(&cheat_mus,buf,sizeofbuf)", false,
                 "DOOM-0676: idmus hands cht_GetParam its buffer size");
        body_has("st_stuff.c", "ST_Responder", "cht_GetParam(&cheat_clev,buf,sizeofbuf)", false,
                 "DOOM-0676: idclev hands cht_GetParam its buffer size");
    }

    return check_summary("bounds_wiring");
}
