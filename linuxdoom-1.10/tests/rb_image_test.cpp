// rb_image_test.cpp — PNG load + box-average downscale (DOOM-0042).
//
// Fixture is a committed PNG in tests/fixtures/ — no fragile on-the-fly generation.
// rb_image_solid.png is a solid 180-grey 64x128 field, so a downscale must preserve ~180
// everywhere: a clean box-average check. make_bringup_hero.py first wrote it; it moved here
// (DOOM-0452) so the DOOM-0042 plan's removal of the bring-up set cannot break this test.
//
// The path is anchored to DOOM_TESTS_ROOT (the absolute path of linuxdoom-1.10/, passed by
// the Makefile) rather than being CWD-relative. It used to be a bare "../assets/..." literal,
// which resolved only when the binary was run from linuxdoom-1.10/ — true under `make test`,
// but running the binary directly from anywhere else failed inside the image loader and
// reported as a mysterious test failure rather than a wrong working directory.
#include "check_util.h"

#include <cstdio>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../rb_image.c"   // single-TU: pulls in the stb impl + wrappers.
                           // (rb_image.h self-guards its decls with extern "C".)

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."     /* fallback == the old CWD-relative behaviour */
#endif
static const char* SOLID = DOOM_TESTS_ROOT "/tests/fixtures/rb_image_solid.png";

// DOOM-0755: a 16x16 PNG whose IDAT inflates to 64 MiB of zeros (65 KB on disk). Made by
// tests/fixtures/png_inflate_bomb.png's recipe: zlib.compress(b"\0" * (64 << 20), 9) as
// the only IDAT of an RGBA8 16x16 image. The header passes any edge cap, so only a bound
// on what the decoder may allocate stops stb's output buffer doubling to 64 MiB.
static const char* BOMB = DOOM_TESTS_ROOT "/tests/fixtures/png_inflate_bomb.png";

// DOOM-0757: files a user's asset folder may hold that are not a usable PNG. Each loader
// must refuse them cleanly. Made by a few lines of Python:
//   png_empty.png       -- zero bytes.
//   png_not_a_png.png   -- one line of text.
//   png_truncated.png   -- the first 60 bytes of rb_image_solid.png: the signature and a
//                          whole 64x128 IHDR, then the image data cut short.
//   png_huge_header.png -- a valid 1000000x1000000 RGBA8 IHDR (correct CRC), one IDAT of
//                          64 zero bytes, and IEND: stb_image's own size limit refuses it.
static const char* const MALFORMED[] = {
    DOOM_TESTS_ROOT "/tests/fixtures/png_empty.png",
    DOOM_TESTS_ROOT "/tests/fixtures/png_not_a_png.png",
    DOOM_TESTS_ROOT "/tests/fixtures/png_truncated.png",
    DOOM_TESTS_ROOT "/tests/fixtures/png_huge_header.png",
};
static const char* const TRUNCATED = MALFORMED[2];

static void malformed_files_fail_cleanly()
{
    for (const char* path : MALFORMED)
    {
        rb_image_t im = {};
        int w = 0, h = 0;
        const bool loadRefused = rb_image_load(path, &im) == 0 && im.pixels == nullptr;
        const bool cappedRefused = rb_image_load_capped(path, 4096, &im, &w, &h) == RB_IMG_FAIL
                                   && im.pixels == nullptr;
        check(loadRefused, "rb_image_load refuses a malformed file and leaves the image empty");
        check(cappedRefused, "rb_image_load_capped refuses a malformed file and leaves the image empty");
        if (!loadRefused || !cappedRefused) std::printf("  (file was %s)\n", path);
        if (path != TRUNCATED)
            check(rb_image_info(path, &w, &h) == 0, "rb_image_info refuses a file with no readable header");
    }
    // The truncated file's header is whole, so its size reads; only the decode must fail.
    int w = 0, h = 0;
    check(rb_image_info(TRUNCATED, &w, &h) == 1 && w == 64 && h == 128,
          "rb_image_info reads the size of a file whose header is whole and data cut short");
}

