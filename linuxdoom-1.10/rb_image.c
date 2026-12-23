#include "rb_image.h"
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#ifdef _WIN32
#include <io.h>          /* open / close */
#else
#include <unistd.h>      /* close */
#endif

/* DOOM-0755: stb_image checks no size before it inflates. Its output buffer doubles
   until the data ends, so a PNG with a 16x16 header and a 64 KB IDAT asks for 64 MiB,
   and a larger one for up to 2 GiB. rb_image_load_capped sets a per-thread budget from
   the header's size; any one allocation over it fails, and stb returns NULL. 0 means no
   budget (rb_image_load). No edit to the vendored header. */
static __thread size_t rb_stbi_budget;
static void* rb_stbi_malloc(size_t n) {
    return (rb_stbi_budget && n > rb_stbi_budget) ? NULL : malloc(n);
}
static void* rb_stbi_realloc(void* p, size_t n) {
    return (rb_stbi_budget && n > rb_stbi_budget) ? NULL : realloc(p, n);
}
#define STBI_MALLOC(n)     rb_stbi_malloc(n)
#define STBI_REALLOC(p, n) rb_stbi_realloc(p, n)
#define STBI_FREE(p)       free(p)

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG            /* v1 ships PNG heroes/derived only */
/* Do NOT define STBI_NO_STDIO, not even to 0: stb_image tests it with #ifndef,
   so any definition strips out the file-path loader stbi_load(path, ...). */
/* STBI_ONLY_PNG leaves two int-overflow helpers (stbi__mul2shorts_valid /
   stbi__addints_valid) compiled-but-unused, so vendored stb_image.h trips
   -Wunused-function under -Wall. We don't edit vendored code (dependency rule),
   and can't drop STBI_ONLY_PNG without pulling in every decoder — so scope-silence
   just this header's warnings, not the project's. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_image.h"
#pragma GCC diagnostic pop

/* DOOM-0202: PNG *writer* (stbi_write_png), used by the -shotverify headless
   screenshot / visual-regression capture in r_vulkan.cpp. Same vendored-stb
   pattern as the loader above (ADR docs/decisions/0002). Implementation lives
   here so the 1.7k-line header is compiled once in this small C TU, not in the
   big r_vulkan.cpp. r_vulkan.cpp and i_video.c include the header for its
   declarations, so a changed signature reaches them. */
#define STB_IMAGE_WRITE_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_image_write.h"
#pragma GCC diagnostic pop

/* DOOM-0294: first free dev-shots/shot-NNNN.png, so a shot never silently
   replaces an earlier one. Lives here rather than in either present path because
   both need it and they are in different languages and translation units.
   DOOM-0669: the name is claimed by an exclusive create, not checked and created
   later, so two running games cannot pick the same one; the caller then writes over
   the empty file, and removes it if that write fails. Any error but "already there"
   hands the path back, so the caller's write fails and names the real cause. */
int rb_devshot_path(char* out, int outsz) {
    int i;
#ifdef _WIN32
    mkdir("dev-shots");			// Windows mkdir takes no mode arg
#else
    mkdir("dev-shots", 0755);
#endif
    for (i = 1; i <= 9999; i++) {
        int fd;
        snprintf(out, (size_t)outsz, "dev-shots/shot-%04d.png", i);
        fd = open(out, O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd >= 0) { close(fd); return 1; }
        if (errno != EEXIST) return 1;
    }
    out[0] = '\0';
    return 0;
}

int rb_image_load(const char* path, rb_image_t* out) {
    int w = 0, h = 0, comp = 0;
    unsigned char* p = stbi_load(path, &w, &h, &comp, 4);   /* force RGBA */
    if (!p) return 0;
    out->pixels = p; out->w = w; out->h = h;
    return 1;
}

int rb_image_info(const char* path, int* w, int* h) {
    int comp = 0;
    return stbi_info(path, w, h, &comp) ? 1 : 0;
}

