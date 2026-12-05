// ui_map_test.cpp -- DOOM-0676: the 320-wide UI canvas maps to display pixels
// through the widescreen offset, both ways (ui_map.h).
#include "check_util.h"
#include "../ui_map.h"

int main()
{
    // 4:3: logical 320, no offset -- the plain 320 -> display scale.
    check_eq_int(UI_ToDisplayX(0, 0, 320, 1280), 0, "4:3: UI x 0 is display x 0");
    check_eq_int(UI_ToDisplayX(160, 0, 320, 1280), 640, "4:3: UI centre is display centre");
    check_eq_int(UI_FromDisplayX(640, 0, 320, 1280), 160, "4:3: display centre is UI centre");

    // 16:9 at 1920 wide: logical 427, offset 53. UI x 0 sits 53 logical pixels in.
    check_eq_int(UI_ToDisplayX(0, 53, 427, 1920), 238, "16:9: UI x 0 lands at the offset, not the display edge");
    check_eq_int(UI_ToDisplayX(160, 53, 427, 1920), 957, "16:9: UI centre lands at the display centre");
    check_eq_int(UI_FromDisplayX(960, 53, 427, 1920), 160, "16:9: display centre is UI centre");
    check_eq_int(UI_FromDisplayX(239, 53, 427, 1920), 0, "16:9: the offset maps back to UI x 0");

    // Round trip across the canvas stays within one UI pixel.
    for (int vx = 0; vx <= 320; vx += 8)
    {
        const int back = UI_FromDisplayX(UI_ToDisplayX(vx, 53, 427, 1920), 53, 427, 1920);
        check(back == vx || back == vx - 1, "16:9: UI -> display -> UI round trip");
    }

    // A zero size answers 0 rather than dividing by it.
    check_eq_int(UI_ToDisplayX(10, 0, 0, 1280), 0, "no logical width: 0, no division");
    check_eq_int(UI_FromDisplayX(10, 0, 320, 0), 0, "no display width: 0, no division");

    return check_summary("ui_map");
}