// Peak resident memory, in KiB, of a child process that runs one capped load of path.
// A child, so the parent's own earlier allocations do not count.
static long capped_load_peak_kib(const char* path, int* rc_out)
{
    const pid_t pid = fork();
    if (pid == 0)
    {
        rb_image_t im;
        int w = 0, h = 0;
        const int rc = rb_image_load_capped(path, 4096, &im, &w, &h);
        if (rc == RB_IMG_OK) rb_image_free(&im);
        _exit(rc);
    }
    int st = 0;
    if (pid < 0 || waitpid(pid, &st, 0) != pid || !WIFEXITED(st)) { *rc_out = -1; return -1; }
    *rc_out = WEXITSTATUS(st);
    struct rusage ru;
    getrusage(RUSAGE_CHILDREN, &ru);
    return ru.ru_maxrss;
}

int main()
{
    rb_image_t img;

    {
        int rc = 0;
        const long kib = capped_load_peak_kib(BOMB, &rc);
        check(rc == RB_IMG_FAIL, "DOOM-0755: the inflate bomb is refused, not decoded");
        check(kib > 0 && kib < 32 * 1024,
              "DOOM-0755: refusing the inflate bomb never holds 32 MiB (stb's buffer stops at the budget)");
        if (!(kib > 0 && kib < 32 * 1024)) std::printf("  (child peak was %ld KiB)\n", kib);
    }

    int missing = rb_image_load("/does/not/exist.png", &img);
    check(missing == 0, "loading a missing file fails cleanly (never crashes)");
    malformed_files_fail_cleanly();

    int loaded = rb_image_load(SOLID, &img);
    check(loaded == 1, "the solid-grey fixture PNG loads");
    if (loaded != 1)
    {
        std::printf("  (fixture path was %s)\n", SOLID);
        return check_summary("rb_image");
    }

    check(img.w == 64 && img.h == 128, "fixture decodes at its authored 64x128 size");
    check(img.pixels[0] >= 176 && img.pixels[0] <= 184, "first texel is the authored ~180 grey");
    check_eq_int(img.pixels[3], 255, "an RGB source decodes to opaque alpha");

    int iw = 0, ih = 0;
    check(rb_image_info(SOLID, &iw, &ih) == 1 && iw == 64 && ih == 128,
          "rb_image_info reads the 64x128 size from the header without decoding");
    {
        // DOOM-0669: one open sizes and decodes the file, so no swap can slip between.
        rb_image_t capped = {};
        int cw = 0, ch = 0;
        check(rb_image_load_capped(SOLID, 100, &capped, &cw, &ch) == RB_IMG_TOO_BIG
                  && cw == 64 && ch == 128 && capped.pixels == nullptr,
              "a capped load refuses an edge over the cap, reports the size, decodes nothing");
        check(rb_image_load_capped(SOLID, 128, &capped, &cw, &ch) == RB_IMG_OK
                  && capped.w == 64 && capped.h == 128 && capped.pixels != nullptr,
              "a capped load decodes a picture whose longest edge equals the cap");
        rb_image_free(&capped);
        check(rb_image_load_capped("/does/not/exist.png", 128, &capped, &cw, &ch) == RB_IMG_FAIL,
              "a capped load of a missing file fails cleanly");
    }
    int fw = 0, fh = 0;
    rb_image_fit_max(64, 128, 32, &fw, &fh);
    check(fw == 16 && fh == 32, "rb_image_fit_max predicts the downscaled 16x32");

    check(rb_image_downscale_max(&img, 32) == RB_DS_DONE,   // longest edge 128 -> 32
          "a downscale that happens reports RB_DS_DONE, so the caller can log it");
    check(img.w == 16 && img.h == 32, "downscale to a 32px longest edge preserves aspect (16x32)");
    check(rb_image_downscale_max(&img, 32) == RB_DS_NONE,
          "an image that already fits reports RB_DS_NONE");

    bool greyOk = true, alphaOk = true;
    for (int i = 0; i < img.w * img.h; i++)
    {
        if (img.pixels[i * 4 + 0] < 176 || img.pixels[i * 4 + 0] > 184) greyOk = false;
        if (img.pixels[i * 4 + 3] != 255) alphaOk = false;
    }
    check(greyOk, "box-average downscale keeps a solid field at ~180 everywhere");
    check(alphaOk, "downscale keeps every texel opaque");

    rb_image_free(&img);
    return check_summary("rb_image");
}
