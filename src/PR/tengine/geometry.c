// geometry.c
//

#include "stdafx.h"

#include "tengine.h"
#include "geometry.h"
#include "romstruc.h"
#include "cartdir.h"
#include "matdefs.h"
#include "textload.h"
#include "shadowt.h"
#include "dlists.h"
#include "tmove.h"

#ifdef PLATFORM_PORT
#include "turok_gfx.h"      /* GBI-free HAL (S1: native section meshes) */
#include "tgfx_meshbake.h"  /* Phase 5b: the offline section-mesh bake lookup (no-op when inactive) */
#include "turok_env.h"      /* turokEnv() debug switches */
extern void *malloc(size_t);
extern void *calloc(size_t, size_t);
extern int   atoi(const char *);
extern void  free(void *);
extern char *getenv(const char *);
extern int   fprintf(void *, const char *, ...);
extern void *stderr;
/* S2: TGfxCombine/TGfxRender are declared 1:1 (same order) with geometry.h's numeric
 * combine/render mode ids so turok_material_from_section() can copy the game's chosen
 * current_combine_mode/current_render_mode straight in. Fail the build if they drift. */
_Static_assert((int) TGFX_CC_BLACK_PRIMALPHA_PASS2 == G_CC_ROB_BLACK_PRIMALPHA__G_CC_PASS2,
               "TGFX_CC enum drift vs geometry.h combine modes");
_Static_assert((int) TGFX_CC_MODULATERGBA == G_CC_MODULATERGBA__G_CC_MODULATERGBA,
               "TGFX_CC S10 ids vs geometry.h combine modes");
_Static_assert((int) TGFX_RM_PASS_CLD_SURF_2D == G_RM_PASS__G_RM_CLD_SURF2,
               "TGFX_RM enum drift vs geometry.h render modes");
#endif

#include "debug.h"

/* Todo 9 (GBI-free): matrix/pop emits. DL=1 keeps the GBI word (the walk feeds the
 * native stack); DL=0 feeds the native stack directly at build time and each staged
 * draw snapshots its MP at stage time. Flags are the build's G_MTX_* == native flags
 * (tools/check_gbi_flags.sh). The address argument is the RAW host pointer (the feed
 * decodes the Mtx bytes now); the DL form re-wraps it in RSP_ADDRESS. */
#ifdef PLATFORM_PORT
#define TUROK_MATRIX(pp, a, f)      turok_native_walk_matrix_n64((int)(f), (const void *)(a))
#define TUROK_POP_MATRIX(pp)        turok_native_walk_pop()
#else
#define TUROK_MATRIX(pp, a, f)      gSPMatrix((*(pp))++, RSP_ADDRESS(a), (f))
#define TUROK_POP_MATRIX(pp)        gSPPopMatrix((*(pp))++, G_MTX_MODELVIEW)
#endif


// globals
DWORD			current_combine_mode ;
DWORD			current_render_mode ;
//DWORD			saved = 0;

BOOL			draw_transparent_geometry = TRUE ;
BOOL			draw_intersect_geometry = TRUE ;

DWORD			fx_mode = FXMODE_NONE;

#ifdef PLATFORM_PORT
/* GBI-free S2 — the ALPHA-COMPARE half of the coverage state, tracked as the DL state it IS.
 * `MATERIAL_MASK` is a SECTION FLAG; the discard Fast3D performs comes from
 * `gDPSetAlphaCompare(G_AC_THRESHOLD)`, an OTHERMODE word the DL emits at exactly ONE site
 * (DrawSection, the `fx_mode == FXMODE_NONE` masked branch) and RESETS to G_AC_NONE at the end
 * of such a section. Under an `fx_mode` (a dissolve / glare / to-color object effect) that branch
 * is never taken, so no threshold is emitted and the reference does NOT discard — a fragment
 * whose combined alpha is under 8/256 still rasterises (and, under Z_UPD, still writes depth and
 * still occludes the layers behind it). Deriving `TGFX_MF_ALPHA_MASK` from the section flag
 * instead of from the emitted word made the native arm discard those fragments, which is the
 * `fxtotrans` residual (findings/p2-to-transparent-fails-on-the-alpha-compare-not-the-blend.md).
 * This mirrors the two emission sites below; it is write-once-per-emit and read by
 * turokMaterialFromSection, so the N64 path is untouched (the whole tracker is port-gated). */
static int		s_dl_ac_thresh = 0;
#endif
float			fx_color[5] = { 255, 255, 255, 255, 255 };

#ifdef PLATFORM_PORT
/* ============================================================================
 * GBI-free S2 — the section's ACTUAL prim/env colour, captured AT THE EMIT SITES.
 *
 * DrawSection OVERRIDES the section's cart colours on the fx_mode path (melting / freeze /
 * regenerate-appearance / glare / portal — set per object by CGameObjectInstance__PreDraw,
 * romstruc.c:8969..9245):
 *   - every fx branch emits `gDPSetEnvColor(fx_color[0..3])` — ENV *is* the "to colour" the
 *     G_CC_FXMODE_* combiners mix toward (geometry.h:48-80);
 *   - FXMODE_TOCOLORANDTRANSPARENT additionally replaces the PRIM alpha with fx_color[4];
 *   - the pseudocolor branch takes its ENV alpha from fx_color[3] when fx_mode != NONE.
 * turokMaterialFromSection() used to read the cart's m_Color/m_BlackColor unconditionally, so a
 * natively staged fx draw (an enemy melting / freezing / regenerating / glaring) was mixed toward
 * the section's DEFAULT env colour instead of the effect's — i.e. the effect was lost on the
 * native path while Fast3D drew it correctly.
 *
 * Capturing at the emit sites (one writer, no re-derivation of the branch tree) is what keeps the
 * native material from drifting from the GBI path: whatever the display list is told, the material
 * gets. TUROK_SEC_RESET() re-seeds the defaults per section, so a branch that emits nothing
 * inherits exactly what the old code assumed (N64-faithful for the plain section colours).
 * ==========================================================================*/
static BYTE s_turokSecPrim[4] = { 255, 255, 255, 255 };
static BYTE s_turokSecEnv[4]  = {   0,   0,   0, 255 };
#define TUROK_SEC_RESET(ps)	(														\
		s_turokSecPrim[0] = (BYTE) (ps)->m_Color[0],								\
		s_turokSecPrim[1] = (BYTE) (ps)->m_Color[1],								\
		s_turokSecPrim[2] = (BYTE) (ps)->m_Color[2],								\
		s_turokSecPrim[3] = (BYTE) (ps)->m_Color[3],								\
		s_turokSecEnv[0]  = (BYTE) (ps)->m_BlackColor[0],							\
		s_turokSecEnv[1]  = (BYTE) (ps)->m_BlackColor[1],							\
		s_turokSecEnv[2]  = (BYTE) (ps)->m_BlackColor[2],							\
		s_turokSecEnv[3]  = (BYTE) (ps)->m_Color[3] )

static void turokRecordPrimColor(float r, float g, float b, float a)
{
	s_turokSecPrim[0] = (BYTE) r; s_turokSecPrim[1] = (BYTE) g;
	s_turokSecPrim[2] = (BYTE) b; s_turokSecPrim[3] = (BYTE) a;
}
static void turokRecordEnvColor(float r, float g, float b, float a)
{
	s_turokSecEnv[0] = (BYTE) r; s_turokSecEnv[1] = (BYTE) g;
	s_turokSecEnv[2] = (BYTE) b; s_turokSecEnv[3] = (BYTE) a;
}
/* Single-statement wrappers so an emit site can be replaced 1:1 (gDPSetPrimColor is a brace
 * block, so it cannot be wrapped in a comma expression). */
static void turokEmitPrimColor(Gfx **ppDLP, int m, int l, float r, float g, float b, float a)
{
	turokRecordPrimColor(r, g, b, a);
	/* P5: the RECORD above is the native material's input (turokMaterialFromSection reads
	 * s_turokSecPrim); the DL word has no native consumer, so the emit goes. */
	(void) ppDLP; (void) m; (void) l;
}
static void turokEmitEnvColor(Gfx **ppDLP, float r, float g, float b, float a)
{
	turokRecordEnvColor(r, g, b, a);
	/* P5: same rule — the record is the native ENV (the fx_mode "to colour"), the word is not. */
	(void) ppDLP;
}
#else
/* N64 / first-party build: no capture, straight to the GBI (byte-identical emit). */
#define TUROK_SEC_RESET(ps)						((void) 0)
#define turokEmitPrimColor(dl, m, l, r, g, b, a)	gDPSetPrimColor((*(dl))++, (m), (l), (r), (g), (b), (a))
#define turokEmitRenderMode(pp, a, b)		gDPSetRenderMode((*(pp))++, (a), (b))
#define turokEmitClearGeometryMode(pp, m)	gSPClearGeometryMode((*(pp))++, (m))
#define turokEmitSetGeometryMode(pp, m)		gSPSetGeometryMode((*(pp))++, (m))
#define turokEmitEnvColor(dl, r, g, b, a)		gDPSetEnvColor((*(dl))++, (r), (g), (b), (a))
#endif

// CGeometry implementation
/////////////////////////////////////////////////////////////////////////////

void	CGeometry__DrawSection(CGeometry *pThis, Gfx **ppDLP, CIndexedSet *pisSection, CCartCache *pCache, BOOL Inter, BOOL Better, int nFrame);
#ifdef PLATFORM_PORT
static void CGeometry__DrawSectionSlow(CGeometry *pThis, Gfx **ppDLP, CIndexedSet *pisSection, CCartCache *pCache, BOOL Inter, BOOL Better, int nFrame);
#endif

// callbacks
void	CGeometry__Decompress(CGeometry *pThis, CCacheEntry **ppceTarget);

/////////////////////////////////////////////////////////////////////////////
void CGeometry__ResetDrawModes(void)
{
	current_render_mode = -1 ;
	current_combine_mode = -1 ;

#ifdef PLATFORM_PORT
	/* PORT: clear the per-object special-effect mode at the per-frame render-state reset (this is
	 * called from tengine.c:1037 before DrawGAME, and from CScene__DrawSelf before the HUD).
	 * CGameObjectInstance__PreDraw sets fx_mode (GLARE / TOTRANSPARENT / TOCOLOR / ...) for an enemy
	 * in a special state, and the reset (romstruc.c:8944 + PostDraw fx_mode=NONE) is gated on
	 * m_asCurrent.m_pceAnim, which DoAI/Advance can NULL mid-draw (a dying/transitioning enemy) —
	 * leaking a non-NONE fx_mode. fx_mode is a global never otherwise reset per frame, so the leak
	 * bleeds into the NEXT frame's WORLD geometry (DrawEnvironment, drawn before objects), which then
	 * renders transparent/glared/solid-color — the sustained, interactive "camera completely fucked
	 * up while walking" regression (ANIMOBJ=0 sets no fx_mode, so it stays NONE = stable). Clearing
	 * it here makes fx_mode strictly per-object-per-frame and cannot corrupt the world or HUD. */
	{ extern char *getenv(const char*); static int s_on=-1; if(s_on<0) s_on=getenv("TUROK_FXLEAK")?1:0;
	  if(s_on && fx_mode != FXMODE_NONE){ extern int fprintf(void*,const char*,...); extern void*stderr; extern DWORD frame_number;
	    static int _c=0; if(_c++<30) fprintf(stderr,"[fxleak] frame=%lu CAUGHT leaked fx_mode=%lu (would render objects/weapon as a solid-color blob) — cleared\n",(unsigned long)frame_number,(unsigned long)fx_mode); } }
	fx_mode = FXMODE_NONE ;
	fx_color[0] = fx_color[1] = fx_color[2] = fx_color[3] = fx_color[4] = 255 ;
#endif

	//rmonPrintf("saved:%d\n", saved) ;
	//saved = 0 ;
}


/////////////////////////////////////////////////////////////////////////////
#ifdef PLATFORM_PORT
/* ── P5: the combine-mode DECISION is not gateable — and, it turns out, neither is the EMIT ──────
 * `CGeometry__SetCombineMode` is a decision (`current_combine_mode = mode`, which
 * `turokMaterialFromSection` reads to build the native material) followed by an emit. The
 * native marker handler never reads the interpreter's combine word: it reads the lights/lookat axes, the fog colour+mul+offset,
 * `geometry_mode & G_FOG`, two `other_mode_l` bits (blend alpha source / fog) plus the cycle type
 * from `other_mode_h`, and the depth state from `geometry_mode`+ZMODE
 * (port/fast3d/gfx_pc.cpp:3428-3518 → `tgfx_native_set_lights`/`tgfx_set_geom_fog`/
 * `tgfx_set_draw_fog`/`tgfx_set_cycle_2cyc`/`tgfx_set_depth_state`). `gDPSetCombineMode` writes
 * none of them, so a stalled native arm is unaffected — which is exactly why this file's
 * render-mode and geometry-mode emits stay (they DO write `other_mode_l`/`geometry_mode`).
 *
 * ★★ BUT A GBI DRAW THAT IS STILL IN THE DL DOES READ IT — so the emit is NOT gateable yet, and
 * `TUROK_GBI_DL=0` must keep emitting it. Measured (iter 303): `COnScreen__DrawBarGraphic`
 * (the health/boss/air bar) is deliberately still a raw `gSPTextureRectangle` — its native fold
 * renders the ramp flat, see the note over that function — so it consumes the INTERPRETER's
 * combine word. Gating this emit left that word at whatever the frame-open left it, the bar's
 * `G_CC_MULTIBIT_ALPHA` pair never arrived, and the boss bar vanished from the `=0` build:
 * `TUROK_WARP=6000 TUROK_FAKEINPUT=1` frame 180, `TUROK_NATIVE=all` `GFX=egl` 640x480, `=1` vs
 * `=0` → **AE 3888** in a perfect 216x18 rect at (214,62) = exactly the bar's texrect (its tan
 * PRIM 139,78,59 → ENV 193,172,106 ramp sampled as (168,128,84) vs the `=0` black). Same trap
 * shapes as `p5-camera-c-frame-level-state-has-an-interpreter-side-reader.md`: an emit that only
 * feeds a *migrated* consumer is deletable, an emit that a *surviving* GBI draw consumes is
 * state authority no matter how few readers it has left.
 * ⇒ the last delete of this file, to be done WITH the bar's native staging (or with Fast3D's
 * unlink), not before. The default build is unchanged either way. */
/* ★★ UPDATE (iter 305): the bar WAS staged (iter 304), so the emit is now gated — under
 * `TUROK_GBI_DL=0` `turokEmitCombineMode` expands to a no-op (see the macro below) and only the
 * DECISION (`current_combine_mode`) survives. The observation above stays true and is why the
 * sequence had to be staging-first: a *surviving* GBI draw reads this emit, a *migrated* one does
 * not. Measured after the gating: `TUROK_GBI_DL=1` vs `=0`, `TUROK_NATIVE=all`, AE 0 on w0, pause,
 * map and tint; w6000 (the bar's own scene) is `AE 65029 / mae 0.071 / max_delta 1/255 / 0 px
 * >10/255`, i.e. the same pre-existing +-1 LSB dither residual iter 304 recorded, not this emit.
 * So no GBI texrect or 3-D draw is left to consume the interpreter's combine word on the native arm. */
/* ★ The gate macro must NOT parenthesise `a`/`b` and must NOT forward through
 * `gDPSetCombineMode`: a combine half like `G_CC_PASS2` is itself a COMMA LIST of eight mux
 * tokens (`lib/ultralib/include/PR/gbi.h:535`) that `defs.h:137` and friends use the same way,
 * and the whole trick only works because those commas reach the 17-argument
 * `gDPSetCombineLERP` AS separators. `gDPSetCombineMode(pkt,a,b)` is a pure forwarder
 * (`lib/ultralib/include/PR/gbi.h:3107`: `gDPSetCombineLERP(pkt, a, b)`), so expanding straight
 * to `gDPSetCombineLERP` is byte-identical — and it is the only form that survives an extra
 * macro layer (measured both ways: forwarding through `gDPSetCombineMode` from inside the wrapper
 * gives "passed 17 arguments, but takes just 3"; forwarding through `gDPSetCombineLERP` compiles
 * to the same word as before). */
/* ★ P5 (iter 305) — `TUROK_GBI_DL=0`: the emit is gone, the DECISION (`current_combine_mode =
 * mode`, below) stays. This is now legal because the last surviving raw-GBI consumer of the
 * interpreter's combine word — `COnScreen__DrawBarGraphic`'s texrect — was staged in iter 304
 * (findings/p5-the-bar-is-staged-and-the-gbi-2d-layer-is-complete.md). Measured: `=1` vs `=0`,
 * `TUROK_NATIVE=all`, AE 0 on w0/pause/map/tint (w6000 = the pre-existing 1-LSB dither).
 * ★ It MUST be variadic: a combine half is itself a comma list of eight mux tokens
 * (`G_CC_PASS2`, lib/ultralib/include/PR/gbi.h:535) that this macro only ever worked with because those commas reach
 * gDPSetCombineLERP as separators — a fixed 3-parameter no-op would receive 17 arguments
 * ("passed 17 arguments, but takes just 3"). */
#define turokEmitCombineMode(...)	((void)0)

/* ── P5: the rest of DrawSection's RDP-state emit population ──────────────────────────────────
 * Each of these writes a piece of interpreter state that the NATIVE arm does not read back, and
 * that the native material derives independently — so under `TUROK_GBI_DL=0` the STATE stays and
 * only the word goes. Consumer map (measured, not assumed):
 *
 *   gDPSetTextureLOD   → the material flag `TGFX_MF_NO_MIP`, derived from the texture FORMAT
 *                        (`geometry.c:903-906`: only MM16RGBA samples the mip chain), which is
 *                        what tgfx_gl.c:1538 / tgfx_c3d.c:1886 consume. Not `rdp.tex_lod`.
 *   gSPTexture(OFF)    → the material's own `TGFX_NULL` texture handle (the builder's
 *                        `hasTexture` argument), not `rdp.texture`.
 *   gDPSetPrimColor    → `s_turokSecPrim` (recorded by turokEmitPrimColor / TUROK_SEC_RESET) and
 *                        `pOut->prim_lod` (from `m_pFormat->m_Effect`, `geometry.c:826`).
 *   gDPSetBlendColor   → nothing: no HAL material flag or C3D plan field encodes a blend colour.
 *   gDPSetAlphaCompare → `s_dl_ac_thresh`, written DIRECTLY at the two emission sites below (the
 *                        existing publication), which is what sets `TGFX_MF_ALPHA_MASK`.
 *   gDPPipeSync        → an interpreter flush; the native marker handler flushes anyway
 *                        (`port/fast3d/gfx_pc.cpp` gfx_flush at the G_NOOP marker).
 *
 * ★ NOT gated, and why (the state-authority boundary this file stops at):
 * `gSPSetGeometryMode`/`gSPClearGeometryMode` write `rsp.geometry_mode`, which the native marker
 * handler READS on both arms — `G_FOG` publishes `tgfx_set_geom_fog` and `G_TEXTURE_GEN` drives
 * `rsp.lookat_enabled` → the lookat-axis publish. Deleting them needs a
 * direct geometry-mode publication into the marker path (a `gfx_pc.cpp` change), not a gate. */
#define turokEmitTexLod(p, v)				((void)0)
#define turokEmitTextureOff(p)				((void)0)
#define turokEmitPipeSync(p)				((void)0)
#define turokEmitBlendColor(p, r, g, b, a)	((void)0)
#define turokEmitAlphaCompare(p, f)			((void)0)
/* DL=0: render/geometry mode emits maintain the native funnel mirrors; the staged record gets
 * its own explicit state from the call site. Render-mode semantics probed verbatim.
 * T2: also remember the resolved word this function last emitted, so a migrated stage site can
 * decode its own draw's depth/combiner fields without reading the inherited mirror (SetRenderMode
 * may translate a request before emitting, so `newRenderMode` is not always the emitted word). */
static uint32_t s_native_staged_rm;
#define turokEmitRenderMode(pp, a, b) \
		(s_native_staged_rm = (uint32_t)((a) | (b)), \
		 turok_native_walk_render_mode(s_native_staged_rm))
#define turokEmitClearGeometryMode(pp, m)	turok_native_walk_geometry_mode((uint32_t)(m), 0u)
#define turokEmitSetGeometryMode(pp, m)		turok_native_walk_geometry_mode(0u, (uint32_t)(m))
#else
#define turokEmitCombineMode(...)			gDPSetCombineLERP(__VA_ARGS__)
#define turokEmitTexLod(p, v)				gDPSetTextureLOD((*(p))++, (v))
#define turokEmitTextureOff(p)				gSPTexture((*(p))++, 0, 0, 0, G_TX_RENDERTILE, G_OFF)
#define turokEmitPipeSync(p)				gDPPipeSync((*(p))++)
#define turokEmitBlendColor(p, r, g, b, a)	gDPSetBlendColor((*(p))++, (r), (g), (b), (a))
#define turokEmitAlphaCompare(p, f)			gDPSetAlphaCompare((*(p))++, (f))
/* Render/geometry modes keep the gDP/gSP forms from the N64 block above. */
#endif

