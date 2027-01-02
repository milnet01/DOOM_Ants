// surface_derive_test.cpp — DOOM-0273 B1: the load-time surface-map derive.
//
// Locks surf::derive and surf::family_roughness (surface_derive.h) with no WAD or
// GPU:
//
//   INV-1  The height and normal equal scripts/pbr_derive.py's for the same texture,
//          within one step of 8-bit rounding.
//   INV-2  family_roughness matches pbr_derive.py's _FAMILY: longest prefix wins,
//          0.70 when nothing matches, and a prefix matches only at the start.
//   INV-3  Liquids, the sky flat, light textures (by exact name) and a texture with
//          a transparent texel get a flat map: every texel normal (0, 0, 1) and
//          height 255.
//   INV-4  (traced half) In pathtrace.comp's surface-map branch the paletted colour
//          is read at the UV surfParallaxUV returned, not at the raw hit UV.
//   INV-4  (raster half) mesh.frag reads the paletted colour at surfOffsetUV's UV.
//   INV-5  (surface_detail 0 changes no frame) has no check here: it compares
//          rendered frames, so the spec holds it by manual capture.
//   INV-6  Every surf helper call in pathtrace.comp sits where usePBR is 0, so an HD
//          material never gets the derived map on top of its own.
//   INV-7  In mesh.frag the derived normal (shadeN) is read only by the flashlight's
//          facing term, the point lights' ndl term, DOOM-0103's highlight (ndh, one
//          in each block) and a liquid's reflectance (ndv, DOOM-0538), and every surf call sits inside #ifndef SINGLE_TARGET, so the
//          weapon overlay build has none.
// INV-4, INV-6 and INV-7 scrape the shader source by name, never by line position.
//
// Build/run: `make test` (from linuxdoom-1.10/).
#include "../surface_derive.h"
#include "check_util.h"
#include "scrape_util.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

#ifndef DOOM_TESTS_ROOT
#error "DOOM_TESTS_ROOT must be defined (the Makefile passes it)"
#endif

static const int W = 8, H = 8;

// The synthetic texture INV-1's reference values were made from. Keep it in step
// with the generator command below.
static std::vector<uint8_t> synthetic_rgb()
{
    std::vector<uint8_t> rgb;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            rgb.push_back((uint8_t)((x * 37 + y * 91) % 256));
            rgb.push_back((uint8_t)((x * x * 13 + y * 29) % 256));
            rgb.push_back((uint8_t)((x * y * 53 + 17) % 256));
        }
    return rgb;
}

// Generated once by pbr_derive.py at surf::kNormalStrength (4.0), from scripts/:
//   python3 -I -c 'import sys; sys.path.insert(0,"."); import pbr_derive as p
//   rgb=bytearray()
//   for y in range(8):
//     for x in range(8): rgb += bytes([(x*37+y*91)%256,(x*x*13+y*29)%256,(x*y*53+17)%256])
//   hb,_=p.derive_height(rgb,8,8); nb,_=p.derive_normal(rgb,8,8,strength=4.0)
//   print(list(hb)); print([nb[i*3] for i in range(64)]); print([nb[i*3+1] for i in range(64)])'
static const int kRefHeight[64] = {
    2, 21, 55, 104, 168, 98, 193, 76, 46, 71, 111, 166, 237, 66, 168, 134,
    90, 121, 91, 123, 49, 112, 69, 191, 58, 95, 118, 185, 88, 157, 120, 143,
    102, 145, 174, 218, 51, 126, 65, 200, 147, 166, 125, 25, 90, 171, 117, 78,
    114, 140, 181, 87, 129, 216, 91, 59, 158, 190, 237, 120, 121, 35, 143, 87 };
static const int kRefNx[64] = {
    156, 69, 64, 11, 195, 127, 68, 254, 196, 66, 25, 4, 218, 177, 23, 242,
    248, 25, 11, 114, 205, 125, 5, 243, 246, 29, 44, 206, 226, 24, 15, 215,
    170, 52, 39, 216, 178, 28, 73, 67, 22, 22, 240, 228, 9, 115, 252, 73,
    4, 36, 213, 204, 3, 143, 250, 34, 54, 64, 165, 242, 201, 96, 195, 242 };
