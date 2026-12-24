// menu_layout.h -- where a menu's parts go (m_menu.c).
// No DOOM headers, so tests/menu_layout_test.cpp can call it.
#ifndef MENU_LAYOUT_H
#define MENU_LAYOUT_H

// The Classic bitmap Options menu: where its rows and its OPTIONS banner start on
// a 320x200 screen, before the menu is slid up clear of the status bar.
#define OPTIONS_ROWS_Y		37
#define OPTIONS_BANNER_Y	15

// The banner's top when the rows start at rowsY. It moves up with the rows, so it
// stays clear of the first one. Below 0 there is no room and it is not drawn.
static inline int MenuBannerY (int rowsY)
{
    return OPTIONS_BANNER_Y - (OPTIONS_ROWS_Y - rowsY);
}

#endif
