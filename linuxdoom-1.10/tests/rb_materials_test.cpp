// rb_materials_test.cpp — materials.csv parsing, the std430 control table, the
// traffic-ordered VRAM budget, and asset-path resolution (DOOM-0042).
//
// Uses check() rather than assert() so one broken case reports every OTHER case's
// result in the same run: this file holds independent tests, and under assert() a
// regression in one hides every later one until it is fixed and the suite re-run.
// See tests/check_util.h.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD or GPU needed.
#include "check_util.h"

#include <cstdlib>   // setenv/unsetenv for the asset-root test
#include <filesystem>
#include <fstream>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <cstdio>
#include "../rb_materials.h"   // header-only inline funcs; C++ TU, no extern "C"

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

static void test_hero_row() {
    rb_matrow_t r;
    int rc = rb_parse_material_line(
        "STARTAN3,hero,heroes/m/a.png,heroes/m/n.png,,,heroes/m/o.png,,heroes/m/h.png,2.0,pom", &r);
    check(rc == 1, "a well-formed hero row parses");
    if (rc != 1) return;
    check(strcmp(r.name, "STARTAN3") == 0, "hero row: name column");
    check_eq_int(r.is_hero, 1, "hero row: source 'hero' sets is_hero");
    check(strcmp(r.maps[RB_ALB], "heroes/m/a.png") == 0, "hero row: albedo map");
    check(strcmp(r.maps[RB_NRM], "heroes/m/n.png") == 0, "hero row: normal map");
    check_eq_int(r.maps[RB_RGH][0], '\0', "hero row: blank cell means no map");
    check(strcmp(r.maps[RB_AO], "heroes/m/o.png") == 0, "hero row: AO map");
    check(strcmp(r.maps[RB_HGT], "heroes/m/h.png") == 0, "hero row: height map");
    check(r.uv_scale == 2.0f, "hero row: uv_scale column");
    check_eq_int(r.flags, RB_FLAG_POM, "hero row: pom flag");
    {
        rb_matrow_t d;
        check(rb_parse_material_line("COMPTALL,hero,a.png,,,,,,,1.0,pom|noDetile", &d) == 1
              && d.flags == (RB_FLAG_POM | RB_FLAG_NO_DETILE), "hero row: noDetile flag");
    }
}

static void test_derive_row_blank_maps() {
    rb_matrow_t r;
    int rc = rb_parse_material_line("FLOOR4_8,derive,,,,,,,,1.0,noPom", &r);
    check(rc == 1, "a derive row with no maps parses");
    if (rc != 1) return;
    check_eq_int(r.is_hero, 0, "derive row: is_hero clear");
    bool blank = true;
    for (int i = 0; i < RB_MAP_COUNT; i++) if (r.maps[i][0] != '\0') blank = false;
    check(blank, "derive row: every map cell is blank");
    check(r.uv_scale == 1.0f, "derive row: uv_scale column");
    check_eq_int(r.flags, RB_FLAG_NOPOM, "derive row: noPom set, pom not");
}

static void test_comment_and_blank() {
    rb_matrow_t r;
    check(rb_parse_material_line("#doom_name,source,...", &r) == 0, "a comment line is skipped");
    check(rb_parse_material_line("   ", &r) == 0, "a whitespace-only line is skipped");
}

static void test_flags_pom_and_nopom_clears_pom() {
    check_eq_int(rb_parse_flags("pom"), RB_FLAG_POM, "flags: pom");
    check_eq_int(rb_parse_flags("pom|noPom"), RB_FLAG_NOPOM, "flags: noPom wins over pom and clears it");
    check_eq_int(rb_parse_flags("pom|flow"), RB_FLAG_POM | RB_FLAG_FLOW, "flags: flow");
    check_eq_int(rb_parse_flags("cutout|pom"), RB_FLAG_CUTOUT | RB_FLAG_NOPOM | RB_FLAG_NO_DETILE,
                 "flags: cutout spends the height cell, so no pom, and holds the picture to its holes");
    check((rb_parse_flags("bogus") & RB_FLAG_BAD) != 0, "flags: an unknown token sets RB_FLAG_BAD");
}