void CGeometry__SetCombineMode(Gfx **ppDLP, DWORD mode)
{
#ifndef PLATFORM_PORT
	/* N64: memoize to skip redundant combine emits. PORT: the memo (current_combine_mode) is a
	 * game-side shadow of gfx_pc's PERSISTENT rdp.combine_mode. The camera setup re-issues
	 * projection/viewport/scissor each frame but NOT the combine/render/othermode, so these persist
	 * across frames and the only guard is this desyncable cache. If gfx_pc's real combine ever
	 * diverges from the cache (a raw emit, an interactive fx_mode draw order), a cache HIT skips the
	 * needed re-emit and the wrong combiner bleeds into the world AND the HUD. Always emit on the
	 * port: when synced this is a visual no-op; when desynced it re-syncs gfx_pc every section. */
	if (current_combine_mode == mode)
	{
		//saved++;
		return ;
	}
#endif

	current_combine_mode = mode;

	switch (mode)
	{
		case	G_CC_ROB_SELFILLUM_PSEUDO_SHADEALPHA__G_CC_PASS2:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_SELFILLUM_PSEUDO_SHADEALPHA,
									G_CC_PASS2) ;
			break ;
		case	G_CC_ROB_SELFILLUM_PSEUDO_SHADEALPHA__G_CC_FXMODE_TOTRANSPARENT:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_SELFILLUM_PSEUDO_SHADEALPHA,
									G_CC_FXMODE_TOTRANSPARENT) ;
			break ;
		case	G_CC_ROB_SELFILLUM_PSEUDO__G_CC_PASS2:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_SELFILLUM_PSEUDO,
									G_CC_PASS2);
			break ;
		case	G_CC_ROB_SELFILLUM_PSEUDO_SHADEALPHA__G_CC_ROB_LIGHTED2:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_SELFILLUM_PSEUDO_SHADEALPHA,
									G_CC_ROB_LIGHTED2);
			break ;
		case	G_CC_ROB_SELFILLUM_PSEUDO__G_CC_ROB_LIGHTED2:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_SELFILLUM_PSEUDO,
									G_CC_ROB_LIGHTED2);
			break ;
		case	G_CC_TRILERP__G_CC_DECALRGB2:
			turokEmitCombineMode(*ppDLP,
									G_CC_TRILERP,
									G_CC_DECALRGB2);
			break ;
		case	G_CC_ROB_SELFILLUM_TEXTURE__G_CC_PASS2:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_SELFILLUM_TEXTURE,
									G_CC_PASS2);
			break ;
		case	G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_TOTRANSPARENT:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_SELFILLUM_TEXTURE,
									G_CC_FXMODE_TOTRANSPARENT);
			break ;
		case	G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_TOCOLOR:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_SELFILLUM_TEXTURE,
									G_CC_FXMODE_TOCOLOR);
			break ;
		case	G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_GLARE:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_SELFILLUM_TEXTURE,
									G_CC_FXMODE_GLARE);
			break ;
		case	G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_FROMCOLOR_TOTRANSPARENT:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_SELFILLUM_TEXTURE,
									G_CC_FXMODE_FROMCOLOR_TOTRANSPARENT);
			break ;
		case	G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_TOCOLORANDTRANSPARENT:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_SELFILLUM_TEXTURE,
									G_CC_FXMODE_TOCOLORANDTRANSPARENT);
			break ;
		case	G_CC_TRILERP__G_CC_MODULATERGB2:
			turokEmitCombineMode(*ppDLP,
									G_CC_TRILERP,
									G_CC_MODULATERGB2);
			break ;
		case	G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_NONE:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_LIGHTED_TEXTURE,
									G_CC_FXMODE_NONE);
			break ;
		case	G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_TOTRANSPARENT:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_LIGHTED_TEXTURE,
									G_CC_FXMODE_TOTRANSPARENT);
			break ;
		case	G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_TOCOLOR:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_LIGHTED_TEXTURE,
									G_CC_FXMODE_TOCOLOR);
			break ;
		case	G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_FROMCOLOR_TOTRANSPARENT:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_LIGHTED_TEXTURE,
									G_CC_FXMODE_FROMCOLOR_TOTRANSPARENT);
			break ;
		case	G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_TOCOLORANDTRANSPARENT:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_LIGHTED_TEXTURE,
									G_CC_FXMODE_TOCOLORANDTRANSPARENT);
			break ;
		case	G_CC_ROB_SELFILLUM_SOLID__G_CC_PASS2:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_SELFILLUM_SOLID,
									G_CC_PASS2);
			break ;
		case	G_CC_ROB_LIGHTED_SOLID__G_CC_FXMODE_NONE:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_LIGHTED_SOLID,
									G_CC_FXMODE_NONE);
			break ;
		case	G_CC_ROB_LIGHTED_SOLID__G_CC_FXMODE_TOTRANSPARENT:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_LIGHTED_SOLID,
									G_CC_FXMODE_TOTRANSPARENT);
			break ;
		case	G_CC_ROB_LIGHTED_SOLID__G_CC_FXMODE_TOCOLOR:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_LIGHTED_SOLID,
									G_CC_FXMODE_TOCOLOR);
			break ;
		case	G_CC_ROB_SELFILLUM_SOLID__G_CC_FXMODE_GLARE:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_SELFILLUM_SOLID,
									G_CC_FXMODE_GLARE);
			break ;
		case	G_CC_ROB_LIGHTED_SOLID__G_CC_FXMODE_FROMCOLOR_TOTRANSPARENT:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_LIGHTED_SOLID,
									G_CC_FXMODE_FROMCOLOR_TOTRANSPARENT);
			break ;


		// ONSCREEN
		case	G_CC_ROB_DECALRGBA_PRIMALPHA__G_CC_ROB_DECALRGBA_PRIMALPHA:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_DECALRGBA_PRIMALPHA,
									G_CC_ROB_DECALRGBA_PRIMALPHA) ;
			break ;
		case	G_CC_PRIMITIVE__G_CC_PRIMITIVE:
			turokEmitCombineMode(*ppDLP,
									G_CC_PRIMITIVE,
									G_CC_PRIMITIVE) ;
			break ;
		case	G_CC_MULTIBIT_ALPHA__G_CC_PASS2:
			turokEmitCombineMode(*ppDLP,
									G_CC_MULTIBIT_ALPHA,
									G_CC_PASS2) ;
			break ;
		case	G_CC_16RGBA_4A__G_CC_PASS2:
			turokEmitCombineMode(*ppDLP,
									G_CC_16RGBA_4A,
									G_CC_PASS2) ;
			break ;
		// FX
		case	G_CC_SHADE__G_CC_SHADE:
			turokEmitCombineMode(*ppDLP,
									G_CC_SHADE,
									G_CC_SHADE) ;
			break ;
		// PARTICLE
		case	G_CC_ROB_PSEUDOCOLOR_PRIMALPHA__G_CC_ROB_PSEUDOCOLOR_PRIMALPHA:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_PSEUDOCOLOR_PRIMALPHA,
									G_CC_ROB_PSEUDOCOLOR_PRIMALPHA) ;
			break ;
		case G_CC_ROB_QUACK_PRIM__G_CC_ROB_QUACK_PRIM:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_QUACK_PRIM,
									G_CC_ROB_QUACK_PRIM) ;
		case G_CC_ROB_QUACK_ENV__G_CC_ROB_QUACK_ENV:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_QUACK_ENV,
									G_CC_ROB_QUACK_ENV) ;
			break ;
		// SCENE
		case	G_CC_ROB_PSEUDOCOLOR_SHADEALPHA__G_CC_ROB_PSEUDOCOLOR_SHADEALPHA:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_PSEUDOCOLOR_SHADEALPHA,
									G_CC_ROB_PSEUDOCOLOR_SHADEALPHA) ;
			break ;
		case	G_CC_MODULATERGB__G_CC_MODULATERGB:
			turokEmitCombineMode(*ppDLP,
									G_CC_MODULATERGB,
									G_CC_MODULATERGB) ;
			break ;
		// ROMSTRUC
		case	G_CC_ROB_BLACK_PRIMALPHA__G_CC_PASS2:
			turokEmitCombineMode(*ppDLP,
									G_CC_ROB_BLACK_PRIMALPHA,
									G_CC_PASS2) ;
			break ;
		default:
			ASSERT(FALSE);
			break;
	}
}

/////////////////////////////////////////////////////////////////////////////
BOOL CGeometry__SetRenderMode(Gfx **ppDLP, DWORD mode)
{
#ifndef PLATFORM_PORT
	/* PORT: always emit — see CGeometry__SetCombineMode. Returning TRUE on every call also makes the
	 * masked-material path (DrawSection ~937) ALWAYS re-emit gDPSetAlphaCompare(G_AC_THRESHOLD) +
	 * gDPSetBlendColor, so the alpha-compare (independent persistent other_mode_l state, untracked by
	 * this cache) can never be left stale across draws. */
	if (current_render_mode == mode)
		return FALSE;
#endif

	current_render_mode = mode;

	switch (mode)
	{
		case	G_RM_PASS__G_RM_AA_ZB_XLU_SURF2:
			turokEmitRenderMode(ppDLP,
									G_RM_PASS,
									G_RM_AA_ZB_XLU_SURF2) ;
			break ;
		case	G_RM_FOG_SHADE_A__G_RM_AA_ZB_XLU_SURF2:
			if (GetApp()->m_dwCheatFlags & CHEATFLAG_QUACKMODE)
			{
				turokEmitRenderMode(ppDLP,
										G_RM_FOG_SHADE_A,
										G_RM_ZB_OPA_SURF2) ;
			}
			else
			{
				turokEmitRenderMode(ppDLP,
										G_RM_FOG_SHADE_A,
										G_RM_AA_ZB_XLU_SURF2) ;
			}
			break ;
		case	G_RM_PASS__G_RM_ZB_XLU_SURF2:
			if (GetApp()->m_dwCheatFlags & CHEATFLAG_QUACKMODE)
			{
				turokEmitRenderMode(ppDLP,
										G_RM_PASS,
										G_RM_ZB_OPA_SURF2) ;
			}
			else
			{
				turokEmitRenderMode(ppDLP,
										G_RM_PASS,
										G_RM_ZB_XLU_SURF2) ;
			}
			break ;
		case	G_RM_PASS__G_RM_ZB_CLD_SURF2:
			if (GetApp()->m_dwCheatFlags & CHEATFLAG_QUACKMODE)
			{
				turokEmitRenderMode(ppDLP,
										G_RM_PASS,
										G_RM_ZB_OPA_SURF2) ;
			}
			else
			{
				turokEmitRenderMode(ppDLP,
										G_RM_PASS,
										G_RM_ZB_CLD_SURF2) ;
			}
			break ;
		case	G_RM_FOG_SHADE_A__G_RM_AA_ZB_XLU_DECAL2:
			turokEmitRenderMode(ppDLP,
									G_RM_FOG_SHADE_A,
									G_RM_AA_ZB_XLU_DECAL2) ;
			break ;
		case	G_RM_FOG_SHADE_A__RM_AA_ZB_XLU_SURF_ZUPD:
			if (GetApp()->m_dwCheatFlags & CHEATFLAG_QUACKMODE)
			{
				turokEmitRenderMode(ppDLP,
										G_RM_FOG_SHADE_A,
										G_RM_ZB_OPA_SURF2) ;
			}
			else
			{
				turokEmitRenderMode(ppDLP,
										G_RM_FOG_SHADE_A,
										RM_AA_ZB_XLU_SURF_ZUPD(2)) ;
			}
			break ;
		case	G_RM_FOG_SHADE_A__G_RM_AA_ZB_TEX_EDGE2:
			turokEmitRenderMode(ppDLP,
									G_RM_FOG_SHADE_A,
									G_RM_AA_ZB_TEX_EDGE2) ;
			break ;
		case	G_RM_FOG_SHADE_A__G_RM_ZB_OPA_DECAL2:
			turokEmitRenderMode(ppDLP,
									G_RM_FOG_SHADE_A,
									G_RM_ZB_OPA_DECAL2) ;
			break ;
		case	G_RM_FOG_SHADE_A__G_RM_AA_ZB_OPA_INTER2:
			if (GetApp()->m_dwCheatFlags & CHEATFLAG_QUACKMODE)
			{
				turokEmitRenderMode(ppDLP,
										G_RM_FOG_SHADE_A,
										G_RM_ZB_OPA_SURF2) ;
			}
			else
			{
				turokEmitRenderMode(ppDLP,
										G_RM_FOG_SHADE_A,
										G_RM_AA_ZB_OPA_INTER2) ;
			}
			break ;
		case	G_RM_FOG_SHADE_A__G_RM_RA_ZB_OPA_INTER2:
			if (GetApp()->m_dwCheatFlags & CHEATFLAG_QUACKMODE)
			{
				turokEmitRenderMode(ppDLP,
										G_RM_FOG_SHADE_A,
										G_RM_ZB_OPA_SURF2) ;
			}
			else
			{
				turokEmitRenderMode(ppDLP,
										G_RM_FOG_SHADE_A,
										G_RM_RA_ZB_OPA_INTER2) ;
			}
			break ;
		case	G_RM_FOG_SHADE_A__G_RM_AA_ZB_OPA_SURF2:
			if (GetApp()->m_dwCheatFlags & CHEATFLAG_QUACKMODE)
			{
				turokEmitRenderMode(ppDLP,
										G_RM_FOG_SHADE_A,
										G_RM_ZB_OPA_SURF2) ;
			}
			else
			{
				turokEmitRenderMode(ppDLP,
										G_RM_FOG_SHADE_A,
										G_RM_AA_ZB_OPA_SURF2) ;
			}
			break ;
		case	G_RM_FOG_SHADE_A__G_RM_RA_ZB_OPA_SURF2:
			if (GetApp()->m_dwCheatFlags & CHEATFLAG_QUACKMODE)
			{
				turokEmitRenderMode(ppDLP,
										G_RM_FOG_SHADE_A,
										G_RM_ZB_OPA_SURF2) ;
			}
			else
			{
				turokEmitRenderMode(ppDLP,
										G_RM_FOG_SHADE_A,
										G_RM_RA_ZB_OPA_SURF2) ;
			}
			break ;

		// scene
		case	G_RM_AA_ZB_XLU_INTER__G_RM_AA_ZB_XLU_INTER2:
			turokEmitRenderMode(ppDLP,
									G_RM_AA_ZB_XLU_INTER,
									G_RM_AA_ZB_XLU_INTER2) ;
			break ;

		case	G_RM_ZB_CLD_SURF__G_RM_ZB_CLD_SURF2:
			turokEmitRenderMode(ppDLP,
									G_RM_ZB_CLD_SURF,
									G_RM_ZB_CLD_SURF2) ;
			break ;

		// fx
		case	G_RM_AA_ZB_XLU_SURF__G_RM_AA_ZB_XLU_SURF2:
			turokEmitRenderMode(ppDLP,
									G_RM_AA_ZB_XLU_SURF,
									G_RM_AA_ZB_XLU_SURF2) ;
			break ;

		// PARTICLE
		case	G_RM_ZB_XLU_DECAL__G_RM_ZB_XLU_DECAL2:
			turokEmitRenderMode(ppDLP,
									G_RM_ZB_XLU_DECAL,
									G_RM_ZB_XLU_DECAL2) ;
			break ;
		case	RM_ROB_ZB_PCL_SURF_BLEND1__RM_ROB_ZB_PCL_SURF_BLEND2:
			turokEmitRenderMode(ppDLP,
									RM_ROB_ZB_PCL_SURF_BLEND(1),
									RM_ROB_ZB_PCL_SURF_BLEND(2));
			break ;
		case	G_RM_AA_ZB_TEX_EDGE__G_RM_AA_ZB_TEX_EDGE2:
			turokEmitRenderMode(ppDLP,
									G_RM_AA_ZB_TEX_EDGE,
									G_RM_AA_ZB_TEX_EDGE2) ;
			break ;

		case	G_RM_AA_TEX_EDGE__G_RM_AA_TEX_EDGE2:
			turokEmitRenderMode(ppDLP,
									G_RM_AA_TEX_EDGE,
									G_RM_AA_TEX_EDGE2) ;
			break ;

		case	G_RM_CLD_SURF__G_RM_CLD_SURF2:
			turokEmitRenderMode(ppDLP,
									G_RM_CLD_SURF,
									G_RM_CLD_SURF2) ;
			break ;


		// tengine
		case	G_RM_NOOP__G_RM_NOOP2:
			turokEmitRenderMode(ppDLP,
									G_RM_NOOP,
									G_RM_NOOP2) ;
			break ;
		case	G_RM_XLU_SURF__G_RM_XLU_SURF2:
			turokEmitRenderMode(ppDLP,
									G_RM_XLU_SURF,
									G_RM_XLU_SURF2) ;
			break ;
		case	G_RM_VISCVG__G_RM_VISCVG2:
			turokEmitRenderMode(ppDLP,
									G_RM_VISCVG,
									G_RM_VISCVG2);
			break ;
		// ROMSTRUC
		case	G_RM_FOG_SHADE_A__G_RM_ZB_CLD_SURF2:
			turokEmitRenderMode(ppDLP,
									G_RM_FOG_SHADE_A,
									G_RM_ZB_CLD_SURF2) ;
			break ;
		case	G_RM_FOG_SHADE_A__G_RM_ZB_XLU_DECAL2:
			turokEmitRenderMode(ppDLP,
									G_RM_FOG_SHADE_A,
									G_RM_ZB_XLU_DECAL2) ;
			break ;
		// ONSCRN
		case	G_RM_PASS__G_RM_XLU_SURF2:
			turokEmitRenderMode(ppDLP,
									G_RM_PASS,
									G_RM_XLU_SURF2) ;
			break ;
		case	G_RM_PASS__G_RM_CLD_SURF2:
			turokEmitRenderMode(ppDLP,
									G_RM_PASS,
									G_RM_CLD_SURF2) ;
			break ;


		default:
			ASSERT(FALSE);
			break;
	}
	return TRUE ;
}


