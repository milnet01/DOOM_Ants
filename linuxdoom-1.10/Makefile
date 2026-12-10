################################################################
#
# $Id:$
#
# $Log:$
#
CC=  gcc  # C engine: 1997 C
CXX= g++  # 3D renderer back-end (DOOM-0008): C++ behind the plain-C seam

# -std=gnu11: this is 1997 C89. gnu11 keeps the K&R idioms it relies on
# (empty () = unspecified args for the action-function table in info.c)
# that C23 — gcc's current default — would reject.
# SDL2 replaces the legacy X11 video / sndserver audio (DOOM-0004).
# SDL2_mixer renders the in-WAD music as General MIDI (DOOM-0016).
SDL_CFLAGS:=$(shell pkg-config --cflags sdl2 SDL2_mixer)
SDL_LIBS:=$(shell pkg-config --libs sdl2 SDL2_mixer)

# Vulkan: the 3D renderer back-end (DOOM-0008). pkg-config if present, else
# the bare loader. A machine without Vulkan still builds and runs Classic.
VULKAN_LIBS:=$(shell pkg-config --libs vulkan 2>/dev/null || echo -lvulkan)

# -MMD -MP: emit a per-object .d header-dependency file (and phony header targets),
# so editing a shared header (r_defs.h, r_mesh.h, ...) rebuilds exactly the objects
# that include it — no more full `make clean` after a header edit, and no silently
# stale object with a mismatched struct layout. The .d files are -include'd below.
DEPFLAGS=-MMD -MP
# Optimisation (DOOM-0434). The engine shipped at -O0 -- no -O flag at all --
# which looks inherited from id's 1997 Makefile rather than decided; every other
# flag here carries an explaining comment and that one did not. Measured before
# switching it on: -O2 costs 4.8% less user CPU on Classic over six timedemo runs
# of the walkuse fixture (16.791s -> 15.981s). That is the honest figure; the
# "multiple of a frame" the review lanes claimed is not supported by anything
# measured, and the real CPU pole is the Solid/Ultra per-frame build, which this
# measurement does not reach.
#
# -fno-strict-aliasing IS NOT OPTIONAL and is written here rather than inherited.
# This code type-puns routinely -- w_wad.c's *(int *)lump_p->name, i_net.c's
# *(int*)&sw -- and -O2 turns strict aliasing on. Both this and
# -fno-strict-overflow were ALREADY arriving on Linux, but by accident: they fall
# out of `pkg-config --cflags sdl2 SDL2_mixer` via the pipewire/spa dependency
# chain, which is nobody's decision and can change under us. Worse, the `windows`
# target below OVERRIDES SDL_CFLAGS with a bare include path, so the cross-build
# was getting neither. Adding -O2 while relying on the inherited flags would have
# enabled strict aliasing for the Windows build ALONE, on the platform that is
# hardest to test and that already lost launches to a signed-overflow wrap
# (tic_time.h). Stated explicitly, both targets get both.
OPTFLAGS=-O2 -fno-strict-aliasing -fno-strict-overflow

# DOOM-0452: the language standards and defines are named so that
# packaging/windows-smoke.sh reads them (`make print-CSTD`) instead of keeping a
# copy -- its copy had drifted to -std=gnu++20 without -Wall.
CSTD=-std=gnu11
CXXSTD=-std=c++23
DEFS=-DNORMALUNIX -DLINUX
CFLAGS=-g $(OPTFLAGS) -Wall $(CSTD) $(DEFS) $(DEPFLAGS) $(SDL_CFLAGS) # -DUSEASM
# C++23 for the Vulkan back-end (ADR 0001; bumped from C++17 2026-07-03 per the
# latest-version dependency rule -- no caller changes needed). Same defines + SDL
# include path. NB the Windows cross-build (target `windows`) inherits this flag;
# its mingw g++ 13 accepts -std=c++23 and the back-end uses no C++23-only features.
CXXFLAGS=-g $(OPTFLAGS) -Wall $(CXXSTD) $(DEFS) $(DEPFLAGS) $(SDL_CFLAGS)
# Link with mold when present (a faster drop-in linker) — native build only; the
# Windows cross-target overrides LDFLAGS, so the mingw link is untouched. Detected
# once; empty (= the default ld) when mold isn't installed.
MOLD:=$(shell command -v mold 2>/dev/null)
LDFLAGS=$(if $(MOLD),-fuse-ld=mold,)
LIBS=$(SDL_LIBS) $(VULKAN_LIBS) -lm

