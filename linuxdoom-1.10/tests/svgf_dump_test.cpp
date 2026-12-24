// svgf_dump_test.cpp — DOOM-0760: -svgfdump fails through I_Error and frees its
// readback buffer at shutdown.
//
// The capture needs a GPU, so this reads r_vulkan.cpp: every folder it makes goes
// through the error_code overload, and RB_Vulkan_Shutdown frees the buffer.
#include <regex>
#include <string>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

#include "check_util.h"
#include "scrape_util.h"

int main()
{
    const std::string vk = scrape_read_stripped(DOOM_TESTS_ROOT "/r_vulkan.cpp");

    // ---- C38: no create_directories call that can throw ----
    {
        const std::regex any("create_directories\\s*\\(");
        const std::regex withEc("create_directories\\s*\\(\\s*\\w+\\s*,\\s*ec\\s*\\)");
        check(scrape_count(vk, any) >= 1, "r_vulkan.cpp makes -svgfdump's folders");
        check_eq_int(scrape_count(vk, any), scrape_count(vk, withEc),
                     "every create_directories call takes an error_code, so a failure reaches I_Error");
        std::string mk;
        check(scrape_body_of(vk, "SvgfDumpMakeDir", &mk)
              && scrape_call_pos(mk, "I_Error") != std::string::npos,
              "SvgfDumpMakeDir stops with I_Error when the folder cannot be made");
    }

    // ---- C39: the readback buffer is freed at shutdown ----
    {
        std::string shut, fr;
        check(scrape_body_of(vk, "RB_Vulkan_Shutdown", &shut), "RB_Vulkan_Shutdown is found");
        const size_t freeAt = scrape_call_pos(shut, "SvgfDumpFree");
        check(freeAt != std::string::npos, "RB_Vulkan_Shutdown frees the -svgfdump buffer");
        check(freeAt == std::string::npos || freeAt < scrape_call_pos(shut, "vkDestroyDevice"),
              "and does so before the device goes");
        check(scrape_body_of(vk, "SvgfDumpFree", &fr), "SvgfDumpFree is found");
        check(scrape_call_pos(fr, "vkDestroyBuffer") != std::string::npos
              && scrape_call_pos(fr, "vkFreeMemory") != std::string::npos,
              "SvgfDumpFree destroys the buffer and frees its memory");
        const std::regex reset("svgfDump\\.(buf|mem|map|cap)\\s*=");
        check_eq_int(scrape_count(fr, reset), 4, "and resets the four handles a re-init would reuse");
        check(std::regex_search(fr, std::regex("svgfDump\\.pending\\s*=\\s*false")),
              "and drops a copy still waiting to be read (DOOM-0844)");
    }

    return check_summary("svgf_dump_test");
}