#ifdef PLATFORM_PORT
/////////////////////////////////////////////////////////////////////////////
//
// GBI-free S2 — build a backend-agnostic TGfxMaterial from a section.
//
// This does NOT re-derive the combine/render choice. CGeometry__SetCombineMode /
// SetRenderMode have ALREADY run inside DrawSection's decision tree and left the chosen
// numeric mode in the file-scope current_combine_mode / current_render_mode; because
// TGfxCombine/TGfxRender are declared 1:1 with geometry.h's mode ids (asserted at the top
// of this file), the material key is a direct copy — ONE decision tree, no drift risk.
//
// pTexInfo is only valid when hasTexture (the section requested a texture set); its
// m_pFormat supplies the mip/TRILERP LOD (MM16RGBA). Inter/Better (AA vs RA) collapse:
// neither PICA200 nor our GL path does N64 coverage AA (spec §3).
//
// GBI-free S2 — combine-mode selector table. Built from the game's OWN G_CC_* macros using
// the same token-paste trick gDPSetCombineMode uses (G_CCMUX_##tok / G_ACMUX_##tok), so the
// 16 selectors per row can never drift from geometry.h/gbi.h. Indexed 1:1 with TGfxCombine.
#define TUROK_CC_ROW(p0,p1,p2,p3,p4,p5,p6,p7,p8,p9,p10,p11,p12,p13,p14,p15)	\
	{	G_CCMUX_##p0, G_CCMUX_##p1, G_CCMUX_##p2,  G_CCMUX_##p3,	\
		G_ACMUX_##p4, G_ACMUX_##p5, G_ACMUX_##p6,  G_ACMUX_##p7,	\
		G_CCMUX_##p8, G_CCMUX_##p9, G_CCMUX_##p10, G_CCMUX_##p11,	\
		G_ACMUX_##p12, G_ACMUX_##p13, G_ACMUX_##p14, G_ACMUX_##p15 }
#define TUROK_CC(A, B)	TUROK_CC_ROW(A, B)
const unsigned char g_turok_cc_selectors[TGFX_CC_COUNT][16] =
{
	[G_CC_ROB_SELFILLUM_PSEUDO_SHADEALPHA__G_CC_PASS2]				= TUROK_CC(G_CC_ROB_SELFILLUM_PSEUDO_SHADEALPHA, G_CC_PASS2),
	[G_CC_ROB_SELFILLUM_PSEUDO_SHADEALPHA__G_CC_FXMODE_TOTRANSPARENT]	= TUROK_CC(G_CC_ROB_SELFILLUM_PSEUDO_SHADEALPHA, G_CC_FXMODE_TOTRANSPARENT),
	[G_CC_ROB_SELFILLUM_PSEUDO__G_CC_PASS2]							= TUROK_CC(G_CC_ROB_SELFILLUM_PSEUDO, G_CC_PASS2),
	[G_CC_ROB_SELFILLUM_PSEUDO_SHADEALPHA__G_CC_ROB_LIGHTED2]		= TUROK_CC(G_CC_ROB_SELFILLUM_PSEUDO_SHADEALPHA, G_CC_ROB_LIGHTED2),
	[G_CC_ROB_SELFILLUM_PSEUDO__G_CC_ROB_LIGHTED2]					= TUROK_CC(G_CC_ROB_SELFILLUM_PSEUDO, G_CC_ROB_LIGHTED2),
	[G_CC_TRILERP__G_CC_DECALRGB2]									= TUROK_CC(G_CC_TRILERP, G_CC_DECALRGB2),
	[G_CC_ROB_SELFILLUM_TEXTURE__G_CC_PASS2]						= TUROK_CC(G_CC_ROB_SELFILLUM_TEXTURE, G_CC_PASS2),
	[G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_TOTRANSPARENT]			= TUROK_CC(G_CC_ROB_SELFILLUM_TEXTURE, G_CC_FXMODE_TOTRANSPARENT),
	[G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_TOCOLOR]				= TUROK_CC(G_CC_ROB_SELFILLUM_TEXTURE, G_CC_FXMODE_TOCOLOR),
	[G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_GLARE]					= TUROK_CC(G_CC_ROB_SELFILLUM_TEXTURE, G_CC_FXMODE_GLARE),
	[G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_FROMCOLOR_TOTRANSPARENT]	= TUROK_CC(G_CC_ROB_SELFILLUM_TEXTURE, G_CC_FXMODE_FROMCOLOR_TOTRANSPARENT),
	[G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_TOCOLORANDTRANSPARENT]		= TUROK_CC(G_CC_ROB_SELFILLUM_TEXTURE, G_CC_FXMODE_TOCOLORANDTRANSPARENT),
	[G_CC_TRILERP__G_CC_MODULATERGB2]								= TUROK_CC(G_CC_TRILERP, G_CC_MODULATERGB2),
	[G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_NONE]						= TUROK_CC(G_CC_ROB_LIGHTED_TEXTURE, G_CC_FXMODE_NONE),
	[G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_TOTRANSPARENT]				= TUROK_CC(G_CC_ROB_LIGHTED_TEXTURE, G_CC_FXMODE_TOTRANSPARENT),
	[G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_TOCOLOR]					= TUROK_CC(G_CC_ROB_LIGHTED_TEXTURE, G_CC_FXMODE_TOCOLOR),
	[G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_FROMCOLOR_TOTRANSPARENT]	= TUROK_CC(G_CC_ROB_LIGHTED_TEXTURE, G_CC_FXMODE_FROMCOLOR_TOTRANSPARENT),
	[G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_TOCOLORANDTRANSPARENT]		= TUROK_CC(G_CC_ROB_LIGHTED_TEXTURE, G_CC_FXMODE_TOCOLORANDTRANSPARENT),
	[G_CC_ROB_SELFILLUM_SOLID__G_CC_PASS2]							= TUROK_CC(G_CC_ROB_SELFILLUM_SOLID, G_CC_PASS2),
	[G_CC_ROB_LIGHTED_SOLID__G_CC_FXMODE_NONE]						= TUROK_CC(G_CC_ROB_LIGHTED_SOLID, G_CC_FXMODE_NONE),
	[G_CC_ROB_LIGHTED_SOLID__G_CC_FXMODE_TOTRANSPARENT]				= TUROK_CC(G_CC_ROB_LIGHTED_SOLID, G_CC_FXMODE_TOTRANSPARENT),
	[G_CC_ROB_LIGHTED_SOLID__G_CC_FXMODE_TOCOLOR]					= TUROK_CC(G_CC_ROB_LIGHTED_SOLID, G_CC_FXMODE_TOCOLOR),
	[G_CC_ROB_SELFILLUM_SOLID__G_CC_FXMODE_GLARE]					= TUROK_CC(G_CC_ROB_SELFILLUM_SOLID, G_CC_FXMODE_GLARE),
	[G_CC_ROB_LIGHTED_SOLID__G_CC_FXMODE_FROMCOLOR_TOTRANSPARENT]		= TUROK_CC(G_CC_ROB_LIGHTED_SOLID, G_CC_FXMODE_FROMCOLOR_TOTRANSPARENT),
	[G_CC_ROB_DECALRGBA_PRIMALPHA__G_CC_ROB_DECALRGBA_PRIMALPHA]		= TUROK_CC(G_CC_ROB_DECALRGBA_PRIMALPHA, G_CC_ROB_DECALRGBA_PRIMALPHA),
	[G_CC_PRIMITIVE__G_CC_PRIMITIVE]									= TUROK_CC(G_CC_PRIMITIVE, G_CC_PRIMITIVE),
	[G_CC_MULTIBIT_ALPHA__G_CC_PASS2]								= TUROK_CC(G_CC_MULTIBIT_ALPHA, G_CC_PASS2),
	[G_CC_16RGBA_4A__G_CC_PASS2]									= TUROK_CC(G_CC_16RGBA_4A, G_CC_PASS2),
	[G_CC_SHADE__G_CC_SHADE]										= TUROK_CC(G_CC_SHADE, G_CC_SHADE),
	[G_CC_ROB_PSEUDOCOLOR_PRIMALPHA__G_CC_ROB_PSEUDOCOLOR_PRIMALPHA]	= TUROK_CC(G_CC_ROB_PSEUDOCOLOR_PRIMALPHA, G_CC_ROB_PSEUDOCOLOR_PRIMALPHA),
	/* id 30's switch case falls through to id 31, so the LAST emitted combine is QUACK_ENV — match Fast3D. */
	[G_CC_ROB_QUACK_PRIM__G_CC_ROB_QUACK_PRIM]						= TUROK_CC(G_CC_ROB_QUACK_PRIM, G_CC_ROB_QUACK_ENV),
	[G_CC_ROB_QUACK_ENV__G_CC_ROB_QUACK_ENV]						= TUROK_CC(G_CC_ROB_QUACK_ENV, G_CC_ROB_QUACK_ENV),
	[G_CC_ROB_PSEUDOCOLOR_SHADEALPHA__G_CC_ROB_PSEUDOCOLOR_SHADEALPHA] = TUROK_CC(G_CC_ROB_PSEUDOCOLOR_SHADEALPHA, G_CC_ROB_PSEUDOCOLOR_SHADEALPHA),
	[G_CC_MODULATERGB__G_CC_MODULATERGB]								= TUROK_CC(G_CC_MODULATERGB, G_CC_MODULATERGB),
	[G_CC_ROB_BLACK_PRIMALPHA__G_CC_PASS2]							= TUROK_CC(G_CC_ROB_BLACK_PRIMALPHA, G_CC_PASS2),
	/* S10: TEXEL0*SHADE for BOTH rows (G_CC_MODULATEIA, PR/gbi.h:483) — the single-texture
	 * form of G_CC_16RGBA_4A after the HUD precombine folded the 4bpp I opacity into alpha. */
	[G_CC_MODULATERGBA__G_CC_MODULATERGBA]							= TUROK_CC(G_CC_MODULATERGBA, G_CC_MODULATERGBA),
};
#undef TUROK_CC
#undef TUROK_CC_ROW

static int turokMatCensusEnabled(void)
{
	extern char *getenv(const char *);
	static int s_on = -1;
	if (s_on < 0)
		s_on = getenv("TUROK_MAT_CENSUS") ? 1 : 0;
	return s_on;
}

/////////////////////////////////////////////////////////////////////////////
//
// GBI-free S3/S5 EVIDENCE CENSUS (TUROK_NATIVE_STAGELOG=1).
//
// The spec lists S3 (node transforms) and S5 (scene orchestration) as independent seams, but the
// S2 marker protocol already carries both: the NOOP marker is emitted IN PLACE of each section's
// gSPDisplayList, so it sits inside the caller's modelview PUSH/POP scope and inside the caller's
// draw ORDER, and the interpreter replays it with the MP matrix it recomputes eagerly at every
// G_MTX (port/fast3d/gfx_pc.cpp:1417 push / :1450 pop — NOT a lazily-pushed value like viewport).
// This census is the falsifiable half of that argument: it tallies, per frame, which KIND of owner
// staged each native draw. World terrain is CGameStaticInstance (grid) → CGeometry__DrawPart;
// actors are CGameObjectInstance__DoDraw (per node, gSPMatrix MUL|PUSH); pickups / props are
// CGameSimpleInstance__Draw. If actor/simple counts are non-zero the node-transform+ordering path
// IS being exercised natively; if they were zero, S3/S5 would be unproven.
// The owner is set by those three callers in romstruc.c immediately before CGeometry__DrawPart.
int g_tgfx_stage_owner = 0;   /* 0=world/static, 1=actor (object instance), 2=simple instance, 3=other */

static void turokStageTally(void)
{
	extern char *getenv(const char *);
	extern int fprintf(void *, const char *, ...);
	extern void *stderr;
	static int s_on = -1;
	static unsigned long s_cnt[4];
	static unsigned s_frame = 0xffffffffu;
	int nFrame = (int) game_frame_number;

	if (s_on < 0)
		s_on = getenv("TUROK_NATIVE_STAGELOG") ? 1 : 0;
	if (!s_on)
		return;
	if (nFrame != s_frame)
	{
		if (s_frame >= 0 && (s_frame % 60) == 0 && (s_cnt[0] | s_cnt[1] | s_cnt[2] | s_cnt[3]))
			fprintf(stderr, "[stage] frame=%d world=%lu actor=%lu simple=%lu other=%lu\n",
				s_frame, s_cnt[0], s_cnt[1], s_cnt[2], s_cnt[3]);
		s_cnt[0] = s_cnt[1] = s_cnt[2] = s_cnt[3] = 0;
		s_frame = nFrame;
	}
	s_cnt[g_tgfx_stage_owner & 3]++;
}

void turokMaterialFromSection(CGameSection *pGameSect, CTextureInfo *pTexInfo, BOOL hasTexture,
                              BOOL Inter, BOOL Better, TGfxMaterial *pOut)
{
	DWORD	matFlags = pGameSect->m_dwMatFlags;
	DWORD	flags = 0;
	int	i;
	static int s_fxOld = -1;

	if (s_fxOld < 0)
	{
		extern char *getenv(const char *);
		s_fxOld = getenv("TUROK_NATIVE_FXOLD") ? 1 : 0;
	}

	(void) Inter; (void) Better;   /* AA/RA and Inter collapse in the HAL */

	/* A material is a semantic value, not caller stack residue. Zero the whole
	 * record first: fields this builder does not set (notably tex1) and the
	 * representation padding after prim_lod must never leak into a backend. */
	memset(pOut, 0, sizeof(*pOut));

	for (i = 0; i < 4; i++)
	{
		/* Captured at the emit sites: on the fx_mode path these are fx_color, not the cart's
		 * m_Color/m_BlackColor (see the turokEmitPrimColor/EnvColor note at the top of this file).
		 * TUROK_NATIVE_FXOLD=1 restores the PRE-FIX derivation (cart colours, fx ignored) — the
		 * falsification arm of the fx A/B, so the fix's contribution is measured, not asserted. */
		if (!s_fxOld)
		{
			pOut->prim[i] = s_turokSecPrim[i];
			pOut->env[i]  = s_turokSecEnv[i];
		}
		else
		{
			pOut->prim[i] = pGameSect->m_Color[i];
			pOut->env[i]  = pGameSect->m_BlackColor[i];
		}
	}
	pOut->prim_lod = hasTexture ? (BYTE) pTexInfo->m_pFormat->m_Effect : 0;

	/* GBI-free S2 — fx_mode census (TUROK_NATIVE_FXLOG=1). Falsifiable evidence that the fx
	 * colours are actually published instead of ASSUMED: it prints, per fx_mode, how many sections
	 * per frame carried it and how far the published prim/env moved from the cart defaults the
	 * material used to be built from (a non-zero delta is the effect the native path used to lose). */
	{
		extern char *getenv(const char *);
		extern int fprintf(void *, const char *, ...);
		extern void *stderr;
		static int		s_on = -1;
		static unsigned long	s_cnt[8], s_maxd[8];
		static unsigned s_frame = 0xffffffffu;
		int		nFrame = (int) game_frame_number;

		if (s_on < 0)
			s_on = getenv("TUROK_NATIVE_FXLOG") ? 1 : 0;
		if (s_on)
		{
			if (nFrame != s_frame)
			{
				int	k;
				for (k = 1; k < 8; k++)
					if (s_cnt[k])
						fprintf(stderr, "[fx] frame=%u mode=%d sections=%lu maxdelta=%lu\n",
							s_frame, k, s_cnt[k], s_maxd[k]);
				for (k = 0; k < 8; k++) { s_cnt[k] = 0; s_maxd[k] = 0; }
				s_frame = nFrame;
			}
			if (fx_mode && fx_mode < 8)
			{
				unsigned long	d = 0;
				for (i = 0; i < 4; i++)
				{
					int	a1 = (int) (s_turokSecPrim[i] - pGameSect->m_Color[i]);
					int	a2 = (int) (s_turokSecEnv[i] - pGameSect->m_BlackColor[i]);
					if (a1 < 0) a1 = -a1;
					if (a2 < 0) a2 = -a2;
					if ((unsigned) a1 > d) d = a1;
					if ((unsigned) a2 > d) d = a2;
				}
				s_cnt[fx_mode]++;
				if (d > s_maxd[fx_mode]) s_maxd[fx_mode] = d;
			}
		}
	}

	/* GBI-free S2 — TEXCOORD NORMALIZATION (this was rendering every world surface as a
	 * single flat texel colour). Fast3D does NOT feed the RSP's raw 10.5 texcoords to the
	 * sampler; it normalizes them (gfx_pc.cpp:1493 + :1997-2033):
	 *
	 *     U = (s * rsp.texture_scaling_factor.s) >> 16      (integer texel-ish units)
	 *     u = U / 32.0f / tex_width                          (normalized [0,1] per repeat)
	 *
	 * `m_MultU/m_MultV` ARE that `texture_scaling_factor` — they are exactly what
	 * DrawSection passes to gSPTexture (textload.c:556/563), i.e. a 16.16 RSP scale. The HAL
	 * backends multiply the RAW int16 s,t by `tex_scale`, so the multiplier must carry all
	 * three factors: /65536 (16.16 -> float), /32 (the 10.5 fixed texcoord), /texture width.
	 * Without this the sample UV is ~4e6 and the texture collapses to one texel. */
	if (hasTexture && pTexInfo && pTexInfo->m_pFormat)
	{
		DWORD	multU = pGameSect->m_MultU,
				multV = pGameSect->m_MultV;
		float	texW = (float) (1 << pTexInfo->m_pFormat->m_WidthShift),
				texH = (float) (1 << pTexInfo->m_pFormat->m_HeightShift);

		/* DrawSection overrides the scale for reflection mapping (geometry.c:825-833); mirror it. */
		if (pGameSect->m_dwMatFlags & MATERIAL_REFLECT_MAP)
		{
			multU = (1 << (6 + pTexInfo->m_pFormat->m_WidthShift));
			multV = (1 << (6 + pTexInfo->m_pFormat->m_HeightShift));
		}
		pOut->tex_scale_s = ((float) multU / 65536.0f) / 32.0f / texW;
		pOut->tex_scale_t = ((float) multV / 65536.0f) / 32.0f / texH;
		/* Fast3D truncates `s*factor` to an integer BEFORE the /32/width normalisation
		 * (gfx_pc.cpp:1524); tex_scale alone is the float-only approximation. Keep the
		 * quantizer so a backend can reproduce the reference exactly. */
		pOut->tex_q_s = (float) multU / 65536.0f;
		pOut->tex_q_t = (float) multV / 65536.0f;
	}
	else
	{
		pOut->tex_scale_s = 0.0f;
		pOut->tex_scale_t = 0.0f;
		pOut->tex_q_s = 0.0f;
		pOut->tex_q_t = 0.0f;
	}
	pOut->tex = TGFX_NULL;

	pOut->key.combine = (uint16_t) current_combine_mode;
	pOut->key.render  = (uint16_t) current_render_mode;

	/* fog: DrawSection sets G_FOG unless the section folds fog into shade alpha */
	if (!(matFlags & MATERIAL_SHADE_ALPHA))
		flags |= TGFX_MF_FOG;

	/* back-face culling unless the section is double sided */
	if (!(matFlags & MATERIAL_TWO_SIDED))
		flags |= TGFX_MF_CULL_BACK;

	/* texture coordinate wrap / mirror */
	if (matFlags & MATERIAL_DECAL_TEXTURE)
		flags |= TGFX_MF_CLAMP_S | TGFX_MF_CLAMP_T;
	if (matFlags & MATERIAL_MIRROR_TEXTURE)
		flags |= TGFX_MF_MIRROR_S | TGFX_MF_MIRROR_T;

	/* alpha coverage: `TGFX_MF_ALPHA_MASK` is the `< 8/256 discard` Fast3D performs for
	 * `gDPSetAlphaCompare(G_AC_THRESHOLD)` — the OTHERMODE word, NOT the section flag that
	 * happens to emit it. `s_dl_ac_thresh` holds the word the DL has actually emitted (set at
	 * the two emission sites in DrawSection), which is the same state the interpreter is in when
	 * it replays this section. Under an `fx_mode` the masked branch never emits the threshold, so
	 * the flag must not be set — see the note at its definition. */
	if (s_dl_ac_thresh)
		flags |= TGFX_MF_ALPHA_MASK;

	/* reflection map -> texture coordinate generation + lighting */
	if (matFlags & MATERIAL_REFLECT_MAP)
		flags |= TGFX_MF_TEXGEN | TGFX_MF_LIGHTING;

	/* lighting: mirror DrawSection's geometry-mode condition exactly */
	if (	   (fx_mode == FXMODE_GLARE)
		|| (   !(matFlags & MATERIAL_SELF_ILLUMINATED)
			&& (   !(matFlags & MATERIAL_PRELIT)
				|| (   (GetApp()->m_Mode == MODE_GAME)
					&& (   (CTurokMovement.SpiritualTime > 0)
						|| (GetApp()->m_dwCheatFlags & CHEATFLAG_DISCO) ) ) ) ) )
		flags |= TGFX_MF_LIGHTING;

	/* ★ TEXTURE-LOD ENABLE, mirroring the reference's per-draw `rdp.tex_lod`. DrawSection sets
	 * G_TL_LOD (mips) ONLY for MM16RGBA sections (geometry.c:1103) and G_TL_TILE (level 0) otherwise
	 * (startup default dlists.c:47, restored at geometry.c:1522). The native GL backend otherwise
	 * always samples the mip chain — that was the whole `map` residual (findings/
	 * s1s2-map-residual-is-the-mip-path.md: matched no-mip both arms drops bad_pct 0.6781% -> 0.0000%). */
	if (!(hasTexture && pTexInfo && pTexInfo->m_pFormat
	      && pTexInfo->m_pFormat->m_Format == TEXTURE_FORMAT_MM16RGBA))
		flags |= TGFX_MF_NO_MIP;

	pOut->key.flags = flags;
}

static void turokMatCensus(const TGfxMaterial *pMat)
{
	static unsigned char	seen[TGFX_CC_COUNT][TGFX_RM_COUNT];
	static unsigned long	total = 0;
	extern int fprintf(void *, const char *, ...);
	extern void *stderr;

	total++;
	if (pMat->key.combine >= TGFX_CC_COUNT || pMat->key.render >= TGFX_RM_COUNT)
	{
		fprintf(stderr, "[matcensus] UNMAPPED cc=%u rm=%u flags=0x%x\n",
			(unsigned) pMat->key.combine, (unsigned) pMat->key.render, (unsigned) pMat->key.flags);
		return;
	}
	if (!seen[pMat->key.combine][pMat->key.render])
	{
		seen[pMat->key.combine][pMat->key.render] = 1;
		fprintf(stderr, "[matcensus] cc=%u rm=%u flags=0x%x (first seen, call #%lu)\n",
			(unsigned) pMat->key.combine, (unsigned) pMat->key.render,
			(unsigned) pMat->key.flags, total);
	}
}
#endif /* PLATFORM_PORT */


/////////////////////////////////////////////////////////////////////////////
#ifdef PLATFORM_PORT
/* ============================================================================
 * WORLD-RETAIN (docs/PERF_O3DS_60FPS_PLAN.md item 38).
 *
 * A static instance's staged records equal last frame's except for the MP, the lights and the frame
 * draw state, which the stage call re-derives. So the first draw of an instance captures what its
 * sections staged (mesh handle + material) and the cart-cache entries it touched; a later draw whose
 * inputs are unchanged re-stages those records through the same tgfx_native_stage_state and skips
 * CGeometry__DrawPart, the cart requests, the texture loader and the material build. The retained
 * bytes are the slow path's own output, so there is no second implementation of the material logic.
 *
 * INVALIDATION (every replay re-checks all of it; any failure falls through to the slow path, which
 * re-captures):
 *   - RetKey: instance geometry version/flags, object-index address, EA model/texture, app mode and
 *     pause (Inter/Better and the lighting override), spirit time, cheat flags (quack render mode,
 *     disco lighting), draw_transparent/intersect_geometry. Anything a section's material reads.
 *   - fx_mode != NONE: never captured, never replayed.
 *   - display list headroom: DrawPart returns early below DISPLAY_LIST_RESERVE_FRONTEND; so does replay.
 *   - cart cache: each entry the slow path touched (object index, geometry, each texture set) must
 *     still be allocated, uncompressed, in the hash table and at the same ROM address (a discard,
 *     relocation or level change fails this). They are then aged in the slow path's order, which
 *     keeps the cache's LRU order identical.
 *   - resources: the mesh and texture handles must still carry the content hash they had
 *     (tgfx_mesh_hash/tgfx_tex_hash: a released or reused slot reads 0 or another hash), and
 *     tgfx_tex_alive must hold: it is false for an evicted image (item 35: the slow path would
 *     re-upload it, a replay cannot) and, on the 3DS, it is also the last-use stamp the slow path's
 *     own texture-cache hit makes.
 *   - never retained (vol == 1, remembered so the instance is not captured again): more than RET_SECTS
 *     sections; an animated texture (frame follows g_turok_tex_anim_frame, i.e. nFrame < 0, with
 *     nBitmaps/nPalettes > 1); a look-at (reflection) section. Not captured this time (vol == 2,
 *     retried): a section that staged nothing or was skipped, an unhashed mesh or texture, a missing
 *     cache entry. A static instance has exactly one node, so a morph (CGeometry__Morph rewrites a
 *     mesh in place) cannot reach it.
 *   - level change / reset: TakeFrom* zero m_tgfxRetain; the cart-cache and resource checks above
 *     fail for anything that was unloaded.
 * Engine trackers the slow path leaves behind are restored from the capture: render mode, combine
 * mode, geometry-mode bits DrawSection writes, section prim/env, and the texture loader's "current
 * texture" (dropped, so the next slow draw reloads and re-stamps).
 * ==========================================================================*/
#define RET_SECTS	4
#define RET_SLOTS	256
#define RET_GEOM_MASK	(G_SHADE | G_SHADING_SMOOTH | G_LIGHTING | G_CULL_BACK | G_TEXTURE_GEN | G_FOG)

typedef struct {
	DWORD		flags, cheat, addr, mode, pause, spirit, transparent, intersect;
	int			model, texture;
} RetKey;
typedef struct {
	TGfxMesh	mesh;
	TGfxTex		tex;
	uint64_t	mesh_hash, tex_hash;
	TGfxMaterial mat;
	uint32_t	rm;
	uint8_t		gf;
} RetSect;
typedef struct {
	const void	*owner;							/* the instance; NULL = dead slot */
	RetKey		key;
	uint32_t	last_frame, geom_mode, cur_rm, cur_cc, staged_rm;
	CCacheEntry	*ce[2 + RET_SECTS];				/* object index, geometry, each textured section's set */
	ROMAddress	*ce_addr[2 + RET_SECTS];
	uint8_t		nce, nsect, entered, vol;
	BYTE		prim[4], env[4];
	RetSect		sect[RET_SECTS];
} RetSlot;

static RetSlot	*s_ret_pool;
static uint32_t	s_ret_next;
static RetSlot	*s_ret;							/* the slot being captured, else NULL */
static uint32_t	s_ret_n0;						/* staged count at capture begin */

static void turokRetKey(const CGameStaticInstance *p, RetKey *k)
{
	memset(k, 0, sizeof *k);
	k->flags = p->m_dwFlags;
	k->cheat = GetApp()->m_dwCheatFlags;
	k->addr = (DWORD) p->m_rpObjectIndexAddress;
	k->mode = GetApp()->m_Mode;
	k->pause = GetApp()->m_bPause ? 1 : 0;
	k->spirit = (CTurokMovement.SpiritualTime > 0) ? 1 : 0;
	k->transparent = draw_transparent_geometry;
	k->intersect = draw_intersect_geometry;
	k->model = p->ih.m_pEA->m_nModel;
	k->texture = p->ih.m_pEA->m_nTexture;
}

#if !defined(PLATFORM_3DS)
/* Host proof instrument. TUROK_RETAIN_CHECK=1: on every replay hit also run the slow path and compare
 * its staged records (STAGEHASH's field hash) and the engine trackers with the replay's; =2: counters only. */
static int		s_ret_mode = -1;
static int		s_ret_checking;
static uint64_t	s_ret_h;
static uint32_t	s_ret_trk[5];
static unsigned	s_ret_n[6];						/* calls, hit, miss, captures, volatile, mismatches */
static void turokRetTrackers(uint32_t t[5])
{
	t[0] = current_render_mode; t[1] = current_combine_mode; t[2] = s_native_staged_rm;
	t[3] = tgfx_native_geom_mode() & RET_GEOM_MASK;
	{ uint32_t p, e; memcpy(&p, s_turokSecPrim, 4); memcpy(&e, s_turokSecEnv, 4); t[4] = p ^ (e * 2654435761u); }
}
#define RET_COUNT(i)	(s_ret_n[i]++)
#else
#define RET_COUNT(i)	((void) 0)
#endif

BOOL CGeometry__RetainReplay(CGameStaticInstance *pThis, Gfx **ppDLP, CCartCache *pCache, CCacheEntry *pceTextureSetsIndex)
{
	RetSlot		*s;
	RetKey		k;
	DWORD		dlistRemain;
	int			i;
	uint32_t	n0;

	(void) pCache;
#if !defined(PLATFORM_3DS)
	if (s_ret_mode < 0)
	{
		const char *e = turokEnv(TENV_RETAIN_CHECK);
		s_ret_mode = e ? atoi(e) : 0;
	}
	if (s_ret_mode && (s_ret_n[0]++ & 1023) == 1023)
		fprintf(stderr, "[retain] calls=%u hit=%u miss=%u cap=%u vol=%u mismatch=%u\n",
				s_ret_n[0], s_ret_n[1], s_ret_n[2], s_ret_n[3], s_ret_n[4], s_ret_n[5]);
#endif
	if (!pThis->m_tgfxRetain || fx_mode != FXMODE_NONE || !pThis->ih.m_pEA)
		return FALSE;
	s = &s_ret_pool[pThis->m_tgfxRetain - 1];
	if (s->owner != pThis || s->vol)
		goto miss;
	turokRetKey(pThis, &k);
	if (memcmp(&k, &s->key, sizeof k))
		goto miss;
	dlistRemain = GLIST_LEN - (((DWORD)*ppDLP) - ((DWORD)CEngineApp__GetFrameData(GetApp())->m_pDisplayList))/sizeof(Gfx);
	if (dlistRemain < DISPLAY_LIST_RESERVE_FRONTEND)
		goto miss;
	for (i = 0; i < s->nce; i++)
	{
		const CCacheEntry *e = s->ce[i];
		if (e->m_Allocated != CACHEENTRY_ALLOCATED || e->m_rpAddress != s->ce_addr[i] || e->m_Compressed || !e->m_InHashTable)
			goto miss;
	}
	for (i = 0; i < s->nsect; i++)
	{
		const RetSect *r = &s->sect[i];
		if (tgfx_mesh_hash(r->mesh) != r->mesh_hash)
			goto miss;
		if (r->tex && (tgfx_tex_hash(r->tex) != r->tex_hash || !tgfx_tex_alive(r->tex)))
			goto miss;
	}

	/* hit: the slow path's side effects, in its order */
	n0 = tgfx_native_staged_count();
	for (i = 0; i < s->nce; i++)
		CCacheEntry__ResetAge(s->ce[i]);
	pThis->m_pceObjectIndex = s->ce[0];
	pThis->m_Geometry.m_pceTextureSetsIndex = pceTextureSetsIndex;
	pThis->m_Geometry.m_pceGeometry = s->ce[1];
	TUROK_MATRIX(ppDLP, &pThis->m_mOrientation, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
	if (g_turok_native & TGFX_SEAM_S3)
		tgfx_load_n64mtx(&pThis->m_mOrientation);
	{ extern int g_tgfx_stage_owner; g_tgfx_stage_owner = 0; }
	for (i = 0; i < s->nsect; i++)
	{
		const RetSect	*r = &s->sect[i];
		TGfxDrawState	ds = *tgfx_drawstate_get_frame();

		tgfx_drawstate_apply_rendermode(&ds, r->rm);
		ds.gf = r->gf;
		if (tgfx_native_stage_state(r->mesh, &r->mat, &ds))
			turokStageTally();
	}
	current_render_mode = s->cur_rm;
	current_combine_mode = s->cur_cc;
	s_native_staged_rm = s->staged_rm;
	turok_native_walk_render_mode(s->staged_rm);
	turok_native_walk_geometry_mode(RET_GEOM_MASK, s->geom_mode);
	memcpy(s_turokSecPrim, s->prim, 4);
	memcpy(s_turokSecEnv, s->env, 4);
	CTextureLoader__InvalidateTextureCache();
	s->last_frame = tgfx_native_frame_no();
	RET_COUNT(1);
#if !defined(PLATFORM_3DS)
	if (s_ret_mode == 1)
	{	/* check: remember what the replay produced, drop it and let the slow path run */
		s_ret_h = tgfx_native_stagehash_since(n0);
		turokRetTrackers(s_ret_trk);
		tgfx_native_staged_rewind(n0);
		s_ret_checking = 1;
		return FALSE;
	}
#endif
	(void) n0;
	return TRUE;
miss:
	RET_COUNT(2);
	return FALSE;
}

void CGeometry__RetainBegin(CGameStaticInstance *pThis)
{
	RetSlot		*s;
	uint32_t	i, now = tgfx_native_frame_no();

	if (!s_ret_pool)
	{
		s_ret_pool = (RetSlot *) calloc(RET_SLOTS, sizeof *s_ret_pool);
		if (!s_ret_pool)
			return;
	}
	i = pThis->m_tgfxRetain;
	if (i && s_ret_pool[i - 1].owner == pThis)
	{
		s = &s_ret_pool[i - 1];
		if (s->vol == 1)
			return;
	}
	else
	{	/* a free slot, else one idle for 2+ frames, else the next in turn */
		uint32_t n;
		for (n = 0; n < RET_SLOTS; n++)
		{
			s = &s_ret_pool[(s_ret_next + n) & (RET_SLOTS - 1)];
			if (!s->owner || s->last_frame + 2 < now)
				break;
		}
		if (n == RET_SLOTS)
			s = &s_ret_pool[s_ret_next & (RET_SLOTS - 1)];
		s_ret_next = (uint32_t) (s - s_ret_pool) + 1;
	}
	memset(s, 0, sizeof *s);
	s->last_frame = now;
	s->nce = 2;
	s_ret = s;
	s_ret_n0 = tgfx_native_staged_count();
}

/* DrawSection staged one record: remember it (idx is its 1-based record index). */
static void turokRetainSect(CGameSection *g, int textured, int animMulti, uint32_t idx, int gf)
{
	RetSlot		*s = s_ret;
	RetSect		*r;

	if (s->nsect >= RET_SECTS)
		{ s->vol = 1; return; }
	r = &s->sect[s->nsect++];
	if (!tgfx_native_staged_get(idx, &r->mesh, &r->mat))
		{ s->vol = 2; return; }
	r->tex = r->mat.tex;
	r->mesh_hash = tgfx_mesh_hash(r->mesh);
	r->tex_hash = r->tex ? tgfx_tex_hash(r->tex) : 0;
	r->rm = s_native_staged_rm;
	r->gf = (uint8_t) gf;
	if (!r->mesh_hash || (textured && !r->tex_hash))
		s->vol = 2;
	if ((r->mat.key.flags & TGFX_MF_TEXGEN) || animMulti)
		s->vol = 1;
	if (textured)
		s->ce[s->nce++] = g->m_TextureLoader.m_pceTextureSet;
}

void CGeometry__RetainEnd(CGameStaticInstance *pThis)
{
	RetSlot		*s = s_ret;
	int			i;

	if (!s)
		return;
	s_ret = NULL;
#if !defined(PLATFORM_3DS)
	if (s_ret_checking)
	{
		uint32_t t[5];
		s_ret_checking = 0;
		turokRetTrackers(t);
		if (tgfx_native_stagehash_since(s_ret_n0) != s_ret_h || memcmp(t, s_ret_trk, sizeof t))
		{
			if (s_ret_n[5]++ < 8)
				fprintf(stderr, "[retain] MISMATCH f=%u records %s trackers %s\n", tgfx_native_frame_no(),
						tgfx_native_stagehash_since(s_ret_n0) != s_ret_h ? "differ" : "equal",
						memcmp(t, s_ret_trk, sizeof t) ? "differ" : "equal");
		}
	}
#endif
	if (s->vol == 1)
	{	/* volatile for good: park the slot so the instance is neither replayed nor captured again */
		s->owner = pThis;
		pThis->m_tgfxRetain = (DWORD) (s - s_ret_pool) + 1;
		RET_COUNT(4);
		return;
	}
	s->ce[0] = pThis->m_pceObjectIndex;
	s->ce[1] = CGeometry__GetCacheEntry(&pThis->m_Geometry);
	if (s->vol || !s->nsect || s->entered != s->nsect || tgfx_native_staged_count() - s_ret_n0 != s->nsect
		|| fx_mode != FXMODE_NONE || s_dl_ac_thresh || !pThis->ih.m_pEA)
		goto vol;
	for (i = 0; i < s->nce; i++)
	{
		if (!s->ce[i])
			goto vol;
		s->ce_addr[i] = s->ce[i]->m_rpAddress;
	}
	turokRetKey(pThis, &s->key);
	s->cur_rm = current_render_mode;
	s->cur_cc = current_combine_mode;
	s->staged_rm = s_native_staged_rm;
	s->geom_mode = tgfx_native_geom_mode() & RET_GEOM_MASK;
	memcpy(s->prim, s_turokSecPrim, 4);
	memcpy(s->env, s_turokSecEnv, 4);
	s->owner = pThis;
	pThis->m_tgfxRetain = (DWORD) (s - s_ret_pool) + 1;
	RET_COUNT(3);
	return;
vol:
	s->owner = NULL;
	RET_COUNT(4);
}
#endif /* PLATFORM_PORT: WORLD-RETAIN */

#ifdef PLATFORM_PORT
/* ============================================================================
 * SECTION-FAST (docs/PERF_O3DS_60FPS_PLAN.md item 41).
 *
 * WORLD-RETAIN covers static instances. Everything else that draws sections (actors, simple
 * instances, an instance WORLD-RETAIN marks volatile) re-ran CTextureLoader__RequestTextureSet /
 * GetTextureInfo / LoadTexture, the render/combine decision tree and turokMaterialFromSection for
 * every section every frame. This keeps, per section, what that produced: the staged (mesh, material)
 * pair, the resolved render-mode word, G_FOG, the cart entry of the texture set, and the trackers the
 * slow path leaves behind. A call whose inputs are unchanged re-applies them and stages through the same
 * tgfx_native_stage_state; the retained bytes are the slow path's own output (no second implementation).
 *
 * Inputs (the key): the cheat bits the render-mode / lighting code reads (QUACKMODE, DISCO), "mode is
 * MODE_GAME" and spirit time (the PRELIT lighting condition), Inter, Better, draw_transparent /
 * draw_intersect_geometry, s_dl_ac_thresh on entry (the material publishes it), and, for a section whose
 * texture set has more than one bitmap or palette, the texture frame (the caller's nFrame, or the
 * animation clock when nFrame < 0). The section's own fields are fixed at decompress; the mesh handle
 * and the texture handle are re-validated by content hash (a released or reused slot reads another
 * hash) and tgfx_tex_alive (an evicted image: the slow path would re-upload it); the texture-set cart
 * entry must still be allocated, uncompressed, in the hash table and at the same ROM address, and is then
 * aged as the slow path's request/load would. fx_mode != NONE: never captured, never replayed.
 * A section the slow path skips after loading its texture (transparent pass, intersect) is retained too
 * (kind 2): it replays only the age reset and the colour / combine trackers.
 * ==========================================================================*/
#define SEC_SLOTS	512
#define SEC_CHEATS	(CHEATFLAG_QUACKMODE | CHEATFLAG_DISCO)

typedef struct {
	const CGameSection	*owner;				/* NULL = dead slot */
	uint32_t			k0, k1;				/* key */
	int32_t				frame;				/* texture frame, compared only when multi */
	TGfxMesh			mesh;
	TGfxTex				tex;
	uint64_t			mesh_hash, tex_hash;
	CCacheEntry			*ce;
	ROMAddress			*ce_addr;
	TGfxMaterial		mat;
	uint32_t			rm, cur_rm, cur_cc, staged_rm, geom, last_frame;
	BYTE				prim[4], env[4];
	uint8_t				kind;				/* 1 = staged, 2 = skipped, 0 = nothing noted */
	uint8_t				multi, textured, gf, ac_out;
} SecSlot;

static SecSlot	*s_sec_pool;
static uint32_t	s_sec_next;
static SecSlot	s_sec_note;					/* what the slow path in flight produced */

#if !defined(PLATFORM_3DS)
static int		s_sec_mode = -1;			/* TUROK_SECT_CHECK: 1 = check every replay, 2 = counters */
static unsigned	s_sec_n[6];					/* calls, hit, capture, staged hit, mismatch, miss */
#define SEC_COUNT(i)	(s_sec_n[i]++)
#else
#define SEC_COUNT(i)	((void) 0)
#endif

/* The slow path reports what it did (kind 1: staged record idx; kind 2: skipped after the texture load). */
static void turokSectNote(CGameSection *g, int kind, uint32_t idx, int gf, const CTextureInfo *ti)
{
	SecSlot	*n = &s_sec_note;

	n->kind = 0;
	n->textured = (ti != NULL);
	n->multi = (ti && (ti->m_nBitmaps > 1 || ti->m_nPalettes > 1));
	n->gf = (uint8_t) gf;
	if (kind == 1)
	{
		if (!tgfx_native_staged_get(idx, &n->mesh, &n->mat))
			return;
		n->tex = n->mat.tex;
		n->mesh_hash = tgfx_mesh_hash(n->mesh);
		n->tex_hash = n->tex ? tgfx_tex_hash(n->tex) : 0;
		n->rm = s_native_staged_rm;
		if (!n->mesh_hash || (ti && !n->tex_hash) || (DWORD) n->mesh != g->m_tgfxMesh)
			return;
	}
	n->kind = (uint8_t) kind;
}

static void turokSectTrackers(SecSlot *s)
{
	s->cur_rm = current_render_mode;
	s->cur_cc = current_combine_mode;
	s->staged_rm = s_native_staged_rm;
	s->geom = tgfx_native_geom_mode() & RET_GEOM_MASK;
	memcpy(s->prim, s_turokSecPrim, 4);
	memcpy(s->env, s_turokSecEnv, 4);
	s->ac_out = (uint8_t) s_dl_ac_thresh;
}

/* All checks first, then the slow path's side effects in its order. -1 = nothing touched, else the staged
 * record index (0 for a skipped section). */
static int turokSectReplay(CGameSection *g, SecSlot *s)
{
	int		idx = 0;

	if (s->textured)
	{
		const CCacheEntry *e = s->ce;
		if (e->m_Allocated != CACHEENTRY_ALLOCATED || e->m_rpAddress != s->ce_addr || e->m_Compressed || !e->m_InHashTable)
			return -1;
	}
	if (s->kind == 1)
	{
		if ((DWORD) s->mesh != g->m_tgfxMesh || tgfx_mesh_hash(s->mesh) != s->mesh_hash)
			return -1;
		if (s->tex && (tgfx_tex_hash(s->tex) != s->tex_hash || !tgfx_tex_alive(s->tex)))
			return -1;
	}
	if (s->textured)
	{
		CCacheEntry__ResetAge(s->ce);
		g->m_TextureLoader.m_pceTextureSet = s->ce;
		CTextureLoader__InvalidateTextureCache();
	}
	current_combine_mode = s->cur_cc;
	memcpy(s_turokSecPrim, s->prim, 4);
	memcpy(s_turokSecEnv, s->env, 4);
	if (s->kind == 1)
	{
		TGfxDrawState	ds = *tgfx_drawstate_get_frame();

		current_render_mode = s->cur_rm;
		s_native_staged_rm = s->staged_rm;
		turok_native_walk_render_mode(s->staged_rm);
		turok_native_walk_geometry_mode(RET_GEOM_MASK, s->geom);
		tgfx_drawstate_apply_rendermode(&ds, s->rm);
		ds.gf = s->gf;
		idx = (int) tgfx_native_stage_state(s->mesh, &s->mat, &ds);
		if (idx)
			turokStageTally();
	}
	s_dl_ac_thresh = s->ac_out;
	return idx;
}
#endif /* PLATFORM_PORT: SECTION-FAST */

void CGeometry__DrawPart(CGeometry *pThis, Gfx **ppDLP, CCartCache *pCache, int nNode, int nPart, BOOL Inter, BOOL Better, int nFrame)
{
	CIndexedSet		isGeometry,
						isNodes, isNode,
						isParts, isPart,
						isSection;
	CUnindexedSet	usPartIndices;
	void				*pbNodes, *pbNode,
						*pbPartIndices,
						*pbParts, *pbPart,
						*pbSection;
	DWORD				*partIndices,
						dlistRemain;
	int				nPartIndices, cSection, nSections;

//	if (GetApp()->m_dwCheatFlags & CHEATFLAG_PENANDINKMODE)
//		Better = TRUE;


	dlistRemain = GLIST_LEN - (((DWORD)*ppDLP) - ((DWORD)CEngineApp__GetFrameData(GetApp())->m_pDisplayList))/sizeof(Gfx);
#if defined(PLATFORM_3DS) && defined(TUROK_HW_HARNESS)
	extern unsigned long long plat3dsTick(void); extern void plat3dsHwDrawPartAdd(unsigned long long);
	unsigned long long t0dp = plat3dsTick();
#define HWDP_DONE plat3dsHwDrawPartAdd(plat3dsTick() - t0dp)
#else
#define HWDP_DONE do {} while (0)
#endif
	if (dlistRemain < DISPLAY_LIST_RESERVE_FRONTEND)
		{ HWDP_DONE; return; }

	if (nPart < 0)
		{ HWDP_DONE; return; }

	CIndexedSet__ConstructFromRawData(&isGeometry,
												 CCacheEntry__GetData(pThis->m_pceGeometry),
												 FALSE);

	pbNodes = CIndexedSet__GetBlock(&isGeometry, CART_GEOMETRY_isNodes);
	CIndexedSet__ConstructFromRawData(&isNodes, pbNodes, FALSE);

	if (CIndexedSet__GetBlockCount(&isNodes))
	{
		ASSERT(nNode < CIndexedSet__GetBlockCount(&isNodes));

		pbNode = CIndexedSet__GetBlock(&isNodes, nNode);
		CIndexedSet__ConstructFromRawData(&isNode, pbNode, FALSE);

		pbPartIndices = CIndexedSet__GetBlock(&isNode, CART_NODE_usPartIndices);

   	// parts are indirected through indices
		CUnindexedSet__ConstructFromRawData(&usPartIndices, pbPartIndices, FALSE);
		nPartIndices = CUnindexedSet__GetBlockCount(&usPartIndices);

		if (nPartIndices)
		{
   		partIndices = (DWORD*) CUnindexedSet__GetBasePtr(&usPartIndices);

   		pbParts = CIndexedSet__GetBlock(&isNode, CART_NODE_isParts);

   		// all parts in node
			CIndexedSet__ConstructFromRawData(&isParts, pbParts, FALSE);

			// single part
   		pbPart = CIndexedSet__GetBlock(&isParts, partIndices[nPart%nPartIndices]);
			CIndexedSet__ConstructFromRawData(&isPart, pbPart, FALSE);

			nSections = CIndexedSet__GetBlockCount(&isPart);
			for (cSection=0; cSection<nSections; cSection++)
			{
				pbSection = CIndexedSet__GetBlock(&isPart, cSection);
				CIndexedSet__ConstructFromRawData(&isSection, pbSection, FALSE);

#if defined(PLATFORM_3DS) && defined(TUROK_HW_HARNESS)
				{ extern unsigned long long plat3dsTick(void); extern void plat3dsHwDrawSectAdd(unsigned long long);
				  unsigned long long t0 = plat3dsTick();
				  CGeometry__DrawSection(pThis, ppDLP, &isSection, pCache, Inter, Better, nFrame);
				  plat3dsHwDrawSectAdd(plat3dsTick() - t0); }
#else
				CGeometry__DrawSection(pThis, ppDLP, &isSection, pCache, Inter, Better, nFrame);
#endif

				CIndexedSet__Destruct(&isSection);
			}

			CIndexedSet__Destruct(&isParts);
			CIndexedSet__Destruct(&isPart);
		}

		CIndexedSet__Destruct(&isNode);
		CUnindexedSet__Destruct(&usPartIndices);
	}

	CIndexedSet__Destruct(&isGeometry);
	CIndexedSet__Destruct(&isNodes);
	HWDP_DONE;
#undef HWDP_DONE
}

#ifdef PLATFORM_PORT
static void CGeometry__DrawSectionSlow(CGeometry *pThis, Gfx **ppDLP, CIndexedSet *pisSection, CCartCache *pCache, BOOL Inter, BOOL Better, int nFrame)
#else
void CGeometry__DrawSection(CGeometry *pThis, Gfx **ppDLP, CIndexedSet *pisSection, CCartCache *pCache, BOOL Inter, BOOL Better, int nFrame)
#endif
{
	void					*pbDispList;
	CGameSection		*pGameSect;
	DWORD					geomMode;
	unsigned int		tileU, tileV;
	CTextureInfo		textureInfo;
	int					nBitmap, nPalette,
							multU, multV;
	DWORD					newRenderMode;
#ifdef PLATFORM_PORT
	int					retAnim;
#endif

	//Inter = FALSE;
	//Better = FALSE;
	newRenderMode = (DWORD) -1;
#ifdef PLATFORM_PORT
	retAnim = (nFrame < 0);	/* the texture frame follows the animation clock (WORLD-RETAIN: volatile) */
#endif

	// in decompressed section, block 0 is the CGameSection struct
	pGameSect = (CGameSection*) CIndexedSet__GetBlock(pisSection, 0);

	TUROK_SEC_RESET(pGameSect);
#ifdef PLATFORM_PORT
	if (s_ret)
		s_ret->entered++;
#endif

#ifdef PLATFORM_PORT
	{	/* GBI-free S2 — QA capture lever `TUROK_FXFORCE=<FXMODE_*>` (1..7): force one special-effect
		 * mode on EVERY section. The fx path only fires on live game state (an enemy melting,
		 * freezing, regenerating or glaring — romstruc.c:8969..9245, or a portal device), which
		 * cannot be scripted headlessly, so this makes the fx prim/env publication A/B-able: it
		 * changes the SCENE for both arms of a comparison, never one renderer. Capture-only. */
		extern char *getenv(const char *);
		static int s_fx = -1;
		if (s_fx < 0)
		{
			const char *e = getenv("TUROK_FXFORCE");
			int	n = 0;
			while (e && *e >= '0' && *e <= '9') n = n * 10 + (*e++ - '0');
			s_fx = e ? n : 0;
		}
		if (s_fx > 0 && s_fx < 8)
		{
			fx_mode = s_fx;
			/* the two fx colours the game sets per object; pick values a diff can see */
			fx_color[0] = 240; fx_color[1] = 40; fx_color[2] = 40; fx_color[3] = 200;
			fx_color[4] = 128;
		}
	}
#endif

	if (pGameSect->m_TextureLoader.m_rpTextureSet)
	{
#if defined(PLATFORM_3DS) && defined(TUROK_HW_HARNESS)
		{ extern unsigned long long plat3dsTick(void); extern void plat3dsHwTexReqAdd(unsigned long long);
		  unsigned long long t0 = plat3dsTick();
		  if (!CTextureLoader__RequestTextureSet(&pGameSect->m_TextureLoader, pCache, "Geometry Texture"))
			{ plat3dsHwTexReqAdd(plat3dsTick() - t0); return; }
		  plat3dsHwTexReqAdd(plat3dsTick() - t0); }
#else
		if (!CTextureLoader__RequestTextureSet(&pGameSect->m_TextureLoader, pCache, "Geometry Texture"))
			return;
#endif

		CTextureLoader__GetTextureInfo(&pGameSect->m_TextureLoader, &textureInfo);

		if (nFrame < 0)
#ifdef PLATFORM_PORT
		{
			/* PORT: drive world texture animation (torch flames, water, animated decals) from the
			 * 30Hz-paced tick clock, not the per-presented-frame game_frame_number — otherwise at the
			 * port's high/uncapped render rate the frame advanced in huge irregular steps and the flame
			 * looked frozen/shimmering. Guard a 0 m_PlaybackSpeed (would divide by zero). */
			extern int g_turok_tex_anim_frame;
			int _ps = textureInfo.m_pFormat->m_PlaybackSpeed;
			if (_ps <= 1)	/* 0 is clamped to 1, and x/1 == x: skip the ARM11 software divide */
				nFrame = g_turok_tex_anim_frame;
			else
				nFrame = g_turok_tex_anim_frame / _ps;
		}
#else
			nFrame = game_frame_number/textureInfo.m_pFormat->m_PlaybackSpeed;
#endif

#ifdef PLATFORM_PORT
		/* x % 1 == 0 for any x: skip the ARM11 software divide for single-bitmap/palette textures. */
		nBitmap = (textureInfo.m_nBitmaps == 1) ? 0 : nFrame % textureInfo.m_nBitmaps;
		if (textureInfo.m_nPalettes)
			nPalette = (textureInfo.m_nPalettes == 1) ? 0 : nFrame % textureInfo.m_nPalettes;
		else
			nPalette = 0;
#else
		nBitmap = nFrame % textureInfo.m_nBitmaps;
		if (textureInfo.m_nPalettes)
			nPalette = nFrame % textureInfo.m_nPalettes;
		else
			nPalette = 0;
#endif

		if (pGameSect->m_dwMatFlags & MATERIAL_REFLECT_MAP)
		{
			multU = (1 << (6 + textureInfo.m_pFormat->m_WidthShift));
			multV = (1 << (6 + textureInfo.m_pFormat->m_HeightShift));
		}
		else
		{
			multU = pGameSect->m_MultU;
			multV = pGameSect->m_MultV;
		}

		if (pGameSect->m_dwMatFlags & MATERIAL_DECAL_TEXTURE)
		{
			tileU = G_TX_CLAMP;
			tileV = G_TX_CLAMP;
		}
		else
		{
			tileU = G_TX_WRAP;
			tileV = G_TX_WRAP;
		}

		if (pGameSect->m_dwMatFlags & MATERIAL_MIRROR_TEXTURE)
		{
			tileU |= G_TX_MIRROR;
			tileV |= G_TX_MIRROR;
		}


		/* Identity-decode + RNC-inflate split (exp/game-split): which half of the
		 * texture path owns the DrawSection bucket. */
#if defined(PLATFORM_3DS) && defined(TUROK_HW_HARNESS)
		{ extern unsigned long long plat3dsTick(void); extern void plat3dsHwTexDecAdd(unsigned long long);
		  unsigned long long t0 = plat3dsTick();
		  CTextureLoader__LoadTexture(&pGameSect->m_TextureLoader, ppDLP,
											 nBitmap, nPalette,
											 multU, multV,
											 tileU, tileV,
											 G_TX_NOLOD);
		  plat3dsHwTexDecAdd(plat3dsTick() - t0); }
#else
		CTextureLoader__LoadTexture(&pGameSect->m_TextureLoader, ppDLP,
											 nBitmap, nPalette,
											 multU, multV,
											 tileU, tileV,
											 G_TX_NOLOD);
#endif
		if (textureInfo.m_pFormat->m_Format == TEXTURE_FORMAT_MM16RGBA)
		{
			turokEmitTexLod(*ppDLP, G_TL_LOD);
		}


		turokEmitPrimColor(ppDLP,
							 textureInfo.m_pFormat->m_Effect, 0,	// mip-map parameters
						 	 pGameSect->m_Color[0],
						 	 pGameSect->m_Color[1],
						 	 pGameSect->m_Color[2],
						 	 pGameSect->m_Color[3]);

		if (pGameSect->m_dwMatFlags & MATERIAL_PSEUDOCOLOR)
		{
			turokEmitEnvColor(ppDLP,
								pGameSect->m_BlackColor[0],
								pGameSect->m_BlackColor[1],
								pGameSect->m_BlackColor[2],
								(fx_mode == FXMODE_NONE) ? pGameSect->m_Color[3] : fx_color[3]);

			if (pGameSect->m_dwMatFlags & MATERIAL_SELF_ILLUMINATED)
			{
				if (pGameSect->m_dwMatFlags & MATERIAL_SHADE_ALPHA)
				{
					if (fx_mode == FXMODE_NONE)
					{
						CGeometry__SetCombineMode(ppDLP, G_CC_ROB_SELFILLUM_PSEUDO_SHADEALPHA__G_CC_PASS2);
					}
					else
					{
						// assume FXMODE_TOTRANSPARENT to keep things simple
						CGeometry__SetCombineMode(ppDLP, G_CC_ROB_SELFILLUM_PSEUDO_SHADEALPHA__G_CC_FXMODE_TOTRANSPARENT);
					}
				}
				else
				{
					CGeometry__SetCombineMode(ppDLP, G_CC_ROB_SELFILLUM_PSEUDO__G_CC_PASS2);
				}
			}
			else
			{
				if (pGameSect->m_dwMatFlags & MATERIAL_SHADE_ALPHA)
				{
					// can't use FXMODE's at the same time as lighted pseudocolor
					CGeometry__SetCombineMode(ppDLP, G_CC_ROB_SELFILLUM_PSEUDO_SHADEALPHA__G_CC_ROB_LIGHTED2);
				}
				else
				{
					CGeometry__SetCombineMode(ppDLP, G_CC_ROB_SELFILLUM_PSEUDO__G_CC_ROB_LIGHTED2);
				}
			}
		}
		else
		{
			if (pGameSect->m_dwMatFlags & MATERIAL_SELF_ILLUMINATED)
			{
				if (textureInfo.m_pFormat->m_Format == TEXTURE_FORMAT_MM16RGBA)
				{
					CGeometry__SetCombineMode(ppDLP, G_CC_TRILERP__G_CC_DECALRGB2);
				}
				else if (fx_mode == FXMODE_NONE)
				{
					CGeometry__SetCombineMode(ppDLP, G_CC_ROB_SELFILLUM_TEXTURE__G_CC_PASS2);
				}
				else
				{
					turokEmitEnvColor(ppDLP,
										fx_color[0], fx_color[1], fx_color[2], fx_color[3]);

					switch (fx_mode)
					{
						case FXMODE_TOTRANSPARENT:
						case FXMODE_TOTRANSPARENT_NOISE:
							CGeometry__SetCombineMode(ppDLP, G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_TOTRANSPARENT);
							break;

						case FXMODE_TOCOLOR:
							CGeometry__SetCombineMode(ppDLP, G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_TOCOLOR);
							break;

						case FXMODE_GLARE:
							CGeometry__SetCombineMode(ppDLP, G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_GLARE);
							break;

						case FXMODE_FROMCOLOR_TOTRANSPARENT:
						case FXMODE_FROMCOLOR_TOTRANSPARENT_NOISE:
							CGeometry__SetCombineMode(ppDLP, G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_FROMCOLOR_TOTRANSPARENT);
							break;

						case FXMODE_TOCOLORANDTRANSPARENT:
							turokEmitPrimColor(ppDLP,
						 						 0, 0,						// LOD stuff
						 						 pGameSect->m_Color[0],
						 						 pGameSect->m_Color[1],
						 						 pGameSect->m_Color[2],
						 						 fx_color[4]);
							CGeometry__SetCombineMode(ppDLP, G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_TOCOLORANDTRANSPARENT);
							break;

						default:
							ASSERT(FALSE);
							break;
					}
				}
			}
			else
			{
				if (textureInfo.m_pFormat->m_Format == TEXTURE_FORMAT_MM16RGBA)
				{
					CGeometry__SetCombineMode(ppDLP, G_CC_TRILERP__G_CC_MODULATERGB2);
				}
				else if (fx_mode == FXMODE_NONE)
				{
					CGeometry__SetCombineMode(ppDLP, G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_NONE);
				}
				else
				{
					turokEmitEnvColor(ppDLP,
										fx_color[0], fx_color[1], fx_color[2], fx_color[3]);

					switch (fx_mode)
					{
						case FXMODE_TOTRANSPARENT:
						case FXMODE_TOTRANSPARENT_NOISE:
							CGeometry__SetCombineMode(ppDLP, G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_TOTRANSPARENT);
							break;

						case FXMODE_TOCOLOR:
							CGeometry__SetCombineMode(ppDLP, G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_TOCOLOR);
							break;

						case FXMODE_GLARE:
							CGeometry__SetCombineMode(ppDLP, G_CC_ROB_SELFILLUM_TEXTURE__G_CC_FXMODE_GLARE);
							break;

						case FXMODE_FROMCOLOR_TOTRANSPARENT:
						case FXMODE_FROMCOLOR_TOTRANSPARENT_NOISE:
							CGeometry__SetCombineMode(ppDLP, G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_FROMCOLOR_TOTRANSPARENT);
							break;

						case FXMODE_TOCOLORANDTRANSPARENT:
							turokEmitPrimColor(ppDLP,
						 						 0, 0,						// LOD stuff
						 						 pGameSect->m_Color[0],
						 						 pGameSect->m_Color[1],
						 						 pGameSect->m_Color[2],
						 						 fx_color[4]);
							CGeometry__SetCombineMode(ppDLP, G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_TOCOLORANDTRANSPARENT);
							break;

						default:
							ASSERT(FALSE);
							break;
					}
				}
			}
		}
	}
	else
	{
		turokEmitPipeSync(*ppDLP);

		turokEmitPrimColor(ppDLP,
						 	0, 0,						// LOD stuff
						 	pGameSect->m_Color[0],
						 	pGameSect->m_Color[1],
						 	pGameSect->m_Color[2],
						 	pGameSect->m_Color[3]);

		turokEmitTextureOff(*ppDLP);

		if (pGameSect->m_dwMatFlags & MATERIAL_SELF_ILLUMINATED)
		{
			CGeometry__SetCombineMode(ppDLP, G_CC_ROB_SELFILLUM_SOLID__G_CC_PASS2);
		}
		else
		{

			if (fx_mode == FXMODE_NONE)
			{
				CGeometry__SetCombineMode(ppDLP, G_CC_ROB_LIGHTED_SOLID__G_CC_FXMODE_NONE);
			}
			else
			{
				turokEmitEnvColor(ppDLP,
									fx_color[0], fx_color[1], fx_color[2], fx_color[3]);

				switch (fx_mode)
				{
					case FXMODE_TOTRANSPARENT:
					case FXMODE_TOTRANSPARENT_NOISE:
						CGeometry__SetCombineMode(ppDLP, G_CC_ROB_LIGHTED_SOLID__G_CC_FXMODE_TOTRANSPARENT);
						break;

					case FXMODE_TOCOLOR:
						CGeometry__SetCombineMode(ppDLP, G_CC_ROB_LIGHTED_SOLID__G_CC_FXMODE_TOCOLOR);
						break;

					case FXMODE_GLARE:
						CGeometry__SetCombineMode(ppDLP, G_CC_ROB_SELFILLUM_SOLID__G_CC_FXMODE_GLARE);
						break;

					case FXMODE_FROMCOLOR_TOTRANSPARENT:
					case FXMODE_FROMCOLOR_TOTRANSPARENT_NOISE:
						CGeometry__SetCombineMode(ppDLP, G_CC_ROB_LIGHTED_SOLID__G_CC_FXMODE_FROMCOLOR_TOTRANSPARENT);
						break;

					case FXMODE_TOCOLORANDTRANSPARENT:
						turokEmitPrimColor(ppDLP,
						 					 0, 0,						// LOD stuff
						 					 pGameSect->m_Color[0],
						 					 pGameSect->m_Color[1],
						 					 pGameSect->m_Color[2],
						 					 fx_color[4]);
						CGeometry__SetCombineMode(ppDLP, G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_TOCOLORANDTRANSPARENT);
						break;

					default:
						ASSERT(FALSE);
						break;
				}
			}
		}
	}

	// Draw transparent materials?
	if ((pGameSect->m_dwMatFlags & MATERIAL_TRANSPARENCY) && (!draw_transparent_geometry))
	{
#ifdef PLATFORM_PORT
		turokSectNote(pGameSect, 2, 0, 0, pGameSect->m_TextureLoader.m_rpTextureSet ? &textureInfo : NULL);
#endif
		return ;
	}

	// Transparent?
	if (		(pGameSect->m_dwMatFlags & MATERIAL_TRANSPARENCY)
			|| (fx_mode == FXMODE_TOTRANSPARENT)
			|| (fx_mode == FXMODE_FROMCOLOR_TOTRANSPARENT)
			|| (fx_mode == FXMODE_TOCOLORANDTRANSPARENT) )
//			|| (fx_mode == FXMODE_TOTRANSPARENT_NOISE)
//			|| (fx_mode == FXMODE_FROMCOLOR_TOTRANSPARENT_NOISE) )
	{
		if (fx_mode == FXMODE_NONE)
		{
			if (pGameSect->m_dwMatFlags & MATERIAL_SHADE_ALPHA)
			{
				newRenderMode = G_RM_PASS__G_RM_ZB_CLD_SURF2;
			}
			else
			{
				if (pGameSect->m_dwMatFlags & MATERIAL_INTERSECT)
				{
					newRenderMode = G_RM_FOG_SHADE_A__G_RM_AA_ZB_XLU_DECAL2;
				}
				else
				{
					newRenderMode = G_RM_FOG_SHADE_A__G_RM_AA_ZB_XLU_SURF2;
				}
			}
		}
		else
		{
			if (pGameSect->m_dwMatFlags & MATERIAL_SHADE_ALPHA)
			{
				// can't have fog and alpha shading at the same time
				newRenderMode = G_RM_PASS__G_RM_ZB_CLD_SURF2;
			}
			else
			{
				newRenderMode = G_RM_FOG_SHADE_A__RM_AA_ZB_XLU_SURF_ZUPD;
			}
		}
	}
	else
	{
		if (pGameSect->m_dwMatFlags & MATERIAL_MASK)
		//if (		(pGameSect->m_dwMatFlags & MATERIAL_MASK)
		//		|| (fx_mode == FXMODE_TOTRANSPARENT_NOISE)
		//		|| (fx_mode == FXMODE_FROMCOLOR_TOTRANSPARENT_NOISE) )
		{
			if (CGeometry__SetRenderMode(ppDLP, G_RM_FOG_SHADE_A__G_RM_AA_ZB_TEX_EDGE2))
			{
				turokEmitBlendColor(*ppDLP, 255, 255, 255, 1);
				turokEmitAlphaCompare(*ppDLP, G_AC_THRESHOLD);
#ifdef PLATFORM_PORT
				s_dl_ac_thresh = 1;   /* published to the native material (see its definition) */
#endif
			}
		}
		else
		{
			if (pGameSect->m_dwMatFlags & MATERIAL_INTERSECT)
			{
				if (!draw_intersect_geometry)
				{
#ifdef PLATFORM_PORT
					turokSectNote(pGameSect, 2, 0, 0, pGameSect->m_TextureLoader.m_rpTextureSet ? &textureInfo : NULL);
#endif
					return ;
				}

				newRenderMode = G_RM_FOG_SHADE_A__G_RM_ZB_OPA_DECAL2;
			}
			else
			{
				if (Inter)
				{
					if (Better)
					{
						newRenderMode = G_RM_FOG_SHADE_A__G_RM_AA_ZB_OPA_INTER2;
					}
					else
					{
						newRenderMode = G_RM_FOG_SHADE_A__G_RM_RA_ZB_OPA_INTER2;
					}
				}
				else
				{
					if (Better)
					{
						newRenderMode = G_RM_FOG_SHADE_A__G_RM_AA_ZB_OPA_SURF2;
					}
					else
					{
						newRenderMode = G_RM_FOG_SHADE_A__G_RM_RA_ZB_OPA_SURF2;
					}
				}
			}
		}
	}

	if (newRenderMode != (DWORD) -1)
		CGeometry__SetRenderMode(ppDLP, newRenderMode);

	geomMode = G_SHADE | G_SHADING_SMOOTH | G_LIGHTING | G_CULL_BACK | G_TEXTURE_GEN;
	if (pGameSect->m_dwMatFlags & MATERIAL_SHADE_ALPHA)
		geomMode |= G_FOG;

	turokEmitClearGeometryMode(ppDLP, geomMode);

	geomMode = 0;
	if (!(pGameSect->m_dwMatFlags & MATERIAL_SHADE_ALPHA))
		geomMode |= G_FOG;

	if (fx_mode == FXMODE_GLARE)
		geomMode |= G_LIGHTING;

	// light non-self-illuminated objects
	if (!(pGameSect->m_dwMatFlags & MATERIAL_SELF_ILLUMINATED))
	{
		// Light also in spirit mode!
		if (	 (!(pGameSect->m_dwMatFlags & MATERIAL_PRELIT))
			 || (   (GetApp()->m_Mode == MODE_GAME)
				  && (   (CTurokMovement.SpiritualTime > 0)
#ifndef KANJI
						|| (GetApp()->m_dwCheatFlags & CHEATFLAG_DISCO) ) ) )
#else
						)))
#endif
		{
			geomMode |= G_LIGHTING;
		}
	}

	// shading must always be on for fog
	geomMode |= G_SHADE | G_SHADING_SMOOTH;

	// only draw backs of double sided faces (normals will face wrong direction)
	if (!(pGameSect->m_dwMatFlags & MATERIAL_TWO_SIDED))
		geomMode |= G_CULL_BACK;

	// reflection maps
	if (pGameSect->m_dwMatFlags & MATERIAL_REFLECT_MAP)
		geomMode |= G_TEXTURE_GEN | G_LIGHTING;
		//geomMode |= G_TEXTURE_GEN | G_LIGHTING | G_TEXTURE_GEN_LINEAR;

	turokEmitSetGeometryMode(ppDLP, geomMode);

	// in decompressed section, block 1 is the display list
	pbDispList = CIndexedSet__GetBlock(pisSection, 1);

