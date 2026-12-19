// menu_slider_test.cpp -- C166 (2026-12-17 review): a crisp menu slider's fill
// cannot overflow. m_menu.c computed barW * num / den and clamped AFTER, so a
// config value far out of range (mouse_sensitivity is deliberately not clamped
// on load: players set it past the slider's 9) overflowed the multiply.
// MenuSliderFill (menu_slider.h) clamps num to 0..den first.
#include <climits>

#include "../menu_slider.h"
#include "check_util.h"

int main()
{
    const int barW = 384;   // dispW / 5 on a 1920-wide display

    // In range: the same widths the old formula drew.
    for (int den = 1; den <= 15; den++)
        for (int num = 0; num <= den; num++)
            if (MenuSliderFill(barW, num, den) != barW * num / den)
                check(false, "an in-range value fills barW * num / den, as before");
    check_eq_int(MenuSliderFill(barW, 5, 9), 213, "sensitivity 5 of 9 fills 213 of 384");

    // Out of range: full or empty, never wrapped.
    check_eq_int(MenuSliderFill(barW, 20, 9), barW, "a sensitivity of 20 fills the bar");
    check_eq_int(MenuSliderFill(barW, INT_MAX, 9), barW,
                 "INT_MAX fills the bar instead of overflowing barW * num");
    check_eq_int(MenuSliderFill(barW, -1, 9), 0, "a negative value fills nothing");
    check_eq_int(MenuSliderFill(barW, INT_MIN, 9), 0,
                 "INT_MIN fills nothing instead of overflowing");
    check_eq_int(MenuSliderFill(barW, 3, 0), barW, "a den below 1 is read as 1");

    return check_summary("menu_slider");
}
