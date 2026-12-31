// fog_light_test.cpp -- DOOM-0321: a glowing surface lights the fog no brighter than a few
// times its own glow, however large it is.
//
// Why this exists: the bake sums a surface into one point light of intensity Le x area,
// and the falloff was softened by one fixed radius, so the peak grew with the area. One
// floor triangle on E3M1 came out about 170 times the map's median light, and the fog
// around it went white.
//
// Contract:
//   1. A light no bigger than a 64 x 64 panel keeps the fixed 32-unit radius.
//   2. The peak, Le x area / softening, never passes 4 x Le, at any area.
//   3. A bigger light is never dimmer in total: its peak does not fall as it grows.
//   4. A liquid's fog gain (liquid_fog.h) scales the light a cluster gives the fog and
//      nothing else: not the emitter's own record, nor the raster light's colour (DOOM-0316
//      INV-10; scrape).
//   5. The bake ranks lights by the softening the shader applies (source scrape).
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include "../fog_light.h"
#include "wiring_util.h"

int main()
{
    check_eq_dbl(FogLightSoftR2(0.0f), 1024.0, "1: a light of no size keeps the 32-unit radius");
    check_eq_dbl(FogLightSoftR2(64.0f * 64.0f), 1024.0, "1: a 64 x 64 panel keeps the 32-unit radius");

    float last = 0.0f;
    for (float side = 8.0f; side <= 4096.0f; side *= 2.0f)
    {
        const float area = side * side;
        const float peak = area / FogLightSoftR2(area);       // for Le = 1
        check(peak <= 4.0f + 1e-3f, "2: the peak never passes 4 x Le");
        check(peak >= last, "3: a bigger light does not peak lower");
        last = peak;
    }

    body_has("r_vulkan.cpp", "ClusterStaticFogLights", "FogLightSoftR2(c.area)",
             "5: each fog light takes its softening from its cluster's area");
    body_has("r_vulkan.cpp", "FogLightBakeRows", "/(d2+L.softR2)",
             "5: the bake ranks by the light's own softening");
    body_has("r_vulkan.cpp", "FogLightBakeRows", "e[7]=L.softR2;",
             "5: the bake stores the softening in the light's last float");
    body_has("shaders/pathtrace.comp", "torchInscatter", "/(d2+leS.w)",
             "5: the shader softens by the baked value");
    body_has("r_vulkan.cpp", "FillFogGains", "RB_LiquidFog(a->names[id]))g.matFogGain[(size_t)id]=liquid->glow;",
             "4: a liquid's gain comes from its table row");
    body_has("r_vulkan.cpp", "BuildStaticEmitterSet",
             "PushEmitter(g.staticEmit,tri,le[0],le[1],le[2]);",
             "4: the emitter's own record takes the plain light");
    body_has("r_vulkan.cpp", "ClusterStaticLights",
             "L.fogI[k]+=rec[NEE_EMIT_LE+k]*a*fogGain;L.col[k]+=col[k];",
             "4: the gain multiplies the fog's share alone");
    {
        const std::string vk = scrape_strip_code(scrape_read(std::string(DOOM_TESTS_ROOT) + "/r_vulkan.cpp"));
        std::string cluster;
        check(scrape_body_of(vk, "ClusterStaticLights", &cluster), "4: ClusterStaticLights is defined");
        check_eq_int((int)scrape_count(cluster, std::regex("\\bfogGain\\b")), 2,
                     "4: the gain is read once and used once");
        check_eq_int((int)scrape_count(vk, std::regex("\\bmatFogGain\\b")), 5,
                     "4: only the table fill and the fog's own list touch the gains");
    }
    return check_summary("fog_light_test");
}
