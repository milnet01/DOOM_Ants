// raster_swapchain_pass_test.cpp — DOOM-0760: the raster frame's swapchain pass
// takes clears that match its own attachments.
//
// RecordRasterFrame reused the scene pass's three clears for g.renderPass, whose
// depth attachment then took DIRECT's colour clear, read as depth 0. Recording
// needs a GPU, so this reads r_vulkan.cpp.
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
    std::string body;
    check(scrape_body_of(vk, "RecordRasterFrame", &body), "RecordRasterFrame is found");

    const size_t at = body.find("rp.renderPass = g.renderPass;");
    check(at != std::string::npos, "RecordRasterFrame begins the swapchain pass");
    const size_t begin = at == std::string::npos ? std::string::npos
                                                 : scrape_call_pos(body, "vkCmdBeginRenderPass", at);
    check(begin != std::string::npos, "and begins it after naming it");
    if (begin != std::string::npos)
    {
        // From the scene pass's end to the swapchain pass's begin.
        const size_t from = body.rfind("vkCmdEndRenderPass", at);
        const std::string setup = body.substr(from == std::string::npos ? 0 : from,
                                              begin - (from == std::string::npos ? 0 : from));
        std::smatch m;
        check(std::regex_search(setup, m, std::regex("rp\\.clearValueCount\\s*=\\s*2\\s*;")),
              "the swapchain pass sets two clears, one per attachment");
        const bool named = std::regex_search(setup, m, std::regex("rp\\.pClearValues\\s*=\\s*(\\w+)\\s*;"));
        check(named, "and points at its own clear array");
        const std::string arr = named ? m[1].str() : std::string();
        check(named && arr != "clears", "not the scene pass's clears");
        check(named && std::regex_search(setup, std::regex(arr + "\\[1\\]\\.depthStencil\\s*=\\s*\\{\\s*1\\.0f\\s*,\\s*0\\s*\\}")),
              "its depth clears to far (1.0)");
    }

    return check_summary("raster_swapchain_pass_test");
}
