// menu_slider.h -- how much of a crisp menu slider's bar is filled (m_menu.c).
// No DOOM headers, so tests/menu_slider_test.cpp can call it.
#ifndef MENU_SLIDER_H
#define MENU_SLIDER_H

// The filled width of a barW-wide bar showing num out of den. num is held to
// 0..den BEFORE the multiply, so a config value far out of range (a hand-set
// mouse_sensitivity, say) cannot overflow barW * num.
static inline int MenuSliderFill (int barW, int num, int den)
{
    if (den < 1)   den = 1;
    if (num < 0)   num = 0;
    if (num > den) num = den;
    return barW * num / den;
}

#endif
