/*
 * tgfx_gl.c -- OpenGL backend of the native draw HAL (port/include/turok_gfx.h), PC only.
 *
 * Draws run inside the GL context the window backend (gfx_egl / gfx_sdl2 / gfx_osmesa) created;
 * gfx_opengl.cpp owns frame begin/end and the default framebuffer. World materials use one
 * generic GLSL program (build_program in gl/02_program.inc): vertex colour, texture, the RDP
 * combiner selectors, fog and the alpha-coverage rules as uniforms. Dynamic geometry reuses the
 * same program through a float vertex layout and 2-D draws through an orthographic projection.
 *
 * One translation unit assembled from gl/NN_*.inc slices; the include order is load-bearing.
 */
#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)

#include "turok_gfx.h"
#include "turok_statetrace.h"
#include "turok_env.h"
#include "tgfx_resid.h"

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "glad/glad.h"

#include "gl/01_state.inc"   /* object tables, draw state, matrix helpers */
#include "gl/02_program.inc"   /* GLSL program, tgfx_init / tgfx_shutdown */
#include "gl/03_frame_state.inc"   /* clears, viewport, matrices, lights, fog */
#include "gl/04_resources.inc"   /* textures, meshes, near-plane classifier */
#include "gl/05_material.inc"   /* render state, uniforms, tgfx_bind_material */
#include "gl/06_diag.inc"   /* native-draw answers, host instruments */
#include "gl/07_draw_mesh.inc"   /* CPU near clip, tgfx_draw_mesh_mvp */
#include "gl/08_draw_dyn.inc"   /* dynamic draws, 2-D quads, render-target stubs */

#endif /* PLATFORM_PORT && !PLATFORM_3DS */
