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
    const std::string vkLit = scrape_strip_comments(vkRaw);
    std::string b;

    // ---- R2: when devices exist but none can run the 3D renderer, the probe says
    // so instead of claiming there is no Vulkan device at all.
    if (get_body("r_vulkan.cpp", vkLit, "RB_VulkanProbe", &b))
        check(b.find("none can run the 3D renderer") != std::string::npos,
              "R2: RB_VulkanProbe names devices that exist but cannot run 3D");

    return check_summary("vk_setup");
}
