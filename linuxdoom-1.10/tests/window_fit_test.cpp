// window_fit_test.cpp — DOOM-0831: with -windowed the window opens inside the screen.
//
//   1. FitWindow keeps the shape, and leaves a window that already fits alone.
//   2. I_CreateWindow asks it with the display's usable area, but keeps a size the
//      player chose with -2, -3 or -scale.
//
// Build/run: `make test` (from linuxdoom-1.10/). No display.
#include "wiring_util.h"

#include "../window_fit.h"

#include <string>

static void fit(int w, int h, int maxw, int maxh, int ew, int eh, const char* what)
{
    FitWindow(&w, &h, maxw, maxh);
    check(w == ew && h == eh, what);
}

int main()
{
    fit(1536, 800, 1280, 800, 1280, 666, "the reported 1536-wide window fits a 1280x800 screen");
    fit(1708, 800, 1920, 1080, 1708, 800, "a window that fits is left alone");
    fit(1280, 800, 1280, 800, 1280, 800, "an exact fit is left alone");
    fit(1000, 900, 1920, 720, 800, 720, "too tall shrinks by its height");
    fit(1708, 800, 0, 0, 1708, 800, "an unknown screen size changes nothing");
    fit(100000, 1, 10, 10, 10, 1, "no side reaches zero");

    std::string b;
    if (get_body("i_video.c", scrape_strip_comments(slurp("i_video.c")), "I_CreateWindow", &b))
        check(nows(b).find("if(!scaleasked&&SDL_GetDisplayUsableBounds(0,&area)==0)"
                           "FitWindow(&w,&h,area.w,area.h);") != std::string::npos,
              "I_CreateWindow fits the default size to the display");

    return check_summary("window_fit_test");
}
