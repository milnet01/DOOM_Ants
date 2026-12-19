// net_wait_test.cpp -- DOOM-0711: the net-start wait ends on a quit request
// and after a timeout, not only on Escape.
//
// A scrape test: D_ArbitrateNetStart waits on sockets and SDL, so it cannot run
// here. The wait polls CheckAbort, and no window exists yet, so I_StartTic
// reads no events; SIGTERM became an SDL_QUIT nothing read, and only SIGKILL
// ended the wait.
#include "scrape_util.h"

int main ()
{
    const std::string net = scrape_strip_code (scrape_read (std::string (DOOM_TESTS_ROOT) + "/d_net.c"));
    std::string body;

    check (scrape_body_of (net, "CheckAbort", &body), "d_net.c defines CheckAbort");
    check (scrape_call_pos (body, "I_QuitRequested") != std::string::npos,
	   "CheckAbort asks SDL whether a quit is waiting");
    check (body.find ("netstartbegan") != std::string::npos
	   && body.find ("NETSTART_TIMEOUT_MINUTES") != std::string::npos,
	   "CheckAbort gives up once the wait passes its timeout");

    std::string arb;
    check (scrape_body_of (net, "D_ArbitrateNetStart", &arb), "d_net.c defines D_ArbitrateNetStart");
    check (arb.find ("netstartbegan") != std::string::npos,
	   "D_ArbitrateNetStart starts the timeout's clock");

    const std::string vid = scrape_strip_code (scrape_read (std::string (DOOM_TESTS_ROOT) + "/i_video.c"));
    std::string q;
    check (scrape_body_of (vid, "I_QuitRequested", &q), "i_video.c defines I_QuitRequested");
    check (scrape_call_pos (q, "SDL_QuitRequested") != std::string::npos,
	   "I_QuitRequested peeks SDL's queue for a quit");

    return check_summary ("net_wait_test");
}