#ifdef PLATFORM_PORT
	/* GBI-free S2: compute the HAL material for this section (single source of truth —
	 * current_combine_mode/current_render_mode were set by the decision tree above). Runs
	 * under the S2 seam or the TUROK_MAT_CENSUS verify switch. When the backend can draw
	 * natively we STAGE the (mesh, material) pair and emit a marker IN PLACE of the section's
	 * gSPDisplayList; the Fast3D interpreter replays it with its live MP matrix, so the draw
	 * lands in exact DL order (after the frame clear) — see turok_gfx.h. Otherwise the Gfx DL
	 * stays live (Fast3D fallback / 3DS until its native backend exists). */
	{
		BOOL	tgfxNativeDraw = FALSE;

		if ((g_turok_native & TGFX_SEAM_S2) || turokMatCensusEnabled())
		{
			TGfxMaterial	mat;

			turokMaterialFromSection(pGameSect, &textureInfo,
					pGameSect->m_TextureLoader.m_rpTextureSet ? TRUE : FALSE,
					Inter, Better, &mat);
			/* S2 texture seam: CTextureLoader__LoadTexture (called above) published the decoded,
			 * content-hash-deduped TGfxTex for THIS section into g_turok_native_tex. Untextured
			 * sections keep the null handle (their material has no texture). */
			if (g_turok_native & TGFX_SEAM_S2)
			{
				extern TGfxTex g_turok_native_tex;
				mat.tex = pGameSect->m_TextureLoader.m_rpTextureSet ? g_turok_native_tex : TGFX_NULL;
			}
			turokMatCensus(&mat);

			if ((g_turok_native & TGFX_SEAM_S2) && tgfx_native_seam_supported(TGFX_SEAM_S2))
			{
				/* T2: this section owns its draw state. Fog/aspect/cycle/depth-source come from
				 * the frame-owned explicit base; the render-mode word this section emitted supplies
				 * the combiner/depth bits; G_FOG is the geometry mode we just set. */
				TGfxDrawState	ds = *tgfx_drawstate_get_frame();

				tgfx_drawstate_apply_rendermode(&ds, s_native_staged_rm);
				ds.gf = (geomMode & G_FOG) ? 1 : 0;
				uint32_t	idx = tgfx_native_stage_state((TGfxMesh) pGameSect->m_tgfxMesh, &mat, &ds);
				if (idx != 0)
				{
					tgfxNativeDraw = TRUE;
					turokStageTally();
					if (s_ret)
						turokRetainSect(pGameSect, pGameSect->m_TextureLoader.m_rpTextureSet != NULL,
										retAnim && pGameSect->m_TextureLoader.m_rpTextureSet
										&& (textureInfo.m_nBitmaps > 1 || textureInfo.m_nPalettes > 1), idx, ds.gf);
					turokSectNote(pGameSect, 1, idx, ds.gf, pGameSect->m_TextureLoader.m_rpTextureSet ? &textureInfo : NULL);
				}
			}
		}

		/* ★ P5 (TUROK_GBI_DL=0): there is no section display list to submit — CGeometry__Decompress
		 * no longer builds one — so a section the native path declines (morph node, or no S1/S2
		 * mesh) draws NOTHING. That is a NAMED hole with a visible consequence, matching map.c /
		 * fx.c, not a silent Fast3D fallback that P5 acceptance would have to keep alive. */
		(void) tgfxNativeDraw;
	}