static const int kRefNy[64] = {
    249, 240, 236, 88, 22, 6, 27, 126, 21, 18, 56, 145, 213, 240, 193, 74,
    100, 73, 93, 235, 224, 157, 125, 142, 97, 54, 34, 30, 57, 99, 112, 92,
    14, 28, 198, 217, 234, 97, 204, 191, 191, 118, 180, 201, 86, 4, 127, 239,
    108, 44, 35, 27, 119, 249, 153, 70, 230, 237, 248, 164, 164, 231, 36, 107 };

// FNV-1a, 64-bit: a fingerprint of the Python INV-1's tables were generated from.
static uint64_t fnv1a(const std::string& s)
{
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}

// The source of a top-level Python definition starting at `head` ("def derive_normal(",
// "_LUM ="): up to the next line that starts in column 0. Empty when it is missing.
static std::string py_top_level(const std::string& py, const std::string& head)
{
    const size_t at = py.find("\n" + head);
    if (at == std::string::npos) return std::string();
    size_t end = at + 1;
    for (;;) {
        end = py.find('\n', end);
        if (end == std::string::npos || end + 1 >= py.size()) return py.substr(at + 1);
        const char c = py[end + 1];
        if (c != ' ' && c != '\t' && c != '\n') return py.substr(at + 1, end + 1 - (at + 1));
        ++end;
    }
}

// pbr_derive.py's height and normal code, as INV-1's tables were generated from. When it
// changes on purpose, re-run the generator command above, paste its three tables, and
// set this to the hash the test prints.
static const uint64_t kRefSourceHash = 0xedbe3e8bdac24b93ull;

// The text of the block that opens at the first '{' at or after `from`, braces included.
static std::string block_at(const std::string& s, size_t from)
{
    const size_t open = s.find('{', from);
    if (open == std::string::npos) return std::string();
    int depth = 0;
    for (size_t p = open; p < s.size(); ++p) {
        if (s[p] == '{') depth++;
        else if (s[p] == '}' && --depth == 0) return s.substr(open, p - open + 1);
    }
    return std::string();
}

// The condition guarding offset `at`: the text from the statement start before the
// '{' that encloses `at`, up to that '{'. Also the call's own line, for a call that
// IS the condition (`else if (... && surfHas(id)) {`).
static std::string guard_of(const std::string& s, size_t at)
{
    int depth = 0;
    size_t p = at;
    while (p > 0) {
        --p;
        if (s[p] == '}') depth++;
        else if (s[p] == '{' && depth-- == 0) break;
    }
    size_t start = s.find_last_of(";}", p - 1);
    start = (start == std::string::npos) ? 0 : start + 1;
    const size_t ls = s.rfind('\n', at), le = s.find('\n', at);
    return s.substr(start, p - start) + " | " + s.substr(ls + 1, le - ls - 1);
}

static bool is_flat_map(const std::vector<uint8_t>& out)
{
    for (size_t i = 0; i < out.size(); i += 4)
        if (out[i] != 128 || out[i + 1] != 128 || out[i + 2] != 255)
            return false;
    return true;
}

static std::vector<uint8_t> derive(const char* name, const bool* mask)
{
    const std::vector<uint8_t> rgb = synthetic_rgb();
    std::vector<uint8_t> out((size_t)W * H * 4, 0);
    surf::derive(rgb.data(), mask, W, H, name, out.data());
    return out;
}