static void test_malformed_wrong_column_count() {
    rb_matrow_t r;
    check_eq_int(rb_parse_material_line("ONLY,three,cols", &r), -1, "too few columns is rejected");
    check_eq_int(rb_parse_material_line("NAME,banana,,,,,,,,1.0,pom", &r), -1, "unknown source is rejected");
}

/* --- Name resolver fixture, relief span and depth, control table, parser limits --- */
static std::map<std::string,int>* g_names;      // test fixture: name -> id
static std::multimap<std::string,int>* g_multi;   // optional: names with 2 ids
static int test_resolver(const char* name, int* out_ids, int max_ids) {
    if (g_multi) {
        int n = 0;
        auto r = g_multi->equal_range(name);
        for (auto it = r.first; it != r.second && n < max_ids; ++it) out_ids[n++] = it->second;
        return n;
    }
    if (!g_names) return 0;                     // fixture not installed: resolve nothing
    auto it = g_names->find(name);
    if (it == g_names->end()) return 0;
    out_ids[0] = it->second; return 1;
}
/* DOOM-0537: art spanning several tiles, and relief at its real depth. */
static void test_span_and_depth() {
    std::map<std::string,int> names = { {"TEKWALL4", 2}, {"PLAIN", 3} };
    g_names = &names;
    rb_matrow_t rows[2];
    check(rb_parse_material_line("TEKWALL4,hero,a.png,,,,,,,0.25x0.5,pom|noDetile|depth=18", &rows[0]) == 1,
          "a two-axis scale and a depth parse");
    check(rb_parse_material_line("PLAIN,hero,a.png,,,,,,,2.0,pom", &rows[1]) == 1,
          "a row with neither still parses");
    rb_matctrl_t table[4];
    rb_build_ctrl_table(rows, 2, 4, test_resolver, table, nullptr);
    check(table[2].uvScale == 0.25f && table[2].uvScaleV == 0.5f, "each axis keeps its own scale");
    check(table[2].pomDepth == 18.0f, "depth reaches the control table");
    check_eq_int(table[2].flags, (RB_FLAG_POM | RB_FLAG_NO_DETILE), "depth is not a flag bit");
    check(table[3].uvScale == 2.0f && table[3].uvScaleV == 2.0f, "one scale means both axes");
    check(table[3].pomDepth == 0.0f, "no depth means the default relief");
    check(table[0].uvScaleV == 1.0f && table[0].pomDepth == 0.0f, "an unmentioned material is untouched");
    g_names = nullptr;

    rb_matrow_t r;
    check(rb_parse_material_line("N,hero,a.png,,,,,,,0.5x0,pom", &r) == 1 && r.uv_scale_v == 1.0f,
          "a zero second scale falls back to 1.0");
    check(rb_parse_material_line("N,hero,a.png,,,,,,,0.5xnan,pom", &r) == 1 && r.uv_scale_v == 1.0f,
          "a NaN second scale falls back to 1.0");
    check_eq_int(rb_parse_material_line("N,hero,a.png,,,,,,,1.0,pom|depth=-3", &r), -1,
          "a negative depth is malformed");
    check_eq_int(rb_parse_material_line("N,hero,a.png,,,,,,,1.0,pom|depth=nan", &r), -1,
          "a NaN depth is malformed");
    check_eq_int(rb_parse_material_line("N,hero,a.png,,,,,,,1.0,pom|depth=", &r), -1,
          "an empty depth is malformed");
    check_eq_int(rb_parse_material_line("N,hero,a.png,,,,,,,1.0,pom|depth=0x1p4", &r), -1,
          "a hex depth is malformed, as a hex uv_scale is (DOOM-0669)");
}

