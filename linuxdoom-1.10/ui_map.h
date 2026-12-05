// ui_map.h -- DOOM-0676: map 320-wide UI x to display pixels and back.
//
// The paletted 2D overlay (screens[0]) is logicalw logical pixels wide
// (SCREENWIDTH/HIRES) and fills the display rectangle the crisp menu draws in
// (dispw pixels). 320-wide UI art sits wsdelta logical pixels in from the
// overlay's left edge (WIDESCREENDELTA, 0 at 4:3), so a UI x moves by wsdelta
// before it scales. Both answer 0 for a zero width rather than divide by it.
#ifndef UI_MAP_H
#define UI_MAP_H

static inline int UI_ToDisplayX(int vx, int wsdelta, int logicalw, int dispw)
{
    return logicalw > 0 ? (vx + wsdelta) * dispw / logicalw : 0;
}

static inline int UI_FromDisplayX(int dx, int wsdelta, int logicalw, int dispw)
{
    return dispw > 0 ? dx * logicalw / dispw - wsdelta : 0;
}

#endif
