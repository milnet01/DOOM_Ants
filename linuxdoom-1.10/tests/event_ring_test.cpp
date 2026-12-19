// event_ring_test.cpp — DOOM-0765 (C136): a burst of input cannot overrun the event
// ring, so a key-up is never lost and a key never sticks.
//
// D_PostEvent wrote every event and moved the head with no full check: past 64 events
// the oldest were overwritten, and exactly 64 made head == tail, which reads as empty.
// D_EventRingPush (d_event_ring.h) now drops the new event when the ring is full. The
// mouse half: I_GetEvent posted one ev_mouse per SDL motion event, the usual way to
// fill the ring; I_StartTic now sums the motion and posts it once. That path needs the
// SDL event loop, so it is scraped.
#include <string>

#include "../d_event_ring.h"
#include "check_util.h"
#include "scrape_util.h"

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

static event_t ring[MAXEVENTS];

int main()
{
    int head = 0, tail = 0, pushed = 0;
    for (int i = 0; i < MAXEVENTS; i++)
    {
        event_t ev = {};
        ev.type = ev_keyup;
        ev.data1 = i;
        if (D_EventRingPush(ring, &head, tail, &ev))
            pushed++;
    }
    check(head != tail, "a full ring does not read as empty");
    check(pushed == MAXEVENTS - 1, "the ring holds MAXEVENTS-1 events and drops the rest");

    int expect = 0;
    bool inorder = true;
    for (; tail != head; tail = (tail + 1) & (MAXEVENTS - 1), expect++)
        if (ring[tail].data1 != expect) inorder = false;
    check(inorder && expect == MAXEVENTS - 1, "the oldest events survive, in order");

    const std::string src = scrape_strip_code(scrape_read(std::string(DOOM_TESTS_ROOT) + "/i_video.c"));
    std::string getev, starttic, dmain;
    check(scrape_body_of(src, "I_GetEvent", &getev), "i_video.c defines I_GetEvent");
    check(scrape_body_of(src, "I_StartTic", &starttic), "i_video.c defines I_StartTic");
    const size_t motion = getev.rfind("case SDL_MOUSEMOTION");   // the posting switch, after -noinput's
    const size_t next = getev.find("case ", motion + 1);
    check(motion != std::string::npos && next != std::string::npos
              && getev.substr(motion, next - motion).find("D_PostEvent") == std::string::npos,
          "a motion event is summed, not posted one by one");
    const size_t poll = starttic.find("SDL_PollEvent");
    const size_t post = scrape_call_pos(starttic, "I_PostMouseMotion");
    check(poll != std::string::npos && post != std::string::npos && post > poll,
          "I_StartTic posts the summed motion once, after the drain");

    check(scrape_body_of(scrape_strip_code(scrape_read(std::string(DOOM_TESTS_ROOT) + "/d_main.c")),
                         "D_PostEvent", &dmain), "d_main.c defines D_PostEvent");
    check(scrape_call_pos(dmain, "D_EventRingPush") != std::string::npos, "D_PostEvent goes through D_EventRingPush");

    return check_summary("event_ring");
}
