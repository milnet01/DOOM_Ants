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
    check(nows(vk).find("boolRecreateSwapchain()") != std::string::npos,
          "C2: RecreateSwapchain reports whether it rebuilt");
    if (get_body("r_vulkan.cpp", vk, "RB_Vulkan_Present", &b))
        check(nows(b).find("if(!RecreateSwapchain())") != std::string::npos,
              "C2: RB_Vulkan_Present skips the frame when the rebuild is refused");

    return check_summary("vk_setup");
}
