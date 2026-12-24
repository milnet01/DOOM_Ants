// vk_setup_test.cpp — DOOM-0760 lane A: the Vulkan back-end's device pick and
// swapchain setup. These paths need a GPU, a window and a driver in a particular
// failure state, so each check reads r_vulkan.cpp (or r_backend.c) and requires the
// guard the fix added, as fix_wiring_test.cpp does.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include "wiring_util.h"

#include <string>

int main()
{
    const std::string vkRaw = slurp("r_vulkan.cpp");
    const std::string vk = scrape_strip_code(vkRaw);
    const std::string vkLit = scrape_strip_comments(vkRaw);
    const std::string be = scrape_strip_code(slurp("r_backend.c"));
    std::string b;

    // ---- R2: when devices exist but none can run the 3D renderer, the probe says
    // so instead of claiming there is no Vulkan device at all.
    if (get_body("r_vulkan.cpp", vkLit, "RB_VulkanProbe", &b))
        check(b.find("none can run the 3D renderer") != std::string::npos,
              "R2: RB_VulkanProbe names devices that exist but cannot run 3D");

    // ---- C5: a failed surface-support query is not read as "cannot present", and a
    // lost surface is named rather than reported as no presenting device.
    if (get_body("r_vulkan.cpp", vk, "FindGraphicsPresentFamily", &b))
    {
        check(whole_tok(b, "VK_ERROR_SURFACE_LOST_KHR") != std::string::npos,
              "C5: FindGraphicsPresentFamily names a lost surface");
        check(nows(b).find("=vkGetPhysicalDeviceSurfaceSupportKHR(") != std::string::npos,
              "C5: FindGraphicsPresentFamily keeps the surface-support query's result");
    }

    // ---- C2: the area check runs after the device-idle wait, before anything is
    // destroyed, and a refused rebuild leaves needRecreate set.
    if (get_body("r_vulkan.cpp", vk, "RecreateSwapchain", &b))
    {
        const size_t wait = scrape_call_pos(b, "vkDeviceWaitIdle");
        const size_t area = scrape_call_pos(b, "SurfaceHasArea");
        const size_t dest = scrape_call_pos(b, "DestroyFramebufferResources");
        check(wait != std::string::npos && area != std::string::npos && dest != std::string::npos
                  && wait < area && area < dest,
              "C2: RecreateSwapchain checks SurfaceHasArea after vkDeviceWaitIdle, before destroying");
    }
    // ---- DOOM-0841 / DOOM-0842: what the device must offer, and when Ultra's art loads.
    if (get_body("r_vulkan.cpp", vk, "DeviceHasRT", &b))
        check(nows(b).find("f2.features.shaderStorageImageExtendedFormats&&props.limits.maxPushConstantsSize>=kRtPushBytes") != std::string::npos,
              "ray tracing needs the motion image's format and room for its push constants");
    if (get_body("r_vulkan.cpp", vk, "RB_Vulkan_Init", &b))
        check(scrape_call_pos(b, "SurfaceHasArea") < scrape_call_pos(b, "CreateSwapchain"),
              "the first swapchain waits for a window with area");
    if (get_body("r_vulkan.cpp", vk, "SurfaceHasArea", &b))
        check(nows(b).find("Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(") != std::string::npos,
              "a lost surface is not taken for a minimised window");
    if (get_body("r_vulkan.cpp", vk, "EnsureHdMaterials", &b))
        check(nows(b).find("||g.hdBuilt||!g.levelMesh||!g.atlasReady)return;") != std::string::npos,
              "Ultra's art waits for a level");
    if (get_body("r_vulkan.cpp", vk, "RB_Vulkan_TierChanged", &b))
        check(nows(b).find("if(rendermode!=TIER_RT3D&&g.hdLoaded)") != std::string::npos,
              "leaving Ultra drops its art even in the frame a level loads");
    check(vk.find("pool.emplace_back(work)") == std::string::npos && vk.find("builders.emplace_back") == std::string::npos,
          "threads start through AddThreads, which survives a refusal");
    if (get_body("r_backend.c", be, "RB_Init", &b))
        check(b.find("active->Init();") < b.find("exit(2)"),
              "the headless checks look for Classic after the back-end may have fallen back to it");

    check(nows(vk).find("boolRecreateSwapchain()") != std::string::npos,
          "C2: RecreateSwapchain reports whether it rebuilt");
    if (get_body("r_vulkan.cpp", vk, "RB_Vulkan_Present", &b))
        check(nows(b).find("if(!RecreateSwapchain())") != std::string::npos,
              "C2: RB_Vulkan_Present skips the frame when the rebuild is refused");

    // ---- C3: a picked device that cannot run the 3D renderer falls back to Classic
    // instead of ending the game (which, with the config still naming a 3D tier,
    // ended every later start too).
    if (get_body("r_vulkan.cpp", vk, "PickPhysicalAndDevice", &b))
        check(scrape_call_pos(b, "I_Error") == std::string::npos,
              "C3: PickPhysicalAndDevice reports an unusable device instead of I_Error");
    if (get_body("r_vulkan.cpp", vk, "RB_Vulkan_Init", &b))
    {
        const size_t pick = scrape_call_pos(b, "PickPhysicalAndDevice");
        const size_t shut = scrape_call_pos(b, "RB_Vulkan_Shutdown");
        check(pick != std::string::npos && shut != std::string::npos && pick < shut
                  && nows(b).find("if(!PickPhysicalAndDevice())") != std::string::npos,
              "C3: RB_Vulkan_Init tears Vulkan down when no device can run 3D");
    }
    if (get_body("r_vulkan.cpp", vk, "RB_Vulkan_Available", &b))
        check(whole_tok(b, "vkInitFailed") != std::string::npos,
              "C3: RB_Vulkan_Available stops offering 3D after an init fell back");
    if (get_body("r_backend.c", be, "Vulkan_Init", &b))
        check(nows(b).find("if(RB_Vulkan_Init())") != std::string::npos
                  && scrape_call_pos(b, "Classic_Init") != std::string::npos
                  && nows(b).find("rendermode=RB_CLASSIC") != std::string::npos,
              "C3: Vulkan_Init switches to Classic when RB_Vulkan_Init fails");

    return check_summary("vk_setup");
}