#else
	gSPDisplayList((*ppDLP)++, RSP_ADDRESS((BYTE*)pbDispList + 8));
#endif

	if (pGameSect->m_dwMatFlags & MATERIAL_MASK)
	{
		turokEmitAlphaCompare(*ppDLP, G_AC_NONE);
#ifdef PLATFORM_PORT
		s_dl_ac_thresh = 0;   /* the section's own DL resets the word; so does the native state */
#endif
	}

	if (pGameSect->m_TextureLoader.m_rpTextureSet)
		if (textureInfo.m_pFormat->m_Format == TEXTURE_FORMAT_MM16RGBA)
			turokEmitTexLod(*ppDLP, G_TL_TILE);

	// for sparkle testing
	//gDPSetAlphaCompare((*ppDLP)++, G_AC_NONE);
}

#ifdef PLATFORM_PORT
#if !defined(PLATFORM_3DS)
static void turokSectReport(void)
{
	fprintf(stderr, "[sectfast] calls=%u hit=%u (staged %u) miss=%u cap=%u mismatch=%u\n",
			s_sec_n[0], s_sec_n[1], s_sec_n[3], s_sec_n[5], s_sec_n[2], s_sec_n[4]);
}
#endif

void CGeometry__DrawSection(CGeometry *pThis, Gfx **ppDLP, CIndexedSet *pisSection, CCartCache *pCache, BOOL Inter, BOOL Better, int nFrame)
{
	extern int g_turok_tex_anim_frame;
	static int		s_on = -1;
	CGameSection	*g;
	SecSlot			*s;
	uint32_t		k0, k1, i, now;
	int32_t			fe;
	int				idx;
#if !defined(PLATFORM_3DS)
	uint32_t		n0 = 0, trk[5], trkNow[5];
	uint64_t		h = 0;
	int				checking = 0, acIn = 0;
#endif

	if (s_on < 0)
		s_on = ((g_turok_native & TGFX_SEAM_S2) && tgfx_native_seam_supported(TGFX_SEAM_S2) && !turokMatCensusEnabled()) ? 1 : 0;
	if (!s_on || fx_mode != FXMODE_NONE)
	{
		CGeometry__DrawSectionSlow(pThis, ppDLP, pisSection, pCache, Inter, Better, nFrame);
		return;
	}
	if (!s_sec_pool)
	{
		s_sec_pool = (SecSlot *) calloc(SEC_SLOTS, sizeof *s_sec_pool);
#if !defined(PLATFORM_3DS)
		{
			const char *e = turokEnv(TENV_SECT_CHECK);
			s_sec_mode = e ? atoi(e) : 0;
			if (s_sec_mode)
				atexit(turokSectReport);
		}
#endif
		if (!s_sec_pool)
		{
			CGeometry__DrawSectionSlow(pThis, ppDLP, pisSection, pCache, Inter, Better, nFrame);
			return;
		}
	}

	g = (CGameSection *) CIndexedSet__GetBlock(pisSection, 0);
	k0 = GetApp()->m_dwCheatFlags & SEC_CHEATS;
	k1 = (GetApp()->m_Mode == MODE_GAME ? 1u : 0u) | (CTurokMovement.SpiritualTime > 0 ? 2u : 0u)
		| (Inter ? 4u : 0u) | (Better ? 8u : 0u) | (draw_transparent_geometry ? 16u : 0u)
		| (draw_intersect_geometry ? 32u : 0u) | (s_dl_ac_thresh ? 64u : 0u) | (nFrame < 0 ? 128u : 0u);
	fe = (nFrame < 0) ? g_turok_tex_anim_frame : nFrame;
	SEC_COUNT(0);

	i = g->m_tgfxFast;
	if (i)
	{
		s = &s_sec_pool[i - 1];
		if (s->owner == g && s->k0 == k0 && s->k1 == k1 && (!s->multi || s->frame == fe))
		{
#if !defined(PLATFORM_3DS)
			if (s_sec_mode == 1)
			{	/* check: replay, remember what it staged and left behind, drop it, run the slow path */
				n0 = tgfx_native_staged_count();
				acIn = s_dl_ac_thresh;
				idx = turokSectReplay(g, s);
				if (idx >= 0)
				{
					h = tgfx_native_stagehash_since(n0);
					turokRetTrackers(trk);
					trk[0] ^= (uint32_t) s_dl_ac_thresh * 0x9E3779B1u;
					tgfx_native_staged_rewind(n0);
					s_dl_ac_thresh = acIn;
					checking = 1;
					SEC_COUNT(1);
				}
				goto slow;
			}
#endif
			idx = turokSectReplay(g, s);
			if (idx >= 0)
			{
				SEC_COUNT(1);
				if (s->kind == 1)
					SEC_COUNT(3);
				if (s_ret)
				{
					s_ret->entered++;
					if (idx)
						turokRetainSect(g, s->textured, (nFrame < 0) && s->multi, (uint32_t) idx, s->gf);
				}
				s->last_frame = tgfx_native_frame_no();
				return;
			}
		}
		SEC_COUNT(5);
	}
	else
		SEC_COUNT(5);
#if !defined(PLATFORM_3DS)
slow:
#endif
	s_sec_note.kind = 0;
	CGeometry__DrawSectionSlow(pThis, ppDLP, pisSection, pCache, Inter, Better, nFrame);
#if !defined(PLATFORM_3DS)
	if (checking)
	{
		turokRetTrackers(trkNow);
		trkNow[0] ^= (uint32_t) s_dl_ac_thresh * 0x9E3779B1u;
		if (tgfx_native_stagehash_since(n0) != h || memcmp(trk, trkNow, sizeof trk))
		{
			if (s_sec_n[4]++ < 8)
				fprintf(stderr, "[sectfast] MISMATCH f=%u records %s trackers %s kind=%d\n", tgfx_native_frame_no(),
						tgfx_native_stagehash_since(n0) != h ? "differ" : "equal",
						memcmp(trk, trkNow, sizeof trk) ? "differ" : "equal", (int) s_sec_note.kind);
		}
	}
	if ((s_sec_mode == 2 || s_sec_mode == 1) && (s_sec_n[0] & 4095) == 4095)
		turokSectReport();
#endif
	if (!s_sec_note.kind || fx_mode != FXMODE_NONE || (s_sec_note.textured && !g->m_TextureLoader.m_pceTextureSet))
		return;

	/* capture */
	i = g->m_tgfxFast;
	now = tgfx_native_frame_no();
	if (i && s_sec_pool[i - 1].owner == g)
		s = &s_sec_pool[i - 1];
	else
	{
		uint32_t n;
		for (n = 0; n < SEC_SLOTS; n++)
		{
			s = &s_sec_pool[(s_sec_next + n) & (SEC_SLOTS - 1)];
			if (!s->owner || s->last_frame + 2 < now)
				break;
		}
		if (n == SEC_SLOTS)
			s = &s_sec_pool[s_sec_next & (SEC_SLOTS - 1)];
		s_sec_next = (uint32_t) (s - s_sec_pool) + 1;
	}
	*s = s_sec_note;
	s->owner = g;
	s->k0 = k0;
	s->k1 = k1;
	s->frame = fe;
	s->ce = g->m_TextureLoader.m_pceTextureSet;
	s->ce_addr = s->textured ? s->ce->m_rpAddress : NULL;
	s->last_frame = now;
	turokSectTrackers(s);
	g->m_tgfxFast = (DWORD) (s - s_sec_pool) + 1;
	SEC_COUNT(2);
}
#endif /* PLATFORM_PORT: SECTION-FAST wrapper */

