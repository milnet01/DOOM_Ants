// relief_static_tex_test.cpp — DOOM-0760: relief.csv names only textures that never change.
//
// Why this exists: a wall's relief geometry is chosen from its texture when the level mesh is
// built, but the per-tic scan (wall_live_tex) swaps an animated wall's or a switch's texture
// without rebuilding the geometry, so a relief row for such a texture would leave the next
// frame's art on the first frame's recesses. No shipped row names one; this keeps it so.
//
// Contract:
//   1. No relief.csv row names a wall texture of an animation in p_spec.c's animdefs (any
//      name sharing the start and end frames' common stem, since the frames between them are
//      not listed there).
//   2. No relief.csv row names a switch texture of p_switch.c's alphSwitchList.
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

#include "check_util.h"
#include "scrape_util.h"

int main()
{
    const std::string spec   = scrape_strip_comments(scrape_read(DOOM_TESTS_ROOT "/p_spec.c"));
    const std::string sw     = scrape_strip_comments(scrape_read(DOOM_TESTS_ROOT "/p_switch.c"));
    const std::string relief = scrape_read(DOOM_TESTS_ROOT "/../assets/ultra/relief.csv");

    // Animation stems: the common prefix of each wall animation's end and start frame names.
    std::vector<std::string> stems;
    const std::regex anim(R"re(\{\s*true\s*,\s*"(\w+)"\s*,\s*"(\w+)")re");
    for (std::sregex_iterator it(spec.begin(), spec.end(), anim), end; it != end; ++it)
    {
        const std::string a = (*it)[1], b = (*it)[2];
        size_t n = 0;
        while (n < a.size() && n < b.size() && a[n] == b[n]) n++;
        stems.push_back(a.substr(0, n));
    }
    check(stems.size() >= 10, "p_spec.c's wall animations are found");

    std::set<std::string> switches;
    const std::regex pair(R"re(\{\s*"(SW1\w+)"\s*,\s*"(SW2\w+)")re");
    for (std::sregex_iterator it(sw.begin(), sw.end(), pair), end; it != end; ++it)
    {
        switches.insert((*it)[1]);
        switches.insert((*it)[2]);
    }
    check(switches.size() >= 40, "p_switch.c's switch textures are found");

    std::istringstream in(relief);
    int rows = 0;
    for (std::string line; std::getline(in, line);)
    {
        if (line.empty() || line[0] == '#') continue;
        const std::string name = line.substr(0, line.find(','));
        rows++;
        for (const std::string& s : stems)
            if (!s.empty() && name.compare(0, s.size(), s) == 0)
                check(false, ("relief.csv row " + name + " names an animated wall texture").c_str());
        if (switches.count(name))
            check(false, ("relief.csv row " + name + " names a switch texture").c_str());
    }
    check(rows > 0, "relief.csv has rows");
    return check_summary("relief_static_tex_test");
}
