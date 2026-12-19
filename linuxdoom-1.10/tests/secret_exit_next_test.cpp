// secret_exit_next_test.cpp — DOOM-0765 (C108): a DOOM II secret exit on a
// map other than MAP15 or MAP31 goes on to the next map.
//
// G_DoCompleted's commercial secret-exit switch named only MAP15 and MAP31, so
// a PWAD's secret exit anywhere else left wminfo.next as the last completed
// level set it, and the game went wherever that pointed -- often back into the
// map just finished. Normal play now goes to the next map; a demo keeps id's
// 1997 rule (DEMO_KEEPS_1997_RULES), since changing the map would desync it.
// G_DoCompleted needs a level and the intermission, so it is read here.
#include <string>

#include "wiring_util.h"

int main()
{
    std::string b;
    if (get_body("g_game.c", scrape_strip_code(slurp("g_game.c")), "G_DoCompleted", &b))
	check(nows(b).find("if(secretexit)switch(gamemap){case15:wminfo.next=30;break;"
			   "case31:wminfo.next=31;break;"
			   "default:if(!DEMO_KEEPS_1997_RULES)wminfo.next=gamemap;}")
		  != std::string::npos,
	      "a DOOM II secret exit elsewhere goes to the next map outside demos");
    return check_summary("secret_exit_next");
}
