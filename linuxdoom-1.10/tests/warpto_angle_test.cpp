// warpto_angle_test.cpp — DOOM-0764: -warpto prints the facing in degrees,
// the unit it takes.
//
// G_WarpToSpot printed angle=mo->angle>>24, 0 to 255 BAM units, while -warpto
// reads its angle in degrees; pasting the printed spot back gave the wrong
// facing. It now prints AngleToWholeDegrees (tables.h), the rounding the F12
// shot note (G_DevShotInfo) already used. G_WarpToSpot needs a level, so its
// printf is read here.
#include <string>

#include "../tables.h"
#include "wiring_util.h"

int main()
{
    check_eq_int((int)AngleToWholeDegrees(0), 0, "east is 0 degrees");
    check_eq_int((int)AngleToWholeDegrees(ANG90), 90, "ANG90 is 90 degrees");
    check_eq_int((int)AngleToWholeDegrees(ANG180), 180, "ANG180 is 180 degrees");
    check_eq_int((int)AngleToWholeDegrees(ANG270), 270, "ANG270 is 270 degrees");
    // -warpto's own conversion, degrees * ANG90 / 90, must come back unchanged.
    for (int deg = 0; deg < 360; deg++)
	check_eq_int((int)AngleToWholeDegrees((angle_t)(((long long)deg * ANG90) / 90)), deg,
		     "a -warpto angle round-trips through the printed degrees");
    check_eq_int((int)AngleToWholeDegrees(0xffffffffu), 0,
		 "an angle just short of a full turn rounds to 0, never 360");

    const std::string g = scrape_strip_code(slurp("g_devtools.c"));
    std::string b;
    if (get_body("g_devtools.c", g, "G_WarpToSpot", &b))
    {
	check(nows(b).find("AngleToWholeDegrees(mo->angle)") != std::string::npos,
	      "G_WarpToSpot prints the facing in degrees");
	check(nows(b).find("mo->angle>>24") == std::string::npos,
	      "G_WarpToSpot no longer prints BAM units");
    }
    return check_summary("warpto_angle");
}