static void test_ctrl_table_build() {
    static_assert(sizeof(rb_matctrl_t) == 48, "std430 control struct must be 48 bytes");
    std::map<std::string,int> names = { {"STARTAN3", 5}, {"FLOOR4_8", 12} };
    g_names = &names;
    rb_matrow_t rows[2];
    int rc0 = rb_parse_material_line("STARTAN3,hero,a.png,,,,,,,1.5,pom", &rows[0]);
    int rc1 = rb_parse_material_line("FLOOR4_8,derive,,,,,,,,1.0,noPom", &rows[1]);
    check(rc0 == 1 && rc1 == 1, "ctrl table: both source rows parse");
    if (rc0 == 1 && rc1 == 1) {
        rb_matctrl_t table[16];
        int dups = -1;
        rb_build_ctrl_table(rows, 2, 16, test_resolver, table, &dups);
        check_eq_int(dups, 0, "ctrl table: no duplicate names");
        check(table[5].usePBR == 1 && table[5].flags == RB_FLAG_POM && table[5].uvScale == 1.5f,
              "ctrl table: hero row lands on its resolved id with its flags/scale");
        check(table[12].usePBR == 1 && table[12].flags == RB_FLAG_NOPOM,
              "ctrl table: derive row lands on its resolved id");
        check(table[0].usePBR == 0, "ctrl table: an unmentioned material stays paletted");
        bool unassigned = true;
        for (int i = 0; i < RB_MAP_COUNT; i++) if (table[5].maps[i] != -1) unassigned = false;
        check(unassigned, "ctrl table: texture slots start unassigned (-1)");
    }
    // The resolver reads this through a file-scope pointer (rb_name_resolver_t has
    // no userdata slot), and `names` dies with this frame -- clear it so a later
    // stray call fails loudly instead of reading a dangling stack address.
    g_names = nullptr;
}
static void test_ctrl_table_dup_last_wins() {
    std::map<std::string,int> names = { {"TEKWALL1", 3} };
    g_names = &names;
    rb_matrow_t rows[2];
    int rc0 = rb_parse_material_line("TEKWALL1,hero,a.png,,,,,,,1.0,pom",   &rows[0]);
    int rc1 = rb_parse_material_line("TEKWALL1,derive,,,,,,,,4.0,noPom",    &rows[1]);
    check(rc0 == 1 && rc1 == 1, "dup test: both source rows parse");
    if (rc0 == 1 && rc1 == 1) {
        rb_matctrl_t table[8]; int dups = 0;
        rb_build_ctrl_table(rows, 2, 8, test_resolver, table, &dups);
        check_eq_int(dups, 1, "duplicate name is counted");
        check(table[3].uvScale == 4.0f && table[3].flags == RB_FLAG_NOPOM,
              "duplicate name: the last row wins");
    }
    g_names = nullptr;
}

/* DOOM-0410: a name that is both a wall texture and a flat gets HD on both. */
static void test_ctrl_table_every_match() {
    std::multimap<std::string,int> multi = { {"BOTHNAME", 4}, {"BOTHNAME", 9} };
    g_multi = &multi;
    rb_matrow_t row;
    check(rb_parse_material_line("BOTHNAME,hero,a.png,,,,,,,2.0,pom", &row) == 1,
          "every-match: the row parses");
    rb_matctrl_t table[12]; int dups = 0;
    rb_build_ctrl_table(&row, 1, 12, test_resolver, table, &dups);
    check(table[4].usePBR == 1 && table[9].usePBR == 1,
          "a row applies to EVERY id its name resolves to, not just the first");
    check(table[9].uvScale == 2.0f && table[9].flags == RB_FLAG_POM,
          "the second match carries the row's scale and flags too");
    check_eq_int(dups, 0, "two ids from one row are not counted as duplicates");
    g_multi = nullptr;
}

