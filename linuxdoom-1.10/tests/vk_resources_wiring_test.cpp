// vk_resources_wiring_test.cpp — the full-review fixes to r_vulkan.cpp's level and
// texture resources (DOOM-0760, lane B). Each sits inline in Vulkan code no test can
// link or run without a GPU, so each clause reads the fixed source and requires the
// corrected text, whitespace ignored. Method as review_wiring_test.cpp.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include "wiring_util.h"

#include <string>

int main()
{
    std::string b;
    // `fn` in r_vulkan.cpp contains `want` (whitespace ignored) -- or, when `absent`,
    // does not.
    const std::string vk = scrape_strip_code(slurp("r_vulkan.cpp"));
    auto body_has = [&](const char* fn, const char* want, bool absent, const char* what) {
        if (get_body("r_vulkan.cpp", vk, fn, &b))
            check((nows(b).find(want) == std::string::npos) == absent, what);
    };

    // D1: the raster sky occluder (DOOM-0162) is built on a device without ray tracing
    // too; only the BLAS build-input bits wait on g.rtEnabled.
    body_has("RB_Vulkan_BuildLevel", "if(g.levelMesh->numsky>=3&&g.levelMesh->sky)", false,
             "D1: the sky mesh buffer is built whenever the level has sky tris");
    body_has("RB_Vulkan_BuildLevel", "if(g.rtEnabled&&g.levelMesh->numsky>=3", true,
             "D1: the sky mesh buffer is not gated on ray tracing");
    body_has("RB_Vulkan_BuildLevel", "VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|(g.rtEnabled?rtUsage:0)",
             false, "D1: the BLAS usage bits are asked for only on an RT device");

    // C14: refused memory while deriving surface maps, on any thread, turns surface
    // detail off instead of ending the game through an uncaught bad_alloc.
    body_has("UploadSurfaceMaps", "try{derived.resize(at0[n]);}catch(conststd::bad_alloc&){noMemory=true;}",
             false, "C14: the derived-maps buffer's allocation is caught");
    body_has("UploadSurfaceMaps", "}catch(conststd::bad_alloc&){noMemory=true;next=n;}}",
             false, "C14: each derive worker catches bad_alloc and stops the others");
    body_has("UploadSurfaceMaps", "if(noMemory){printf(", false,
             "C14: a refused derive takes the logged no-memory way out");

    // C15: a new seep field clears the NEE list address, so a level whose lists are not
    // rebuilt does not trace the previous level's lists.
    body_has("UploadSeepField", "x[6]=0.0f;x[7]=0.0f;", false,
             "C15: UploadSeepField zeroes SeepXform.neeAddr");

    // C25: packed art refused for want of BC support is logged (DOOM-0632 spec § 3).
    body_has("LoadHdMaterials", "if(RB_HdPackFormatBlock(e->format)&&!g.bcSupported)needBc++;",
             false, "C25: a block-compressed entry on a card without BC is counted");
    body_has("LoadHdMaterials", "if(needBc)printf(", false,
             "C25: the count of BC-refused pictures is logged");

    return check_summary("vk_resources_wiring");
}
