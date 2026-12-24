// viewpoints_test.cpp — DOOM-0288: scripts/viewpoints.py names places a player
// can stand, in the sector it says.
//
// The map is scripts/make_view_fixture.py's: a grid of 64-unit squares, printed
// by the maker, so every printed spot is checked here against the drawing and
// not against the script's own geometry. Needs python3, no WAD.
//
// Build/run: `make test` (from linuxdoom-1.10/).
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "check_util.h"

#ifndef DOOM_TESTS_ROOT
#error "DOOM_TESTS_ROOT must be defined (the Makefile passes it)"
#endif

#define SCRIPTS "'" DOOM_TESTS_ROOT "/../scripts/"

static const int SIZE = 64;
static const std::string ORDER = "absdrlft";   // sector number of each letter

static std::vector<std::string> rows;

static char cell(int x, int y)
{
    const int col = x / SIZE, row = (int)rows.size() - 1 - y / SIZE;
    if (x < 0 || y < 0 || row < 0 || col >= (int)rows[0].size())
        return '#';
    return rows[row][col];
}

static std::string run(const std::string& command, int* status)
{
    std::string out;
    FILE* p = popen((command + " 2>&1").c_str(), "r");
    char buf[512];
    while (p && std::fgets(buf, sizeof buf, p))
        out += buf;
    *status = p ? pclose(p) : -1;
    return out;
}

static std::vector<std::string> split_lines(const std::string& s)
{
    std::vector<std::string> out;
    size_t at = 0, end;
    while ((end = s.find('\n', at)) != std::string::npos) {
        out.push_back(s.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

// One output line: the class, the spot, the sector stood in.
struct Spot { std::string cls, text; int x, y, angle, sector; };

static std::vector<Spot> spots(const std::string& out)
{
    std::vector<Spot> found;
    for (const std::string& line : split_lines(out)) {
        char cls[16];
        Spot s;
        if (std::sscanf(line.c_str(), "%15s -warpto %d %d %d sector %d", cls,
                        &s.x, &s.y, &s.angle, &s.sector) == 5) {
            s.cls = cls;
            s.text = line;
            found.push_back(s);
        }
    }
    return found;
}

static void check_standable(const Spot& s)
{
    const char* what = s.text.c_str();
    const char here = cell(s.x, s.y);
    check(s.sector >= 0 && s.sector < (int)ORDER.size() && ORDER[s.sector] == here, what);
    // The player's 16-unit box: no wall, shut door or crawlspace under it, and
    // no higher floor, where the player would stand instead.
    for (int dx = -16; dx <= 16; dx += 16)
        for (int dy = -16; dy <= 16; dy += 16) {
            const char under = cell(s.x + dx, s.y + dy);
            check(under != '#' && under != 'd' && under != 't', what);
            check(under != 'l' || here == 'l', what);
            check(here != 'b' || under == 'b', what);      // b is below the rest
        }
    // The green pillar, radius 16, stands in the middle of square (9, 3).
    const int px = 9 * SIZE + 32, py = ((int)rows.size() - 3) * SIZE - 32;
    check(std::abs(s.x - px) >= 32 || std::abs(s.y - py) >= 32, what);
    // Facing into the map, not at the nearest wall.
    const double a = s.angle * M_PI / 180;
    for (int far = 16; far <= 64; far += 16)
        check(cell(s.x + (int)std::lround(far * std::cos(a)),
                   s.y + (int)std::lround(far * std::sin(a))) != '#', what);
}

int main(int, char** argv)
{
    const std::string wad = std::string("'") + argv[0] + ".wad'";
    const std::string make = "python3 " SCRIPTS "make_view_fixture.py' " + wad;
    const std::string view = "python3 " SCRIPTS "viewpoints.py' " + wad + " MAP01";
    int status;

    for (const std::string& line : split_lines(run(make, &status)))
        if (line.rfind("row ", 0) == 0)
            rows.push_back(line.substr(4));
    check(status == 0 && !rows.empty(), "the fixture maker writes the map");
    if (rows.empty())
        return check_summary("viewpoints_test");

    const std::string all = run(view + " --per-class 20", &status);
    check(status == 0, "viewpoints.py runs on the fixture");
    check(all.rfind("# MAP01: paste after -warp 1\n", 0) == 0, "the first line gives -warp");

    std::set<std::string> seen;            // "class:letter"
    for (const Spot& s : spots(all)) {
        check_standable(s);
        seen.insert(s.cls + ":" + cell(s.x, s.y));
        if (s.cls == "door")
            check(s.text.find("faces door sector 3 (line special 1)") != std::string::npos,
                  s.text.c_str());
        if (s.cls == "lift")
            check(s.text.find("faces lift sector 5 (line special 62)") != std::string::npos,
                  s.text.c_str());
        if (s.cls == "liquid")
            check(s.text.find("NUKAGE1, damaging") != std::string::npos, s.text.c_str());
    }
    // Each class finds its sectors and no others. The shut door (d) and the
    // crawlspace (t) hold no one.
    const std::set<std::string> want = {
        "start:a", "teleport:r", "sky:s", "liquid:b", "door:a", "lift:a", "light:f",
        "room:a", "room:b", "room:s", "room:r", "room:l", "room:f",
        "sight:a", "sight:b", "sight:s", "sight:r", "sight:l", "sight:f" };
    check(seen == want, "each class lists exactly its own sectors");
    if (seen != want)
        std::printf("%s", all.c_str());

    const std::vector<Spot> one = spots(run(view + " --class room --per-class 1", &status));
    check(one.size() == 1 && one[0].cls == "room" && one[0].sector == 0,
          "--class and --per-class pick the largest room");

    // A broken or missing map ends in one line and a non-zero exit.
    const std::string broken[] = { view + "7", view + " --class room",
                                   view + " --class room" };
    const std::string mode[] = { "", " no-nodes", " short-sectors" };
    for (int i = 0; i < 3; i++) {
        run(make + mode[i], &status);
        const std::string out = run(broken[i], &status);
        check(status != 0 && split_lines(out).size() == 1 && out.rfind("viewpoints: ", 0) == 0,
              out.c_str());
    }
    std::remove((std::string(argv[0]) + ".wad").c_str());

    return check_summary("viewpoints_test");
}
