// hd_raster_test.cpp - DOOM-0182: Ultra's HD art in the rasterised view.
//
// Scrapes the shaders and r_vulkan.cpp, like shader_mirror_test.cpp. What it locks:
//   - The HD maps have mips, and an implicit LOD outside a fragment shader is not
//     defined, so the trace must read them at an explicit level. A plain
//     texture(hdTex...) in pathtrace.comp could pick a tiny mip on some drivers.
//   - The shared code samples through the includer's HD_TEX macros only, so mesh.frag's
//     explicit gradients reach every read, across de-tile cell edges too.
//   - mesh.frag's HD path is off unless g.hdPipeline set it, so Solid stays free of it,
//     and only the world's twins turn it on: g.hdPipeline, and g.hdNoSpecPipeline with
//     specular compiled out (DOOM-0680).
//   - An HD material takes no derived surface map (DOOM-0273 INV-6's raster half).
//   - The HD tangent frame carries the sign that makes it dP/du, dP/dv. Without it every
//     surface had both axes reversed, seen 2026-10-30 by painting them by direction.
//
#include <string>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

#include "check_util.h"
#include "scrape_util.h"

// The file with comments blanked, so a mention in a comment is not code.
static std::string slurp(const char* path)
{
    return scrape_strip_comments(scrape_read(path));
}
// Reads of an HD map through `fn` (texture, textureLod), however spaced.
static int reads(const std::string& s, const char* fn)
{
    return scrape_count(s, std::regex(std::string("\\b") + fn + "\\s*\\(\\s*hdTex\\b"));
}
// Definitions of the HD_TEX macro `macro` whose body starts with `body`, however aligned.
static int defines(const std::string& s, const char* macro, const char* body)
{
    return scrape_count(s, std::regex(std::string("#define\\s+") + macro + "\\s+" + body));
}
static int count(const std::string& s, const std::string& what)
{
    int n = 0;
    for (size_t p = s.find(what); p != std::string::npos; p = s.find(what, p + 1)) n++;
    return n;
}

int main()
{
    const std::string pt = slurp(DOOM_TESTS_ROOT "/shaders/pathtrace.comp");
    const std::string hs = slurp(DOOM_TESTS_ROOT "/shaders/formulas/hd_surface.glsl");
    const std::string mf = slurp(DOOM_TESTS_ROOT "/shaders/mesh.frag");
    const std::string vk = slurp(DOOM_TESTS_ROOT "/r_vulkan.cpp");
    check(!pt.empty() && !hs.empty() && !mf.empty() && !vk.empty(), "the sources are readable");

    // The zero-read counts below key on the name hdTex, so they go blind if it is renamed.
    // Hold the name where it is declared and in both shaders' sampling macros.
    const std::string set = slurp(DOOM_TESTS_ROOT "/shaders/formulas/hd_set.glsl");
    check(scrape_count(set, std::regex("\\bsampler2D\\s+hdTex\\s*\\[\\s*\\]")) == 1,
          "hd_set.glsl declares the HD map array as hdTex[]");
    const char* const kTex  = R"(HD_TEX\(i, uv\))";
    const char* const kTexW = R"(HD_TEX_W\(i, w, k, off\))";
    check(defines(pt, kTex, "textureGrad\\(hdTex\\[") > 0 && defines(pt, kTexW, "textureLod\\(hdTex\\[") > 0,
          "pathtrace.comp's HD_TEX macros sample hdTex");
    check(defines(mf, kTex, "textureGrad\\(hdTex\\[") > 0 && defines(mf, kTexW, "textureGrad\\(hdTex\\[") > 0,
          "mesh.frag's HD_TEX macros sample hdTex");
    check(count(hs, "HD_TEX(") > 0, "hd_surface.glsl still samples through HD_TEX");

    check_eq_int(reads(pt, "texture"), 0, "pathtrace.comp has no implicit-LOD read of an HD map");
    // DOOM-0600: explicit gradients (the anisotropic ray cone) are an explicit level too.
    check(defines(pt, kTex, "textureGrad\\(") > 0,
          "pathtrace.comp's HD_TEX reads with explicit gradients");
    check(reads(hs, "texture") == 0 && reads(hs, "textureLod") == 0,
          "hd_surface.glsl has no direct HD map read");
    check(defines(mf, kTex, "textureGrad\\(") > 0,
          "mesh.frag's HD_TEX passes explicit gradients");
    check_eq_int(reads(mf, "texture"), 0, "mesh.frag has no implicit-LOD read of an HD map");

    check(mf.find("layout(constant_id = 0) const bool kHdPipeline = false;") != std::string::npos,
          "mesh.frag's HD path is off by default");
    check(scrape_count(vk, std::regex("\\bhdStages\\s*\\[\\s*1\\s*\\]\\s*\\.\\s*pSpecializationInfo\\s*=\\s*&\\s*hdSi\\s*;")) == 1
              && count(vk, "hdSi = specRun(2, 1);") == 1 && count(vk, "nsHd = specRun(1, 2);") == 1
              && count(vk, "hdPci.pStages = hdStages;") == 1 && count(vk, "hdNsPci.pStages = hdNsStages;") == 1
              && count(vk, "queue(hdPci, &g.hdPipeline,") == 1 && count(vk, "queue(hdNsPci, &g.hdNoSpecPipeline,") == 1,
          "two pipelines, g.hdPipeline and g.hdNoSpecPipeline, are built with it on");
    check(vk.find("g.hdBuilt ? (noSpec ? g.hdNoSpecPipeline : g.hdPipeline)") != std::string::npos,
          "the world draws with an HD pipeline only when the HD set is built");

    check(mf.find("T = (py * dux.x + px * duy.x) * hand;") != std::string::npos
              && mf.find("const float hand = sign(dot(n, cross(dpx, dpy)));") != std::string::npos,
          "the HD tangent frame is corrected for window y running down");

    check(mf.find("else if ((vFlags & FLAG_PSPRITE) == 0 && surfHas(uint(id)))") != std::string::npos,
          "an HD material takes no derived surface map");

    return check_summary("hd_raster_test");
}
