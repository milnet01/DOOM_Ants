// specular_test.cpp — DOOM-0103: the specular lobe (docs/specs/DOOM-0103-specular-lobe.md).
//
//   INV-1  specBrdf follows GGX with the given roughness (floored at kSpecRoughMin), and
//          is 0 when the view direction is zero or a direction is below the surface.
//          specOn is false when the setting is off or the material is lava, and
//          every specBrdf call in pt_common.glsl and pathtrace.comp sits behind specOn.
//   INV-2  The bake turns the highlight off in shadeSurface and calls no specBrdf.
//   INV-3  gspec is stored with no albedo or division; the composite adds the specular
//          a-trous result (satrous) without albedo; svgf_atrous.comp filters it in its
//          own sums, never with the matte light's and never with albedo (DOOM-0565).
//   INV-6  In mesh.frag the highlight goes into direct, never ambient, its exponent comes
//          from specExponent, and both blocks holding it skip the weapon.
//   INV-7  specBrdf and specExponent are defined only in shaders/formulas/specular.glsl.
//
// INV-1 does not keep a C++ copy of specBrdf. It compiles the shader's own
// specular.glsl, and the Workbench's formulas.glsl it includes, as C++ through the
// small GLSL shim below, so an edit to the shader is what this test runs. The reference
// it is checked against is GGX and height-correlated Smith in their tangent (Lambda)
// forms, as Walter et al. 2007 and Heitz 2014 publish them, not the cosine forms the
// Workbench exports, so a wrong rearrangement cannot agree with itself.
//
// DOOM-0279: the same shim checks the a-trous pass's edge stops in log form against the
// published curves they stand for.
//
// The lava bit is checked against rb_materials.h here rather than in
// shader_mirror_test, because the GLSL constant is compiled in and needs no scrape.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU, no display.
#include "../rb_materials.h"
#include "check_util.h"
#include "scrape_util.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#ifndef DOOM_TESTS_ROOT
#error "DOOM_TESTS_ROOT must be defined (the Makefile passes it)"
#endif

// --- The GLSL shim: just enough of GLSL for formulas.glsl and specular.glsl. ---
namespace glsl {
typedef unsigned int uint;
struct vec3 {
    float x, y, z;
    explicit vec3(float s) : x(s), y(s), z(s) {}
    vec3(float a, float b, float c) : x(a), y(b), z(c) {}
};
static vec3 operator+(vec3 a, vec3 b) { return vec3(a.x + b.x, a.y + b.y, a.z + b.z); }
static vec3 operator-(float s, vec3 a) { return vec3(s - a.x, s - a.y, s - a.z); }
static vec3 operator*(vec3 a, float s) { return vec3(a.x * s, a.y * s, a.z * s); }
static vec3 operator*(float s, vec3 a) { return a * s; }
static vec3 mix(vec3 a, vec3 b, float t)
{
    return vec3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t);
}
static float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static vec3 normalize(vec3 a) { return a * (1.0f / std::sqrt(dot(a, a))); }
static float max(float a, float b) { return a > b ? a : b; }
static float min(float a, float b) { return a < b ? a : b; }
static float clamp(float x, float lo, float hi) { return min(max(x, lo), hi); }
[[maybe_unused]] static float mix(float a, float b, float t) { return a + (b - a) * t; }
[[maybe_unused]] static float smoothstep(float e0, float e1, float x)
{
    float t = clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
// GLSL leaves pow undefined below a base of 0, and a card's exp2(e * log2(b)) gives NaN.
static float pow(float b, float e) { return b < 0.0f ? NAN : std::pow(b, e); }
static float sqrt(float x) { return std::sqrt(x); }
static float abs(float x) { return std::fabs(x); }
static float floor(float x) { return std::floor(x); }
static float mod(float x, float y) { return x - y * std::floor(x / y); }
static float log(float x) { return std::log(x); }
static float exp(float x) { return std::exp(x); }
static float sin(float x) { return std::sin(x); }
static float cos(float x) { return std::cos(x); }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "../shaders/formulas/specular.glsl"
#pragma GCC diagnostic pop
} // namespace glsl

