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
    // D1: the raster sky occluder (DOOM-0162) is built on a device without ray tracing
    // too; only the BLAS build-input bits wait on g.rtEnabled.
    body_has("r_vulkan.cpp", "RB_Vulkan_BuildLevel", "if(g.levelMesh->numsky>=3&&g.levelMesh->sky)",
             "D1: the sky mesh buffer is built whenever the level has sky tris");
    body_lacks("r_vulkan.cpp", "RB_Vulkan_BuildLevel", "if(g.rtEnabled&&g.levelMesh->numsky>=3",
               "D1: the sky mesh buffer is not gated on ray tracing");
    body_has("r_vulkan.cpp", "RB_Vulkan_BuildLevel", "VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|(g.rtEnabled?rtUsage:0)",
             "D1: the BLAS usage bits are asked for only on an RT device");

    // C14: refused memory while deriving surface maps, on any thread, turns surface
    // detail off instead of ending the game through an uncaught bad_alloc.
    body_has("r_vulkan.cpp", "UploadSurfaceMaps", "try{derived.resize(at0[n]);}catch(conststd::bad_alloc&){noMemory=true;}",
             "C14: the derived-maps buffer's allocation is caught");
    body_has("r_vulkan.cpp", "UploadSurfaceMaps", "}catch(conststd::bad_alloc&){noMemory=true;next=n;}}",
             "C14: each derive worker catches bad_alloc and stops the others");
    body_has("r_vulkan.cpp", "UploadSurfaceMaps", "if(noMemory){printf(",
             "C14: a refused derive takes the logged no-memory way out");

    // C15: a new seep field clears the NEE list address, so a level whose lists are not
    // rebuilt does not trace the previous level's lists.
    body_has("r_vulkan.cpp", "UploadSeepField", "x[6]=0.0f;x[7]=0.0f;",
             "C15: UploadSeepField zeroes SeepXform.neeAddr");

    // C25: packed art refused for want of BC support is logged (DOOM-0632 spec § 3).
    body_has("r_vulkan.cpp", "LoadHdMaterials", "if(RB_HdPackFormatBlock(e->format)&&!g.bcSupported)needBc++;",
             "C25: a block-compressed entry on a card without BC is counted");
    body_has("r_vulkan.cpp", "LoadHdMaterials", "if(needBc)printf(",
             "C25: the count of BC-refused pictures is logged");

    // DOOM-0842: the bounce bake runs in slices, one submission each, that together cover
    // every probe; a dispatch with an offset needs the pipeline's flag.
    body_has("r_vulkan.cpp", "RunGiBake", "for(uint32_tat=0;at<groups;at+=BAKE_SLICE){VkCommandBuffercb=BeginOneTime();",
             "0842: each slice of the bake is its own submission");
    body_has("r_vulkan.cpp", "RunGiBake", "vkCmdDispatchBase(cb,at,0,0,std::min(BAKE_SLICE,groups-at),1,1);",
             "0842: the slices cover every probe once");
    body_has("r_vulkan.cpp", "CreateBakePipeline", "VK_PIPELINE_CREATE_DISPATCH_BASE_BIT",
             "0842: the bake's pipeline allows an offset dispatch");

    // DOOM-0008 INV-5: a scene where nothing moves never rebuilds or refits the world's
    // geometry. The refit has one call, behind the mark only a moved plane sets.
    std::string vk;
    for (char c : scrape_blank(slurp("r_vulkan.cpp"), true))
        if (!std::isspace((unsigned char)c)) vk += c;
    auto count_of = [](const std::string& s, const char* t) {
        int n = 0;
        for (size_t p = s.find(t); p != std::string::npos; p = s.find(t, p + 1)) n++;
        return n;
    };
    check_eq_int(count_of(vk, "RecordRefitAS(g.cmd)"), 1, "INV-5: one call refits the world");
    check(vk.find("if(g.blasDirty){RecordRefitAS(g.cmd);") != std::string::npos,
          "INV-5: the refit waits for the moved mark");
    check_eq_int(count_of(vk, "g.blasDirty=true"), 1, "INV-5: one place sets the moved mark");
    check(vk.find("if(upd&RB_UPD_MOVED)g.blasDirty=true;") != std::string::npos,
          "INV-5: only a moved floor, ceiling or wall sets it");

    return check_summary("vk_resources_wiring");
}
