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
//   6. Lamps facing apart never make one light (DOOM-0478).
//   7. A light stands in its room's air, clear of the panel's own line, also when the panel
//      is sunk behind it; the map's sight test calls a point on a line blocked (DOOM-0478).
//   8. A level's first fog bake reads that level's own subsector tables (DOOM-0478; scrape).
//   9. The march blends the four nearest cells' lights: one cell alone draws a line through
//      the fog at the cell's edge (DOOM-0478; scrape).
//  10. A light faces the way its surface does in the mesh, not toward its subsector's middle,
//      which a lowered ceiling passes and a one-line subsector has on the line (DOOM-0866; scrape).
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

    check_eq_int(FogLightFacing(1.0f, 0.0f, 0.0f), 0, "6: +x");
    check_eq_int(FogLightFacing(-1.0f, 0.2f, 0.0f), 1, "6: the far side of that wall faces apart");
    check_eq_int(FogLightFacing(0.1f, 3.0f, 0.0f), 2, "6: +y");
    check_eq_int(FogLightFacing(0.0f, -3.0f, 1.0f), 3, "6: -y");
    check_eq_int(FogLightFacing(0.0f, 0.0f, 2.0f), 4, "6: a floor light faces up");
    check_eq_int(FogLightFacing(0.0f, 0.0f, -2.0f), 5, "6: a ceiling light faces down");

    // A room at x > 0, whose wall runs along x = 0.
    auto room = [](const float* p) { return p[0] > 0.0f; };
    const float east[3] = { 64.0f, 0.0f, 0.0f };          // any length
    float p[3];
    const float flush[3] = { 0.0f, 10.0f, 30.0f };
    FogLightStand(flush, east, room, p);
    check(p[0] == RB_FOG_LIGHT_STEP && p[1] == 10.0f && p[2] == 30.0f, "7: a flush panel's light stands one step off");
    const float sunk[3] = { -12.0f, 10.0f, 30.0f };
    FogLightStand(sunk, east, room, p);
    check(p[0] > 0.0f && p[0] <= RB_FOG_LIGHT_STEP, "7: a panel sunk 12 units still lights from the room");
    const float buried[3] = { -100.0f, 10.0f, 30.0f };
    FogLightStand(buried, east, room, p);
    check_eq_dbl(p[0], -100.0 + RB_FOG_LIGHT_STEP, "7: with no air in reach it stands one step off");
    const float still[3] = { 0.0f, 0.0f, 0.0f };
    FogLightStand(flush, still, room, p);
    check_eq_dbl(p[0], 0.0, "7: a surface with no facing leaves the light where it is");
    body_has("r_vulkan.cpp", "ClusterStaticFogLights", "ClusterStaticLights(staticN,true,",
             "6: the fog's clusters split by facing");
    body_has("r_vulkan.cpp", "ClusterStaticFogLights", "RbFogLightL={p[0],p[1],p[2],",
             "7: the fog light is the point FogLightStand gives");
    {
        std::string load;
        if (body_nows("r_vulkan.cpp", "RB_Vulkan_BuildLevel", &load))
        {
            const size_t tables = load.rfind("CacheSubsectors();"), bake = load.rfind("BuildFogLightGrid();");
            check(tables != std::string::npos && bake != std::string::npos && tables < bake,
                  "8: the tables are filled before the first bake");
            check_eq_int((int)scrape_count(load, std::regex("CacheSubsectors\\(\\);BuildFogLightGrid\\(\\);")), 2,
                         "8: on both of the load's paths");
        }
    }

    body_has("shaders/pathtrace.comp", "marchFog", "torchHeld=torchBlend(", "9: the march takes the blend");
    body_has("shaders/pathtrace.comp", "torchBlend", "k<4", "9: four cells");
    body_has("shaders/pathtrace.comp", "torchBlend", "sum+=w.x*w.y*torchInscatter(",
             "9: each cell counts by its distance");
    body_has("shaders/pathtrace.comp", "torchBlend", "returnsum;",
             "9: a cell with no air counts as dark, its share given to no other");

    body_has("r_vulkan.cpp", "ClusterStaticLights",
             "face=g.levelMesh->verts[(size_t)g.staticEmitTri[(size_t)e]*3];"
             "if(nx*face.nx+ny*face.ny+nz*face.nz<0.0f){nx=-nx;ny=-ny;nz=-nz;}",
             "10: each light is turned to its mesh face's normal");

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