/* DOOM-0410: values that would truncate or that fail every comparison. */
static void test_parser_rejects_what_it_used_to_truncate() {
    rb_matrow_t r;
    check(rb_parse_material_line("NAME,hero,a.png,,,,,,,nan,pom", &r) == 1 && r.uv_scale == 1.0f,
          "a NaN uv_scale falls back to 1.0 instead of reaching the shader");
    check(rb_parse_material_line("NAME,hero,a.png,,,,,,,inf,pom", &r) == 1 && r.uv_scale == 1.0f,
          "an infinite uv_scale falls back to 1.0");
    // DOOM-0553: a number with anything after it, or written in hex, is malformed too.
    check_eq_int(rb_parse_material_line("NAME,hero,a.png,,,,,,,2.0abc,pom", &r), -1,
          "a uv_scale with junk after it is malformed, not read as 2.0");
    check_eq_int(rb_parse_material_line("NAME,hero,a.png,,,,,,,0.25x,pom", &r), -1,
          "a uv_scale with an empty second axis is malformed");
    check_eq_int(rb_parse_material_line("NAME,hero,a.png,,,,,,,0.5x0.5y,pom", &r), -1,
          "a second axis with junk after it is malformed");
    check_eq_int(rb_parse_material_line("NAME,hero,a.png,,,,,,,0x1p-2,pom", &r), -1,
          "a hex uv_scale is malformed, not read as 0.25");
    check_eq_int(rb_parse_material_line("NAME,hero,a.png,,,,,,,0.5x0x1p1,pom", &r), -1,
          "a hex second axis is malformed");
    check_eq_int(rb_parse_material_line("TOOLONGNAME,hero,a.png,,,,,,,1.0,pom", &r), -1,
          "a name over 8 characters is malformed, not truncated to a different name");
    std::string longPath(200, 'p');
    std::string line = "NAME,hero," + longPath + ",,,,,,,1.0,pom";
    check_eq_int(rb_parse_material_line(line.c_str(), &r), -1,
          "a map path longer than its buffer is malformed, not truncated");
    std::string longFlags = "NAME,hero,a.png,,,,,,,1.0," + std::string(130, 'x');
    check_eq_int(rb_parse_material_line(longFlags.c_str(), &r), -1,
          "a flags field longer than its buffer is malformed");

    // A line that exactly fills the 1024-byte fgets buffer: 1022 characters plus
    // its newline is complete and parses.
    std::string body = "NAME,hero,a.png,,,,,,,1.0,pom";
    std::string full = body + std::string(1022 - body.size(), ' ') + "\n";
    check(full.size() == 1023 && rb_parse_material_line(full.c_str(), &r) == 1,
          "a 1022-character line with its newline fills the buffer and still parses");
}

/* DOOM-0524: only the reader can tell a line fgets split from one that ends the file
   exactly full, so rb_read_csv_line decides, and drains a split line's tail. */
static int read_all(const std::string& text, std::vector<int>* codes, std::vector<std::string>* lines) {
    std::FILE* f = std::tmpfile();
    if (!f) return 0;
    std::fwrite(text.data(), 1, text.size(), f);
    std::rewind(f);
    char buf[1024];
    int rc;
    while ((rc = rb_read_csv_line(f, buf, sizeof buf)) != 0) {
        codes->push_back(rc);
        lines->push_back(buf);
    }
    std::fclose(f);
    return 1;
}

static void test_read_material_line() {
    const std::string body = "NAME,hero,a.png,,,,,,,1.0,pom";
    const std::string exact = body + std::string(1023 - body.size(), ' ');   // fills the buffer
    rb_matrow_t r;
    std::vector<int> codes; std::vector<std::string> lines;

    check(read_all(exact, &codes, &lines) && codes.size() == 1 && codes[0] == 1
              && rb_parse_material_line(lines[0].c_str(), &r) == 1,
          "a 1023-character last line with no newline is whole and parses");

    codes.clear(); lines.clear();
    check(read_all(exact + "\nB,hero,b.png,,,,,,,1.0,pom\n", &codes, &lines) && codes.size() == 2
              && codes[0] == 1 && codes[1] == 1,
          "a 1023-character line with its newline is whole, and the next line reads");

    codes.clear(); lines.clear();
    const std::string tail = "TAIL,hero,t.png,,,,,,,1.0,pom";
    check(read_all(exact + tail + "\nB,hero,b.png,,,,,,,1.0,pom\n", &codes, &lines) && codes.size() == 2
              && codes[0] == -1 && codes[1] == 1 && lines[1].rfind("B,", 0) == 0,
          "an over-long line is refused once, and its tail never comes back as a row");
}

