// sprite_size_test.cpp — DOOM-0760: a sprite quad is as wide as the atlas tile it samples.
//
// Why this exists: sprite_patch took the quad's height from the atlas tile, which
// AtlasClampTile cuts to RB_ATLAS_WIDTH, but its width from r_data.c's spritewidth, the
// header's raw width. On a crafted WAD with a sprite wider than the atlas, the quad's UVs ran
// past its tile into the next one. Stock sprites are far narrower, so they never differed.
//
// Contract (source scrape: these functions need the engine and the atlas):
//   1. sprite_patch and model_verts read the quad's width from sprite_w, never spritewidth.
//   2. ensure_sprite_sizes fills sprite_w after tile_size, which applies the atlas clamp.
#include <string>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

#include "check_util.h"
#include "scrape_util.h"

int main()
{
    const std::string src = scrape_strip_comments(scrape_read(DOOM_TESTS_ROOT "/r_mesh.c"));
    std::string body;

    // 1.
    for (const char* fn : {"sprite_patch", "model_verts"})
    {
        const bool found = scrape_body_of(src, fn, &body);
        check(found, (std::string(fn) + " is defined in r_mesh.c").c_str());
        if (!found) continue;
        check(body.find("spritewidth[") == std::string::npos,
              (std::string(fn) + " does not take the quad's width from the raw spritewidth").c_str());
        check(body.find("sprite_w[") != std::string::npos,
              (std::string(fn) + " takes the quad's width from the clamped sprite_w").c_str());
    }

    // 2.
    if (scrape_body_of(src, "ensure_sprite_sizes", &body))
    {
        const size_t tile = scrape_call_pos(body, "tile_size");
        check(tile != std::string::npos && body.find("sprite_w[i] = (short)", tile) != std::string::npos,
              "ensure_sprite_sizes fills sprite_w after tile_size's clamp");
    }
    else
        check(false, "ensure_sprite_sizes is defined in r_mesh.c");

    return check_summary("sprite_size_test");
}
