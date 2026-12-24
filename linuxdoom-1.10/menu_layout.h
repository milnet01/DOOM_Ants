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

// The room between a crisp menu's columns, and left of them for the skull.
static inline int MenuColumnGap (int rowH)	{ return rowH / 4; }
static inline int MenuColumnMargin (int rowH)	{ return rowH * 3 / 2; }

// The label and value columns of a crisp menu that has values: the label column's
// left edge and the value column's right edge, on a dispW-wide picture. textW is
// the widest label with its value string; barRowW the widest label of a slider
// row, or 0, its bar being a fifth of the picture. gap goes between the two,
// margin is the room the skull needs at the left.
//
// The columns sit at the quarters while every row fits there. On a narrower
// picture they move apart, and past the margins the text shrinks: the return is
// the factor to shrink it by, with gap and margin.
static inline float MenuValueColumns (int dispW, int textW, int barRowW, int gap,
				      int margin, int* colX, int* valRightX)
{
    const int	barW = dispW / 5;
    int		need = barRowW && barRowW + barW > textW ? barRowW + barW : textW;
    float	f = 1.0f;

    *colX      = dispW / 4;
    *valRightX = dispW - dispW / 4;
    if (need <= *valRightX - *colX)
	return f;

    need += gap;
    if (need + 2 * margin <= dispW)
	*colX = (dispW - need) / 2;
    else
    {
	// The bar is a share of the picture, so it does not shrink with the text.
	f = (float)dispW / (float)(textW + gap + 2 * margin);
	if (barRowW && (float)(dispW - barW) / (float)(barRowW + gap + 2 * margin) < f)
	    f = (float)(dispW - barW) / (float)(barRowW + gap + 2 * margin);
	*colX = (int)((float)margin * f);
    }
    *valRightX = dispW - *colX;
    return f;
}

#endif