# Parallel compile, but capped by FREE RAM so the build can never exhaust memory and
# hang the machine. A heavy C++ TU here peaks ~300 MB; we budget a generous 1 GB/job,
# so jobs = min(cores, MemAvailable_GB), floor 1. On a roomy box this is all cores; on
# a tight-RAM box it auto-throttles down instead of OOM-thrashing. Override explicitly
# with `make -jN` (or `-j1` for serial). mold threads the LINK step separately (brief,
# low RAM) — this cap is only about the compile processes, the real memory risk.
# Safe to parallelise now that the .d files above complete the dependency graph.
JOBS:=$(shell n=$$(nproc 2>/dev/null || echo 4); \
	m=$$(awk '/MemAvailable/{print int($$2/1048576)}' /proc/meminfo 2>/dev/null); \
	[ -z "$$m" ] && m=$$n; j=$$m; [ "$$j" -gt "$$n" ] && j=$$n; [ "$$j" -lt 1 ] && j=1; echo $$j)
MAKEFLAGS+=-j$(JOBS)

# Output binary name and any platform-extra link libs. The Windows cross-build
# (target `windows`, DOOM-0006) overrides these via a recursive make.
BIN=linuxxdoom
EXTRALIBS=

# subdirectory for objects
O=linux

# Shaders (DOOM-0008): GLSL compiled to SPIR-V with glslc, then embedded as C
# byte arrays with xxd so the binary is self-contained (no runtime shader
# files). r_vulkan.cpp #includes the generated *.spv.h headers.
SHADER_DIR=shaders
SHADER_SRCS=$(SHADER_DIR)/mesh.vert $(SHADER_DIR)/mesh.frag \
		$(SHADER_DIR)/shadow.vert $(SHADER_DIR)/shadow.frag \
		$(SHADER_DIR)/blob.vert $(SHADER_DIR)/blob.frag \
		$(SHADER_DIR)/overlay.vert $(SHADER_DIR)/overlay.frag \
		$(SHADER_DIR)/tint.frag \
		$(SHADER_DIR)/wipe.frag \
		$(SHADER_DIR)/gamma.frag \
		$(SHADER_DIR)/composite.vert $(SHADER_DIR)/composite.frag \
		$(SHADER_DIR)/text.vert $(SHADER_DIR)/text.frag \
		$(SHADER_DIR)/ssao.frag \
		$(SHADER_DIR)/pathtrace.comp $(SHADER_DIR)/bake.comp \
		$(SHADER_DIR)/svgf_temporal.comp $(SHADER_DIR)/svgf_atrous.comp \
		$(SHADER_DIR)/svgf_composite.comp $(SHADER_DIR)/label.comp \
		$(SHADER_DIR)/taau.comp $(SHADER_DIR)/rcas.comp \
		$(SHADER_DIR)/bloom_extract_raster.comp \
		$(SHADER_DIR)/bloom_blur.comp \
		$(SHADER_DIR)/rt_tonemap.comp \
		$(SHADER_DIR)/bloom_extract_rt.comp
SHADER_HDRS=$(SHADER_SRCS:=.spv.h)
# DOOM-0345 R1 — a second build of svgf_composite.comp with -DBLOOM_SPLIT (stores unexposed
# linear radiance into rtHdrImage instead of tone-mapping straight to rtImage), used only
# when the bloom dial is on. Not derived from a source file of its own, so it needs the
# explicit rule below and is appended here so it builds + gates r_vulkan.o like the rest.
SHADER_HDRS+=$(SHADER_DIR)/svgf_composite_split.comp.spv.h
# DOOM-0678 — a second build of svgf_atrous.comp with -DATROUS_TILE (the shared-memory tile
# for the narrow hole steps). Same explicit-rule reason as the composite split above.
SHADER_HDRS+=$(SHADER_DIR)/svgf_atrous_tile.comp.spv.h
# DOOM-0170 L2b — a second build of mesh.frag with -DSINGLE_TARGET (one combined colour
# output) for the RT weapon overlay, which draws into the single-attachment swapchain pass.
# Not derived from a source file of its own (it IS mesh.frag), so it needs the explicit rule
# below and is appended here so it builds + gates r_vulkan.o like the other shader headers.
SHADER_HDRS+=$(SHADER_DIR)/mesh_overlay.frag.spv.h
# DOOM-0206 v2 — crisp menu skull cursor: an RGBA-sampling fragment variant of the text
# pipeline (samples the decoded WAD M_SKULL1 instead of the R8 glyph atlas). Built by the
# generic $(SHADER_DIR)/%.spv.h rule (array name cursor_frag_spv); listed here so it builds
# and gates r_vulkan.o like the other shader headers.
SHADER_HDRS+=$(SHADER_DIR)/cursor.frag.spv.h

# DOOM-0206 L4 — the bundled Oxanium menu font (OFL), embedded as a C byte array the same
# way the shaders are (xxd -n). r_vulkan.cpp #includes the generated header and bakes the
# glyph atlas from oxanium_ttf[] at init, so the game ships self-contained (no system font).
ASSET_DIR=assets
ASSET_HDRS=$(ASSET_DIR)/Oxanium-SemiBold.ttf.h

