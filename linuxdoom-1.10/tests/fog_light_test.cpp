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
//   4. Only nukage takes the fog-only pool gain; lava, far brighter, does not (scrape).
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
    body_has("r_vulkan.cpp", "ForceLiquidEmissive",
             "if(e.bit!=RB_FLAG_LIQUID_LAVA)g.gooMatIds.push_back(id);",
             "4: lava is not on the list the pool gain reads");
    return check_summary("fog_light_test");
}
