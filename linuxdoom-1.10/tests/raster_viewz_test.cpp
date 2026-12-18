// raster_viewz_test — DOOM-0761 (2026-12-17 review): the viewZ tag the raster scene pass
// writes in DIRECT's alpha (formulas/view_depth.glsl) reaches its readers intact.
//
// No GPU harness runs these shaders, so the checks read the source with its comments
// blanked (scrape_util.h) and assert the shape of each guard.

#include "scrape_util.h"

#include <string>

static std::string code(const char* rel)
{
    return scrape_strip_comments(scrape_read(std::string(DOOM_TESTS_ROOT) + "/" + rel));
}

// The text with every run of whitespace squeezed to one space.
static std::string squeeze(const std::string& s)
{
    std::string o;
    for (char c : s)
    {
        const bool ws = std::isspace((unsigned char)c) != 0;
        if (ws && (o.empty() || o.back() == ' ')) continue;
        o += ws ? ' ' : c;
    }
    return o;
}

static bool has(const std::string& s, const char* text) { return s.find(text) != std::string::npos; }

int main()
{
    const std::string cf = squeeze(code("shaders/composite.frag"));

    // C62: the tag is a sentinel (sky, sprite, weapon), and a filtered read blends it with
    // its neighbour below 100% render scale, so the weapon's outline took the bloom and the
    // sky's edge took invulnerability's invert. composite.frag reads the colour filtered and
    // the tag from one texel, as ssao.frag and the bloom extract do.
    check(!has(cf, "textureLod(directTex, suv, 0.0), aoTex"),
          "C62: composite.frag does not hand sceneRecombineParts a filtered DIRECT alpha");
    check(has(cf, ".a = texelFetch(directTex,"),
          "C62: composite.frag reads DIRECT's viewZ tag with texelFetch");

    return check_summary("raster_viewz_test");
}