# not too sophisticated dependency
OBJS=				\
		$(O)/doomdef.o		\
		$(O)/doomstat.o		\
		$(O)/dstrings.o		\
		$(O)/i_system.o		\
		$(O)/i_sound.o		\
		$(O)/mus2mid.o		\
		$(O)/i_video.o		\
		$(O)/i_net.o			\
		$(O)/tables.o			\
		$(O)/f_finale.o		\
		$(O)/f_wipe.o 		\
		$(O)/d_main.o			\
		$(O)/d_ledger.o		\
		$(O)/bot_play.o		\
		$(O)/run_ledger.o		\
		$(O)/d_net.o			\
		$(O)/d_items.o		\
		$(O)/g_game.o			\
		$(O)/m_menu.o			\
		$(O)/m_misc.o			\
		$(O)/m_argv.o  		\
		$(O)/m_bbox.o			\
		$(O)/m_fixed.o		\
		$(O)/m_swap.o			\
		$(O)/m_cheat.o		\
		$(O)/m_random.o		\
		$(O)/am_map.o			\
		$(O)/p_ceilng.o		\
		$(O)/p_doors.o		\
		$(O)/p_enemy.o		\
		$(O)/p_floor.o		\
		$(O)/p_inter.o		\
		$(O)/p_lights.o		\
		$(O)/p_map.o			\
		$(O)/p_maputl.o		\
		$(O)/p_plats.o		\
		$(O)/p_pspr.o			\
		$(O)/p_setup.o		\
		$(O)/p_sight.o		\
		$(O)/p_spec.o			\
		$(O)/p_switch.o		\
		$(O)/p_mobj.o			\
		$(O)/p_telept.o		\
		$(O)/p_tick.o			\
		$(O)/p_saveg.o		\
		$(O)/p_user.o			\
		$(O)/r_backend.o		\
		$(O)/r_mesh.o			\
		$(O)/r_lightwall.o		\
		$(O)/rb_image.o		\
		$(O)/lz4.o			\
		$(O)/rb_text.o		\
		$(O)/menu_text.o		\
		$(O)/r_vulkan.o		\
		$(O)/r_bsp.o			\
		$(O)/r_data.o			\
		$(O)/r_draw.o			\
		$(O)/r_main.o			\
		$(O)/r_plane.o		\
		$(O)/r_segs.o			\
		$(O)/r_sky.o			\
		$(O)/r_things.o		\
		$(O)/w_wad.o			\
		$(O)/wi_stuff.o		\
		$(O)/v_video.o		\
		$(O)/st_lib.o			\
		$(O)/st_stuff.o		\
		$(O)/hu_stuff.o		\
		$(O)/hu_lib.o			\
		$(O)/s_sound.o		\
		$(O)/z_zone.o			\
		$(O)/info.o				\
		$(O)/sounds.o

# ---- Developer build (DOOM-0294) ----
# `make DEV=1` compiles the Developer menu and its testing tools in. A plain
# `make` leaves them out of the binary entirely -- not merely unreachable, but
# absent, strings and all.
#
# Default OFF is the load-bearing part, and it is a fail-safe choice rather than
# a preference: every release path runs a plain `make` (packaging/linux-build.sh,
# build-appimage.sh, windows-build.sh, release.sh and .github/workflows/build.yml
# all do), so a published build is clean WITHOUT any of them having to remember
# anything. Had the default been on, shipping the developer tools would be the
# consequence of one forgotten flag; this way, forgetting the flag costs a
# rebuild and is obvious the moment the menu is missing.
#
# Only `make DEV=1` on the command line counts. make also reads its variables
# from the environment, so a shell with DEV=1 exported would otherwise turn a
# release path's plain `make` into a developer build.
ifneq ($(filter environment%,$(origin DEV)),)
override DEV :=
endif
ifeq ($(DEV),1)
CFLAGS   += -DDOOM_DEV
CXXFLAGS += -DDOOM_DEV
endif

# Toggling DEV must not leave objects from the other setting behind. The flag is
# a -D, which the .d header-dependency files cannot see, so a stamp file carrying
# the current setting is made a prerequisite of every object: switching rewrites
# it and rebuilds, switching nothing rebuilds nothing.
DEVSTAMP=$(O)/.dev-$(if $(filter 1,$(DEV)),on,off)

# A recipe that fails part-way (xxd, glslc, a compile) must not leave a truncated
# target that the next make takes as up to date.
.DELETE_ON_ERROR:

.PHONY:	all clean windows generated test nee-test hdpack compile_commands.json

all:	 $(O)/$(BIN)

# DOOM-0452: `make -s --no-print-directory print-VAR` prints one variable, so a
# script can read a flag from its owner rather than copy it.
print-%:
	@echo '$($*)'