#ifdef PLATFORM_PORT
/* ============================================================================
 * GBI-free S7 — the native blob shadow (docs/gbi-free/findings/s7-shadow-decal-seam.md).
 *
 * CGeometry__DrawShadow is the CHEAPEST seam in the table: everything it draws is a constant.
 *   - geometry: `shadow_vtxs`, a 2x2 quad written ONCE by CEngineApp__SetupShadowVtxs
 *     (tengine.c:752) — a stock 16-byte Vtx, i.e. exactly TGfxVtxN64's layout, host-order
 *     integers the game itself wrote (no ORDERBYTES involved);
 *   - texture: `shadow_texture`, a 16x16 I8 falloff (shadowt.h), imported by Fast3D as
 *     `dest[0..3] = intensity` (gfx_pc.cpp import_texture_i8:1090) so it decodes to RGBA32
 *     here the same way the S2 seam decodes cart textures;
 *   - material: combine `G_CC_ROB_BLACK_PRIMALPHA` + `G_RM_FOG_SHADE_A` with
 *     ZB_CLD_SURF2 (opaque blob) or ZB_XLU_DECAL2 (decal), i.e. fixed mode ids 34 / 23 / 24;
 *   - and one matrix, which the marker protocol already carries (the interpreter's LIVE MP at
 *     the marker, after the gSPMatrix LOAD right above it).
 * So S7 needs NO dynamic transport: it stages one STATIC mesh (built once, content-hashed) and
 * emits the same TGFX_NATIVE_TAG marker S2 uses. The state half of the display list is still
 * EMITTED (shadow_state_dl, dlists.c) so the interpreter/Fast3D state this draw leaves behind is
 * identical to the GBI path's; only the vertex+triangle leaf is replaced.
 * ==========================================================================*/
#define TUROK_SHADOW_MESH_HASH	0x736861646f773031ULL	/* "shadow01" */
#define TUROK_SHADOW_TEX_HASH	0x736861646f773032ULL	/* "shadow02" */

static TGfxTex turokNativeShadowTex(void)
{
	static TGfxTex	s_tex;
	static int		s_tried;
	unsigned char	rgba[16 * 16 * 4];
	int			i;

	if (s_tex != TGFX_NULL || s_tried)
		return s_tex;

	for (i = 0; i < 16 * 16; i++)
	{
		unsigned char iv = shadow_texture[i];

		rgba[4*i + 0] = iv;
		rgba[4*i + 1] = iv;
		rgba[4*i + 2] = iv;
		rgba[4*i + 3] = iv;
	}

	s_tex = tgfx_tex_create(16, 16, TGFX_TF_RGBA32, rgba, TUROK_SHADOW_TEX_HASH);
	/* Only a successful create is one-shot. Setting s_tried before the attempt
	 * made one transient allocation/upload failure remove shadows for the
	 * whole session; a null result now retries on the next shadow draw. */
	s_tried = (s_tex != TGFX_NULL);
	return s_tex;
}

static TGfxMesh turokNativeShadowMesh(void)
{
	static TGfxMesh		s_mesh;
	static int		s_tried;
	static const uint16_t	idx[6] = { 0, 1, 2, 2, 3, 0 };  /* shadow_geom_dl's gsSP2Triangles order */

	if (s_mesh != TGFX_NULL || s_tried)
		return s_mesh;

	s_mesh = tgfx_mesh_create((const TGfxVtxN64 *) shadow_vtxs, 4, idx, 6, TUROK_SHADOW_MESH_HASH);
	/* As with the texture above: latch only success, so a transient linear
	 * allocation failure is retried instead of losing the shadow mesh. */
	s_tried = (s_mesh != TGFX_NULL);
	{
		/* One-shot handle print: lets a probe target just the shadow draw with
		 * TUROK_NATIVE_ONLYMESH / TUROK_NATIVE_SKIPMESH=<mesh> (see findings note). */
		extern char *getenv(const char *);
		extern int fprintf(void *, const char *, ...);
		extern void *stderr;

		if (getenv("TUROK_NATIVE_SHADOWLOG"))
			fprintf(stderr, "[shadow] handles mesh=%u tex=%u\n",
			        (unsigned) s_mesh, (unsigned) turokNativeShadowTex());
	}
	return s_mesh;
}

/* Stage one native shadow draw. Returns the 1-based replay index (0 = keep the GBI display list). */
static uint32_t turokNativeStageShadow(BOOL Decal, BYTE Alpha, const TGfxDrawState *st)
{
	TGfxMesh	mesh = turokNativeShadowMesh();
	TGfxTex		tex  = turokNativeShadowTex();
	TGfxMaterial	mat;

	if (mesh == TGFX_NULL || tex == TGFX_NULL)
		return 0;

	memset(&mat, 0, sizeof(mat));
	mat.key.combine = (uint16_t) TGFX_CC_BLACK_PRIMALPHA_PASS2;
	mat.key.render  = (uint16_t) (Decal ? TGFX_RM_FOG_SHADE_A_ZB_XLU_DECAL
	                                    : TGFX_RM_FOG_SHADE_A_ZB_CLD_SURF);
	/* The blob is a world-space decal: it takes the frame's fog (the DL sets G_FOG and its render
	 * mode folds fog into the colour, gfx_pc.cpp:1858) and it CLAMPs on both axes
	 * (gDPLoadTextureBlock's G_TX_CLAMP), which also keeps the half-texel sampling bias from
	 * bleeding the opposite edge. ★ Fog is KEPT because it is what the interpreter does — and it is
	 * why the blob is nearly invisible on BOTH paths where the fog factor is high: the shadow's rgb
	 * is black, so mix(black, fogColour, f) lands on the fogged backdrop and the 0.59-alpha blend
	 * then differs from the ground by <=8 LSB (measured, see findings/s7-shadow-decal-seam.md).
	 * Dropping TGFX_MF_FOG makes the blob visually POP (max_delta 25 vs the no-shadow reference)
	 * but then it no longer matches the interpreter at all (11.5k px differ): that is an ART
	 * question about the fogged look, not a seam-parity one. */
	mat.key.flags   = TGFX_MF_FOG | TGFX_MF_CLAMP_S | TGFX_MF_CLAMP_T;
	mat.tex         = tex;
	mat.prim[0] = mat.prim[1] = mat.prim[2] = 255;
	mat.prim[3] = Alpha;
	/* gsSPTexture(0x8000, 0x8000) == Fast3D's texture_scaling_factor 0.5; the quad's texcoords are
	 * 10.5 fixed (0..32*32) over a 16x16 texture, so the same normalisation
	 * turokMaterialFromSection() uses applies: factor/65536 / 32 / width. */
	mat.tex_scale_s = (0x8000 / 65536.0f) / 32.0f / 16.0f;
	mat.tex_scale_t = mat.tex_scale_s;
	mat.tex_q_s = mat.tex_q_t = (float) (0x8000 / 65536.0f);

	return tgfx_native_stage_state(mesh, &mat, st);
}

/* Census (TUROK_NATIVE_SHADOWLOG=1): count native vs GBI shadows per frame, so "S7 is on" is
 * measured rather than assumed (the same instrument shape as S6's SKYLOG / S1's MULTIPARTLOG;
 * the old S1 MORPHLOG census was folded into MULTIPARTLOG in iter 35). */
static void turokShadowCensus(int native)
{
	extern char *getenv(const char *);
	extern int fprintf(void *, const char *, ...);
	extern void *stderr;
	static int		s_on = -1;
	static unsigned long	s_native, s_gbi;
	static unsigned		s_frame = 0xffffffffu;
	unsigned		frame = (unsigned) game_frame_number;

	if (s_on < 0)
		s_on = getenv("TUROK_NATIVE_SHADOWLOG") ? 1 : 0;
	if (!s_on)
		return;

	if (frame != s_frame)
	{
		if (s_frame != 0xffffffffu && (s_native | s_gbi))
			fprintf(stderr, "[shadow] frame=%u native=%lu gbi=%lu\n", s_frame, s_native, s_gbi);
		s_native = s_gbi = 0;
		s_frame = frame;
	}
	if (native) s_native++; else s_gbi++;
}
#endif /* PLATFORM_PORT */

void CGeometry__DrawShadow(Gfx **ppDLP, Mtx *pmShadow, BOOL Decal, BYTE Alpha)
{

  	TUROK_MATRIX(ppDLP, pmShadow, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);

#ifdef PLATFORM_PORT
	{
		uint32_t	idx = 0;

		if ((g_turok_native & TGFX_SEAM_S7) && tgfx_native_seam_supported(TGFX_SEAM_S7))
		{
			/* ★ S7 STATE HALF (dlists.c shadow_state_dl / decal_shadow_state_dl). At
			 * TUROK_GBI_DL=1 this function emitted the state block as a display list, so
			 * the walk fed the native state copies and the staged record carried the
			 * shadow's OWN depth state (DECAL -> ZMODE_DEC, no depth write). e718ccc
			 * stripped that emit along with the =1 branches, so the shadow's explicit
			 * state is built below from the SAME ops: earlier captures took the PREVIOUS
			 * draw's state (ZMODE_INTER, depth writes ON), and the decal z-fought the
			 * ground it lies on (measured: 9 px / max delta 8 LSB for the whole shadow
			 * pass). The walk emits below also keep the inherited funnel mirrors exact.
			 * The native material still carries combine/texture/PRIM. */
			turokEmitClearGeometryMode(ppDLP, G_LIGHTING | G_CULL_BACK | G_TEXTURE_GEN);
			turokEmitSetGeometryMode(ppDLP, G_SHADE | G_SHADING_SMOOTH | G_FOG);
			turokEmitRenderMode(ppDLP, G_RM_FOG_SHADE_A,
			                    Decal ? G_RM_ZB_XLU_DECAL2 : G_RM_ZB_CLD_SURF2);

			/* T2: the shadow owns its state. The frame supplies fog/aspect/cycle/Z-source;
			 * the render mode emitted just above supplies ZMODE/compare/write and fog blend.
			 * gf=1 mirrors the shadow's OWN feed above, which sets G_FOG UNCONDITIONALLY —
			 * deliberately NOT gated on g_cfg_fog (that gate only wraps tengine's frame fog
			 * block), so with `fog 0` both arms still say gf=1 and the fmul/foff factor is 0.
			 * (Adversarial-review MAJOR-3 judged this a divergence; it is not — verified.) */
			{
				TGfxDrawState	ds = *tgfx_drawstate_get_frame();
				tgfx_drawstate_apply_rendermode(&ds, s_native_staged_rm);
				ds.gf = 1;   /* G_FOG set above */
				idx = turokNativeStageShadow(Decal, Alpha, &ds);
			}
		}

		turokShadowCensus(idx != 0);

		if (idx != 0)
		{
			/* The marker replays the static quad mesh with the interpreter's live MP
			 * (= this shadow's matrix); the state half above already built this shadow's
			 * explicit state. */

			CGeometry__ResetDrawModes();
			CTextureLoader__InvalidateTextureCache();
			return;
		}
	}
#endif


	CGeometry__ResetDrawModes();
	CTextureLoader__InvalidateTextureCache();
}

void CGeometry__RequestBlock(CGeometry *pThis, CCartCache *pCache,
	  						 		  ROMAddress *rpGeometryAddress, DWORD GeometrySize,
									  CCacheEntry *pceTextureSetsIndex)
{
	// necessary for decompressing sections
	pThis->m_pceTextureSetsIndex = pceTextureSetsIndex;

	// make sure current version is used
	pThis->m_pceGeometry = NULL;

	// request geometry data (will be decompressed)
	CCartCache__RequestBlock(pCache,
									 pThis, (pfnCACHENOTIFY) CGeometry__Decompress, NULL,
									 &pThis->m_pceGeometry,
                            rpGeometryAddress, GeometrySize,
                            "Object Geometry");
}

//#define PRINT_VTX_LOADS
#define BOUNDS_CHECK_THRESHOLD	24
//#define BOUNDS_CHECK_THRESHOLD	16

#ifdef PLATFORM_PORT
/* --------------------------------------------------------------------------
 * GBI-free S1: build a native HAL mesh (TGfxMesh) from the decoded polystream.
 *
 * The section's triangles are synthesized as gSPVertex + gSP1/2Triangle: each
 * facet's three 5-bit vertex fields index the RSP's 32-entry VERTEX CACHE, and
 * the cache is loaded in half-reloads (gSPVertex places each new chunk at slot
 * 0 or 16, RETAINING the other half). So a facet field is a *cache slot* whose
 * absolute vertex depends on the load history -- NOT `base + field` (the naive
 * absolute reading mis-indexes every multi-load section). We reproduce the exact
 * load loop and keep slot->absolute. Verified on all 3670 retail sections: 0
 * uninitialised slots, 0 out-of-range vertices (tools/ probes, see
 * docs/gbi-free/findings/polystream-vertex-cache-slot-map.md).
 *
 * Only called under `g_turok_native & TGFX_SEAM_S1`; the caller still builds the
 * Gfx display list (Phase 5 removes it), so Fast3D fallback stays live. Content-
 * hash dedup makes a cart-cache re-decompress reuse the already-created mesh — EXCEPT
 * multi-part nodes, whose hash is salted per section (see the iter-35 note at the
 * build site): those are private/dynamic and are rebuilt on a cache relocation.
 * -------------------------------------------------------------------------- */
static uint64_t turokNativeHash(const void *a, size_t na, const void *b, size_t nb)
{
	const unsigned char	*p;
	uint64_t		h = 1469598103934665603ULL;	/* FNV-1a 64 */
	size_t		i;

	p = (const unsigned char *) a;
	for (i = 0; i < na; i++) { h ^= p[i]; h *= 1099511628211ULL; }
	p = (const unsigned char *) b;
	for (i = 0; i < nb; i++) { h ^= p[i]; h *= 1099511628211ULL; }
	return h;
}