int rb_image_load_capped(const char* path, int max_edge, rb_image_t* out, int* w, int* h) {
    int comp = 0, dw = 0, dh = 0, rc = RB_IMG_FAIL;
    unsigned char* p;
    FILE* f = stbi__fopen(path, "rb");     /* stb's own open: UTF-8 paths on Windows */
    *w = *h = 0;
    if (!f) return RB_IMG_FAIL;
    if (stbi_info_from_file(f, w, h, &comp)) {          /* restores the file position */
        if (*w > max_edge || *h > max_edge)
            rc = RB_IMG_TOO_BIG;
        else {
            /* DOOM-0755: 8 bytes a pixel is a 16-bit RGBA row; doubled because stb grows
               its compressed-data buffer by doubling; 1 MiB covers small images' slack. */
            rb_stbi_budget = (size_t)*w * (size_t)*h * 16 + ((size_t)1 << 20);
            p = stbi_load_from_file(f, &dw, &dh, &comp, 4);
            rb_stbi_budget = 0;
            if (p) {
                out->pixels = p; out->w = dw; out->h = dh;
                rc = RB_IMG_OK;
            }
        }
    }
    fclose(f);
    return rc;
}

void rb_image_fit_max(int w, int h, int max_edge, int* nw, int* nh) {
    int longest = w > h ? w : h;
    *nw = w; *nh = h;
    if (longest <= max_edge || longest == 0) return;
    double s = (double)max_edge / (double)longest;
    *nw = (int)(w * s); if (*nw < 1) *nw = 1;
    *nh = (int)(h * s); if (*nh < 1) *nh = 1;
}

/* Box-filter downscale so the longest edge is <= max_edge. Averages the source
   texels covered by each destination texel (fractional box, area-weighted-ish via
   nearest integer coverage — good enough for material maps at <=1024). */
int rb_image_downscale_max(rb_image_t* img, int max_edge) {
    int nw, nh;
    rb_image_fit_max(img->w, img->h, max_edge, &nw, &nh);
    if (nw == img->w && nh == img->h) return RB_DS_NONE;
    unsigned char* dst = (unsigned char*)malloc((size_t)nw * nh * 4);
    if (!dst) return RB_DS_OOM;             /* never crash; the caller must not upload it */
    for (int y = 0; y < nh; y++) {
        int sy0 = (int)((double)y     * img->h / nh);
        int sy1 = (int)((double)(y+1) * img->h / nh); if (sy1 <= sy0) sy1 = sy0 + 1;
        for (int x = 0; x < nw; x++) {
            int sx0 = (int)((double)x     * img->w / nw);
            int sx1 = (int)((double)(x+1) * img->w / nw); if (sx1 <= sx0) sx1 = sx0 + 1;
            // DOOM-0229: 64-bit sums, so no source size can overflow them. A
            // 32-bit sum overflows once one output texel covers more than
            // 2^32 / 255 (about 16.8 million) source texels of 255.
            uint64_t acc[4] = {0,0,0,0}, cnt = 0;
            for (int sy = sy0; sy < sy1 && sy < img->h; sy++)
                for (int sx = sx0; sx < sx1 && sx < img->w; sx++) {
                    const unsigned char* sp = img->pixels + ((size_t)sy * img->w + sx) * 4;
                    for (int c = 0; c < 4; c++) acc[c] += sp[c];
                    cnt++;
                }
            unsigned char* dp = dst + ((size_t)y * nw + x) * 4;
            for (int c = 0; c < 4; c++) dp[c] = (unsigned char)(cnt ? acc[c] / cnt : 0);
        }
    }
    /* The old buffer came from stbi_load (malloc'd by stb's default allocator);
       free it with plain free() here since we're replacing it with our own
       malloc'd buffer. rb_image_free's stbi_image_free() also just calls free()
       under the hood, so freeing either buffer through either path is safe. */
    free(img->pixels);
    img->pixels = dst; img->w = nw; img->h = nh;
    return RB_DS_DONE;
}

void rb_image_free(rb_image_t* img) {
    if (img && img->pixels) { stbi_image_free(img->pixels); img->pixels = NULL; }
}