/* --- Parser: blank uv_scale, unknown flag, too many columns --- */
static void test_parser_coverage_gaps() {
    rb_matrow_t r;
    int rc = rb_parse_material_line("NAME,hero,a.png,,,,,,,,pom", &r);
    check(rc == 1, "a blank uv_scale cell still parses");
    if (rc == 1) check(r.uv_scale == 1.0f, "a blank uv_scale cell defaults to 1.0");
    check_eq_int(rb_parse_material_line("NAME,hero,a.png,,,,,,,1.0,bogus", &r), -1,
          "an unknown flags token is rejected");
    check_eq_int(rb_parse_material_line("A,hero,x,x,x,x,x,x,x,1.0,pom,extra", &r), -1,
          "too many columns is rejected");
}

/* --- Traffic-ordered budget --- */
static void test_budget_drops_lowest_traffic() {
    // 3 HD materials, each ~2 MB, ceiling 5 MB -> two fit, the third (lowest traffic) drops.
    rb_matctrl_t table[3];
    for (int i = 0; i < 3; i++) { table[i].usePBR = 1; table[i].flags = 0; table[i].uvScale = 1; }
    float traffic[3] = { 100.0f, 300.0f, 50.0f };   // id1 biggest, id2 smallest
    float est_mb[3]  = { 2.0f, 2.0f, 2.0f };
    int   is_hero[3] = { 0, 0, 0 };
    int order[3] = { -1, -1, -1 }, nloaded = -1;
    rb_apply_budget(table, 3, traffic, est_mb, is_hero, 5.0f, order, &nloaded);
    check_eq_int(nloaded, 2, "budget: a 5 MB ceiling admits two 2 MB materials");
    check(order[0] == 1 && order[1] == 0, "budget: load order is descending traffic");
    check(table[1].usePBR == 1 && table[0].usePBR == 1, "budget: the two busiest stay HD");
    check(table[2].usePBR == 0, "budget: the lowest-traffic material is dropped");
}
static void test_budget_pins_hero_over_bigger_derived() {
    rb_matctrl_t table[2];
    for (int i = 0; i < 2; i++) { table[i].usePBR = 1; table[i].uvScale = 1; table[i].flags = 0; }
    float traffic[2] = { 10.0f, 999.0f };           // id1 huge traffic but derived
    float est_mb[2]  = { 4.0f, 4.0f };
    int   is_hero[2] = { 1, 0 };                     // id0 is a hero
    int order[2], nloaded = 0;
    rb_apply_budget(table, 2, traffic, est_mb, is_hero, 5.0f, order, &nloaded);
    check(nloaded == 1 && order[0] == 0, "budget: a hero is pinned ahead of a busier derived map");
    check(table[0].usePBR == 1 && table[1].usePBR == 0, "budget: the derived map is dropped");
}
static void test_drop_unused_keeps_what_the_level_names() {
    // id0 on a wall here, id1 on no wall, id2 a pickup model (the mesh cannot name it),
    // id3 already paletted and unused.
    rb_matctrl_t table[4];
    for (int i = 0; i < 4; i++) { table[i].usePBR = 1; table[i].uvScale = 1; table[i].flags = 0; }
    table[3].usePBR = 0;
    const char used[4]   = { 1, 0, 0, 0 };
    const char exempt[4] = { 0, 0, 1, 0 };
    int dropped = rb_drop_unused(table, 4, used, exempt);
    check_eq_int(dropped, 1, "unused: only the HD material no wall names is dropped");
    check(table[0].usePBR == 1, "unused: a material the level names stays HD");
    check(table[1].usePBR == 0, "unused: a material the level does not name goes paletted");
    check(table[2].usePBR == 1, "unused: a model's atlas is kept though no wall names it");
}

