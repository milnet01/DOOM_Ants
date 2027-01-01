// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright(C) 2026 DOOM_Ants contributors
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//	The compiled shaders, embedded as byte arrays. Each generated header
//	(Makefile: GLSL -> SPIR-V -> xxd -i) defines <name>_spv[] and
//	<name>_spv_len; r_vulkan.cpp declares them in its RB_SHADER list and
//	uses them. They are compiled here, in a file of their own, so that a
//	shader edit recompiles this file rather than r_vulkan.cpp, the heaviest
//	one in the engine (DOOM-0452).
//
//-----------------------------------------------------------------------------

#include "shaders/mesh.vert.spv.h"
#include "shaders/mesh.frag.spv.h"
#include "shaders/mesh_overlay.frag.spv.h"   // DOOM-0170 L2b: 1-output variant (RT weapon overlay)
#include "shaders/predepth.vert.spv.h"      // DOOM-0811: the raster view's depth first
#include "shaders/shadow.vert.spv.h"
#include "shaders/shadow.frag.spv.h"
#include "shaders/blob.vert.spv.h"
#include "shaders/blob.frag.spv.h"
#include "shaders/overlay.vert.spv.h"
#include "shaders/overlay.frag.spv.h"
#include "shaders/tint.frag.spv.h"          // DOOM-0379: palette flash blend
#include "shaders/wipe.frag.spv.h"          // DOOM-0379: screen melt
#include "shaders/gamma.frag.spv.h"         // DOOM-0491: the gamma setting
#include "shaders/sharpen.frag.spv.h"
#include "shaders/gamma_inplace.comp.spv.h" // DOOM-0716: the gamma setting, in place
#include "shaders/composite.vert.spv.h"
#include "shaders/composite.frag.spv.h"
#include "shaders/text.vert.spv.h"          // DOOM-0206 L1b: display-res menu glyph text
#include "shaders/text.frag.spv.h"
#include "shaders/cursor.frag.spv.h"        // DOOM-0206 v2: RGBA menu skull cursor (M_SKULL1)
#include "shaders/ssao.frag.spv.h"          // DOOM-0170 L2b: half-res SSAO (contact shadows)
#include "shaders/pathtrace.comp.spv.h"
#include "shaders/bake.comp.spv.h"
#include "shaders/svgf_temporal.comp.spv.h"
#include "shaders/svgf_atrous.comp.spv.h"
#include "shaders/svgf_composite.comp.spv.h"
#include "shaders/label.comp.spv.h"
#include "shaders/taau.comp.spv.h"
#include "shaders/rcas.comp.spv.h"                   // DOOM-0599: sharpen after TAAU
#include "shaders/bloom_extract_raster.comp.spv.h"   // DOOM-0331 L2: raster bright pass
#include "shaders/bloom_blur.comp.spv.h"             // DOOM-0331 L3: separable blur (both chains)
#include "shaders/svgf_composite_split.comp.spv.h"   // DOOM-0345 R1: composite, -DBLOOM_SPLIT
#include "shaders/svgf_atrous_tile.comp.spv.h"       // DOOM-0678: a-trous, -DATROUS_TILE
#include "shaders/bake_ref.comp.spv.h"               // DOOM-0477: the GI bake, -DBAKE_REFERENCE
#include "shaders/rt_tonemap.comp.spv.h"             // DOOM-0345 R1: RT expose + tone-map + combine
#include "shaders/bloom_extract_rt.comp.spv.h"       // DOOM-0345 R2: RT bright pass
