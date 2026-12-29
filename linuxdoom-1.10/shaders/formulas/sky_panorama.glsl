// sky_panorama.glsl — DOOM-0141/0162: where a pixel reads the classic sky panorama, one copy
// for the raster sky (mesh.frag's shadeSky) and the traced one (pathtrace.comp's skyPanorama).
// A cylindrical projection keyed on the view yaw, exactly like classic DOOM: 90 degrees of
// view span one sky-texture width, and the 128px sky pins its row 100 to the horizon at screen
// centre. The includer defines PI.
#ifndef SKY_PANORAMA_GLSL
#define SKY_PANORAMA_GLSL

// The below-horizon haze's colour (DOOM-0143): mid grey in the level's sky tint (DOOM-0509).
// The haze mixes display-encoded colours, so the linear tint is encoded here, near enough.
vec3 skyMistColor(vec3 tint) { return 0.5 * sqrt(tint); }

// The panorama's texel column for a pixel at ndcX (-1 left .. +1 right) looking along yaw
// (radians), on a sky texture of size sz. The column REPEAT-wraps for the 360 degrees.
float skyColumn(float yaw, float ndcX, vec2 sz)
{
    // DOOM's sky column is viewangle + xtoviewangle[x], and xtoviewangle is
    // +left/-right; ndcX is -left/+right, so the screen term is -atan(ndcX).
    float ang = yaw - atan(ndcX);
    return ang / (PI * 0.5) * sz.x;
}

// The panorama's texel row for a pixel at suvY (0 top .. 1 bottom of the frame) and ndcX, on
// a sky texture of size sz.
float skyRow(float suvY, float ndcX, vec2 sz)
{
    // DOOM's fixed sky scale -- one 320x200 logical screen pixel per texel, with the
    // texture's skytexturemid (row 100) pinned to the horizon at screen centre, as classic
    // r_sky (dc_texturemid = skytexturemid = 100<<FRACBITS, dc_iscale = FRACUNIT).
    // The sqrt makes it a true cylinder around the viewer. A perspective view stretches the
    // sky sideways towards the frame's edges; without the same stretch upwards, mountains
    // widen and squash as they cross the screen, which reads as an absurdly wide field of
    // view. It is 1 at screen centre, so the scale there is still classic's.
    float row = 100.0 + (suvY - 0.5) * 200.0 / sqrt(1.0 + ndcX * ndcX);
    // DOOM-0143/0162: below the horizon the fixed scale runs row past the 128px sky texture.
    // Classic never draws sky there, so the pixel is undefined: the vertical REPEAT wraps to
    // the bright top-of-sky rows (a bright band), and clamping to the base row squashed the
    // panorama into the DOOM-0076 black band. Clamp to stop the bright wrap; skyHorizonHaze
    // then fades the below-horizon strip into mist, so the sky dissolves at the wall line
    // rather than showing either seam.
    return min(row, sz.y - 0.5);
}

// The below-horizon haze: 0 at and above the horizon, 1 at the wall line, wherever that sits.
float skyHorizonHaze(float suvY) { return smoothstep(0.50, 0.63, suvY); }

#endif // SKY_PANORAMA_GLSL