/* Multi-part-node fix A/B lever (default ON). TUROK_NATIVE_MORPHFIX=0 restores the pre-fix
 * behavior — every nParts>=3 node left unmapped and no morph re-upload — so the exact geometry
 * the fix adds can be measured against an otherwise identical native frame. */
static int turokNativeMorphFixEnabled(void)
{
	static int s = -1;
	if (s < 0) {
		extern char *getenv(const char*);
		const char *v = getenv("TUROK_NATIVE_MORPHFIX");
		s = (v && v[0] == '0' && v[1] == '\0') ? 0 : 1;
	}
	return s;
}

static int turokNativeMultiPartLog(void)
{
	static int s = -1;
	if (s < 0) {
		extern char *getenv(const char*);
		const char *v = getenv("TUROK_NATIVE_MULTIPARTLOG");
		/* Same convention as TUROK_NATIVE_MORPHFIX: "0" disables, unset is off. */
		s = (v && !(v[0] == '0' && v[1] == '\0')) ? 1 : 0;
	}
	return s;
}

static TGfxMesh turokNativeBuildSectionMesh(WORD *facets, int nFacets, Vtx *newVertices, int nVertices,
							 uint16_t *prebuiltIdx, int prebuiltNI, uint64_t bakeKey, uint64_t hashSalt)
{
	int			slot[VERTEX_CACHE_SIZE];
	int			nVertexLoads, cVertexLoad, cVertex, cFacet, i, k;
	uint16_t	*idx;
	TGfxMesh	mesh;
	uint64_t	hash;
	BOOL		bBuilt;

	if (nVertices <= 0 || nFacets <= 0)
		return TGFX_NULL;

	/* Phase 5b: on a bake hit the index list is already built (and re-validated by the caller),
	 * so the slot-map walk below is skipped. The CONTENT hash is still computed over the final
	 * vertices + indices, so the re-decompress dedup keeps working identically on both paths. */
	bBuilt = FALSE;
	if (prebuiltIdx && prebuiltNI == nFacets * 3)
	{
		idx = prebuiltIdx;
		k = prebuiltNI;
	}
	else
	{
		if (nVertices <= VERTEX_CACHE_SIZE)
			nVertexLoads = 1;
		else
		{
			nVertexLoads = 1 + ((nVertices - VERTEX_CACHE_SIZE) / (VERTEX_CACHE_SIZE/2));
			if ((nVertices - VERTEX_CACHE_SIZE) % (VERTEX_CACHE_SIZE/2))
				nVertexLoads++;
		}

		idx = (uint16_t*) malloc((size_t) nFacets * 3 * sizeof(uint16_t));
		if (!idx)
			return TGFX_NULL;
		bBuilt = TRUE;

		for (i = 0; i < VERTEX_CACHE_SIZE; i++)
			slot[i] = -1;

		cVertex = 0;
		cFacet = 0;
		k = 0;
		for (cVertexLoad = 0; cVertexLoad < nVertexLoads && cFacet < nFacets; cVertexLoad++)
		{
			int	count, base, v0;

			if (cVertexLoad == 0)
			{
				count = (nVertices < VERTEX_CACHE_SIZE) ? nVertices : VERTEX_CACHE_SIZE;
				base = 0;
				v0 = 0;
			}
			else
			{
				int rem = nVertices - cVertex;
				count = (rem < (VERTEX_CACHE_SIZE/2)) ? rem : (VERTEX_CACHE_SIZE/2);
				base = cVertex;
				v0 = (cVertexLoad & 1) ? 0 : (VERTEX_CACHE_SIZE/2);
			}
			for (i = 0; i < count; i++)
				slot[v0 + i] = base + i;
			cVertex += count;

			while (cFacet < nFacets)
			{
				WORD	poly = facets[cFacet++];
				int		a = slot[POLYSTREAM_GETVA(poly)];
				int		b = slot[POLYSTREAM_GETVB(poly)];
				int		c = slot[POLYSTREAM_GETVC(poly)];

				if (a >= 0 && b >= 0 && c >= 0 &&
				    a < nVertices && b < nVertices && c < nVertices)
				{
					idx[k++] = (uint16_t) a;
					idx[k++] = (uint16_t) b;
					idx[k++] = (uint16_t) c;
				}
				if (POLYSTREAM_ISLASTINRUN(poly))
					break;
			}
		}
	}

	/* Equality instrument: the FINAL (post-light-bake) vertex array + the index list, which is
	 * exactly the bake payload layout. The checker masks cn[0..2] because the PRELIT light bake
	 * overwrote them (the bake is deliberately unlit). */
	if (bakeKey)
		tgfx_bake_meshes_dump(bakeKey, newVertices, nVertices, idx, k);

	hash = turokNativeHash(newVertices, (size_t) nVertices * sizeof(Vtx),
	                       idx, (size_t) k * sizeof(uint16_t));
	/* Multi-part nodes get a per-section salt: a morph destination must never dedup onto a
	 * frame-source part's mesh, because CGeometry__Morph updates the destination in place. */
	if (hashSalt) { hash ^= hashSalt; if (!hash) hash = 1; }
	mesh = tgfx_mesh_create((const TGfxVtxN64*) newVertices, nVertices, idx, k, hash);

	if (bBuilt)
		free(idx);
	return mesh;
}

#endif /* PLATFORM_PORT */

void CGeometry__Decompress(CGeometry *pThis, CCacheEntry **ppceTarget)
{
	int				allocSize,
						dispListSize, verticesSize,
						cNode, nNodes,
						cPart, nParts,
						cSection, nSections,
						cVertex, nVertices,
						cVertexLoad, nVertexLoads,
						vertexCount,
						cFacet, nFacets, nFacetLoads, nThisFacetLoad,
						gameSectionSize,
						newSectionSize,
						offset,
						nodesOffset, nodeOffset,
						partsOffset, partOffset,
						sectionOffset;
	void				*pbGeometry,
						*pbGeometryInfo,
						*pbNodes, *pbNode,
						*pbChildNodeIndices,
						*pbPartIndices,
						*pbParts, *pbPart,
						*pbSection, *pbNewSection,
						*pbROMSection,
						*pbPStream,
						*pbVertices,
						*pbNewGeometry,
						*pbNewGeometryInfo,
						*pbNewNodes, *pbNewNode,
						*pbNewChildNodeIndices,
						*pbNewPartIndices,
						*pbNewParts, *pbNewPart,
						*pbDispList;
	CGameSection	*pbNewGameSection;
	CIndexedSet		isGeometry, isNewGeometry,
						isNodes, isNode,
						isParts, isPart,
						isSection, isNewSection,
						isNewPart, isNewParts,
						isNewNodes, isNewNode;
	CUnindexedSet	usVertices,
						usPStream;
	DWORD				childNodeIndicesSize,
						partIndicesSize,
						*pVertexCount;
	BYTE				*pBytes;
	Gfx 				*pDLP;
	Vtx				*vertices, *newVertices, *pVert, *boundsVertices;
	BYTE				*inBytes, *pOutPlace;
#ifdef PLATFORM_PORT
	uint16_t			*pbBakeIdx;		/* Phase 5b: baked index list for this section (NULL = build it) */
	uint64_t			nBakeKey;		/* its input-identity key (0 = no dump instrument) */
	int					nBakeNI;
#endif
	int				cBlock, cSize;
	BOOL				boundsCheck;
	int				dir[3], dot;
	WORD				*facets;
	short				minX, minY, minZ, maxX, maxY, maxZ;
	WORD				poly, nextPoly;
	BOOL				last;
#ifdef IG_DEBUG
	OSTime			startTime, endTime, diffTime;
#endif

	ASSERT(pThis->m_pceGeometry == *ppceTarget);
	ASSERT(BOUNDS_CHECK_THRESHOLD >= 1);

	if (!CCacheEntry__DecompressTemp(*ppceTarget))
		return;

	TRACE0("CGeometry: Starting geometry decompression...\r\n");
#ifdef IG_DEBUG
   startTime = osGetTime();
#endif

	// calculate allocation size
	allocSize = 0;

	// geometry
	pbGeometry = CCacheEntry__GetData(pThis->m_pceGeometry);
	CIndexedSet__ConstructFromRawData(&isGeometry, pbGeometry, FALSE);
	allocSize += IS_INDEX_SIZE(CART_GEOMETRY_nItems);

	// geometry info
	pbGeometryInfo = CIndexedSet__GetBlock(&isGeometry, CART_GEOMETRY_info);
	allocSize += FixAlignment(sizeof(CGameGeometryInfo), IS_ALIGNMENT);

	// nodes
	pbNodes = CIndexedSet__GetBlock(&isGeometry, CART_GEOMETRY_isNodes);
	CIndexedSet__ConstructFromRawData(&isNodes, pbNodes, FALSE);
	nNodes = CIndexedSet__GetBlockCount(&isNodes);
	allocSize += IS_INDEX_SIZE(nNodes);

	for (cNode=0; cNode<nNodes; cNode++)
	{
		// node
		pbNode = CIndexedSet__GetBlock(&isNodes, cNode);
		CIndexedSet__ConstructFromRawData(&isNode, pbNode, FALSE);
		allocSize += IS_INDEX_SIZE(CART_NODE_nItems);

		// child node indices
		pbChildNodeIndices = CIndexedSet__GetBlockAndSize(&isNode, CART_NODE_usChildNodeIndices, &childNodeIndicesSize);
		allocSize += childNodeIndicesSize;

		// part indices
		pbPartIndices = CIndexedSet__GetBlockAndSize(&isNode, CART_NODE_usPartIndices, &partIndicesSize);
		allocSize += partIndicesSize;

		// parts
		pbParts = CIndexedSet__GetBlock(&isNode, CART_NODE_isParts);
		CIndexedSet__ConstructFromRawData(&isParts, pbParts, FALSE);
		nParts = CIndexedSet__GetBlockCount(&isParts);
		allocSize += IS_INDEX_SIZE(nParts);

		for (cPart=0; cPart<nParts; cPart++)
		{
			// part
			pbPart = CIndexedSet__GetBlock(&isParts, cPart);
			CIndexedSet__ConstructFromRawData(&isPart, pbPart, FALSE);
			nSections = CIndexedSet__GetBlockCount(&isPart);
			allocSize += IS_INDEX_SIZE(nSections);

			for (cSection=0; cSection<nSections; cSection++)
			{
				// section
				pbSection = CIndexedSet__GetBlock(&isPart, cSection);
				CIndexedSet__ConstructFromRawData(&isSection, pbSection, FALSE);
				allocSize += IS_INDEX_SIZE(2);

				// poly stream
				pbPStream = CIndexedSet__GetBlock(&isSection, CART_SECTION_usPStream);
				CUnindexedSet__ConstructFromRawData(&usPStream, pbPStream, FALSE);
				nFacets = CUnindexedSet__GetBlockCount(&usPStream);
				facets = (WORD*) CUnindexedSet__GetBasePtr(&usPStream);
#ifdef PLATFORM_PORT
				/* PORT: poly-stream facets are big-endian packed 16-bit WORDs (vtx indices bits 0/5/10,
				 * LASTINRUN bit 15). Swap ONCE here in the size pass; the build pass shares this blob.
				 * CGeometry__Decompress is a one-time decompress callback, so no re-entry double-swap. */
				{ int _f; for (_f = 0; _f < nFacets; _f++) facets[_f] = ORDERBYTES(facets[_f]); }
#endif

				// vertices
				pbVertices = CIndexedSet__GetBlock(&isSection, CART_SECTION_usVertices);
				CUnindexedSet__ConstructFromRawData(&usVertices, pbVertices, FALSE);
				nVertices = CUnindexedSet__GetBlockCount(&usVertices);

				TRACE2("CGeometry: nVertices:%u, nFacets:%u\r\n", nVertices, nFacets);

				// gameSection struct
				gameSectionSize = FixAlignment(sizeof(CGameSection), IS_ALIGNMENT);
				allocSize += gameSectionSize;

				// number of vertex loads required
				if (nVertices == 0)
				{
					nVertexLoads = 0;
				}
				else if (nVertices <= VERTEX_CACHE_SIZE)
				{
					nVertexLoads = 1;
				}
				else
				{
					nVertexLoads = 1 + ((nVertices - VERTEX_CACHE_SIZE) / (VERTEX_CACHE_SIZE/2));

					if ((nVertices - VERTEX_CACHE_SIZE) % (VERTEX_CACHE_SIZE/2))
						nVertexLoads++;
				}

				// number of polygon draw commands required
				nFacetLoads = nThisFacetLoad = 0;
				for (cFacet=0; cFacet<nFacets; cFacet++)
				{
					if (nThisFacetLoad)
					{
						nThisFacetLoad = 0;
						nFacetLoads++;
					}
					else
					{
						if (POLYSTREAM_ISLASTINRUN(facets[cFacet]))
							nFacetLoads++;
						else
							nThisFacetLoad++;
					}
				}

				dispListSize = (nVertexLoads + nFacetLoads + 1)*sizeof(Gfx);
				verticesSize = nVertices*sizeof(Vtx);

				// bounds check
				boundsCheck = (nNodes && (nVertices > BOUNDS_CHECK_THRESHOLD));
				if (boundsCheck)
				{
					dispListSize += 2*sizeof(Gfx);
					verticesSize += 8*sizeof(Vtx);
				}

				newSectionSize = 8 + dispListSize + verticesSize;
				newSectionSize = FixAlignment(newSectionSize, IS_ALIGNMENT);

				allocSize += newSectionSize;

				CIndexedSet__Destruct(&isSection);
				CUnindexedSet__Destruct(&usPStream);
				CUnindexedSet__Destruct(&usVertices);
			}

			CIndexedSet__Destruct(&isPart);
		}

		CIndexedSet__Destruct(&isParts);
		CIndexedSet__Destruct(&isNode);
	}

	// allocate block for decompressed data
	pBytes = CCacheEntry__AllocDataForReplacement(pThis->m_pceGeometry, allocSize);
	if (pBytes)
	{
		// for debugging
		//memset(pBytes, 0xcd, allocSize);

		// isNewGeometry
		pbNewGeometry = pBytes;
		CIndexedSet__ConstructFromRawData(&isNewGeometry, pbNewGeometry, FALSE);

		// isNewGeometry index
		offset = IS_INDEX_SIZE(CART_GEOMETRY_nItems);
		CIndexedSet__SetBlockCount(&isNewGeometry, 0);
		CIndexedSet__SetNextOffset(&isNewGeometry, offset);

		// scaler
		pbNewGeometryInfo = pBytes + offset;
		CGameGeometryInfo__TakeFromROMGeometryInfo((CGameGeometryInfo*) pbNewGeometryInfo, (CROMGeometryInfo*) pbGeometryInfo);

		offset += FixAlignment(sizeof(CGameGeometryInfo), IS_ALIGNMENT);
		CIndexedSet__SetBlockCount(&isNewGeometry, 1);
		CIndexedSet__SetNextOffset(&isNewGeometry, offset);

		// isNewNodes
		pbNewNodes = pBytes + offset;
		CIndexedSet__ConstructFromRawData(&isNewNodes, pbNewNodes, FALSE);

		// isNewNodes index
		nodesOffset = IS_INDEX_SIZE(nNodes);
		CIndexedSet__SetBlockCount(&isNewNodes, 0);
		CIndexedSet__SetNextOffset(&isNewNodes, nodesOffset);

		for (cNode=0; cNode<nNodes; cNode++)
		{
			// isNode
			pbNode = CIndexedSet__GetBlock(&isNodes, cNode);
			CIndexedSet__ConstructFromRawData(&isNode, pbNode, FALSE);

			// isNewNode
			pbNewNode = pBytes + offset + nodesOffset;
			CIndexedSet__ConstructFromRawData(&isNewNode, pbNewNode, FALSE);

			// isNewNode index
			nodeOffset = IS_INDEX_SIZE(CART_NODE_nItems);
			CIndexedSet__SetBlockCount(&isNewNode, 0);
			CIndexedSet__SetNextOffset(&isNewNode, nodeOffset);

			// usChildNodeIndices
			pbChildNodeIndices = CIndexedSet__GetBlockAndSize(&isNode, CART_NODE_usChildNodeIndices, &childNodeIndicesSize);

			// usNewChildNodeIndices
			pbNewChildNodeIndices = pBytes + offset + nodesOffset + nodeOffset;
			memcpy(pbNewChildNodeIndices, pbChildNodeIndices, childNodeIndicesSize);
#ifdef PLATFORM_PORT
			/* PORT: DWORD child-node indices are big-endian; DoDraw recurses with them as nNode.
			 * Swap the DATA only (skip the US header — swapping it corrupts the block-count). */
			{ CUnindexedSet _us; int _n,_i; DWORD *_d; CUnindexedSet__ConstructFromRawData(&_us,pbNewChildNodeIndices,FALSE);
			  _n=CUnindexedSet__GetBlockCount(&_us); _d=(DWORD*)CUnindexedSet__GetBasePtr(&_us);
			  for(_i=0;_i<_n;_i++) _d[_i]=ORDERBYTES(_d[_i]); }
#endif

			nodeOffset += childNodeIndicesSize;
			CIndexedSet__SetBlockCount(&isNewNode, 1);
			CIndexedSet__SetNextOffset(&isNewNode, nodeOffset);

			// usPartIndices
			pbPartIndices = CIndexedSet__GetBlockAndSize(&isNode, CART_NODE_usPartIndices, &partIndicesSize);

			// usNewChildNodeIndices
			pbNewPartIndices = pBytes + offset + nodesOffset + nodeOffset;
			memcpy(pbNewPartIndices, pbPartIndices, partIndicesSize);
#ifdef PLATFORM_PORT
			/* PORT: DWORD part indices are big-endian (DrawPart partIndices[...]). Swap DATA only. */
			{ CUnindexedSet _us; int _n,_i; DWORD *_d; CUnindexedSet__ConstructFromRawData(&_us,pbNewPartIndices,FALSE);
			  _n=CUnindexedSet__GetBlockCount(&_us); _d=(DWORD*)CUnindexedSet__GetBasePtr(&_us);
			  for(_i=0;_i<_n;_i++) _d[_i]=ORDERBYTES(_d[_i]); }
#endif

			nodeOffset += partIndicesSize;
			CIndexedSet__SetBlockCount(&isNewNode, 2);
			CIndexedSet__SetNextOffset(&isNewNode, nodeOffset);

			// isParts
			pbParts = CIndexedSet__GetBlock(&isNode, CART_NODE_isParts);
			CIndexedSet__ConstructFromRawData(&isParts, pbParts, FALSE);
			nParts = CIndexedSet__GetBlockCount(&isParts);

			// isNewParts
			pbNewParts = pBytes + offset + nodesOffset + nodeOffset;
			CIndexedSet__ConstructFromRawData(&isNewParts, pbNewParts, FALSE);

			// isNewParts index
			partsOffset = IS_INDEX_SIZE(nParts);
			CIndexedSet__SetBlockCount(&isNewParts, 0);
			CIndexedSet__SetNextOffset(&isNewParts, partsOffset);

			for (cPart=0; cPart<nParts; cPart++)
			{
				// isPart
				pbPart = CIndexedSet__GetBlock(&isParts, cPart);
				CIndexedSet__ConstructFromRawData(&isPart, pbPart, FALSE);
				nSections = CIndexedSet__GetBlockCount(&isPart);

				// isNewPart
				pbNewPart = pBytes + offset + nodesOffset + nodeOffset + partsOffset;
				CIndexedSet__ConstructFromRawData(&isNewPart, pbNewPart, FALSE);

				// isNewPart index
				partOffset = IS_INDEX_SIZE(nSections);
				CIndexedSet__SetBlockCount(&isNewPart, 0);
				CIndexedSet__SetNextOffset(&isNewPart, partOffset);

				for (cSection=0; cSection<nSections; cSection++)
				{
					// isSection
					pbSection = CIndexedSet__GetBlock(&isPart, cSection);
					CIndexedSet__ConstructFromRawData(&isSection, pbSection, FALSE);

					// isNewSection
					pbNewSection = pBytes + offset + nodesOffset + nodeOffset + partsOffset + partOffset;
					CIndexedSet__ConstructFromRawData(&isNewSection, pbNewSection, FALSE);

					// isNewSection index
					sectionOffset = IS_INDEX_SIZE(2);
					CIndexedSet__SetBlockCount(&isNewSection, 0);
					CIndexedSet__SetNextOffset(&isNewSection, sectionOffset);

					// romSection
               pbROMSection = CIndexedSet__GetBlock(&isSection, CART_SECTION_section);

               // newGameSection
               pbNewGameSection = (CGameSection*) (pBytes + offset + nodesOffset + nodeOffset + partsOffset + partOffset + sectionOffset);

               CGameSection__TakeFromRomSection(pbNewGameSection, pbROMSection,
																pThis->m_pceTextureSetsIndex);
#ifdef PLATFORM_PORT
				pbNewGameSection->m_tgfxMesh = (DWORD) TGFX_NULL;	/* set below once the mesh is built */
				pbNewGameSection->m_tgfxFast = 0;
#endif

					gameSectionSize = FixAlignment(sizeof(CGameSection), IS_ALIGNMENT);
         		sectionOffset += gameSectionSize;
         		CIndexedSet__SetBlockCount(&isNewSection, 1);
         		CIndexedSet__SetNextOffset(&isNewSection, sectionOffset);

					// poly stream
					pbPStream = CIndexedSet__GetBlock(&isSection, CART_SECTION_usPStream);
					CUnindexedSet__ConstructFromRawData(&usPStream, pbPStream, FALSE);
					nFacets = CUnindexedSet__GetBlockCount(&usPStream);
					facets = (WORD*) CUnindexedSet__GetBasePtr(&usPStream);

					// vertices
					pbVertices = CIndexedSet__GetBlock(&isSection, CART_SECTION_usVertices);
					CUnindexedSet__ConstructFromRawData(&usVertices, pbVertices, FALSE);
					nVertices = CUnindexedSet__GetBlockCount(&usVertices);
					vertices = (Vtx*) CUnindexedSet__GetBasePtr(&usVertices);

					// number of vertex loads required
					if (nVertices == 0)
					{
						nVertexLoads = 0;
					}
					else if (nVertices <= VERTEX_CACHE_SIZE)
					{
						nVertexLoads = 1;
					}
					else
					{
						nVertexLoads = 1 + ((nVertices - VERTEX_CACHE_SIZE) / (VERTEX_CACHE_SIZE/2));

						if ((nVertices - VERTEX_CACHE_SIZE) % (VERTEX_CACHE_SIZE/2))
							nVertexLoads++;
					}

					// number of polygon draw commands required
					nFacetLoads = nThisFacetLoad = 0;
					for (cFacet=0; cFacet<nFacets; cFacet++)
					{
						if (nThisFacetLoad)
						{
							nFacetLoads++;
							nThisFacetLoad = 0;
						}
						else
						{
							if (POLYSTREAM_ISLASTINRUN(facets[cFacet]))
								nFacetLoads++;
							else
								nThisFacetLoad++;
						}
					}

   				dispListSize = (nVertexLoads + nFacetLoads + 1)*sizeof(Gfx);
   				verticesSize = nVertices*sizeof(Vtx);

					// bounds check
					boundsCheck = (nNodes && (nVertices > BOUNDS_CHECK_THRESHOLD));
					if (boundsCheck)
					{
						dispListSize += 2*sizeof(Gfx);
						verticesSize += 8*sizeof(Vtx);
					}

   				newSectionSize = 8 + dispListSize + verticesSize;
   				newSectionSize = FixAlignment(newSectionSize, IS_ALIGNMENT);

   				// vertex count
					pVertexCount = (DWORD*) (pBytes + offset + nodesOffset + nodeOffset + partsOffset + partOffset + sectionOffset);
					*pVertexCount = nVertices;

					// display list
               pbDispList = ((BYTE*)pVertexCount) + 8;

   				// new vertices
   				newVertices = (Vtx*) (((BYTE*)pbDispList) + dispListSize);
					// bounds check
					if (boundsCheck)
					{
						boundsVertices = newVertices;
						newVertices += 8;
					}

					// vertex address
					pVertexCount++;
					*pVertexCount = (DWORD) newVertices;

					// deinterleave and copy outside of CUnindexedSet
#ifdef PLATFORM_PORT
					/* Phase 5b mesh bake: try the offline payload BEFORE the transpose. A hit copies the
					 * already-transposed, already-swapped, UNLIT vertex array into `newVertices` and the
					 * index list into pbBakeIdx, skipping the byte-plane transpose + 6*n swaps below and
					 * the slot-map build inside turokNativeBuildSectionMesh. The load-time light bake
					 * still runs, so per-instance version rotation / level light / purdycolors are
					 * unaffected (findings/phase5b-the-mesh-blob-keeps-shade-at-load-time.md).
					 * The key covers the RAW cart vertex block + the (already ORDERBYTES'd) facet words
					 * — the only two inputs both sides hold before the decode. A key match whose shape
					 * disagrees (nv or 3*nFacets) is refused, never rendered: the bake must never change
					 * how many triangles a section has. */
					pbBakeIdx = NULL;
					nBakeNI = 0;
					nBakeKey = 0;
					{
						static int s_bakeWanted = -1;

						if (g_turok_native & TGFX_SEAM_S1)
						{
							if (s_bakeWanted < 0)
							{
								const char *env = getenv("TUROK_BAKE_MESH");
								extern int g_cfg_bake_mesh;
								int want = env ? (env[0] != '0') : (g_cfg_bake_mesh != 0);

								if (want) tgfx_bake_meshes_open(NULL);
								s_bakeWanted = tgfx_bake_meshes_active() ? 1 : 0;
								if (s_bakeWanted) fprintf(stderr, "[meshbake] mesh bake lookup ON\n");
							}
							nBakeKey = tgfx_bake_meshes_key(nVertices, nFacets, vertices, facets);
							if (s_bakeWanted)
							{
								int nvBaked = 0;

								pbBakeIdx = (uint16_t*) malloc((size_t) nFacets * 3 * sizeof(uint16_t));
								if (pbBakeIdx &&
								    tgfx_bake_meshes_read(nBakeKey, newVertices, nVertices*sizeof(Vtx),
								                          pbBakeIdx, nFacets*3*(int)sizeof(uint16_t),
								                          &nvBaked, &nBakeNI) &&
								    nvBaked == nVertices && nBakeNI == nFacets*3)
									;	/* hit: verts + indices are in place */
								else
								{
									if (pbBakeIdx) free(pbBakeIdx);
									pbBakeIdx = NULL;
									nBakeNI = 0;
								}
							}
						}
					}
					if (!pbBakeIdx)
#endif
					{
					pOutPlace = (BYTE*) newVertices;
					inBytes = (BYTE*) vertices;
					for (cBlock=0; cBlock<nVertices; cBlock++)
					{
						for (cSize=0; cSize<sizeof(Vtx); cSize++)
						{
							*pOutPlace = inBytes[cSize*nVertices + cBlock];
							pOutPlace++;
						}
					}
					}
#ifdef PLATFORM_PORT
					/* PORT: the de-interleave is a pure byte-plane transpose (no byte swap). Each Vtx's
					 * six 16-bit fields (ob[0..2] pos, flag, tc[0..1]) are big-endian — swap them. The
					 * cn[4]/n[3]/a fields are single BYTEs (shared union tail) and stay raw.
					 * A bake hit already carries host-order s16 fields, so it skips this too. */
					if (!pbBakeIdx)
					for (cBlock=0; cBlock<nVertices; cBlock++)
					{
						Vtx *vt = &newVertices[cBlock];
						vt->v.ob[0]=ORDERBYTES(vt->v.ob[0]); vt->v.ob[1]=ORDERBYTES(vt->v.ob[1]); vt->v.ob[2]=ORDERBYTES(vt->v.ob[2]);
						vt->v.flag =ORDERBYTES(vt->v.flag);
						vt->v.tc[0]=ORDERBYTES(vt->v.tc[0]); vt->v.tc[1]=ORDERBYTES(vt->v.tc[1]);
					}
#endif

					// light vertices
					if (		(pbNewGameSection->m_dwMatFlags & MATERIAL_PRELIT)
							&& !(GetApp()->m_dwCheatFlags & CHEATFLAG_PURDYCOLORS) )
					{
						switch (CACHE_BLOCK_GETVERSION(CCacheEntry__GetRequestedAddress(pThis->m_pceGeometry)))
						{
							case 0:
								// rotate 0
								dir[0] = GetApp()->m_Scene.m_LightDirection[0];
								dir[1] = GetApp()->m_Scene.m_LightDirection[1];
								dir[2] = GetApp()->m_Scene.m_LightDirection[2];
								break;

							case 1:
								// rotate 90
								dir[0] = -GetApp()->m_Scene.m_LightDirection[2];
								dir[1] = GetApp()->m_Scene.m_LightDirection[1];
								dir[2] = GetApp()->m_Scene.m_LightDirection[0];
								break;

							case 2:
								// rotate 180
								dir[0] = -GetApp()->m_Scene.m_LightDirection[0];
								dir[1] = GetApp()->m_Scene.m_LightDirection[1];
								dir[2] = -GetApp()->m_Scene.m_LightDirection[2];
								break;

							case 3:
								// rotate 270
								dir[0] = GetApp()->m_Scene.m_LightDirection[2];
								dir[1] = GetApp()->m_Scene.m_LightDirection[1];
								dir[2] = -GetApp()->m_Scene.m_LightDirection[0];
								break;

							default:
								ASSERT(FALSE);
								break;
						}

						for (cVertex=0; cVertex<nVertices; cVertex++)
						{
							pVert = &newVertices[cVertex];

							dot = ((pVert->n.n[0]*dir[0]
									+ pVert->n.n[1]*dir[1]
									+ pVert->n.n[2]*dir[2]) + 16384) >> 9;

							//dot = max(0, min(63, dot));
							// slightly faster version
							dot = (dot < 0) ? 0 : ((dot > 63) ? 63 : dot);

							pVert->v.cn[0] = light_table_red[dot];
							pVert->v.cn[1] = light_table_green[dot];
							pVert->v.cn[2] = light_table_blue[dot];
						}
					}

				/* ★ P5 (TUROK_GBI_DL=0) — the Decompress DL BUILD is gone: no Gfx command list is
				 * constructed for a section. The native S1 mesh (below) is the only consumer of
				 * the decoded stream and the S2 marker is the only draw, so the vertex/facet walk
				 * above (and the bounds-cull prologue inside it) has nothing left to emit.
				 * The blob LAYOUT is untouched — the size pass still reserves dispListSize, so
				 * every block offset (and block 1's {nVertices, vertexPtr} header that
				 * CGeometry__Morph rewrites in place) is byte-for-byte the same as a =1 build.
				 * Reclaiming the reserved space is a separate deletion. */
				(void) pDLP;
				(void) pbDispList;
				(void) cVertexLoad;
				(void) cFacet;
				(void) vertexCount;

#ifdef PLATFORM_PORT
				/* GBI-free S1: build the native HAL mesh from the same decoded stream.
				 * PD-revision 4: the mesh is owned by THIS cache entry — when the cart cache drops the
				 * block (it re-decompresses at a new address by design) the handle is released at
				 * end of frame instead of leaking for the session.
				 * ★ MULTI-PART NODES (iter 35): `nParts >= 3` is CGeometry__Morph's gate, but it is
				 * ALSO how AI_OBJECT_CHARACTER_HUMAN1 / the player select a switchable model part —
				 * every part is a complete static model. Build a mesh for every part. A true morph
				 * node's destination part is stale after decompress; CGeometry__Morph (below)
				 * re-uploads it from the live in-place array via tgfx_mesh_update_verts(). Under
				 * TUROK_GBI_DL=0 there is no Gfx fallback, so skipping these sections would draw
				 * nothing. */
				if (g_turok_native & TGFX_SEAM_S1) {
					/* MULTI-PART NODES ARE TWO THINGS (iter 35): `nParts >= 3` is not only the
					 * morph gate. AI_OBJECT_CHARACTER_HUMAN1 ("only human with switchable
					 * models") and the player pick a PART through
					 * CGameObjectInstance__GetModelIndex — every part is a complete static model.
					 * The old skip treated *every* parts>=3 node as morph and left those
					 * switchable-model limbs/hands/water with no mesh (drawn as nothing). Build a
					 * mesh for every part instead. True morph nodes (portals/morph props) have a
					 * stale destination part after decompress; CGeometry__Morph re-uploads it each
					 * frame through tgfx_mesh_update_verts(). Salt the dedup hash for these nodes
					 * so a morph destination cannot alias a frame-source part's mesh. */
					if (nParts >= 3 && !turokNativeMorphFixEnabled()) {
						/* A/B arm: pre-fix behavior — multi-part node stays unmapped. */
					}
					else {
						uint64_t hashSalt = 0;
						if (nParts >= 3)
							hashSalt = (uint64_t)(uintptr_t) newVertices * 0x9E3779B97F4A7C15ULL;
						tgfx_owner_begin(*ppceTarget);
						pbNewGameSection->m_tgfxMesh =
							(DWORD) turokNativeBuildSectionMesh(facets, nFacets, newVertices, nVertices,
							                                     pbBakeIdx, nBakeNI, nBakeKey, hashSalt);
						tgfx_owner_end();
						if (nParts >= 3 && turokNativeMultiPartLog()) {
							static int s_bld;
							if ((s_bld++ % 32) == 0)
								fprintf(stderr, "[multipart] build #%d nParts=%d part=%d sect=%d nv=%d mesh=%ld\n",
								        s_bld, nParts, (int) cPart, (int) cSection, nVertices,
								        (long) pbNewGameSection->m_tgfxMesh);
						}
					}
				}
				if (pbBakeIdx) { free(pbBakeIdx); pbBakeIdx = NULL; }
#endif


					sectionOffset += newSectionSize;
					CIndexedSet__SetBlockCount(&isNewSection, 2);
					CIndexedSet__SetNextOffset(&isNewSection, sectionOffset);

   				partOffset += sectionOffset;
   				CIndexedSet__SetBlockCount(&isNewPart, cSection + 1);
   				CIndexedSet__SetNextOffset(&isNewPart, partOffset);

					CIndexedSet__Destruct(&isSection);
					CIndexedSet__Destruct(&isNewSection);
            }

				partsOffset += partOffset;
				CIndexedSet__SetBlockCount(&isNewParts, cPart + 1);
				CIndexedSet__SetNextOffset(&isNewParts, partsOffset);

				CIndexedSet__Destruct(&isPart);
				CUnindexedSet__Destruct(&usPStream);
				CUnindexedSet__Destruct(&usVertices);
			}

			nodeOffset += partsOffset;
			CIndexedSet__SetBlockCount(&isNewNode, 4);
			CIndexedSet__SetNextOffset(&isNewNode, nodeOffset);

			nodesOffset += nodeOffset;
			CIndexedSet__SetBlockCount(&isNewNodes, cNode + 1);
			CIndexedSet__SetNextOffset(&isNewNodes, nodesOffset);

			CIndexedSet__Destruct(&isNode);
			CIndexedSet__Destruct(&isNewNode);
			CIndexedSet__Destruct(&isParts);
			CIndexedSet__Destruct(&isNewParts);
		}

		offset += nodesOffset;
		ASSERT(offset == allocSize);
		CIndexedSet__SetBlockCount(&isNewGeometry, 2);
		CIndexedSet__SetNextOffset(&isNewGeometry, offset);

		CIndexedSet__Destruct(&isNewGeometry);
		CIndexedSet__Destruct(&isNewNodes);
	}
	else
	{
		TRACE("CGeometry: WARNING - could not allocate %x bytes for geometry.\r\n", allocSize);
	}

	CCacheEntry__DeallocAndReplaceData(pThis->m_pceGeometry, pBytes, allocSize);

#ifdef IG_DEBUG
   endTime = osGetTime();
	diffTime = endTime - startTime;
#endif
	TRACE("...Finished geometry decompression in %8.2f msec.\r\n",
			((float)(CYCLES_TO_NSEC(diffTime)))/1000000);

	CIndexedSet__Destruct(&isNodes);
	CIndexedSet__Destruct(&isGeometry);
}

