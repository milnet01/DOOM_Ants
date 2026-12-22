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
// ensure_sprite_sizes still call PatchHasHeader.
//
// A call whose result is discarded is caught too: verdict_refuses holds that
// each reader's bounds call is the negated test of an if whose branch refuses
// (INV-3 (F-C) holds the same for LevelBspIsTree's I_Error). The unit tests hold the
// decision; this holds that the decision is consulted and obeyed.
//
// It also holds DOOM-0432's wiring clauses (INV-3, INV-4's wiring half, INV-6
// to INV-10): every patch reader asks W_PatchOk / W_PatchLumpOk before it
// follows columnofs. Their labels begin "DOOM-0432 INV-n". And the inline
// hardening guards of DOOM-0093 / DOOM-0240 and DOOM-0665's crafted-input
// guards: each comparison comes before the read it guards.
//
// The single fixes' wiring is in fix_wiring_test.cpp, the full-review batches'
// in review_wiring_test.cpp.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include "wiring_util.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <regex>
#include <string>
#include <vector>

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
    if (get_body("r_mesh.c", mesh, "ensure_sprite_sizes", &b))
        // It reads the height through tile_size (the atlas clamp, checked above).
        require_call_before(b, "ensure_sprite_sizes", "PatchHasHeader", "tile_size",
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

        // ---- INV-6: the three texture readers use no words of their own (that each
        // asks through R_TexPatchOk is INV-3's reader_asks above).
        for (const char* fn : { "R_GenerateLookup", "R_GenerateComposite", "R_RenderTextureToAtlas" })
        {
            std::string fb;
            const bool ok = scrape_body_of(data, fn, &fb);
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
                before(c, "!=(actionf_p1)T_VerticalDoor)return;", "door=(vldoor_t*)sec->specialdata",
                       "DOOM-0665: EV_VerticalDoor returns on a sector thinker that is not a door, before casting it");
                const size_t sd = c.find("if(sec->specialdata)");
                const size_t spawn = c.find("P_SpawnSectorThinker");
                // The switch's last return, its brace, then the block's own
                // return, which demos skip to keep id's second door.
                check(sd != std::string::npos && spawn != std::string::npos &&
                      c.find("return;}if(!DEMO_KEEPS_1997_RULES)return;}", sd) < spawn,
                      "DOOM-0665: EV_VerticalDoor returns on a busy sector in normal play instead of spawning a second door");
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

    return check_summary("bounds_wiring");
}