int main()
{
    std::printf("surface_derive_test (DOOM-0273): load-time surface maps\n");

    // --- INV-1: height and normal match pbr_derive.py ----------------------------
    {
        const std::vector<uint8_t> out = derive("STARTAN3", nullptr);
        int worst = 0;
        for (int i = 0; i < W * H; i++) {
            worst = std::max(worst, std::abs(out[i * 4 + 0] - kRefNx[i]));
            worst = std::max(worst, std::abs(out[i * 4 + 1] - kRefNy[i]));
            worst = std::max(worst, std::abs(out[i * 4 + 2] - kRefHeight[i]));
        }
        std::printf("  [INV-1] worst channel difference from pbr_derive.py: %d\n", worst);
        check(worst <= 1, "INV-1: normal x, y and height equal pbr_derive.py's within one 8-bit step");
        check_eq_int(out[3], 179, "INV-1: alpha carries STARTAN3's roughness, 0.70 -> 179");

        // The tables above are a printout, so an edit to the Python would go unseen:
        // fingerprint the code that made them.
        const std::string py = scrape_read(DOOM_TESTS_ROOT "/../scripts/pbr_derive.py");
        std::string code;
        for (const char* head : { "_LUM =", "def _height_field(", "def _wrap(", "def derive_height(",
                                  "def derive_normal(" }) {
            const std::string part = py_top_level(py, head);
            char what[96];
            std::snprintf(what, sizeof what, "INV-1: pbr_derive.py defines %s", head);
            check(!part.empty(), what);
            code += part;
        }
        const uint64_t hash = fnv1a(code);
        std::printf("  [INV-1] pbr_derive.py height/normal code hash: 0x%016llx\n",
                    (unsigned long long)hash);
        check(hash == kRefSourceHash,
              "INV-1: pbr_derive.py's height and normal code is what the tables were generated from "
              "(changed on purpose: regenerate the tables and kRefSourceHash)");
    }

    // --- INV-2: family roughness -------------------------------------------------
    {
        struct { const char* name; float want; } cases[] = {
            { "STONE2", 0.85f }, { "FLOOR5_2", 0.80f }, { "METAL1", 0.35f },
            { "STARTAN3", 0.70f }, { "XMETAL", 0.70f },
        };
        for (const auto& c : cases) {
            const float got = surf::family_roughness(c.name);
            std::printf("  [INV-2] %-8s %.2f\n", c.name, got);
            char what[96];
            std::snprintf(what, sizeof what, "INV-2: %s gets roughness %.2f", c.name, c.want);
            check_near(got, c.want, 1e-6f, what);
        }

        // The table itself against pbr_derive.py's _FAMILY, row by row, and its default.
        const std::string py = scrape_read(DOOM_TESTS_ROOT "/../scripts/pbr_derive.py");
        const size_t tab = py.find("\n_FAMILY = [");
        const size_t tabEnd = tab == std::string::npos ? tab : py.find("\n]", tab);
        check(tabEnd != std::string::npos, "INV-2: pbr_derive.py defines _FAMILY");
        int rows = 0, wrong = 0;
        for (size_t q = tab == std::string::npos ? tab : py.find("(\"", tab);
             q != std::string::npos && q < tabEnd; q = py.find("(\"", q + 1)) {
            const size_t close = py.find('"', q + 2);
            const std::string prefixes = py.substr(q + 2, close - (q + 2));
            const float rough = std::strtof(py.c_str() + py.find(',', close) + 1, nullptr);
            const int i = rows++;
            if (i >= (int)std::size(surf::kFamilies) || prefixes != surf::kFamilies[i].prefixes
                || std::fabs(rough - surf::kFamilies[i].roughness) > 1e-6f) {
                wrong++;
                std::printf("  [INV-2] _FAMILY row %d differs: \"%s\" %.2f\n", i, prefixes.c_str(), rough);
            }
        }
        check_eq_int(rows, (int)std::size(surf::kFamilies), "INV-2: _FAMILY has kFamilies' row count");
        check_eq_int(wrong, 0, "INV-2: every _FAMILY row has kFamilies' prefixes and roughness");
        const size_t dflt = py.find("best = (0, ");
        check(dflt != std::string::npos
                  && std::fabs(std::strtof(py.c_str() + dflt + 11, nullptr) - surf::kDefaultRoughness) < 1e-6f,
              "INV-2: pbr_derive.py's no-match roughness is kDefaultRoughness");

        // Longest prefix wins, whichever row comes first. kFamilies has no prefix that
        // starts another, so these tables supply the overlap.
        const surf::Family shortFirst[] = { { "MET", 0.10f }, { "METAL", 0.20f } };
        const surf::Family longFirst[]  = { { "METAL", 0.20f }, { "MET", 0.10f } };
        check_near(surf::family_roughness("METAL1", shortFirst), 0.20f, 1e-6f,
                   "INV-2: METAL beats MET when the shorter prefix's row comes first");
        check_near(surf::family_roughness("METAL1", longFirst), 0.20f, 1e-6f,
                   "INV-2: METAL beats MET when the longer prefix's row comes first");
        check_near(surf::family_roughness("METX", shortFirst), 0.10f, 1e-6f,
                   "INV-2 control: METX matches only MET");
    }

    // --- INV-3: flat maps --------------------------------------------------------
    {
        check(!is_flat_map(derive("STARTAN3", nullptr)),
              "INV-3 control: an opaque wall with relief does NOT get a flat map");
        // DOOM-0183 INV-2's liquids, typed here rather than read from kLiquidFlats, so a
        // misspelt or missing entry there fails. r_vulkan.cpp flags liquids by that list.
        const struct { const char* name; unsigned int bit; } liquids[] = {
            { "NUKAGE1", RB_FLAG_LIQUID_NUKAGE }, { "NUKAGE2", RB_FLAG_LIQUID_NUKAGE },
            { "NUKAGE3", RB_FLAG_LIQUID_NUKAGE },
            { "LAVA1", RB_FLAG_LIQUID_LAVA }, { "LAVA2", RB_FLAG_LIQUID_LAVA },
            { "LAVA3", RB_FLAG_LIQUID_LAVA }, { "LAVA4", RB_FLAG_LIQUID_LAVA },
        };
        check_eq_int((int)std::size(surf::kLiquidFlats), (int)std::size(liquids),
                     "INV-3: kLiquidFlats lists exactly the seven liquid flats");
        // DOOM-0832: the liquids filth stays off hold every glowing one, and no rock.
        const auto unpainted = [](const char* name) {
            for (const char* u : surf::kUnpaintedFlats) if (!std::strcmp(u, name)) return true;
            return false;
        };
        for (const surf::LiquidFlat& f : surf::kLiquidFlats)
            check(unpainted(f.name), "DOOM-0832: filth stays off each glowing liquid");
        for (const char* n : { "BLOOD1", "FWATER4", "SWATER1", "SLIME08" })
            check(unpainted(n), "DOOM-0832: filth stays off blood, water and slime");
        check(!unpainted("SLIME09") && !unpainted("RROCK05"), "DOOM-0832: animated rock still takes filth");
        for (const auto& l : liquids) {
            char what[80];
            std::snprintf(what, sizeof what, "INV-3: the liquid %s gets a flat map", l.name);
            check(is_flat_map(derive(l.name, nullptr)), what);
            bool listed = false;
            for (const surf::LiquidFlat& f : surf::kLiquidFlats)
                listed = listed || (std::strcmp(f.name, l.name) == 0 && f.bit == l.bit);
            std::snprintf(what, sizeof what, "INV-3: kLiquidFlats lists %s with its liquid's flag", l.name);
            check(listed, what);
        }
        check(is_flat_map(derive("F_SKY1", nullptr)), "INV-3: the sky flat F_SKY1 gets a flat map");
        // DOOM-0527: light textures are flat, by exact name; a LITE prefix is not enough.
        for (const char* n : { "TLITE6_5", "LITE3", "FLAT2", "FLOOR1_7", "CEIL3_6", "TEKLITE" }) {
            char what[80];
            std::snprintf(what, sizeof what, "INV-3: the light %s gets a flat map", n);
            check(is_flat_map(derive(n, nullptr)), what);
        }
        for (const char* n : { "LITEMET", "LITESTON", "CRATELIT" }) {
            char what[80];
            std::snprintf(what, sizeof what, "INV-3 control: %s (not a light) keeps relief", n);
            check(!is_flat_map(derive(n, nullptr)), what);
        }

        bool mask[W * H] = {};
        check(!is_flat_map(derive("STARTAN3", mask)),
              "INV-3 control: an all-opaque mask does NOT give a flat map");
        mask[W * 3 + 5] = true;
        check(is_flat_map(derive("STARTAN3", mask)),
              "INV-3: a texture with one transparent texel gets a flat map");
    }

    // --- INV-4 / INV-6: pathtrace.comp, scraped ----------------------------------
    {
        const std::string pt = scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/pathtrace.comp");
        check(!pt.empty(), "pathtrace.comp is readable");

        // INV-4: the albedo in the surf branch of primaryHitSurface is read at h.sUV,
        // and h.sUV there comes from surfParallaxUV.
        const size_t fn = pt.find("PrimaryHit primaryHitSurface(");
        const std::string body = block_at(pt, fn);
        check(fn != std::string::npos && !body.empty(), "INV-4: primaryHitSurface is found");
        check(body.find("h.sUV = surfParallaxUV(") != std::string::npos,
              "INV-4: primaryHitSurface sets h.sUV from surfParallaxUV");
        const size_t br = body.find("else if (h.mc.usePBR == 0u && h.surf)");
        const std::string albedo = br == std::string::npos ? std::string() : block_at(body, br);
        check(albedo.find("decodeAlbedo(h.id, h.sUV") != std::string::npos,
              "INV-4: the surf branch reads the paletted colour at the marched h.sUV");
        check(albedo.find("hitUV") == std::string::npos,
              "INV-4: the surf branch's colour read does not use the raw hitUV");

        // INV-6: every surf helper call is guarded by usePBR == 0u.
        int calls = 0, unguarded = 0;
        for (size_t p = pt.find("surf"); p != std::string::npos; p = pt.find("surf", p + 1)) {
            if (p > 0 && scrape_is_ident(pt[p - 1])) continue;
            size_t q = p + 4;
            if (q >= pt.size() || !std::isupper((unsigned char)pt[q])) continue;
            while (q < pt.size() && scrape_is_ident(pt[q])) ++q;
            if (q >= pt.size() || pt[q] != '(') continue;
            calls++;
            if (guard_of(pt, p).find("usePBR == 0u") == std::string::npos) {
                unguarded++;
                std::printf("  [INV-6] unguarded: %s\n", pt.substr(p, q - p).c_str());
            }
        }
        std::printf("  [INV-6] %d surf helper call(s), %d unguarded\n", calls, unguarded);
        check(calls > 0, "INV-6: pathtrace.comp calls the surf helpers at all");
        check_eq_int(unguarded, 0, "INV-6: every surf helper call sits where usePBR is 0");
    }

    // --- INV-4 (raster) / INV-7: mesh.frag, scraped ---------------------------------
    {
        const std::string mf = scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/mesh.frag");
        check(!mf.empty(), "mesh.frag is readable");

        check(mf.find("uv01 = surfOffsetUV(") != std::string::npos,
              "INV-4: mesh.frag sets uv01 from surfOffsetUV");
        check(mf.find("float index   = texture(materialTex[nonuniformEXT(id)], uv01)")
                  != std::string::npos,
              "INV-4: mesh.frag's paletted colour read uses uv01");

        // The raster offset must not divide by viewTS.z: at grazing views that grew the
        // shift to tiles and the texture slid as the player walked (DOOM-0527).
        const std::string sd =
            scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/formulas/surface_detail.glsl");
        const size_t fo = sd.find("vec2 surfOffsetUV(");
        const size_t fe = fo == std::string::npos ? fo : sd.find("\n}", fo);
        check(fe != std::string::npos, "surface_detail.glsl defines surfOffsetUV");
        if (fe != std::string::npos)
            check(sd.substr(fo, fe - fo).find("viewTS.z") == std::string::npos,
                  "DOOM-0527: surfOffsetUV's shift is bounded (no divide by viewTS.z)");
        // The traced march had the same runaway: maxOff divided by the clamped view z.
        const size_t po = sd.find("vec2 surfParallaxUV(");
        const size_t pe = po == std::string::npos ? po : sd.find("\n}", po);
        check(pe != std::string::npos, "surface_detail.glsl defines surfParallaxUV");
        if (pe != std::string::npos)
            check(sd.substr(po, pe - po).find("viewTS.xy / nv") == std::string::npos,
                  "DOOM-0527: surfParallaxUV's march is bounded (no divide by nv)");

        // Walk the lines, tracking whether SINGLE_TARGET is known to be undefined.
        std::vector<char> stack;               // 'N' #ifndef ST, 'D' #ifdef ST, 'O' other
        int surfCalls = 0, outside = 0, shadeUses = 0, strayUses = 0;
        size_t ls = 0;
        while (ls < mf.size()) {
            size_t le = mf.find('\n', ls);
            if (le == std::string::npos) le = mf.size();
            const std::string line = mf.substr(ls, le - ls);
            ls = le + 1;
            const size_t h = line.find_first_not_of(" \t");
            if (h != std::string::npos && line[h] == '#') {
                if (line.find("#ifndef SINGLE_TARGET") != std::string::npos) stack.push_back('N');
                else if (line.find("#ifdef SINGLE_TARGET") != std::string::npos) stack.push_back('D');
                else if (line.compare(h, 3, "#if") == 0) stack.push_back('O');
                else if (line.compare(h, 5, "#else") == 0 && !stack.empty())
                    stack.back() = stack.back() == 'N' ? 'D' : stack.back() == 'D' ? 'N' : 'O';
                else if (line.compare(h, 6, "#endif") == 0 && !stack.empty()) stack.pop_back();
                if (line.find("surface_detail.glsl") == std::string::npos) continue;
            }
            bool inN = false;
            for (char c : stack) inN = inN || c == 'N';
            for (size_t p = line.find("surf"); p != std::string::npos; p = line.find("surf", p + 1)) {
                const size_t q = p + 4;
                const bool call = q < line.size() && std::isupper((unsigned char)line[q])
                               && line.find('(', q) != std::string::npos;
                const bool inc = line.find("surface_detail.glsl") != std::string::npos;
                if (!call && !inc) continue;
                surfCalls++;
                if (!inN) { outside++; std::printf("  [INV-7] outside #ifndef SINGLE_TARGET: %s\n", line.c_str()); }
                break;
            }
            if (line.find("shadeN") != std::string::npos) {
                // readSurface takes shadeN inout only to bend it; its body writes and never reads it.
                // addFlashlight and addWorldLights are handed it and hold four of the reads, so
                // their parameter lists and calls are not reads themselves.
                // The double spaces below match mesh.frag's alignment on purpose.
                const bool def = line.find("shadeN  =") != std::string::npos
                              || line.find("vec3  shadeN") != std::string::npos
                              || line.find("vec3 shadeN,") != std::string::npos
                              || line.find("readSurface(id,") != std::string::npos
                              // DOOM-0538: the ripple only bends it further.
                              || line.find("shadeN = rippleNormal(shadeN,") != std::string::npos
                              || line.find("addFlashlight(albedo, shadeN,") != std::string::npos
                              || line.find("addWorldLights(albedo, shadeN,") != std::string::npos;
                if (def) continue;
                shadeUses++;
                // rasterLightAt only asks whether the light is behind it, ndl's own sign (DOOM-0869).
                if (line.find("facing") == std::string::npos && line.find("rasterLightAt(") == std::string::npos && line.find("ndl") == std::string::npos
                    && line.find("ndh") == std::string::npos && line.find("ndv") == std::string::npos) {
                    strayUses++;
                    std::printf("  [INV-7] shadeN read outside facing/ndl/ndh/ndv: %s\n", line.c_str());
                }
            }
        }
        std::printf("  [INV-7] %d surf line(s), %d outside; shadeN read %d time(s), %d stray\n",
                    surfCalls, outside, shadeUses, strayUses);
        check(surfCalls > 0 && outside == 0, "INV-7: every surf call sits inside #ifndef SINGLE_TARGET");
        // The six reads: facing, rasterLightAt's facing test, ndl, the ndh of each of the two
        // highlight blocks, and ndv.
        check(shadeUses == 6 && strayUses == 0,
              "INV-7: the derived normal is read only by the facing, ndl, ndh and ndv terms");
    }

    return check_summary("surface_derive_test");
}