void CGeometry__MorphInc(CGeometry *pThis, int nNode, float Increment)
{
	CIndexedSet				isGeometry;
	CGameGeometryInfo		*pInfo;

	if (!pThis->m_pceGeometry)
		return;

	CIndexedSet__ConstructFromRawData(&isGeometry,
												 CCacheEntry__GetData(pThis->m_pceGeometry),
												 FALSE);

	pInfo = (CGameGeometryInfo*) CIndexedSet__GetBlock(&isGeometry, CART_GEOMETRY_info);
	// only one morph per frame
	if (pInfo->m_MorphFrameNumber != frame_number)
	{
		/* PORT: m_cMorph is a float in the byte-parsed geometry-info block; a direct
		 * read-modify-write emits vldr/vstr which fault on a non-4-aligned buffer on ARM11.
		 * Route through the unaligned-safe accessor (integer ldr) + a noinline byte store. */
		float _cMorph = turok_rd_f32(&pInfo->m_cMorph) + Increment;
		turok_memcpy_unaligned(&pInfo->m_cMorph, &_cMorph, sizeof _cMorph);

		CGeometry__Morph(pThis, nNode, _cMorph);
	}


	CIndexedSet__Destruct(&isGeometry);
}

void CGeometry__Morph(CGeometry *pThis, int nNode, float Frame)
{
	CIndexedSet				isGeometry,
								isNodes, isNode,
								isParts, isFramePart[2], isDestPart,
								isSection[2], isDestSection;
	CGameGeometryInfo		*pInfo;
	void						*pbNodes, *pbNode,
								*pbParts, *pbPart,
								*pbSection, *pbData;
	int						nParts,
								cSection, nDestSections, nSections[2],
								nDestVertices, nVertices[2], cVert;

	float						fraction;
	int						frame,
								i,
								c1, c2,
								s1, s2;

	Vtx						*destVertices, *pDestVert,
								*vertices[2], *pV1, *pV2;

	if (!pThis->m_pceGeometry)
		return;

	CIndexedSet__ConstructFromRawData(&isGeometry,
												 CCacheEntry__GetData(pThis->m_pceGeometry),
												 FALSE);

	pInfo = (CGameGeometryInfo*) CIndexedSet__GetBlock(&isGeometry, CART_GEOMETRY_info);
	// only one morph per frame
	if (pInfo->m_MorphFrameNumber != frame_number)
	{
		pInfo->m_MorphFrameNumber = frame_number;

		pbNodes = CIndexedSet__GetBlock(&isGeometry, CART_GEOMETRY_isNodes);
		CIndexedSet__ConstructFromRawData(&isNodes, pbNodes, FALSE);

		if (nNode < CIndexedSet__GetBlockCount(&isNodes))
		{
			pbNode = CIndexedSet__GetBlock(&isNodes, nNode);
			CIndexedSet__ConstructFromRawData(&isNode, pbNode, FALSE);

   		pbParts = CIndexedSet__GetBlock(&isNode, CART_NODE_isParts);

   		// all parts in node
			CIndexedSet__ConstructFromRawData(&isParts, pbParts, FALSE);

			nParts = CIndexedSet__GetBlockCount(&isParts);
			if (nParts >= 3)
			{
				pbPart = CIndexedSet__GetBlock(&isParts, even_odd);
				CIndexedSet__ConstructFromRawData(&isDestPart, pbPart, FALSE);
				nDestSections = CIndexedSet__GetBlockCount(&isDestPart);

				while (Frame < 0)
					Frame += nParts - 2;
				while (Frame >= (nParts - 2))
					Frame -= nParts - 2;

				/* PORT: float store into the byte-parsed geometry-info block — vstr faults on a
				 * non-4-aligned buffer on ARM11; write via a noinline byte copy from an aligned local. */
				turok_memcpy_unaligned(&pInfo->m_cMorph, &Frame, sizeof Frame);

				fraction = Frame - (int) Frame;
				c2 = (int) (fraction*256);
				c1 = 256 - c2;

				s2 = (int) (fraction*65536);
				s1 = 65536 - s2;

				for (i=0; i<2; i++)
				{
					frame = ((((int) Frame) + i) % (nParts - 2)) + 2;
					pbPart = CIndexedSet__GetBlock(&isParts, frame);

					CIndexedSet__ConstructFromRawData(&isFramePart[i], pbPart, FALSE);

					nSections[i] = CIndexedSet__GetBlockCount(&isFramePart[i]);
				}


				if ((nSections[0] == nDestSections) && (nSections[1] == nDestSections))
				{
					for (cSection=0; cSection<nDestSections; cSection++)
					{
						pbSection = CIndexedSet__GetBlock(&isDestPart, cSection);
						CIndexedSet__ConstructFromRawData(&isDestSection, pbSection, FALSE);

						pbData = CIndexedSet__GetBlock(&isDestSection, 1);
						nDestVertices = *((DWORD*) pbData);
						destVertices = (Vtx*) *(((DWORD*) pbData) + 1);

						for (i=0; i<2; i++)
						{
							pbSection = CIndexedSet__GetBlock(&isFramePart[i], cSection);
							CIndexedSet__ConstructFromRawData(&isSection[i], pbSection, FALSE);

							pbData = CIndexedSet__GetBlock(&isSection[i], 1);
							nVertices[i] = *((DWORD*) pbData);
							vertices[i] = (Vtx*) *(((DWORD*) pbData) + 1);
						}

						if ((nVertices[0] == nDestVertices) && (nVertices[1] == nDestVertices))
						{
							for (cVert=0; cVert<nDestVertices; cVert++)
							{
								pDestVert = &destVertices[cVert];

								pV1 = &vertices[0][cVert];
								pV2 = &vertices[1][cVert];

	#define BlendShort(s1, s2, v1, v2) ((short) ((((v1)*(int)(s1)) + ((v2)*(int)(s2))) >> 16))
	#define BlendChar(c1, c2, v1, v2) ((signed char) ((((v1)*(int)(c1)) + ((v2)*(int)(c2))) >> 8))

								pDestVert->n.ob[0] = BlendShort(s1, s2, pV1->n.ob[0], pV2->n.ob[0]);
								pDestVert->n.ob[1] = BlendShort(s1, s2, pV1->n.ob[1], pV2->n.ob[1]);
								pDestVert->n.ob[2] = BlendShort(s1, s2, pV1->n.ob[2], pV2->n.ob[2]);

								pDestVert->n.n[0] = BlendChar(c1, c2, pV1->n.n[0], pV2->n.n[0]);
								pDestVert->n.n[1] = BlendChar(c1, c2, pV1->n.n[1], pV2->n.n[1]);
								pDestVert->n.n[2] = BlendChar(c1, c2, pV1->n.n[2], pV2->n.n[2]);
							}
						}

#ifdef PLATFORM_PORT
						/* Native mesh: the destination part's VBO/AABB was built at decompress
						 * from the initial array. Mirror this frame's in-place blend into the
						 * mesh so the drawn part (portals, morph props, animated water) is the
						 * live pose rather than the decompress-time one. */
						if ((g_turok_native & TGFX_SEAM_S1) && turokNativeMorphFixEnabled() && nDestVertices > 0 &&
						    (nVertices[0] == nDestVertices) && (nVertices[1] == nDestVertices)) {
							CGameSection *pGameSect = (CGameSection*) CIndexedSet__GetBlock(&isDestSection, 0);
							if (pGameSect && pGameSect->m_tgfxMesh != (DWORD) TGFX_NULL) {
								tgfx_mesh_update_verts((TGfxMesh) pGameSect->m_tgfxMesh,
								                       (const TGfxVtxN64 *) destVertices, nDestVertices);
								if (turokNativeMultiPartLog()) {
									static int s_upd;
									if ((s_upd++ % 32) == 0)
										fprintf(stderr, "[multipart] update #%d nv=%d mesh=%ld\n",
										        s_upd, nDestVertices, (long) pGameSect->m_tgfxMesh);
								}
							}
						}
#endif

						CIndexedSet__Destruct(&isDestSection);
						CIndexedSet__Destruct(&isSection[0]);
						CIndexedSet__Destruct(&isSection[1]);
					}
				}

				CIndexedSet__Destruct(&isDestPart);
				CIndexedSet__Destruct(&isFramePart[0]);
				CIndexedSet__Destruct(&isFramePart[1]);
			}

			CIndexedSet__Destruct(&isParts);
			CIndexedSet__Destruct(&isNode);
		}

		CIndexedSet__Destruct(&isNodes);
	}

	CIndexedSet__Destruct(&isGeometry);
}