static void test_swapped_art_counts_as_used() {
    // DOOM-0854: the mesh names a switch's unpressed art (id1) and one slime frame (id4). The
    // pressed art (id2) and the other frames (3, 5) appear later and must load too.
    char used[7] = { 0, 1, 0, 0, 1, 0, 0 };
    float traffic[7] = { 0, 50, 0, 0, 80, 0, 0 };
    const int sw[2] = { 1, 2 }, slime[3] = { 3, 4, 5 }, elsewhere[2] = { 0, 6 };
    rb_mark_swaps(used, traffic, 7, sw, 2);
    rb_mark_swaps(used, traffic, 7, slime, 3);
    rb_mark_swaps(used, traffic, 7, elsewhere, 2);
    check(used[2] == 1, "swaps: a pressed switch's art is used where the switch is");
    check(used[3] == 1 && used[5] == 1, "swaps: every frame of an animation in use is used");
    check(traffic[2] == 50 && traffic[3] == 80 && traffic[5] == 80,
          "swaps: unseen art ranks with the art it replaces, so a full budget keeps both");
    check(used[0] == 0 && used[6] == 0, "swaps: a pair this level never shows stays unused");
    const int bad[3] = { -1, 1, 99 };
    rb_mark_swaps(used, traffic, 7, bad, 3);     // an id outside the table is passed over, not written
    check(used[1] == 1, "swaps: an id outside the table is ignored");
}

/* --- Asset-root resolution -----------------------------------------------------
   rb_asset_path() joins $DOOMASSETDIR (or the built-in default) with a relative
   name. A missing or doubled separator here sends every HD material lookup to a
   path that does not exist, and only shows up as "no HD textures" on whichever
   machine has the variable set. */