// --- The published reference, in double. ---
struct D3 { double x, y, z; };
static double dot3(const D3& a, const D3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static D3 unit(const D3& a) { double s = 1.0 / std::sqrt(dot3(a, a)); return {a.x * s, a.y * s, a.z * s}; }
static double tan2(double c) { return (1.0 - c * c) / (c * c); }

// GGX NDF, Walter et al. 2007 eq. 33: 1 / (pi a^2 cos^4 (1 + tan^2 / a^2)^2), a = rough^2.
static double refD(double NdotH, double a)
{
    double c4 = NdotH * NdotH * NdotH * NdotH;
    double q  = 1.0 + tan2(NdotH) / (a * a);
    return 1.0 / (M_PI * a * a * c4 * q * q);
}
// Smith GGX Lambda, Heitz 2014 eq. 72: (-1 + sqrt(1 + a^2 tan^2)) / 2.
static double lambda(double c, double a) { return 0.5 * (-1.0 + std::sqrt(1.0 + a * a * tan2(c))); }
// Height-correlated G2 (Heitz eq. 99) over the 4 NdotV NdotL denominator.
static double refV(double NdotV, double NdotL, double a)
{
    double g2 = 1.0 / (1.0 + lambda(NdotV, a) + lambda(NdotL, a));
    return g2 / (4.0 * NdotV * NdotL);
}
// Schlick 1994.
static double refF(double VdotH, double f0) { return f0 + (1.0 - f0) * std::pow(1.0 - VdotH, 5.0); }

static double refSpec(const D3& n, const D3& v, const D3& l, double rough, double f0 = 0.04)
{
    double NdotV = dot3(n, v), NdotL = dot3(n, l);
    if (NdotV <= 0.0 || NdotL <= 0.0) return 0.0;
    D3 h = unit({v.x + l.x, v.y + l.y, v.z + l.z});
    double r = rough > 0.35 ? rough : 0.35;   // the spec's floor, written out on purpose
    double a = r * r;
    return refD(dot3(n, h), a) * refV(NdotV, NdotL, a) * refF(dot3(v, h), f0);
}

// The shader's lobe; f0 defaults to the dielectric 0.04 written out, not kSpecF0.
static glsl::vec3 shader3(const D3& n, const D3& v, const D3& l, float rough, glsl::vec3 f0)
{
    return glsl::specBrdf(glsl::vec3(float(n.x), float(n.y), float(n.z)),
                          glsl::vec3(float(v.x), float(v.y), float(v.z)),
                          glsl::vec3(float(l.x), float(l.y), float(l.z)), rough, f0);
}
static float shader(const D3& n, const D3& v, const D3& l, float rough)
{
    return shader3(n, v, l, rough, glsl::vec3(0.04f)).x;
}

// The top-level, whitespace-trimmed arguments of the call whose '(' is at open.
static std::vector<std::string> callArgs(const std::string& src, size_t open)
{
    std::vector<std::string> args;
    std::string cur;
    int depth = 0;
    for (size_t i = open + 1; i < src.size(); ++i) {
        char c = src[i];
        if (c == '(') ++depth;
        if (c == ')' && depth-- == 0) { args.push_back(cur); break; }
        if (c == ',' && depth == 0) { args.push_back(cur); cur.clear(); continue; }
        if (!std::isspace((unsigned char)c)) cur += c;
    }
    return args;
}

// A guard test: does this statement or block-header text hold the guard, the right way up?
typedef bool (*GuardFn)(const std::string& text);

// Whether t[lo, hi) is the whole condition of an if or while, or an && part of it, at
// every level of parentheses out to that header. A '!', '||', '?' or anything else around
// any level means the code can run with the piece false.
static bool conditionPart(const std::string& t, size_t lo, size_t hi)
{
    for (;;) {
        size_t l = lo, r = hi;
        while (l > 0 && std::isspace((unsigned char)t[l - 1])) --l;
        while (r < t.size() && std::isspace((unsigned char)t[r])) ++r;
        const bool andLeft = l >= 2 && t.compare(l - 2, 2, "&&") == 0;
        const bool andRight = t.compare(r, 2, "&&") == 0;
        if (!andLeft && !(l > 0 && t[l - 1] == '(')) return false;
        if (!andRight && !(r < t.size() && t[r] == ')')) return false;
        // The parentheses around the piece.
        size_t open = lo, close = hi;
        int depth = 0;
        while (open-- > 0) {
            if (t[open] == ')') ++depth;
            else if (t[open] == '(' && depth-- == 0) break;
        }
        if (open == std::string::npos) return false;
        for (depth = 0; close < t.size(); ++close) {
            if (t[close] == '(') ++depth;
            else if (t[close] == ')' && depth-- == 0) break;
        }
        if (close >= t.size()) return false;
        // && binds tighter than ||, so an || anywhere at this level lets the code run
        // without the piece; so does a ?: choice.
        int d = 0;
        for (size_t i = open + 1; i < close; ++i) {
            if (t[i] == '(') ++d;
            else if (t[i] == ')') --d;
            else if (d == 0 && (t[i] == '?' || t.compare(i, 2, "||") == 0)) return false;
        }
        size_t k = open;
        while (k > 0 && std::isspace((unsigned char)t[k - 1])) --k;
        for (const char* kw : { "if", "while" }) {
            const size_t n = std::strlen(kw);
            if (k >= n && t.compare(k - n, n, kw) == 0 && (k == n || !scrape_is_ident(t[k - n - 1])))
                return true;
        }
        lo = open;
        hi = close + 1;
    }
}

// specOn( as an if's whole condition or an && part of it, never negated: `!specOn(`,
// `!(specOn(` or `specOn( || x` turns the guard into its opposite or none.
static bool specOnGuard(const std::string& t)
{
    for (size_t at = t.find("specOn"); at != std::string::npos; at = t.find("specOn", at + 1)) {
        if (at > 0 && scrape_is_ident(t[at - 1])) continue;
        size_t e = at + 6;
        while (e < t.size() && std::isspace((unsigned char)t[e])) ++e;
        if (e >= t.size() || t[e] != '(') continue;
        size_t c = e;
        for (int depth = 0; c < t.size(); ++c) {
            if (t[c] == '(') ++depth;
            else if (t[c] == ')' && --depth == 0) break;
        }
        if (c < t.size() && conditionPart(t, at, c + 1)) return true;
    }
    return false;
}

// The weapon skipped: (vFlags & FLAG_PSPRITE) == 0, or a mask holding FLAG_PSPRITE
// tested == 0; never != 0.
static bool notPspriteGuard(const std::string& t)
{
    static const std::regex re(
        "\\(\\s*vFlags\\s*&\\s*\\(?[^()]*\\bFLAG_PSPRITE\\b[^()]*\\)?\\s*\\)\\s*==\\s*0\\b");
    return std::regex_search(t, re);
}

// Whether the code at `at` sits behind `guard`: the statement holding it, or the header
// of a block enclosing it, passes that test.
static bool guardedBy(const std::string& src, size_t at, GuardFn guard)
{
    // The statement: back to the previous ; { or }.
    size_t s = src.find_last_of(";{}", at - 1);
    if (guard(src.substr(s + 1, at - s - 1))) return true;
    // Each enclosing block's header: walk back over balanced braces.
    int depth = 0;
    for (size_t i = at; i-- > 0;) {
        if (src[i] == '}') ++depth;
        else if (src[i] == '{') {
            if (depth > 0) { --depth; continue; }
            size_t h = src.find_last_of(";{}", i - 1);
            h = (h == std::string::npos) ? 0 : h + 1;
            if (guard(src.substr(h, i - h))) return true;
        }
    }
    return false;
}

// INV-1's guard rule: every specBrdf( call sits behind specOn(. Returns the number of
// unguarded calls; *calls counts every call (definitions excluded).
static int unguardedCalls(const std::string& src, int* calls)
{
    int bad = 0;
    *calls = 0;
    const std::string tok = "specBrdf(";
    for (size_t at = src.find(tok); at != std::string::npos; at = src.find(tok, at + 1)) {
        if (at > 0 && scrape_is_ident(src[at - 1])) continue;
        if (at >= 5 && src.compare(at - 5, 5, "vec3 ") == 0) continue;   // the definition
        ++*calls;
        if (!guardedBy(src, at, specOnGuard)) ++bad;
    }
    return bad;
}

int main()
{
    std::printf("specular_test\n");
    char what[200];

    // The guard matchers say no as well as yes, so a flipped guard cannot pass for one.
    {
        const std::string on   = "if (specOn(s, f)) { r += specBrdf(n); }";
        const std::string off  = "if (!specOn(s, f)) { r += specBrdf(n); }";
        const std::string off2 = "if (x && ! specOn(s, f)) { r += specBrdf(n); }";
        check(guardedBy(on, on.find("specBrdf"), specOnGuard), "self-test: specOn( guards");
        check(!guardedBy(off, off.find("specBrdf"), specOnGuard), "self-test: !specOn( does not guard");
        check(!guardedBy(off2, off2.find("specBrdf"), specOnGuard), "self-test: ! specOn( does not guard");
        const std::string and1 = "if (x && specOn(s, f) && y) { r += specBrdf(n); }";
        const std::string nest = "if ((specOn(s, f)) && (x && specOn(s, f))) { r += specBrdf(n); }";
        check(guardedBy(and1, and1.find("specBrdf"), specOnGuard), "self-test: an && part guards");
        check(guardedBy(nest, nest.find("specBrdf"), specOnGuard), "self-test: specOn( in parentheses guards");
        for (const char* bad : { "if (!(specOn(s, f))) { r += specBrdf(n); }",
                                 "if (!(x && specOn(s, f))) { r += specBrdf(n); }",
                                 "if (specOn(s, f) || x) { r += specBrdf(n); }",
                                 "if (x || y && specOn(s, f)) { r += specBrdf(n); }",
                                 "if (specOn(s, f) == false) { r += specBrdf(n); }",
                                 "if (notOn(specOn(s, f))) { r += specBrdf(n); }" }) {
            const std::string b = bad;
            std::snprintf(what, sizeof what, "self-test: does not guard: %s", bad);
            check(!guardedBy(b, b.find("specBrdf"), specOnGuard), what);
        }
        const std::string skip = "if ((vFlags & FLAG_PSPRITE) == 0) { d += pow(ndh, specN); }";
        const std::string only = "if ((vFlags & FLAG_PSPRITE) != 0) { d += pow(ndh, specN); }";
        check(guardedBy(skip, skip.find("pow("), notPspriteGuard), "self-test: == 0 skips the weapon");
        check(!guardedBy(only, only.find("pow("), notPspriteGuard), "self-test: != 0 is the weapon only");
        const std::string mask = "if ((vFlags & (FLAG_SPRITE | FLAG_PSPRITE)) == 0) { d += pow(ndh, specN); }";
        const std::string maskOn = "if ((vFlags & (FLAG_SPRITE | FLAG_PSPRITE)) != 0) { d += pow(ndh, specN); }";
        check(guardedBy(mask, mask.find("pow("), notPspriteGuard), "self-test: a mask == 0 skips the weapon");
        check(!guardedBy(maskOn, maskOn.find("pow("), notPspriteGuard), "self-test: a mask != 0 does not");
    }

    // INV-1: the shader's lobe against the published model.
    const D3 n = {0, 0, 1};
    const D3 dirs[][2] = {
        {{0, 0, 1}, {0, 0, 1}},                         // head-on
        {{0.6, 0, 0.8}, {-0.6, 0, 0.8}},                // mirror pair
        {{0.6, 0, 0.8}, {0.3, 0.4, 0.866}},             // off the mirror
        {{0.9, 0.1, 0.42}, {-0.2, -0.7, 0.68}},         // grazing view
        {{0.1, 0.2, 0.97}, {-0.95, 0.05, 0.3}},         // grazing light
    };
    const float roughs[] = {0.0f, 0.2f, 0.35f, 0.5f, 0.8f, 1.0f};
    double worst = 0.0;
    for (const auto& d : dirs) {
        D3 v = unit(d[0]), l = unit(d[1]);
        for (float r : roughs) {
            double want = refSpec(n, v, l, r);
            double got  = shader(n, v, l, r);
            double err  = std::fabs(got - want) / std::fmax(want, 1e-6);
            if (err > worst) worst = err;
        }
    }
    std::printf("  [INV-1] worst relative error vs Walter/Heitz/Schlick: %.2e\n", worst);
    check(worst < 1e-4, "specBrdf matches published GGX x height-correlated Smith x Schlick");

    // A light exactly along the view: rounding can put VdotH just above 1.
    int notFinite = 0;
    for (int i = -40; i <= 40; i++)
        for (int j = -40; j <= 40; j++) {
            const D3 d = unit({i / 17.0, j / 23.0, 1.0});
            if (!std::isfinite(shader(n, d, d, 0.5f))) notFinite++;
        }
    check_eq_int(notFinite, 0, "a light along the view gives a finite highlight");

    const D3 v = unit({0.6, 0, 0.8}), l = unit({-0.3, 0.2, 0.9});
    check(shader(n, v, l, 0.5f) != shader(n, v, l, 0.8f), "specBrdf reads its roughness");
    check_eq_dbl(shader(n, v, l, 0.1f), shader(n, v, l, glsl::kSpecRoughMin),
          "roughness below kSpecRoughMin is floored to it");
    check_eq_dbl(shader(n, {0, 0, 0}, l, 0.5f), 0.0f, "a zero view direction returns 0");
    check_eq_dbl(shader(n, unit({0.6, 0, -0.8}), l, 0.5f), 0.0f, "a view below the surface returns 0");
    check_eq_dbl(shader(n, v, unit({0.3, 0, -0.95}), 0.5f), 0.0f, "a light below the surface returns 0");

    // DOOM-0517: specF0 is 0.04 for a dielectric and the albedo for a metal, and the lobe
    // reflects each channel with its own f0.
    const glsl::vec3 grey(0.55f, 0.6f, 0.65f);
    glsl::vec3 d0 = glsl::specF0(grey, 0.0f), m1 = glsl::specF0(grey, 1.0f), mh = glsl::specF0(grey, 0.5f);
    check(d0.x == 0.04f && d0.y == 0.04f && d0.z == 0.04f, "specF0 at metal 0 is 0.04 in every channel");
    check(m1.x == grey.x && m1.y == grey.y && m1.z == grey.z, "specF0 at metal 1 is the albedo");
    check_near(mh.y, 0.32f, 1e-6f, "specF0 at metal 0.5 is halfway (0.04 to 0.6 gives 0.32)");
    glsl::vec3 lobe = shader3(n, v, l, 0.9f, m1);
    double we[3] = {grey.x, grey.y, grey.z}, gotc[3] = {lobe.x, lobe.y, lobe.z}, mworst = 0.0;
    for (int c = 0; c < 3; ++c) {
        double want = refSpec(n, v, l, 0.9, we[c]);
        mworst = std::fmax(mworst, std::fabs(gotc[c] - want) / std::fmax(want, 1e-6));
    }
    std::printf("  [0517] metal lobe worst relative error per channel: %.2e\n", mworst);
    check(mworst < 1e-4, "a metal's lobe matches Schlick with its albedo as f0, channel by channel");

    // DOOM-0517 / §4.2: a sprite light's RIS target counts the specular part, so a fully
    // metal surface (no matte part) still picks the light; with the lobe off the target is
    // the matte one.
    const glsl::vec3 none(0.0f), matte(0.3f, 0.5f, 0.1f), shine(0.2f, 0.25f, 0.3f);
    check(glsl::risTarget(none, shine) > 0.0f, "risTarget picks a light for a surface with no matte part");
    check_eq_dbl(glsl::risTarget(matte, none), 0.5f, "risTarget is the matte max channel with the lobe off");
    check_near(glsl::risTarget(matte, shine), 0.75f, 1e-6f,
          "risTarget is the max channel of matte plus specular");
    {
        const std::string ptc = scrape_read_stripped(std::string(DOOM_TESTS_ROOT) + "/shaders/pt_common.glsl");
        check(ptc.find("risTarget(refl, sguess)") != std::string::npos,
              "pt_common.glsl's RIS loop weighs each light by risTarget(refl, sguess)");
    }

    // §4.3: specExponent is 2/alpha^2 - 2 with specBrdf's alpha, floored at 1, so it narrows
    // as the surface gets smoother.
    const double a35 = 0.35 * 0.35;
    check_near(glsl::specExponent(0.35f), (2.0 / (a35 * a35) - 2.0), 1e-2,
          "specExponent at the roughness floor is 2/alpha^2 - 2");
    check_eq_dbl(glsl::specExponent(0.1f), glsl::specExponent(glsl::kSpecRoughMin),
          "specExponent floors roughness like specBrdf");
    check_eq_dbl(glsl::specExponent(1.0f), 1.0f, "specExponent is floored at 1 for the roughest surface");
    check(glsl::specExponent(0.5f) > glsl::specExponent(0.8f), "a smoother surface gets a tighter highlight");

    check(!glsl::specOn(0u, 0u), "specOn is false with the setting off");
    check(glsl::specOn(1u, 0u), "specOn is true with the setting on and no flags");
    check(glsl::specOn(1u, RB_FLAG_SPRITE | RB_FLAG_NO_DETILE), "specOn ignores flags that mark no liquid");
    check(glsl::specOn(1u, RB_FLAG_LIQUID_NUKAGE), "specOn is true on nukage, which gleams (DOOM-0538)");
    check(!glsl::specOn(1u, RB_FLAG_LIQUID_LAVA), "specOn is false on lava");
    check_eq_int(glsl::kSpecLavaFlag, RB_FLAG_LIQUID_LAVA, "kSpecLavaFlag is RB_FLAG_LIQUID_LAVA");

    // INV-1: the guard rule fires on a bad call, so a pass below means something.
    int calls = 0;
    check(unguardedCalls("void f(){ s += specBrdf(n, v, l, r); }", &calls) == 1,
          "the guard scrape flags an unguarded call");
    check(unguardedCalls("void f(){ if (specOn(a, b)) { x = 1; s += specBrdf(n, v, l, r); } }", &calls) == 0,
          "the guard scrape accepts a call inside a specOn block");
    check(unguardedCalls("void f(){ if (specOn(a, b)) s += specBrdf(n, v, l, r); }", &calls) == 0,
          "the guard scrape accepts a call in a specOn statement");
    check(unguardedCalls("void f(){ if (specOn(a, b)) { } s += specBrdf(n, v, l, r); }", &calls) == 1,
          "the guard scrape flags a call after a closed specOn block");

    for (const char* rel : {"/shaders/pt_common.glsl", "/shaders/pathtrace.comp"}) {
        std::string src = scrape_read_stripped(std::string(DOOM_TESTS_ROOT) + rel);
        std::snprintf(what, sizeof what, "%s is readable", rel);
        check(!src.empty(), what);
        int bad = unguardedCalls(src, &calls);
        std::printf("  [INV-1] %s: %d specBrdf call(s), %d unguarded\n", rel, calls, bad);
        // B3 put calls in both files; none found means the scrape is looking at nothing.
        std::snprintf(what, sizeof what, "%s calls specBrdf, so the guard scrape has work", rel);
        check(calls > 0, what);
        std::snprintf(what, sizeof what, "every specBrdf call in %s sits behind specOn", rel);
        check_eq_int(bad, 0, what);
    }

    // INV-2: the bake gives every shadeSurface call specOn's off setting, in its SurfaceHit's
    // `specSet`, and never calls specBrdf itself.
    {
        const std::string ptc = scrape_read_stripped(std::string(DOOM_TESTS_ROOT) + "/shaders/pt_common.glsl");
        // All whitespace dropped, so a field is its type and name run together.
        auto squash = [](const std::string& s) {
            std::string out;
            for (char c : s) if (!std::isspace((unsigned char)c)) out += c;
            return out;
        };
        auto structBody = [&](const char* name) {
            size_t at = ptc.find(std::string("struct ") + name);
            size_t end = at == std::string::npos ? at : ptc.find("};", at);
            return end == std::string::npos ? std::string() : squash(ptc.substr(at, end - at));
        };
        const std::string hitT = structBody("SurfaceHit"), lightsT = structBody("SceneLights");
        check(hitT.find("uintspecSet;") != std::string::npos,
              "SurfaceHit carries the highlight setting `uint specSet`");
        // DOOM-0664: the bake once passed these two swapped, so light Things gave
        // almost no bounce. bake.comp's push constants: misc.z = count, misc2.x = omniStart.
        check(lightsT.find("uintemitCount;") != std::string::npos &&
              lightsT.find("uintomniStart;") != std::string::npos,
              "SceneLights carries `uint emitCount` and `uint omniStart`");
        check(squash(ptc).find("vec3shadeSurface(SurfaceHith,SceneLightssc,") != std::string::npos,
              "shadeSurface takes a SurfaceHit and a SceneLights");
        // The bake's 0 counts only if every guard in shadeSurface asks for the hit's setting.
        const size_t fnAt = ptc.find("vec3 shadeSurface(");
        const std::string fn = fnAt == std::string::npos ? "" : squash(ptc.substr(fnAt, ptc.find("\n}", fnAt) - fnAt));
        const std::string mine = "specOn(h.specSet,h.ctrlFlags)";
        int guards = 0, own = 0;
        for (size_t at = fn.find("specOn("); at != std::string::npos; at = fn.find("specOn(", at + 1)) {
            ++guards;
            if (fn.compare(at, mine.size(), mine) == 0) ++own;
        }
        check(guards > 0, "shadeSurface guards its highlight with specOn");
        check_eq_int(own, guards, "every specOn in shadeSurface takes the hit's own setting");

        const std::string bake = scrape_read_stripped(std::string(DOOM_TESTS_ROOT) + "/shaders/bake.comp");
        check(!bake.empty(), "bake.comp is readable");
        const std::string flat = squash(bake);
        // Whether every write of var.field before `call` gives it `value`, with at least
        // one; values are compared as spelled (whitespace aside), not evaluated.
        auto fieldIs = [&](size_t call, const std::string& var, const char* field, const char* value) {
            const std::string lhs = var + "." + field + "=";
            int writes = 0;
            for (size_t at = flat.find(lhs); at != std::string::npos && at < call;
                 at = flat.find(lhs, at + 1)) {
                if (at > 0 && scrape_is_ident(flat[at - 1])) continue;
                const size_t from = at + lhs.size();
                if (flat.substr(from, flat.find(';', from) - from) != value) return false;
                ++writes;
            }
            return writes > 0;
        };
        int n = 0, bad = 0, swapped = 0;
        for (size_t at = flat.find("shadeSurface("); at != std::string::npos;
             at = flat.find("shadeSurface(", at + 1)) {
            auto a = callArgs(flat, at + std::string("shadeSurface").size());
            ++n;
            if (a.size() < 2 || !fieldIs(at, a[0], "specSet", "0u")) ++bad;
            if (a.size() < 2 || !fieldIs(at, a[1], "emitCount", "pc.misc.z")
                             || !fieldIs(at, a[1], "omniStart", "pc.misc2.x"))
                ++swapped;
        }
        std::printf("  [INV-2] bake.comp: %d shadeSurface call(s), %d with the highlight on\n", n, bad);
        check(n > 0, "bake.comp calls shadeSurface");
        check_eq_int(bad, 0, "every bake shadeSurface call takes specSet 0");
        check_eq_int(swapped, 0, "DOOM-0664: every bake shadeSurface call takes "
                            "emitCount = pc.misc.z and omniStart = pc.misc2.x");
        check(bake.find("specBrdf(") == std::string::npos, "bake.comp never calls specBrdf");
    }

    // INV-3: gspec is stored undivided, the composite adds satrous without albedo, and the
    // a-trous passes never touch either.
    {
        const std::string pt = scrape_read_stripped(std::string(DOOM_TESTS_ROOT) + "/shaders/pathtrace.comp");
        size_t at = pt.find("imageStore(gspec");
        check(at != std::string::npos, "pathtrace.comp stores gspec");
        std::string store = (at == std::string::npos) ? "" : pt.substr(at, pt.find(';', at) - at);
        check(store.find("albedo") == std::string::npos && store.find('/') == std::string::npos,
              "the gspec store holds no albedo and no division");

        const std::string cs = scrape_read_stripped(std::string(DOOM_TESTS_ROOT) + "/shaders/svgf_composite.comp");
        size_t ld = cs.find("imageLoad(satrous");
        check(ld != std::string::npos, "svgf_composite.comp reads the specular a-trous result");
        size_t s0 = (ld == std::string::npos) ? 0 : cs.find_last_of(";{}", ld) + 1;
        std::string load = (ld == std::string::npos) ? "" : cs.substr(s0, cs.find(';', ld) - s0);
        check(load.find("albedo") == std::string::npos, "the satrous read is not multiplied by albedo");
        const std::regex mul("albedo\\s*\\*\\s*spec\\b|\\bspec\\s*\\*\\s*albedo");
        check(!std::regex_search(cs, mul), "the composite never multiplies spec by albedo");

        const std::string atrous = scrape_read_stripped(std::string(DOOM_TESTS_ROOT) + "/shaders/svgf_atrous.comp");
        check(!atrous.empty(), "svgf_atrous.comp is readable");
        // DOOM-0565: the highlight is filtered in its own images. It is never divided by
        // albedo there, and its sums take only its own samples, never the matte light's.
        check(atrous.find("albedo") == std::string::npos, "the a-trous passes never touch albedo");
        check(std::regex_search(atrous, std::regex("sumS\\s*\\+=\\s*cqs\\.rgb")),
              "the specular sum takes the specular samples");
        check(!std::regex_search(atrous, std::regex("sumS\\s*\\+=\\s*cq\\.|\\bsum\\s*\\+=\\s*cqs")),
              "the specular and matte sums never take each other's samples");
    }

    // INV-6: in mesh.frag the highlight goes into direct, never ambient, takes its exponent
    // from specExponent, and each block holding it skips the weapon (FLAG_PSPRITE).
    {
        const std::string mf = scrape_read_stripped(std::string(DOOM_TESTS_ROOT) + "/shaders/mesh.frag");
        check(!mf.empty(), "mesh.frag is readable");
        int adds = 0, badAdds = 0, terms = 0, unskipped = 0, ambientMix = 0;
        std::istringstream lines(mf);
        for (std::string line; std::getline(lines, line);) {
            size_t f = line.find_first_not_of(" \t");
            std::string t = (f == std::string::npos) ? "" : line.substr(f);
            if (t.find("kRasterSpecStrength *") != std::string::npos) {
                ++adds;
                if (t.rfind("direct +=", 0) != 0) ++badAdds;
            }
            if (t.find("ambient") != std::string::npos &&
                (t.find("spec") != std::string::npos || t.find("ndh") != std::string::npos))
                ++ambientMix;
        }
        for (size_t at = mf.find("pow(ndh, specN)"); at != std::string::npos;
             at = mf.find("pow(ndh, specN)", at + 1)) {
            ++terms;
            if (!guardedBy(mf, at, notPspriteGuard)) ++unskipped;
        }
        std::printf("  [INV-6] mesh.frag: %d highlight term(s), %d add(s) to direct, %d elsewhere\n",
                    terms, adds, badAdds);
        check(terms == 2 && adds == 2 && badAdds == 0,
              "the flashlight's and the point lights' highlights are each added to direct");
        check_eq_int(ambientMix, 0, "no ambient line touches the highlight");
        check(mf.find("specN    = specExponent(specR)") != std::string::npos,
              "the highlight's exponent comes from specExponent on the surface roughness");
        check_eq_int(unskipped, 0, "both blocks holding the highlight skip the weapon (FLAG_PSPRITE)");
    }

    // DOOM-0279: the log-form edge stops svgf_atrous.comp adds up are the product of the three
    // published curves, so a re-fit of one side alone fails here.
    {
        double worstStop = 0.0;
        for (float ndot : {-1.0f, 0.0f, 0.5f, 0.9f, 0.97f, 0.999f, 1.0f})
        for (float dz : {0.0f, 0.01f, 0.5f, 3.0f, 40.0f})
        for (float span : {0.0f, 0.25f, 4.0f, 200.0f})
        for (float dl : {0.0f, 0.02f, 0.7f, 30.0f})
        for (float var : {1e-8f, 0.01f, 1.0f, 65000.0f}) {
            const double want = (double)glsl::edgeStoppingNormal(ndot) * glsl::edgeStoppingDepth(dz, span)
                              * glsl::edgeStoppingLuminance(dl, var);
            const double got  = glsl::exp(glsl::doomEdgeStopExponent(ndot, dz, span)
                                          - dl * glsl::doomLuminanceStopScale(var));
            worstStop = std::fmax(worstStop, std::fabs(got - want));
        }
        std::printf("  [edge stops] worst difference, log form vs product: %.2e\n", worstStop);
        check(worstStop < 1e-5, "the log-form edge stops equal the three curves' product");
    }

    // INV-7: one definition, in specular.glsl.
    const std::regex def("^\\s*(?:(?:highp|mediump|lowp|precise)\\s+)?(?:vec3|float)\\s+(?:specBrdf|specExponent)\\s*\\(");
    std::vector<std::string> homes;
    for (const auto& e : std::filesystem::recursive_directory_iterator(
             std::string(DOOM_TESTS_ROOT) + "/shaders")) {
        if (!e.is_regular_file()) continue;
        std::ifstream f(e.path());
        for (std::string line; std::getline(f, line);)
            if (std::regex_search(line, def)) { homes.push_back(e.path().filename().string()); break; }
    }
    std::printf("  [INV-7] files defining specBrdf/specExponent: %zu\n", homes.size());
    check(homes.size() == 1 && homes[0] == "specular.glsl",
          "specBrdf and specExponent are defined only in formulas/specular.glsl");

    return check_summary("specular_test");
}