clean:
	rm -f *.o *~ *.flc
	rm -f linux/* mingw/* linux/.dev-* mingw/.dev-*
	rm -f $(SHADER_DIR)/*.spv $(SHADER_DIR)/*.spv.h
	rm -f $(ASSET_DIR)/*.ttf.h

# ---- compile_commands.json (for the static analysers) ----
# cppcheck and clang-tidy take a file's LANGUAGE from its extension, so a sweep that
# picks one language for the whole project parses r_vulkan.cpp -- C++ -- as C. It then
# reports a syntax error on the first std:: construct it meets and analyses nothing:
# 10k lines, the most-changed file here, with silently ZERO coverage. Found 2026-08-03.
#
# A compilation database removes the guess. Each entry carries that file's real
# compiler, -std (gnu11 for the 1997 C, c++23 for the Vulkan back-end), defines and
# include paths, exactly as this Makefile invoked them:
#     make compile_commands.json && cppcheck --project=compile_commands.json
#
# Phony rather than a file target on purpose: a database is only true of the build that
# produced it, and a stale one is worse than none -- it reports on flags no longer used.
# -B forces every TU through the compiler so bear observes them all (a no-op incremental
# build would yield an empty database); `test` is included so tests/*.cpp is covered too.
# Generated artifact, gitignored. bear is packaged (openSUSE: zypper in bear).
compile_commands.json:
	@command -v bear >/dev/null 2>&1 || \
	  { echo "compile_commands.json needs 'bear' -- install it (zypper in bear)" >&2; exit 1; }
	bear --output $@ -- $(MAKE) -B all test

# ---- Unit tests ----
# Every tests/*_test.cpp is a self-contained unit test (includes the header under
# test; no WAD, no GPU, no Vulkan link). Built to its own binary under $(O), so the
# set scales without the build getting longer:
#   * incremental — a test binary is a real file target, recompiled only when its
#     source or (via the auto-generated .d header deps) an included header changes.
#     Unchanged tests are skipped, so `make test` stays cheap as tests are added.
#   * parallel — `make -j test` compiles every test concurrently (then runs them).
#   * fast at runtime — -O2 (these CPU-only tests do millions of iterations; the
#     optimisation is free speed since test code never ships).
#   * host-independent — -DDOOM_TESTS_ROOT hands each test the absolute path of
#     this directory, so a test that opens a fixture file finds it whatever the
#     CWD is (rb_image_test.cpp), and the order-only $(ASSET_HDRS) prerequisite
#     means a test may embed the bundled font the same way the engine does
#     (rb_text_test.cpp) even on a fresh tree where the header isn't generated yet.
# Adding a test is one file: drop tests/<name>_test.cpp in — no Makefile edit.
TEST_SRCS=$(wildcard tests/*_test.cpp)
TEST_BINS=$(TEST_SRCS:tests/%.cpp=$(O)/%)
TEST_CXXFLAGS=$(CXXFLAGS) -O2 -MMD -MP -DDOOM_TESTS_ROOT='"$(CURDIR)"'

$(O)/%_test:	tests/%_test.cpp | $(O) $(ASSET_HDRS)
	$(CXX) $(TEST_CXXFLAGS) $< -o $@

# Build all tests (parallel-friendly: the binaries are prerequisites, so -j builds
# them concurrently) then run every one, even after a failure, and list each failing
# binary at the end; any failure fails the target. Each run is capped at TEST_TIMEOUT
# seconds, so a test that hangs is reported as a failure instead of stopping the run.
TEST_TIMEOUT?=300
test:	$(TEST_BINS)
	@failed=""; \
	for t in $(TEST_BINS); do \
	  echo "== $$t =="; \
	  timeout $(TEST_TIMEOUT) $$t; rc=$$?; \
	  if [ $$rc -eq 124 ]; then echo "  FAIL: $$t timed out after $(TEST_TIMEOUT)s"; fi; \
	  [ $$rc -eq 0 ] || failed="$$failed $$t"; \
	done; \
	if [ -n "$$failed" ]; then echo "make test: FAILED:$$failed"; exit 1; fi; \
	echo "make test: every test passed"

# Back-compat alias for the original single test (now incremental — only rebuilds
# tests/nee_sampling_test.cpp when it or nee_sampling.h changes).
nee-test:	$(O)/nee_sampling_test
	$(O)/nee_sampling_test

# ---- The HD art baker (DOOM-0632) ----
# A host tool, never linked into the game and not part of `all`: it turns an asset root's
# PNGs into ultra.hdpack. `make hdpack` only builds it; run it to bake:
#     linux/hdpack ../assets/ultra
# bc7enc.cpp and the two LZ4 files are vendored (dependencies standard) and are built without
# warnings on. The baker is built without DEFS and the SDL flags: it uses neither.
HDPACK_CXXFLAGS=-g $(OPTFLAGS) -Wall $(CXXSTD)
hdpack:	$(O)/hdpack

$(O)/hdpack:	hdpack.cpp bc7enc.cpp rb_image.c lz4.c lz4hc.c | $(O)
	$(CXX) $(HDPACK_CXXFLAGS) -w -c bc7enc.cpp -o $(O)/hdpack_bc7enc.o
	$(CC) -g $(OPTFLAGS) -Wall $(CSTD) -c rb_image.c -o $(O)/hdpack_rb_image.o
	$(CC) -g $(OPTFLAGS) -w $(CSTD) -c lz4.c -o $(O)/hdpack_lz4.o
	$(CC) -g $(OPTFLAGS) -w $(CSTD) -c lz4hc.c -o $(O)/hdpack_lz4hc.o
	$(CXX) $(HDPACK_CXXFLAGS) -MMD -MP -MF $(O)/hdpack.d -MT $@ hdpack.cpp $(O)/hdpack_bc7enc.o $(O)/hdpack_rb_image.o $(O)/hdpack_lz4.o $(O)/hdpack_lz4hc.o -o $@ -lpthread

-include $(O)/hdpack.d

# Auto-generated header dependencies for the tests (-MMD), so editing a shared
# header under test rebuilds exactly the affected tests — no manual `make clean`.
-include $(TEST_BINS:=.d)

# Auto-generated header dependencies for the engine objects (-MMD above), so editing
# a shared header rebuilds exactly the affected objects — the same incremental, no-
# `make clean` workflow the tests already have. Leading '-' ignores the .d files that
# don't exist yet on a fresh build.
-include $(OBJS:.o=.d) $(O)/i_main.d

# Link with the C++ driver (g++) so libstdc++ is pulled in for the Vulkan
# back-end. Linking the C objects this way is harmless.
$(O)/$(BIN):	$(OBJS) $(O)/i_main.o
	$(CXX) $(LDFLAGS) $(OBJS) $(O)/i_main.o \
	-o $(O)/$(BIN) $(LIBS) $(EXTRALIBS)

# The generated headers r_vulkan.cpp #includes: the shaders (GLSL -> SPIR-V -> C
# byte array) and the bundled menu font. Broken out as its own phony target so a
# syntax-only check, which never links, can materialise just these -- on a fresh
# clone they don't exist yet and every #include of them fails.
generated:	$(SHADER_HDRS) $(ASSET_HDRS)

# ---- Windows cross-build (DOOM-0006) ----
# mingw-w64 cross-compiler (zypper: mingw64-cross-gcc{,-c++}) plus upstream
# SDL2 / SDL2_mixer / Vulkan dev libs staged under ../mingw-deps/prefix (see
# mingw-deps/README.md). Re-enters make with the cross toolchain and Windows
# flags so the one OBJS list and pattern rules are reused unchanged. Winsock
# (-lws2_32) replaces BSD sockets; vulkan-1.dll ships with the user's GPU
# driver, so it is linked (-lvulkan-1) but not bundled. Static libgcc/libstdc++
# keep the GCC runtime out of the distributable.
WIN_PREFIX=../mingw-deps/prefix
windows:	generated
	mkdir -p mingw
	$(MAKE) O=mingw BIN=doom_ants.exe \
	  CC=x86_64-w64-mingw32-gcc \
	  CXX=x86_64-w64-mingw32-g++ \
	  SDL_CFLAGS="-I$(WIN_PREFIX)/include -I$(WIN_PREFIX)/include/SDL2" \
	  SDL_LIBS="-L$(WIN_PREFIX)/lib -lSDL2_mixer -lSDL2" \
	  VULKAN_LIBS="-L$(WIN_PREFIX)/lib -lvulkan-1" \
	  LDFLAGS="-static-libgcc -static-libstdc++" \
	  EXTRALIBS="-lws2_32" \
	  mingw/doom_ants.exe

# DOOM-0502: a frameledger run file names the commit it was built from. The stamp
# is compared before it is replaced, so a build with no new commit recompiles nothing.
# Dirty looks at this directory alone: a docs edit does not change the engine.
.PHONY:	FORCE
$(O)/build_stamp.h:	FORCE | $(O)
	@c=$$(git rev-parse --short=12 HEAD 2>/dev/null || echo unknown); \
	if git diff --quiet HEAD -- . 2>/dev/null; then d=0; else d=1; fi; \
	printf '#define BUILD_COMMIT "%s"\n#define BUILD_DIRTY %s\n' "$$c" "$$d" > $@.new; \
	cmp -s $@.new $@ || cp $@.new $@; rm -f $@.new
$(O)/d_ledger.o:	$(O)/build_stamp.h
$(O)/d_ledger.o:	CFLAGS += -I$(O)

# Create the object output dir on demand. Order-only prerequisite (| $(O)) so its
# mtime never forces a rebuild; needed on a fresh clone where linux/ doesn't exist
# yet and -MMD would fail writing linux/*.d.
$(O):
	mkdir -p $(O)

# The DEV stamp (see the developer-build block above). Only one of the two names
# ever exists, so creating the other is what makes every object out of date.
$(DEVSTAMP): | $(O)
	rm -f $(O)/.dev-on $(O)/.dev-off
	touch $@

$(OBJS) $(O)/i_main.o:	$(DEVSTAMP)

$(O)/%.o:	%.c | $(O)
	$(CC) $(CFLAGS) -c $< -o $@

$(O)/%.o:	%.cpp | $(O)
	$(CXX) $(CXXFLAGS) -c $< -o $@

# GLSL -> SPIR-V -> embedded C header. Stage is inferred from the .vert/.frag/
# .comp extension by glslc; xxd -n pins a stable array name (mesh_vert_spv, ...).
# --target-env=vulkan1.2 is required by pathtrace.comp (VK_KHR_ray_query +
# buffer_reference need SPIR-V 1.5); harmless for the 1.0-era raster shaders.
# DOOM-0452: the one GLSL -> embedded-header recipe, called by this rule and the two
# variant rules below, so --target-env lives in one place.
#   $(call spv_embed,<source>,<output base name>,<extra glslc flags>)
define spv_embed
	glslc --target-env=vulkan1.2 -O $(3) $(1) -o $(SHADER_DIR)/$(2).spv
	xxd -i -n $(subst .,_,$(2))_spv $(SHADER_DIR)/$(2).spv > $@
endef

$(SHADER_DIR)/%.spv.h:	$(SHADER_DIR)/%
	$(call spv_embed,$<,$*,)

# The path-tracer compute shaders #include the shared shading header
# (pt_common.glsl); glslc emits no auto-dep here, so name it explicitly or an edit
# to the shared math would silently skip the recompile (the same hazard the C
# objects have — see the "make clean after a shared header" project note). Listed
# after the default goal (all:) so it stays a dependency, not make's first target.
$(SHADER_DIR)/pathtrace.comp.spv.h $(SHADER_DIR)/bake.comp.spv.h: \
		$(SHADER_DIR)/pt_common.glsl
# pathtrace.comp also #includes the tone pipeline (Workbench-exported scalar curves
# + the hand-written PBR-Neutral operator), step 4b-iii. The SVGF composite reuses
# the same tone operator (step 6a).
$(SHADER_DIR)/pathtrace.comp.spv.h $(SHADER_DIR)/svgf_composite.comp.spv.h \
$(SHADER_DIR)/composite.frag.spv.h: \
		$(SHADER_DIR)/formulas/formulas.glsl \
		$(SHADER_DIR)/formulas/pbr_neutral_tonemap.glsl

# DOOM-0331 L2 — the raster HDR recombination is shared between the composite (which
# tone-maps it) and the bloom bright pass (which thresholds it), so both consumers rebuild
# when the include changes. Same missing-auto-dep hazard as the two rules above.
$(SHADER_DIR)/composite.frag.spv.h $(SHADER_DIR)/bloom_extract_raster.comp.spv.h: \
		$(SHADER_DIR)/formulas/scene_recombine.glsl

# DOOM-0345 R1 — the RT tone operator is shared by the composite (both variants) and the
# new rt_tonemap pass; DOOM-0440 added pathtrace.comp, which carried a third copy.
# Same missing-auto-dep hazard; the include pulls formulas.glsl and
# pbr_neutral_tonemap.glsl in itself, so an edit to either still reaches these through the
# rule above (svgf_composite) and through this one's own prerequisites (rt_tonemap).
$(SHADER_DIR)/svgf_composite.comp.spv.h $(SHADER_DIR)/svgf_composite_split.comp.spv.h \
$(SHADER_DIR)/rt_tonemap.comp.spv.h $(SHADER_DIR)/pathtrace.comp.spv.h: \
		$(SHADER_DIR)/formulas/tonemap_encode.glsl \
		$(SHADER_DIR)/formulas/formulas.glsl \
		$(SHADER_DIR)/formulas/pbr_neutral_tonemap.glsl

# DOOM-0440 — the GI probe read side (ProbesRO, giIrradiance) is shared by the path
# tracer, through pt_common.glsl, and by both variants of the raster mesh.frag.
$(SHADER_DIR)/pathtrace.comp.spv.h $(SHADER_DIR)/bake.comp.spv.h \
$(SHADER_DIR)/mesh.frag.spv.h $(SHADER_DIR)/mesh_overlay.frag.spv.h: \
		$(SHADER_DIR)/formulas/gi_probe.glsl

# DOOM-0642 B5 — the raster light grid's read side is shared by both variants of the
# raster mesh.frag (world surfaces) and mesh.vert (Things), which also reads the probes.
# Same missing-auto-dep hazard as the rule above.
$(SHADER_DIR)/mesh.vert.spv.h $(SHADER_DIR)/mesh.frag.spv.h $(SHADER_DIR)/mesh_overlay.frag.spv.h: \
		$(SHADER_DIR)/formulas/raster_lights.glsl
$(SHADER_DIR)/mesh.vert.spv.h: $(SHADER_DIR)/formulas/gi_probe.glsl

# DOOM-0630 — the sector-light curve is shared by the path tracer and both variants of
# the raster mesh.frag.
$(SHADER_DIR)/pathtrace.comp.spv.h \
$(SHADER_DIR)/mesh.frag.spv.h $(SHADER_DIR)/mesh_overlay.frag.spv.h: \
		$(SHADER_DIR)/formulas/sector_light.glsl

# DOOM-0631 — the model-to-sprite dither is shared by the path tracer and both variants of
# the raster mesh.frag. Same missing-auto-dep hazard as the rules above.
$(SHADER_DIR)/pathtrace.comp.spv.h \
$(SHADER_DIR)/mesh.frag.spv.h $(SHADER_DIR)/mesh_overlay.frag.spv.h: \
		$(SHADER_DIR)/formulas/model_fade.glsl

# DOOM-0660 — the teleporter line glow is shared by the path tracer and both variants of
# the raster mesh.frag. Same missing-auto-dep hazard as the rules above.
$(SHADER_DIR)/pathtrace.comp.spv.h \
$(SHADER_DIR)/mesh.frag.spv.h $(SHADER_DIR)/mesh_overlay.frag.spv.h: \
		$(SHADER_DIR)/formulas/glow_lines.glsl

# DOOM-0619 — the rising bubbles are shared by the path tracer and the raster mesh.frag.
# Same missing-auto-dep hazard as the rules above.
$(SHADER_DIR)/pathtrace.comp.spv.h \
$(SHADER_DIR)/mesh.frag.spv.h $(SHADER_DIR)/mesh_overlay.frag.spv.h: \
		$(SHADER_DIR)/formulas/bubbles.glsl

# DOOM-0440 — lum and the previous-frame reprojection are shared by the SVGF passes;
# DOOM-0609 — the sky marker in the motion vector by the composite and the upscaler.
$(SHADER_DIR)/svgf_temporal.comp.spv.h $(SHADER_DIR)/svgf_atrous.comp.spv.h \
$(SHADER_DIR)/svgf_atrous_tile.comp.spv.h \
$(SHADER_DIR)/svgf_composite.comp.spv.h $(SHADER_DIR)/svgf_composite_split.comp.spv.h \
$(SHADER_DIR)/taau.comp.spv.h: \
		$(SHADER_DIR)/formulas/svgf_shared.glsl

# DOOM-0440 — the bloom soft-knee weight (formulas.glsl's bloomKneeQuadratic) is
# shared by both bright passes. Same missing-auto-dep hazard as the rules above.
$(SHADER_DIR)/bloom_extract_raster.comp.spv.h $(SHADER_DIR)/bloom_extract_rt.comp.spv.h: \
		$(SHADER_DIR)/formulas/formulas.glsl

# DOOM-0388 — the a-trous pass calls formulas.glsl's depth and luminance edge stops.
$(SHADER_DIR)/svgf_atrous.comp.spv.h $(SHADER_DIR)/svgf_atrous_tile.comp.spv.h: \
		$(SHADER_DIR)/formulas/formulas.glsl

# DOOM-0550 — the Spectre's bend and darkening are shared by the composite, which shows
# them, and the raster bloom extract, which thresholds them. Same missing-auto-dep hazard.
$(SHADER_DIR)/composite.frag.spv.h $(SHADER_DIR)/bloom_extract_raster.comp.spv.h: \
		$(SHADER_DIR)/formulas/spectre_bend.glsl

# DOOM-0455 — invulnerability's invert and the visor's lamp are shared by every site
# that applies them. Same missing-auto-dep hazard as the rules above.
$(SHADER_DIR)/mesh.frag.spv.h $(SHADER_DIR)/mesh_overlay.frag.spv.h \
$(SHADER_DIR)/composite.frag.spv.h $(SHADER_DIR)/rt_tonemap.comp.spv.h \
$(SHADER_DIR)/svgf_composite.comp.spv.h $(SHADER_DIR)/svgf_composite_split.comp.spv.h: \
		$(SHADER_DIR)/formulas/fixed_colormap.glsl

# DOOM-0273 — the derived surface map's read and parallax are shared by the path tracer and
# both variants of the raster mesh.frag. Same missing-auto-dep hazard as the rules above.
$(SHADER_DIR)/pathtrace.comp.spv.h \
$(SHADER_DIR)/mesh.frag.spv.h $(SHADER_DIR)/mesh_overlay.frag.spv.h: \
		$(SHADER_DIR)/formulas/surface_detail.glsl

# DOOM-0182 — the HD set, de-tiling and filth are shared by the path tracer and the raster
# mesh.frag. Same missing-auto-dep hazard as the rules above.
$(SHADER_DIR)/pathtrace.comp.spv.h \
$(SHADER_DIR)/mesh.frag.spv.h $(SHADER_DIR)/mesh_overlay.frag.spv.h: \
		$(SHADER_DIR)/formulas/hd_set.glsl \
		$(SHADER_DIR)/formulas/hd_surface.glsl \
		$(SHADER_DIR)/formulas/pcg_hash.glsl \
		$(SHADER_DIR)/formulas/formulas.glsl
$(SHADER_DIR)/bake.comp.spv.h: $(SHADER_DIR)/formulas/pcg_hash.glsl

# DOOM-0511 — an emitter's visible glow is shared by the raw display path (through
# pt_common.glsl) and both composite variants. Same missing-auto-dep hazard as above.
$(SHADER_DIR)/pathtrace.comp.spv.h $(SHADER_DIR)/bake.comp.spv.h \
$(SHADER_DIR)/svgf_composite.comp.spv.h $(SHADER_DIR)/svgf_composite_split.comp.spv.h: \
		$(SHADER_DIR)/formulas/shown_emission.glsl

# DOOM-0103 — the specular lobe is shared by every path-tracer site through pt_common.glsl
# and by both variants of the raster mesh.frag. Same missing-auto-dep hazard as above.
$(SHADER_DIR)/pathtrace.comp.spv.h $(SHADER_DIR)/bake.comp.spv.h \
$(SHADER_DIR)/mesh.frag.spv.h $(SHADER_DIR)/mesh_overlay.frag.spv.h: \
		$(SHADER_DIR)/formulas/specular.glsl
# DOOM-0549 — specular.glsl includes formulas.glsl, and make does not follow that, so bake
# names it itself. svgf_temporal includes formulas.glsl directly (doomTemporalAlpha).
$(SHADER_DIR)/bake.comp.spv.h $(SHADER_DIR)/svgf_temporal.comp.spv.h: \
		$(SHADER_DIR)/formulas/formulas.glsl

# DOOM-0345 R1 — the BLOOM_SPLIT variant of svgf_composite.comp. Explicit rule (the pattern
# rule above can't produce it — there is no svgf_composite_split.comp source); depends on
# svgf_composite.comp so editing the shader rebuilds both variants.
$(SHADER_DIR)/svgf_composite_split.comp.spv.h:	$(SHADER_DIR)/svgf_composite.comp
	$(call spv_embed,$<,svgf_composite_split.comp,-DBLOOM_SPLIT)

# DOOM-0678 — the ATROUS_TILE variant of svgf_atrous.comp. Explicit rule, as above.
$(SHADER_DIR)/svgf_atrous_tile.comp.spv.h:	$(SHADER_DIR)/svgf_atrous.comp
	$(call spv_embed,$<,svgf_atrous_tile.comp,-DATROUS_TILE)

# DOOM-0170 L2b — the SINGLE_TARGET variant of mesh.frag (RT weapon overlay). Explicit rule
# (the pattern rule above can't produce it — there is no mesh_overlay.frag source); depends on
# mesh.frag so editing the shader rebuilds both variants.
$(SHADER_DIR)/mesh_overlay.frag.spv.h:	$(SHADER_DIR)/mesh.frag
	$(call spv_embed,$<,mesh_overlay.frag,-DSINGLE_TARGET)

# DOOM-0206 L4 — bundled font (.ttf) -> embedded C byte array. Same vendored pattern as the
# shader .spv.h step: xxd -i emits the bytes, -n pins the stable array name (oxanium_ttf +
# oxanium_ttf_len) r_vulkan.cpp bakes the atlas from.
$(ASSET_DIR)/Oxanium-SemiBold.ttf.h:	$(ASSET_DIR)/Oxanium-SemiBold.ttf
	xxd -i -n oxanium_ttf $< > $@

# The Vulkan back-end embeds the compiled shaders and the bundled menu font.
$(O)/r_vulkan.o:	$(SHADER_HDRS) $(ASSET_HDRS)
# DOOM-0712: -svgfdump names the glslc that built the shaders in its capture.json.
$(O)/r_vulkan.o: CXXFLAGS += -DDOOM_GLSLC_VERSION='"$(shell glslc --version 2>/dev/null | head -n1)"'

#############################################################
#
#############################################################