static void test_asset_path() {
    char buf[256];

    unsetenv("DOOMASSETDIR");
    check(strcmp(rb_asset_root(), "assets/ultra/") == 0, "asset root: default when unset");
    rb_asset_path(buf, sizeof buf, "materials.csv");
    check(strcmp(buf, "assets/ultra/materials.csv") == 0,
          "asset path: default root already ends in '/', so no separator is added");

    setenv("DOOMASSETDIR", "/opt/hd", 1);
    rb_asset_path(buf, sizeof buf, "materials.csv");
    check(strcmp(buf, "/opt/hd/materials.csv") == 0,
          "asset path: a root without a trailing slash gets one");

    setenv("DOOMASSETDIR", "/opt/hd/", 1);
    rb_asset_path(buf, sizeof buf, "materials.csv");
    check(strcmp(buf, "/opt/hd/materials.csv") == 0,
          "asset path: a root with a trailing slash is not doubled");

    setenv("DOOMASSETDIR", "", 1);
    check(strcmp(rb_asset_root(), "assets/ultra/") == 0,
          "asset root: an empty variable falls back to the default");

    char tiny[8];
    unsetenv("DOOMASSETDIR");
    check(rb_asset_path(tiny, sizeof tiny, "materials.csv") == 0 && tiny[0] == '\0',
          "asset path: a result that would truncate is refused, not cut short");

    // DOOM-0410: the default follows the EXECUTABLE, not the launch directory. The
    // tests build into linuxdoom-1.10/linux/, the same place as the engine, so the
    // repo's own assets/ultra/ must be found from there.
    check(rb_asset_set_exe_dir(DOOM_TESTS_ROOT "/linux/") == 1,
          "asset root: the source tree's assets/ultra/ is found beside the executable");
    check(strstr(rb_asset_root(), "/linux/../../assets/ultra/") != nullptr,
          "asset root: with no DOOMASSETDIR, the executable-relative root is used");
    setenv("DOOMASSETDIR", "/opt/hd/", 1);
    check(strcmp(rb_asset_root(), "/opt/hd/") == 0,
          "asset root: DOOMASSETDIR still wins over the executable-relative root");
    unsetenv("DOOMASSETDIR");
    check(rb_asset_set_exe_dir("/nonexistent/dir/") == 0
          && strcmp(rb_asset_root(), "assets/ultra/") == 0,
          "asset root: a directory with no materials.csv is not adopted");

    // DOOM-0498: a download's layout, the art in assets/ultra/ beside the executable. It
    // wins over a source tree two levels up, whose art is not the art this build shipped.
    {
        namespace fs = std::filesystem;
        // mkdtemp: a private folder, so two make test runs at once do not delete each
        // other's tree.
        std::string tmpl = (fs::temp_directory_path() / "doom_rb_materials_test.XXXXXX").string();
        // With no folder, the template's literal XXXXXX path would be created and
        // deleted below, so stop here.
        const bool made = mkdtemp(&tmpl[0]) != nullptr;
        check(made, "asset root: a private temp folder can be made");
        if (!made)
            return;
        const fs::path top = tmpl;
        const fs::path exe = top / "a" / "b";
        fs::create_directories(exe / "assets" / "ultra");
        fs::create_directories(top / "assets" / "ultra");
        std::ofstream(top / "assets" / "ultra" / "materials.csv") << "#\n";
        const std::string dir = exe.string() + "/";
        check(rb_asset_set_exe_dir(dir.c_str()) == 1
              && strstr(rb_asset_root(), "/a/b/../../assets/ultra/") != nullptr,
              "asset root: an empty assets/ultra/ beside the executable is passed over");
        std::ofstream(exe / "assets" / "ultra" / "materials.csv") << "#\n";
        check(rb_asset_set_exe_dir(dir.c_str()) == 1
              && strcmp(rb_asset_root(), (dir + "assets/ultra/").c_str()) == 0,
              "asset root: the art beside the executable wins over the source tree");
        fs::remove_all(top);
        rb_asset_set_exe_dir("/nonexistent/dir/");
    }
}

/* DOOM-0534: de-tiling marches one cell's height map, so relief with no depth limit slides the
   picture by a different amount in each cell and cuts a straight step at the cell's edge. Such
   a row must turn de-tiling off. */
static void test_shipped_rows_do_not_step() {
    std::ifstream csv(DOOM_TESTS_ROOT "/../assets/ultra/materials.csv");
    check(csv.is_open(), "shipped rows: materials.csv opens");
    int rows = 0;
    for (std::string line; std::getline(csv, line); ) {
        rb_matrow_t r;
        if (rb_parse_material_line(line.c_str(), &r) != 1) continue;
        rows++;
        const bool steps = (r.flags & RB_FLAG_POM) && r.pom_depth <= 0.0f
                        && !(r.flags & RB_FLAG_NO_DETILE);
        check(!steps, (std::string("shipped rows: no unlimited relief with de-tiling on: ") + r.name).c_str());
    }
    check(rows > 0, "shipped rows: at least one row parsed");
}

int main() {
    test_shipped_rows_do_not_step();
    test_hero_row();
    test_derive_row_blank_maps();
    test_comment_and_blank();
    test_flags_pom_and_nopom_clears_pom();
    test_malformed_wrong_column_count();
    test_parser_coverage_gaps();
    test_read_material_line();
    test_span_and_depth();
    test_ctrl_table_build();
    test_ctrl_table_dup_last_wins();
    test_ctrl_table_every_match();
    test_parser_rejects_what_it_used_to_truncate();
    test_budget_drops_lowest_traffic();
    test_budget_pins_hero_over_bigger_derived();
    test_drop_unused_keeps_what_the_level_names();
    test_swapped_art_counts_as_used();
    test_asset_path();
    return check_summary("rb_materials");
}
