// shader_guards_test — DOOM-0671 (full review batch 8, with DOOM-0388, DOOM-0550 and
// DOOM-0663): the shader guards that batch added are still in place.
//
// No GPU harness runs these shaders, so each check reads the source with its comments
// blanked (scrape_util.h) and asserts the guard's shape, or the absence of the form it
// replaced. Each names the defect it stops coming back.

#include "../effects_clock.h"
#include "../new_view.h"
#include "../rb_materials.h"   // RB_FLAG_*
#include "scrape_util.h"

#include <cmath>
#include <fstream>
#include <string>

static std::string code(const char* rel)
{
    return scrape_read_stripped(std::string(DOOM_TESTS_ROOT) + "/" + rel);
}

static bool has(const std::string& s, const char* text) { return s.find(text) != std::string::npos; }

// The body of `name`'s definition, or an empty string (and a failure).
static std::string body(const std::string& src, const char* name)
{
    std::string b;
    const bool ok = scrape_body_of(src, name, &b);
    char what[160];
    std::snprintf(what, sizeof what, "%s is still defined", name);
    check(ok, what);
    return b;
}

int main()
{
    const std::string pc = code("shaders/pt_common.glsl");
    const std::string pt = code("shaders/pathtrace.comp");
    const std::string hs = code("shaders/formulas/hd_surface.glsl");
    const std::string mf = code("shaders/mesh.frag");
    const std::string cf = code("shaders/composite.frag");
    const std::string be = code("shaders/bloom_extract_raster.comp");
    const std::string sc = code("shaders/svgf_composite.comp");
    const std::string st = code("shaders/svgf_temporal.comp");
    const std::string sa = code("shaders/svgf_atrous.comp");
    const std::string lb = code("shaders/label.comp");
    const std::string vk = code("r_vulkan.cpp");

    // DOOM-0718: g.solidPipeline's build of mesh.frag can discard nothing: every discard in
    // main sits under a condition kSolidLevel, or the Spectre mask, turns off at compile time.
    // The cut-outs and back faces it no longer tests, mesh.vert must drop.
    const std::string mfMain = body(mf, "main");
    size_t discards = 0;
    for (size_t p = mfMain.find("discard;"); p != std::string::npos; p = mfMain.find("discard;", p + 1))
        discards++;
    check_eq_int((int)discards, 7, "mesh.frag's main has the seven discards checked here");
    check(has(mfMain, "if (!kSolidLevel && meshModelLight(vFlags))")
              && has(mfMain, "fadeDrop = !kSolidLevel && !modelFadeKeeps(")
              && has(mfMain, "if (!kSolidLevel && meshSidedefFace(vFlags)")
              && has(mfMain, "if (!kSolidLevel && meshAlphaTested(vFlags) && hole)")
              && has(mfMain, "if (!kSolidLevel && (vFlags & FLAG_SHADOW) != 0)")
              && has(mfMain, "if (kSpectreMask && (vFlags & FLAG_SHADOW) == 0)"),
          "the solid-level build of mesh.frag compiles every discard away");
    const std::string mv = body(code("shaders/mesh.vert"), "main");
    check(has(mv, "behind > 1.0 || (kSolidLevel && meshAlphaTested(inFlags))")
              && has(mv, "else if (kSolidLevel && behind > 0.0)"),
          "mesh.vert drops the cut-outs and back faces the solid-level build no longer tests");
    // The torch's shadow map draws the same way, its solid faces with no fragment stage.
    check(has(code("shaders/shadow.vert"), "|| (kSolidLevel && meshAlphaTested(inFlags))"),
          "shadow.vert drops the cut-outs from the shadow map's solid-level draw");
    for (const char* fn : { "RecordRasterWorld", "RecordFlashlightShadow" })
    {
        const std::string b = body(vk, fn);
        const size_t solid = b.find(fn[6] == 'R' ? "g.solidPipeline[" : "g.shadowSolidPipeline)");
        const size_t back = b.find(fn[6] == 'R' ? "GRAPHICS, worldPipe)" : "GRAPHICS, g.shadowPipeline)", solid);
        check(solid != std::string::npos && back != std::string::npos
                  && b.find("DrawLevelCutouts();", back) != std::string::npos,
              "the cut-outs the solid-level draw dropped are drawn after it, by a shader that keeps them");
    }

    // DOOM-0663: rnd keeps the top 24 bits, so it never returns 1.0; hash3 likewise.
    check(has(body(pc, "rnd"), "float(s >> 8u) * (1.0 / 16777216.0)"),
          "pt_common.glsl's rnd takes the top 24 bits");
    check(has(body(hs, "hash3"), ">> 8u) * (1.0 / 16777216.0)"),
          "hd_surface.glsl's hash3 takes the top 24 bits");
    static_assert((float)(0xFFFFFFFFu >> 8) * (1.0f / 16777216.0f) < 1.0f &&
                  (float)0xFFFFFFFFu * (1.0f / 4294967296.0f) == 1.0f,
                  "the 24-bit form stays below 1.0 where the 32-bit form reaches it");

    // DOOM-0663, DOOM-0836: occluded casts shadowRay's ray (shadow_ray_test.cpp) with rayLift's
    // lift. The muzzle flash and flashlight cast their shadow ray through it.
    const std::string occ = body(pc, "occluded");
    check(has(occ, "rayLift(hitP)") && has(occ, "shadowRay(hitP, n, wi, dist, lift, origin, dir, tMax)")
          && has(occ, "origin, lift, dir, tMax)"),
          "occluded lifts by rayLift and casts shadowRay's ray");
    check(!has(pt, "n * 1e-3"), "pathtrace.comp casts no fixed-lift ray of its own");
    check(scrape_call_pos(body(pt, "muzzleFlashDelta"), "occluded") != std::string::npos,
          "muzzleFlashDelta casts occluded()'s ray");
    check(scrape_call_pos(body(pt, "flashlightDelta"), "occluded") != std::string::npos,
          "flashlightDelta casts occluded()'s ray");

    // DOOM-0663: the frame is hashed apart from the pixel.
    check(!has(pt, "2654435761u"), "no seed adds pixel and frame * K");
    // Searched in the callers' bodies: in the whole file, pixelSeed's own definition matches.
    check(scrape_call_pos(body(pt, "shadeFeed"), "pixelSeed") != std::string::npos,
          "the play path (shadeFeed) seeds with pixelSeed");
    check(scrape_call_pos(body(pt, "verifyAccumulate"), "pixelSeed") != std::string::npos,
          "the verify path (verifyAccumulate) seeds with pixelSeed");

    // DOOM-0671: with no sprite lights, directNEEVerify never draws one, so it cannot read
    // a record past the table.
    check(has(body(pc, "directNEEVerify"), "if (emitCount > omniStart)"),
          "directNEEVerify draws a sprite light only where there is one");

    // DOOM-0671: both sky closed forms use open-sky air's in-scatter gain, sun share included.
    check(!has(pt, "kFogColor * kSkyShaftStrength * (1.0 - trans)"),
          "no sky closed form uses the bare kSkyShaftStrength gain");
    {
        size_t n = 0;
        for (size_t i = pt.find("skyFogInscatter(ray.dir, trans)"); i != std::string::npos;
             i = pt.find("skyFogInscatter(ray.dir, trans)", i + 1))
            n++;
        check_eq_int((long)n, 2, "both sky closed forms (modes 4 and 6) take skyFogInscatter");
        check(has(body(pt, "skyFogInscatter"), "kFogColor * fogMediumTint() * skyFogGain(dir) * (1.0 - trans)"),
              "skyFogInscatter uses skyFogGain and the medium's tint");
        check(has(body(pt, "marchFog"), "mediumTint = fogMediumTint()"),
              "the march and the sky closed form share the medium's tint (DOOM-0321)");
        check(has(body(pt, "skyFogGain"), "sunPhaseGain(rd)") &&
              has(body(pt, "marchFog"), "sunPhaseGain(rd)"),
              "the sky closed form and the march share sunPhaseGain");
    }

    // DOOM-0316 INV-6, INV-9: the fog at a point does not depend on the surface behind it, and
    // a level with no liquid runs a build of the march that has no mist in it.
    {
        const std::string march = body(pt, "marchFog");
        check(has(pt, "vec4 marchFog(vec3 ro, vec3 rd, float tHit, uvec2 px)") && !has(march, "LIQUID_"),
              "marchFog takes nothing from the hit but its distance");
        check(has(march, "bool  levelHasMist = mode == kFogMistMode || (mode == 4u && seep.skyTint.w > 0.0);"),
              "the fog pass builds its mist in or out");
        check(has(body(vk, "BuildLiquidAir"), "g.liquidMist         = here;") && has(body(vk, "UploadSeepField"), "g.liquidMist = false;"),
              "only a level with a liquid runs the mist build");
        const size_t gate = march.find("if (levelHasMist) {"), tap = march.find("texture(uLiquidAir,");
        check(gate != std::string::npos && tap != std::string::npos && gate < tap &&
              march.find('}', gate) > tap && march.find("uLiquidAir", tap + 20) == std::string::npos,
              "the mist's one tap sits behind the level flag");
        check(has(march, "* strength * skyExposure\n                          + haze * strength;") &&
              has(march, "liquidAir.rgb * (strength * exp(") && has(march, "sigma += mistSigma;\n        }\n        sigma *= wisp("),
              "the mist adds outside the open-sky gate, inside the dial and the wisps");
        const size_t tint = march.find("if (mistSigma > 0.0)\n                Ls *="), lamps = march.find("Ls += torchHeld;");
        check(tint < lamps && lamps != std::string::npos && march.find("Ls *=", lamps) == std::string::npos,
              "the mist tints the sky's light and not the lamps'");
    }

    // DOOM-0671: the sky-only base shows no HD emissive glow on the display path.
    check(has(pt, "if (!noSurfaceGlow()) L += hdEmissive("), "mode 4's HD glow is gated on noSurfaceGlow");

    // DOOM-0671: the view-mode specialization constant sits at global scope.
    {
        const size_t m = pt.find("layout(constant_id = 0) const uint mode");
        const size_t main = pt.find("void main()");
        check(m != std::string::npos && main != std::string::npos && m < main,
              "the mode specialization constant is declared before main");
    }

    // DOOM-0671: a heightmap-only HD material does not divide its offset by nv.
    check(has(body(hs, "hdParallaxUV"), ": vT.xy * kPomHeightScale;"),
          "hdParallaxUV's heightmap-only offset has no divide by nv");

    // DOOM-0671: the fade dither discards after the texture reads, not before.
    {
        const std::string m = body(mf, "main");
        const size_t fade = m.find("const bool fadeDrop = !kSolidLevel && !modelFadeKeeps(");
        check(fade != std::string::npos, "mesh.frag keeps the fade test as fadeDrop");
        const size_t afterFade = m.find_first_not_of(" \n;", m.find(';', fade) + 1);
        check(afterFade != std::string::npos && m.compare(afterFade, 7, "discard") != 0,
              "no discard follows the fade test directly");
        const size_t last = m.rfind("if (fadeDrop)");
        const size_t sampled = m.rfind("texture(");
        check(last != std::string::npos && sampled != std::string::npos && last > sampled,
              "mesh.frag's last fadeDrop discard comes after its last texture read");
    }

    // DOOM-0550: the mask pass blends alpha by MAX, so it
    // leaves the sky's far tag and the weapon's tag in place.
    {
        const size_t s = vk.find("&g.spectrePipeline");
        const size_t open = vk.rfind("VkPipelineColorBlendAttachmentState cbaMask", s);
        // alphaBlendOp itself, alone or chained (a.colorBlendOp = a.alphaBlendOp = MAX):
        // the mask writes alpha only, so a MAX on colorBlendOp alone does nothing.
        check(s != std::string::npos && open != std::string::npos
              && std::regex_search(vk.substr(open, s - open),
                     std::regex("\\balphaBlendOp\\s*=\\s*(?:[\\w.]+\\s*=\\s*)*VK_BLEND_OP_MAX\\b")),
              "the Spectre mask pipeline blends alpha by MAX");
    }

    // DOOM-0550: the composite and the raster bloom extract share one Spectre include and
    // read the mask unfiltered. DOOM-0671: the bent coordinate stays in the world corner.
    check(has(cf, "#include \"formulas/spectre_bend.glsl\"") &&
          has(be, "#include \"formulas/spectre_bend.glsl\""),
          "composite.frag and bloom_extract_raster.comp include spectre_bend.glsl");
    check(!has(cf, "kSpectreBendUV =") && !has(be, "kSpectreBendUV ="),
          "neither shader keeps its own Spectre constants");
    check(has(cf, "spectreMask = texelFetch(ambientTex"), "the composite reads the mask with texelFetch");
    check(has(cf, "pc.uvScale - hp)"), "the composite clamps the bent coordinate to the world corner");
    check(has(be, "sp.direct  *= tint;") && has(be, "sp.ambient *= tint;"),
          "the bloom extract thresholds the Spectre's darkened value");

    // DOOM-0316: the half-res march runs in its own dispatch, after the trace's writes, only with
    // fog on, and dithers by the full-res pixel as mode 4 does.
    check(scrape_call_pos(body(pt, "shadeFeed"), "marchFog") == std::string::npos,
          "shadeFeed does not call marchFog");
    check(!has(body(pt, "marchFog"), "gl_GlobalInvocationID"),
          "marchFog does not read gl_GlobalInvocationID");
    const std::string trace = body(vk, "RecordRtTrace");
    const char* fogPipeline = "g.rtPipeline[g.liquidMist ? kRtFogMistMode : kRtFogMode]";
    check(trace.find(fogPipeline) == trace.rfind(fogPipeline) &&
          std::regex_search(trace, std::regex(
              R"(if\s*\(denoise && pc\.misc6\[2\] != 0u\)\s*\{\s*SvgfBarrier\(\);\s*)"
              R"(vkCmdBindPipeline\(g\.cmd, VK_PIPELINE_BIND_POINT_COMPUTE,\s*g\.rtPipeline\[g\.liquidMist \? kRtFogMistMode : kRtFogMode\]\);)"
              R"(\s*vkCmdDispatch\([^;]+\);\s*\})")),
          "RecordRtTrace dispatches the fog pass behind a barrier, only in mode 6 with fog enabled");
    check(has(body(pt, "encodeFogRay"), "min(tHit, kFogMaxDist) + 2.0") &&
          has(body(pt, "resolveFog"), "marchFog(pc.camPos.xyz, pending.rgb, pending.a - 2.0, 2u * block)"),
          "the fog pass takes back the length it was given, at the block's first pixel");

    // DOOM-0671: the fog upsample stops at the last texel written this frame.
    check(!has(sc, "imageSize(fogImg) - ivec2(1)"), "no fog fetch clamps to the image size");
    check(has(body(sc, "fogTexelHi"), "(ivec2(int(pc.misc.y), int(pc.misc.z)) - 1) / 2"),
          "fogTexelHi clamps to this frame's written fog texels");

    // DOOM-0864: neither side of an outline takes the other side's fog.
    check(has(body(sc, "fetchFog"), "const bool sky = gpFull.w < 0.0;") &&
          has(body(sc, "fetchFog"), "if ((gq.w < 0.0) != sky) continue;"),
          "a sky pixel blends the sky's fog texels, a surface pixel the surfaces'");

    // DOOM-0565: a traced matte sample is valid at any pixel. The temporal filter skips missing samples.
    check(has(body(pt, "shadeFeed"), "imageStore(gillum, ivec2(px), vec4(illum, 1.0));"),
          "shadeFeed marks every traced matte sample valid");
    check(has(body(pt, "shadeFeed"), "frameLights(),\n                              feedSampleCount(px.x), false, spec, seed);"),
          "shadeFeed passes the per-pixel sample count to shadeSurface");
    check(std::regex_search(pt, std::regex("\\bconst\\s+uint\\s+NEE_SAMPLES\\s*=\\s*"
                                          + std::to_string(new_view::kBaseSamples) + "u\\s*;")),
          "pathtrace.comp NEE_SAMPLES agrees with new_view.h");
    check(has(body(st, "main"), "vec4 sgi = unpackH(tIll[t]);\n"
                               "        if (sgi.a < 0.5) continue;"),
          "svgf_temporal skips neighbouring matte samples with alpha below 0.5");

    // DOOM-0671: a carried pixel keeps its second moment.
    check(has(st, "(noSample && valid) ? m2 :"), "svgf_temporal carries m2 for a no-sample pixel");

    // DOOM-0279: the matte history is 8 bytes a pixel. A half cannot hold the second moment
    // (DOOM-0409), so it stores the stddev, and the reader squares it back.
    check(has(st, "binding = 5, rg32ui) uniform uimage2D hmom[2];") &&
          has(vk, "|| i == SV_HMOM0 || i == SV_HMOM1) ? VK_FORMAT_R32G32_UINT"),
          "hmom is rg32ui in svgf_temporal and in r_vulkan.cpp");
    check(has(body(st, "packMom"), "sqrt(max(m2 - m1 * m1, 0.0))") &&
          has(body(st, "main"), "m2 = m1 * m1 + sl.x * sl.x;"),
          "svgf_temporal stores the stddev and rebuilds the second moment from it");

    // DOOM-0279: gpos.glsl packs the hit into 8 bytes and rebuilds the point along
    // pathtrace.comp's primary ray, so the two must build that ray the same way, jitter
    // included; a slip in either shows only as ghosting in motion.
    {
        const std::string gp  = code("shaders/formulas/gpos.glsl");
        const std::string hit = body(gp, "gposUnpack");
        const std::string ptm = body(pt, "main");
        check(has(ptm, "ndcX = (2.0 * (float(px.x) + 0.5 + pc.camPos.w) / float(imgW)) - 1.0;") &&
              has(ptm, "ndcY = (2.0 * (float(px.y) + 0.5 + pc.camDir.w) / float(imgH)) - 1.0;") &&
              has(ptm, "+ pc.camUp.xyz    * (-ndcY * pc.camUp.w)"),
              "pathtrace.comp's primary ray is the one gposUnpack rebuilds");
        check(has(hit, "ndcX = 2.0 * (at.x + 0.5 + pos.w) / float(w) - 1.0;") &&
              has(hit, "ndcY = 2.0 * (at.y + 0.5 + dir.w) / float(h) - 1.0;") &&
              has(hit, "right.xyz * (ndcX * right.w) - up.xyz * (ndcY * up.w)"),
              "gposUnpack rebuilds pathtrace.comp's primary ray");
        // Without the bend, a moving Spectre leaves a trail of stale wall behind it.
        check(has(body(pt, "shadeFeed"), "gposPack(h.hitP, h.id, ray.spectreT > 0.0,"),
              "shadeFeed marks a hit seen through a Spectre as bent");
        check(has(gp, "const uint kGposSky = 0xFFFFu;") && has(vk, "sky.uint32[1] = 0xFFFFu;") &&
              has(body(pt, "feedSky"), "uvec4(0u, kGposSky, 0u, 0u)"),
              "a cleared gpos and a sky pixel both read as sky");
        const char* fmt = "binding = 0, rg32ui) uniform";
        check(has(pt, fmt) && has(st, fmt) && has(sa, fmt) && has(sc, fmt) &&
              has(vk, "(i == SV_GPOS0 || i == SV_GPOS1"),
              "gpos is rg32ui in every pass");
    }

    // DOOM-0279: a traced frame drawn straight to the swapchain. Each slip below shows only
    // as a stale or missing world on some frames, or as a write before the image is acquired.
    {
        const std::string tr = body(vk, "RecordRtTrace"), ov = body(vk, "RecordRtOverlay");
        check(has(tr, "g.rtDirect = taauActive && !rb_rtdebug_menu && !g.shotCapture;"),
              "the label and -shotverify frames keep the picture in an image");
        check(has(ov, "if (!g.rtDirect && !drawOverlay"),
              "RecordRtOverlay does not return early while the world is still to be drawn");
        const size_t world = ov.find("RecordSharpen();"), gun = ov.find("g.rtWeaponPipeline");
        check(world != std::string::npos && gun != std::string::npos && world < gun,
              "the world is drawn before the weapon");
        check(has(body(vk, "RecordWipeCapture"), "if (traced && g.rtDirect)"),
              "a melt redraws the old world the way it was drawn");
        check(has(vk, "waitStage = rtActive && !g.rtDirect"),
              "a direct frame waits for the swapchain image at its colour-attachment stage");
        // The other half of the history is last frame's picture, which no still shows.
        check(has(code("shaders/sharpen.frag"), "pc.cur == 0u ? texelFetch(hist[0], p, 0).rgb : texelFetch(hist[1], p, 0).rgb;")
                  && has(body(vk, "RecordTaau"), "g.sharpenPush = { svgfParity,"),
              "sharpen.frag draws the half of TAAU's history this frame wrote");
    }

    // DOOM-0671: the label plate is as wide as the characters it can draw.
    check(has(body(lb, "main"), "labelW = int(n * cw)"), "label.comp sizes its plate by the clamped count");

    // DOOM-0388, DOOM-0279: the a-trous pass calls the generated edge stops, in log form.
    // specular_test.cpp checks that form against the published curves.
    check(scrape_call_pos(sa, "doomEdgeStopExponent") != std::string::npos &&
          scrape_call_pos(sa, "doomLuminanceStopScale") != std::string::npos,
          "svgf_atrous calls doomEdgeStopExponent and doomLuminanceStopScale");
    check(!has(sa, "sigZ") && !has(sa, "sigL") && !has(sa, "sigN"),
          "svgf_atrous keeps no inline sigN, sigZ or sigL");
    // DOOM-0388: both temporal blends and both flashlight cones come from formulas.glsl, and
    // the export carries DOOM's values (sigmaN 64, the 0.82-0.92 cone).
    check(has(st, "alpha = doomTemporalAlpha(newHist, 1.0);") &&
          has(st, "specAlpha = doomTemporalAlpha(newHist, rough);"),
          "svgf_temporal blends both histories with doomTemporalAlpha");
    check(!has(pt, "smoothstep(FLASHLIGHT_COS") && has(pt, "doomFlashlightCone(dot(-fwi"),
          "the traced flashlight cone is doomFlashlightCone");
    check(!has(mf, "smoothstep(0.82, 0.92") && has(mf, "doomFlashlightCone(dot(fdir"),
          "the rasterised flashlight cone is doomFlashlightCone");
    {
        const std::string fx = code("shaders/formulas/formulas.glsl");
        check(has(body(fx, "edgeStoppingNormal"), "safePow(max(0.0, ndot), 64.0)"),
              "the exported edgeStoppingNormal is fitted to 64");
        check(has(body(fx, "doomFlashlightCone"), "0.81999999") &&
              has(body(fx, "doomFlashlightCone"), "0.92000002"),
              "the exported doomFlashlightCone runs 0.82 to 0.92");
    }

    // DOOM-0761 C47: hd_surface's stain fades with ordered smoothstep edges (edge0 > edge1 is
    // undefined in GLSL), and the ordered form gives the same values as the reversed one did
    // on common drivers, so the look does not change.
    check(!has(hs, "smoothstep(kStainThresh, kStainThresh - kStainEdge"),
          "hd_surface's stain passes smoothstep no reversed edges");
    check(has(hs, "1.0 - smoothstep(kStainThresh - kStainEdge, kStainThresh, g)"),
          "hd_surface's stain is one minus the ordered smoothstep");
    {
        // GLSL's smoothstep formula, as common drivers evaluate it for any edge order.
        auto smooth = [](double e0, double e1, double x) {
            double t = std::fmin(std::fmax((x - e0) / (e1 - e0), 0.0), 1.0);
            return t * t * (3.0 - 2.0 * t);
        };
        const double th = 0.44, edge = 0.07;   // kStainThresh, kStainEdge
        bool same = true;
        for (int i = 0; i <= 1000; i++) {
            const double g = i / 1000.0;
            same = same && std::fabs(smooth(th, th - edge, g) - (1.0 - smooth(th - edge, th, g))) < 1e-12;
        }
        check(same, "the ordered stain form equals the reversed one over g in [0, 1]");
    }

    // DOOM-0761 C49: mode 4 shows a surface's glow from the undimmed albedo, as mode 6's
    // composite does; diffW dims only its matte light.
    check(!has(pt, "NEE_SAMPLES, h.addEmis"),
          "mode 4's shadeSurface adds no emission from the diffW-dimmed albedo");
    check(has(pt, "pc.matEmis.m[h.id * 3u + 2u]), h.albedo, h.emisW);"),
          "mode 4 adds shownEmission from the undimmed albedo");

    // DOOM-0761 C50: the shading point's lift scales with rayLift (2e-3 near the origin).
    check(!has(pt, "n * 2e-3"), "pathtrace.comp lifts the shading point by no fixed 2e-3");
    check(has(body(pt, "primaryHitLighting"), "h.hitP + n * (2.0 * rayLift(h.hitP))"),
          "primaryHitLighting lifts the shading point by two ray lifts");

    // DOOM-0847: a wall or floor light that REJECT hides from the hit gets no shadow ray. The test
    // stands after the pick and the draw of a point on the light, so the random numbers, and with
    // them the picture, are the ones a blocked ray would leave.
    const std::string ssf = body(pc, "shadeSurface");
    const size_t pickAt = ssf.find("neePickStatic("), drawAt = ssf.find("emitterContribUnshadowed(lo,"),
                 hideAt = ssf.find("if (c == vec3(0.0) || rejectHides(lo, h.hitSec, sc.numSectors, sc.emitSec, sc.reject)\n"
                                   "                    || occluded(h.hitP, h.n, wi, dist))\n"
                                   "                    continue;");
    check(pickAt < drawAt && drawAt < hideAt && hideAt != std::string::npos,
          "shadeSurface drops a hidden static light after its draw and before its shadow ray");
    check(has(body(pc, "risSprite"), "if (rejectHides(k, hitSec, numSectors, emitSec, reject))"),
          "a hidden sprite light never enters the pool");
    const std::string rh = body(pc, "rejectHides");
    check(has(rh, "hitSec * numSectors + es") && has(rh, "return (byteval & (1u << (pnum & 7u))) != 0u;"),
          "REJECT is read viewer row, light column, and a set bit hides");
    check(has(body(vk, "FinalizeEmitters"), "ss = g.staticEmitSs[(size_t)i];")
              && has(body(vk, "FinalizeEmitters"), "(uint32_t)g.subSecSector[(size_t)ss]"),
          "a static light carries the sector its face looks into");

    // DOOM-0761 C51: a picked record with no chance gives no light, not area / 0.
    check(has(body(pc, "emitterContribUnshadowed"), "if (!(pdfSel > 0.0)) return vec3(0.0);"),
          "emitterContribUnshadowed returns no light for a zero pdfSel");

    // DOOM-0833: an HD normal map's +y is up the picture and V runs down it, so every read
    // goes through hdUnpackNormal, which turns y over.
    const std::string set = code("shaders/formulas/hd_set.glsl");
    check(has(body(set, "hdUnpackNormal"), "(rgb * 2.0 - 1.0) * vec3(1.0, -1.0, 1.0)"),
          "hdUnpackNormal turns an OpenGL map's y over");
    for (const std::string* s : { &pt, &hs, &mf })
        check(has(*s, "hdUnpackNormal(HD_TEX(") && !has(*s, ".xyz * 2.0 - 1.0"),
              "HD normals are read through hdUnpackNormal alone");

    // DOOM-0832: no filth on a liquid, whatever its colour: applyGrime leaves a flagged
    // material before any term, and both views hand it the material's flags.
    const std::string gr = body(hs, "applyGrime");
    check(gr.find("(ctrlFlags & kCtrlNoFilth) != 0u) return albedo") < gr.find("detileWorldUV("),
          "applyGrime returns a flagged liquid untouched, before any term");
    check(has(set, "kCtrlNoFilth  = 512u"), "hd_set.glsl's kCtrlNoFilth is RB_FLAG_NO_FILTH");
    static_assert(RB_FLAG_NO_FILTH == 512u);
    check(has(set, "kCtrlCutout   = 2048u"), "hd_set.glsl's kCtrlCutout is RB_FLAG_CUTOUT");
    static_assert(RB_FLAG_CUTOUT == 2048u);

    // DOOM-0851: living flesh glows in both views through one shared pattern, and only where
    // the CPU flagged it.
    static_assert(RB_FLAG_SKIN == 4096u);
    check(has(code("shaders/formulas/skin_glow.glsl"), "kCtrlSkin       = 4096u"),
          "skin_glow.glsl's kCtrlSkin is RB_FLAG_SKIN");
    check(has(body(pt, "primaryHitFill"), "if ((h.mc.flags & kCtrlSkin) != 0u && !noSurfaceGlow())\n"
                                          "        L += modAlbedo * skinGlow(h.hitP, h.albedo, rippleTime()) * kSkinGlowGain;"),
          "the trace glows through flagged skin alone, and not with the glows off");
    check(has(body(mf, "main"), "if (worldSurf && !glowOff && id < ctrl.length() && (ctrl[id].flags & kCtrlSkin) != 0u)\n"
                                "        direct += albedo * kSkinGlowGain"),
          "the rasterised view does the same");
    // Its slow pulse: one clock in both views, and no jump when that clock wraps.
    check(has(body(mf, "main"), "srgbToLinear(albedo.b)), scene.misc.x);"), "the rasterised glow beats on the ripple clock");
    check(has(code("shaders/formulas/skin_glow.glsl"), "kSkinPulseSeconds = 5.0;"), "a beat lasts five seconds");
    check(has(code("shaders/formulas/skin_glow.glsl"), "(glow * thin * flesh * skinPulse(worldPos, seconds))"),
          "and the glow follows the beat");
    check(std::fmod(EFFECTS_CLOCK_PERIOD_SEC, 5.0) == 0.0, "and the clock wraps on a whole beat");
    const std::string flag = body(vk, "FlagGlowMaterials");
    // DOOM-0867: a lamp shows its own light in the rasterised view, by the trace's own rules.
    static_assert(RB_FLAG_LAMP == 8192u);
    check(has(mf, "kCtrlLamp = 8192u"), "mesh.frag's kCtrlLamp is RB_FLAG_LAMP");
    static_assert(RB_FLAG_GLOW_WHOLE == 128u);
    check(has(code("shaders/formulas/emis_weight.glsl"), "GLOW_WHOLE = 128u"), "emis_weight.glsl's GLOW_WHOLE is RB_FLAG_GLOW_WHOLE");
    check(has(flag, "!(table[id].flags & (RB_FLAG_LIQUID_NUKAGE | RB_FLAG_LIQUID_LAVA))") &&
          has(flag, "(table[id].flags & ~RB_FLAG_LAMP) | RB_FLAG_GLOW_LINES"),
          "a liquid and a teleporter's lines keep their own glow rules");
    check(has(body(mf, "addLampGlow"), "shownEmission(Le,") && has(body(mf, "main"), "lampW > 0.0 && !glowOff ? addLampGlow("),
          "a lamp shows shownEmission's light, and none with the glows off");
    check(has(body(mf, "main"), "const vec3 lit = ambient + direct;") && has(body(mf, "main"), "lampGainPack(max(lit.r, max(lit.g, lit.b)), lampHeld)"),
          "a lamp's gain is worked out from the finished pixel");
    check(has(body(vk, "LoadHdModelRows"), "RB_FLAG_NO_DETILE | (table[id].flags & RB_FLAG_LAMP)"),
          "a lamp with a model still glows as a far sprite");
    check(has(body(mf, "main"), "(vFlags & FLAG_PSPRITE) == 0 && (worldSurf || (vFlags & FLAG_EMISSIVE) != 0)"),
          "a billboard glows only where it is a light, and the weapon never");
    check(has(flag, "for (const char* name : kSkinWalls)") && has(flag, "for (const char* name : kSkinFlats)"),
          "the CPU flags the skin walls and floors");
    size_t uses = 0;
    for (size_t p = pt.find("skinGlow("); p != std::string::npos; p = pt.find("skinGlow(", p + 1))
        uses++;
    check_eq_int((int)uses, 1, "the trace reads the skin's glow once, so no bounce or light list casts it");
    check(has(pt, "applyGrime(h.albedo, h.hitP, tri.n, h.ao, h.mc.flags, h.gooWet)"),
          "the trace hands applyGrime the material's flags");
    check(has(mf, "ctrl[id].flags : 0u, hdOcc, gooWet)") && has(body(mf, "hdAndFilthAlbedo"), "hdOcc, ctrlFlags, gooWet)"),
          "the rasterised view hands applyGrime the material's flags");

    // DOOM-0538: nukage, lava and goo puddles look alike in both views: one shared file, whose
    // glow is the one the CPU forces, and each view ripples nukage, smooths it, and lights a
    // puddle, all behind the wet switch. Lava takes no ripple and no highlight.
    const std::string lq = code("shaders/formulas/liquid.glsl");
    static_assert(RB_FLAG_LIQUID_NUKAGE == 8u && RB_FLAG_LIQUID_LAVA == 16u);
    check(has(lq, "LIQUID_NUKAGE = 8u") && has(lq, "LIQUID_LAVA   = 16u"),
          "liquid.glsl's bits are rb_materials.h's");
    check(has(lq, "kNukageGlow = vec3(0.05, 0.19, 0.02)")
          && has(vk, "kNukageLe[3] = { 0.05f, 0.19f, 0.02f }"), "both views' nukage glow is one colour");
    check(has(lq, "kLavaGlow   = vec3(0.55, 0.19, 0.03)")
          && has(vk, "kLavaLe[3]   = { 0.55f, 0.19f, 0.03f }"), "both views' lava glow is one colour");
    for (const std::string* s : { &pt, &mf })
        check(has(*s, "#include \"formulas/liquid.glsl\""), "both views read liquid.glsl");
    check(has(pt, "if (isNukage(h.mc) && wetOn()) s.shadeN = rippleNormal("), "the trace ripples wet nukage");
    check(has(pt, "if (wetOn()) rough = mix(rough, kWetRoughness, nukage ? 1.0 : h.gooWet);"),
          "the trace smooths nukage and puddles");
    check(has(pt, "uint setting = (nukage && !wetOn()) ? 0u : pc.misc7.y;"),
          "the trace's nukage takes no highlight with the wet look off");
    const std::string mm = body(mf, "main");
    const size_t wetAt = mm.find("wetNukage = liquid == LIQUID_NUKAGE && wetOn;");
    check(wetAt != std::string::npos && mm.find("shadeN = rippleNormal(", wetAt) != std::string::npos
          && mm.find("shadeN = rippleNormal(", wetAt) < mm.find("addFlashlight(", wetAt),
          "the rasterised view ripples wet nukage before any light reads its normal");
    check(has(mm, "if (wetNukage)\n        shadeN = rippleNormal("), "only wet nukage ripples there");
    check(has(mm, "worldSurf && specOn(scene.flags.y, liquid)")
          && has(mm, "&& (liquid != LIQUID_NUKAGE || wetOn);"),
          "the rasterised view's highlight skips lava, and nukage with the wet look off");
    check(mm.find("addLiquidGlow(") < mm.find("addFlashlight(")
          && mm.rfind("addLiquidGlow(") < mm.find("addFlashlight("),
          "a liquid's glow goes in before the lights, which it would drown");
    check(has(mm, "metal *= 1.0 - wetness;") && has(pt, "if (wetOn()) metal *= 1.0 - h.gooWet;"),
          "a puddle on a metal floor is not metal in either view");
    check(has(mm, "selfLit = liquid != 0u && !glowOff;") && has(mm, "else if (!selfLit)"),
          "the light-amp visor adds nothing to a liquid already shown fully lit");
    check(has(mm, "if (!wetOn)\n        gooWet = 0.0;"),
          "a puddle is dry with the wet look off");
    check(has(mm, "if (liquid != 0u && !glowOff)"), "a liquid glows unless every glow is off");
    check(has(vk, "misc[2] = rb_wet ? 1.0f : 0.0f;"), "r_vulkan.cpp hands the rasterised view rb_wet");

    // DOOM-0860: both views show a liquid by one rule, from one de-tiled read of its art. The
    // trace showed one flat colour, and both showed the flat's 64-unit grid.
    const std::string se = code("shaders/formulas/shown_emission.glsl");
    check(has(body(se, "shownEmission"), "if (emisWeight < 0.0)\n        return w * liquidGlowShown(Le, kShownGlowMax * albedo);"),
          "the trace shows a liquid's art, not its flat glow");
    check(has(lq, "{ return litArt + kLiquidGlowShare * Le; }"), "what a liquid shows is its art, plus a share of its glow");
    check(has(mm, "addLiquidGlow(liquidGlowShown("), "the rasterised view shows a liquid by the same rule");
    const std::string la = code("shaders/formulas/liquid_art.glsl");
    check(has(body(la, "liquidShift"), "vec2(float(h & 63u), float((h >> 8u) & 63u)) / 64.0"),
          "each corner slides the art by its own hash, in whole texels of a 64-texel flat");
    check(has(body(la, "liquidArt"), "uv01 + liquidShift(corner[i])")
          && has(body(la, "liquidArtHd"), "base + liquidShift(corner[i])"), "both art reads slide by corner");
    check(has(mm, "if (liquid != 0u && !hd)\n        albedo = liquidArt(uint(id), vUV, vWorldPos.xy);"),
          "the rasterised view reads a liquid's art de-tiled");
    check(has(body(mf, "readSurface"), "(LIQUID_NUKAGE | LIQUID_LAVA)) != 0u)\n            hdCol = liquidArtHd("),
          "and Ultra's HD nukage too");
    const std::string ps = body(pt, "primaryHitSurface");
    const size_t artAt = ps.find("h.albedo = liquidArtHd(uint(h.mc.maps[0]), h.sUV, h.hitP.xy);");
    const size_t palAt = ps.find("liquidArt(h.id, tri.hitUV, h.hitP.xy)");
    check(artAt != std::string::npos && palAt != std::string::npos, "the trace reads both kinds of art de-tiled");
    check(artAt < ps.find("h.albedo = detile(") && palAt < ps.find("h.albedo = decodeAlbedo("),
          "the trace asks for a liquid before the general reads, which would take it");
    // liquidArtHd slides the UV that a material's other maps are read at, so detile() must not
    // slide it again.
    std::ifstream csv(DOOM_TESTS_ROOT "/../assets/ultra/materials.csv");
    int liquidRows = 0, held = 0;
    for (std::string line; std::getline(csv, line); )
        if (line.rfind("NUKAGE", 0) == 0 || line.rfind("LAVA", 0) == 0)
        {
            liquidRows++;
            held += has(line, "noDetile");
        }
    check(liquidRows >= 3 && held == liquidRows, "every HD liquid row carries noDetile");

    return check_summary("shader_guards_test");
}
