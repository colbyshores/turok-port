// onscrn.cpp
#include "cppu64.h"
#include "tengine.h"
#include "onscrn.h"
#include "tmove.h"
#include "textload.h"
#include "romstruc.h"
#include "boss.h"
#include "pickup.h"
#include "cartdir.h"
#include "sun.h"

#include "gfx16bit.h"

/* Todo 9: HUD texture filter/persp words have no native reader (the HAL material
 * carries filter/perspective per draw); gate at DL=0. */
#ifdef PLATFORM_PORT
#if TUROK_GBI_DL
#define TUROK_TEXFILTER(pp, v)  gDPSetTextureFilter((*(pp))++, (v))
#define TUROK_TEXPERSP(pp, v)   gDPSetTexturePersp((*(pp))++, (v))
#define TUROK_PIPE_SYNC(pp)     gDPPipeSync((*(pp))++)
#define TUROK_CYCLE(pp, c)      gDPSetCycleType((*(pp))++, (c))
#else
#define TUROK_TEXFILTER(pp, v)  ((void)0)
#define TUROK_TEXPERSP(pp, v)   ((void)0)
#define TUROK_PIPE_SYNC(pp)     ((void)0)
#define TUROK_CYCLE(pp, c)      turok_native_walk_cycle_type((uint32_t)(c))
#endif
#else
#define TUROK_TEXFILTER(pp, v)  gDPSetTextureFilter((*(pp))++, (v))
#define TUROK_TEXPERSP(pp, v)   gDPSetTexturePersp((*(pp))++, (v))
#define TUROK_PIPE_SYNC(pp)     gDPPipeSync((*(pp))++)
#define TUROK_CYCLE(pp, c)      gDPSetCycleType((*(pp))++, (c))
#endif



//#undef DISPLAY_FRAMERATE
//#undef DISPLAY_COORDINATES


/////////////////////////////////////////////////////////////////////////////
// Constants
/////////////////////////////////////////////////////////////////////////////

// health position defines
#define	HEALTH_XPOS								(16+32)
#define	HEALTH_YPOS								212
#define	HEALTH_START_YPOS						300

#define	LOWHEALTH_ALERT						15
#define	LOWARMOR_ALERT							5

// lives position defines
#define	LIVES_XPOS								(16)
#define	LIVES_START_XPOS						(LIVES_XPOS-64)
#define	LIVES_YPOS								16
#define	LIVES_TIMER								96

// tokens position defines
#define	TOKENS_XPOS								(320-40)
#define	TOKENS_START_XPOS						(TOKENS_XPOS+64)
#define	TOKENS_YPOS								16
#define	TOKENS_TIMER							96


// air meter position defines  (PORT: m_Width is big-endian in the static blob -> swap)
#define	AIR_XPOS							((320/2)- (ONSCRN_SW16(((C16BitGraphic *)AirBarOverlay)->m_Width)/2))
#define	AIR_YPOS							16

#define	BOSS_XPOS				 		((320/2)- (ONSCRN_SW16(((C16BitGraphic *)BossBarOverlay)->m_Width)/2))
#define	BOSS_YPOS				 		16



// compass position defines
//#define	COMPASS_XPOS							((320/2)-(64/2))
//#define	COMPASS_YPOS							16


// world position defines
#define	POSITION_XPOS							226
#define	POSITION_YPOS							16

//  on screen weapon defines
#define	ONSCRN_WEAPONSELECTION_TIMER		40		// weapon selection timer before dropping off
#define	ONSCRN_WEAPONICON_SEL_X				29
#define	ONSCRN_WEAPONICON_SEL_Y				32
#define	ONSCRN_WEAPONICON_XOFF				-1//2
#define	ONSCRN_WEAPONICON_YOFF				72


// on screen run / walk defines
#define	RUNWALK_XPOS							240
#define	RUNWALK_YPOS							16
#define	RUNWALK_START_YPOS					-96
#define	ONSCRN_RUNWALKSELECTION_TIMER		30		// run / walk selection timer before dropping off



// numeral size & spacing
#define	ONSCRN_NUMERAL_WIDTH		12
#define	ONSCRN_NUMERAL_HEIGHT	12
#define	ONSCRN_NUMERAL_SPACER	-3


#if (ONSCRN_NUMERAL_WIDTH & 0x3)
#define ONSCRN_ALIGNEDWIDTH ((ONSCRN_NUMERAL_WIDTH/4*4) + 4)
#else
#define ONSCRN_ALIGNEDWIDTH ONSCRN_NUMERAL_WIDTH
#endif


/////////////////////////////////////////////////////////////////////////////
// Text
/////////////////////////////////////////////////////////////////////////////
#ifdef ENGLISH
// ---------------------- English text ---------------------------
static char	text_low_health[] = {"low health"} ;
static char	text_low_armor[] = {"low armor"} ;
#endif

#ifdef GERMAN
// ---------------------- German text ---------------------------
static char	text_low_health[] = {"gesundheit schwach"} ;
static char	text_low_armor[] = {"r/stung shwach"} ;		//u.
#endif

#ifdef KANJI
// ---------------------- Japanese text ---------------------------
static char	text_low_health[] = {0x21, 0x01, 0x19, 0xA8, 0x92, -1};
static char	text_low_armor[] = {0x00, 0x41, 0x1B, 0x41, 0x00, 0x21, 0x41, 0x13, -1};
#endif

/////////////////////////////////////////////////////////////////////////////
// Data
/////////////////////////////////////////////////////////////////////////////
typedef struct s_WeaponInfo
{
	int	XOff, YOff ;
	void *Icon ;
} t_WeaponInfo ;

// regular ammo icons
static t_WeaponInfo pAmmoIcons[] =
{
	0, 0,  NULL,						// 1 Knife
	0, 0,  NULL,						// 2 Tomahawk
	0, -1, AmmoArrowOverlay,		// 3 TekBow
	4, 0,  AmmoBulletOverlay,		// 4 SemiAutomaticPistol
	0, 0,  AmmoShellOverlay,		// 5 RiotShotgun
	0, 0,  AmmoShellOverlay,		// 6 AutomaticShotgun
	4, 0,  AmmoBulletOverlay,		// 7 AssaultRifle
	0, 0,  AmmoEnergyOverlay,		// 8 MachinGun
	4, -2, AmmoMinigunOverlay,		// 9 MiniGun
	0, 0,  AmmoGrenadeOverlay,		// 10 GrenadeLauncher
	0, 0,  AmmoEnergyOverlay,		// 11 TechWeapon1
	0, -1, AmmoRocketOverlay,		// 12	Rocket Launcher
	0, 0,  AmmoEnergyOverlay,		// 13 Shockwave
	4, 0,  AmmoKamfOverlay,			// 14 TechWeapon2
	0, 0,  AmmoEnergyOverlay,		// 15 Chronoscepter
} ;

// explosive ammo icons
static t_WeaponInfo pExplosiveAmmoIcons[] =
{
	0, 0,  NULL,						// 1 Knife
	0, 0,  NULL,						// 2 Tomahawk
	0, -1, AmmoExpArrowOverlay,	// 3 TekBow
	4, 0,  AmmoBulletOverlay,		// 4 SemiAutomaticPistol
	0, 0,  AmmoExpShellOverlay,	// 5 RiotShotgun
	0, 0,  AmmoExpShellOverlay,  	// 6 AutomaticShotgun
	4, 0,  AmmoBulletOverlay,		// 7 AssaultRifle
	0, 0,  AmmoEnergyOverlay,		// 8 MachinGun
	4, -2, AmmoMinigunOverlay,		// 9 MiniGun
	0, 0,  AmmoGrenadeOverlay,		// 10 GrenadeLauncher
	0, 0,  AmmoEnergyOverlay,		// 11 TechWeapon1
	0, -1, AmmoRocketOverlay,		// 12	Rocket Launcher
	0, 0,	 AmmoEnergyOverlay,		// 13 Shockwave
	4, 0,	 AmmoKamfOverlay,			// 14 TechWeapon2
	0, 0,  AmmoEnergyOverlay,		// 15 Chronoscepter
} ;



static t_WeaponInfo pWeaponIcons[] =
{
	10, 6, KnifeWeapon,			// 1 Knife
	0, 0, KnifeWeapon,			// 2 Tomahawk
	0, 2, TekBowWeapon,			// 3 TekBow
	16, 4, PistolWeapon,			// 4 SemiAutomaticPistol
	0, 4, ShotgunWeapon,			// 5 RiotShotgun
	0, 4, AutoShotgunWeapon,	// 6 AutomaticShotgun
	0, 2, RifleWeapon,			// 7 AssaultRifle
	0, 1, LongHunterWeapon,		// 8 MachinGun
	0, 0, MinigunWeapon,			// 9 MiniGun
	0, 0, GrenadeWeapon,			// 10 GrenadeLauncher
	0, 2, InfantryWeapon,		// 11 TechWeapon1
	0, 1, RocketWeapon,			// 12 Rocket Launcher
	0, 0, ShockWeapon,			// 13 Shockwave
	0, 3, FusionWeapon,			// 14 TechWeapon2
	0, 2, CronosceptorWeapon,		// 15 Chronoscepter
};


// Pointers to digit data
#ifdef PLATFORM_PORT
/* The 2-D path's TEXTURE FILTER is DL state exactly like COnScreen__Init16BitDraw's opacity:
 * that function emits gDPSetTextureFilter(G_TF_POINT) (the HUD overlays/readouts) and
 * COnScreen__InitFontDraw emits G_TF_BILERP (the glyphs), so a 16-bit block's filter is whatever
 * the last Init*Draw left behind. The reference then samples PER DRAW --
 * `linear_filter = (rdp.other_mode_h & (3<<G_MDSFT_TEXTFILT)) != G_TF_POINT`
 * (port/fast3d/gfx_pc.cpp:2033-2039, applied in gfx_opengl.cpp:774-789) -- which on the HUD's 2x
 * magnification is a per-pixel difference against a bilinear+mip sample. Latched here and
 * published as TGFX_MF_TEX_POINT on the staged quad.
 *
 * ★ DEFAULT 1 (nearest) = the reference's own filter, on the merits (iter 84).
 * `COnScreen__Init16BitDraw` emits gDPSetTextureFilter(G_TF_POINT) (:3292), so the GBI arm samples
 * NEAREST here.
 * ★★ WHY THE DEFAULT WAS *STUCK* AT 0 AND WHY IT MOVED. Iter 83 measured nearest as a wash
 * frame-wide (2.47 vs 2.50 mae) and WORSE on the block band, and correctly refused to flip on that.
 * But that whole comparison was polluted: the precombine decoded BLUE as `(lo >> 2) & 0x1f` instead
 * of `(lo >> 1) & 0x1f` (the low byte's bits 7..6 are G's low bits, so blue starts at bit 5), which
 * pushed every texel's blue to the wrong 5-bit step — a per-texel error that point sampling shows
 * faithfully (the whole point of a point filter over a 2x-magnified block) and bilinear partly
 * blurs away. So the filter A/B was really measuring "which filter hides a broken channel".
 * With the decode fixed (iter 84), the same `pause` scene: nearest mae 0.88 / bad_pct 0.0127 %
 * (PASS) vs bilinear mae 1.48 / bad_pct 0.5615 % (FAIL). Point sampling is not merely defensible,
 * it is ~44x better on the visible-coverage gate, so it is now the default. */
static int			s_on16_tex_point = 1;

/* ★★ iter 89 — the 2-D path's ENV COLOUR is DL state too, and it is not a constant.
 * `G_CC_16RGBA_4A` multiplies BOTH rows by ENVIRONMENT (`RGB = TEXEL0*ENV`,
 * `A = TEXEL1.a*ENV.a`, geometry.h:97-99, `(a-b)*c+d`). The precombine folds the I4 opacity into
 * the texel alpha, so the native quad can carry that with TGFX_CC_MODULATERGBA — but only if it
 * also carries ENV, and ENV is re-set per draw by its callers: the lens-flare ghosts tint
 * themselves `color[cnt]` at `alpha[cnt]*Opacity` (:1431/:1454), the weapon-select icons set a
 * pulsing `192+mod` grey (:1503/:1512), the fonts set the text colour and Opacity (:2997/:3022).
 * Latching only ENV.a (the old `s_on16_opacity`) meant the `sun` scene's flare chain — 7 tinted
 * ghosts at ENV.a=24 staged against a latched 255 — came out ~10x too opaque AND untinted, while
 * the fonts ignored their colour entirely. Latched here, baked into the precombine texel (RGB
 * included), and the whole ENV goes into the cache key. */
static int			s_on16_env[4] = { 255, 255, 255, 255 };

static void on16_env(int r, int g, int b, int a)
{
	s_on16_env[0] = r & 0xff;
	s_on16_env[1] = g & 0xff;
	s_on16_env[2] = b & 0xff;
	s_on16_env[3] = a & 0xff;
}

/* ★ P5 — the ENV latch is FILE-LOCAL but the emit that sets it is not. Every `gDPSetEnvColor`
 * inside this file publishes its state through `on16_env()` on the line below it, so the native
 * S10 arm (which folds `s_on16_env` into the precombined texels, `on16_tex`) sees the same tint the
 * GBI does. A `gDPSetEnvColor` living in ANOTHER file cannot reach the static, so its tint silently
 * vanished from the native arm — `options.c`'s level-key icons (locked = blue, unlocked = white)
 * were the one such site. This is the exported state half for those; the emit stays in the caller
 * under `TUROK_GBI_DL`. */
void COnScreen__Set16BitEnv(int r, int g, int b, int a)
{
	on16_env(r, g, b, a);
}

/* TUROK_NATIVE_HUDPOINT=0 forces the BILINEAR arm (the one that measured worse) so the A/B above
 * stays re-testable without editing code again. */
static int on16_force_point(void)
{
	extern char *getenv(const char *);
	static int	s_v = -2;
	if (s_v == -2) {
		const char *e = getenv("TUROK_NATIVE_HUDPOINT");
		s_v = (e && (e[0] == '0' || e[0] == '1')) ? (e[0] - '0') : -1;
	}
	return s_v;              /* 1 = point, 0 = bilinear, -1 = no override (use the latch) */
}

/* ★★ iter 107 — CONSUMER ATTRIBUTION LEVER (`TUROK_NATIVE_BLOCK=0`). The S10 seam has three
 * separate 2-D consumers sharing one mask bit: the C16BitGraphic BLOCKS (`COnScreen__Draw16Bit
 * Graphic` -> `on16_tex`/`on16_stage`, onscrn.c:4016), the solid box FILLS (`onbox_stage`), and
 * the glyphs (`TUROK_NATIVE_FONT`). Measuring which one owns a residual needs a per-consumer arm;
 * with only the whole-seam mask, "--mask s10 reproduces the bad_pct" says the residual is 2-D but
 * not WHICH draw. `TUROK_NATIVE_BLOCK=0` leaves the blocks on the GBI draw (the staged path's own
 * escape hatch, exactly like `TUROK_NATIVE_FONT=0` for glyphs) so a single-consumer A/B is one env
 * var away. Default 1 = staged, i.e. byte-identical behaviour to before this lever existed. */
static int on16_block_on(void)
{
	extern char *getenv(const char *);
	static int	s_v = -1;
	if (s_v < 0) {
		const char *e = getenv("TUROK_NATIVE_BLOCK");
		s_v = (e && e[0] == '0') ? 0 : 1;
	}
	return s_v;
}

/* ★★ iter 95 — the font path's PRIM is DL state too, and unlike ENV it is NOT a tint of the
 * same value. `G_CC_MULTIBIT_ALPHA` (geometry.h:102-104) is `(a-b)*c+d` on BOTH rows:
 *   RGB = (ENV - PRIM) * TEXEL1 + PRIM   -> a ramp-indexed gradient from PRIM (bottom) to ENV (top)
 *   A   = TEXEL0.a * ENV.a              -> glyph coverage x the font `opacity`
 * so the precombine needs BOTH colours, and `COnScreen__DrawText` re-sets the pair per draw
 * (the drop shadow is the same pair at /4, onscrn.c:3036-3046 / :3062-3072). */
static int			s_on16_prim[3] = { 255, 255, 255 };

static void on16_prim(int r, int g, int b)
{
	s_on16_prim[0] = r & 0xff;
	s_on16_prim[1] = g & 0xff;
	s_on16_prim[2] = b & 0xff;
}

/* Forward declarations for the native stagers: the font/text consumers sit ABOVE the S10 block
 * that defines them. */
/* ★★ iter 95 — `TUROK_NATIVE_FONT=1` opts the glyph/bar consumers INTO the staged path. It is
 * DEFAULT OFF because it is MEASURED WORSE than the GBI draw it would replace: same binary, same
 * frame, `--mask all --only pause` gives mae 0.93 / bad_pct 0.2428 / max_delta 111 with the glyphs
 * staged, versus 0.73 / 0.0000 / 18 with them left on GBI. P1 acceptance was closed at
 * bad_pct 0.0000 on every scene (findings/s1s2-map-residual-is-the-mip-path.md), so enabling this
 * by default would hand back a residual the project had already eliminated. The code stays because
 * the seam is now WRITTEN and the residual is a named, reproducible precombine question rather than
 * "S10 is unstarted"; see findings/s10-the-staged-glyph-is-measurably-worse-than-the-gbi-draw.md.
 * NOTE this lever is the inverse of the old `TUROK_NATIVE_2DOFF` A/B, which existed only to measure
 * this exact comparison — it is kept as the same instrument, just defaulted to the safe side. */
static int on16_font_on(void)
{
	extern char *getenv(const char *);
	static int s_v = -1;
	if (s_v < 0) {
		const char *e = getenv("TUROK_NATIVE_FONT");
		/* ★ 2 = the EXACT two-unit glyph — the DEFAULT since the wrap fix (iter 104), because it
		 * measures pixel-identical to the GBI draw it replaces (see the clamp note in
		 * on16_stage_uv). 1 = the single-texture precombine (the A/A control; it also passes now, at
		 * mae 0.75/0.0000 %), 0 = the GBI draw (the escape hatch that keeps this A/B-able). */
		s_v = (e && e[0] == '0') ? 0 : (e && e[0] == '1') ? 1 : 2;
	}
	return s_v;
}

static int on16_native_on(void);
static int onbox_stage(Gfx **ppDLP, INT32 x1, INT32 y1, INT32 x2, INT32 y2,
							int r, int g, int b, int a);
static TGfxTex onfont_tex(void *tile0, void *tile1, int gw, int gh, const int *prim, const int *env);
static int on16_stage(Gfx **ppDLP, TGfxTex tex, float x, float y, float w, float h);
static int on16_stage_uv(Gfx **ppDLP, TGfxTex tex, float x, float y, float w, float h, float u1);
static int on16_stage_texrect(Gfx **ppDLP, TGfxTex tex, float x, float y, float w, float h);
/* ★ The two-unit glyph stager sets this immediately before on16_stage_uv and that function
 * consumes + clears it, so the pending tile1 can never leak onto a later 2-D quad. */
static TGfxTex s_on16_tex1 = TGFX_NULL;
static int onfont_tex2(void *tile0, void *tile1, int gw, int gh, TGfxTex *o0, TGfxTex *o1);
#endif

static void *pNumbers[10]=
{
	Font0,
	Font1,
	Font2,
	Font3,
	Font4,
	Font5,
	Font6,
	Font7,
	Font8,
	Font9,
};

// Pointers to digit data 4bit
static void *pNumbers4Bit[10]=
{
	Font0_4,
	Font1_4,
	Font2_4,
	Font3_4,
	Font4_4,
	Font5_4,
	Font6_4,
	Font7_4,
	Font8_4,
	Font9_4,
};

// Pointers to font data (4bit)
void *pFont[26]=
{
	FontA,
	FontB,
	FontC,
	FontD,
	FontE,
	FontF,
	FontG,
	FontH,
	FontI,
	FontJ,
	FontK,
	FontL,
	FontM,
	FontN,
	FontO,
	FontP,
	FontQ,
	FontR,
	FontS,
	FontT,
	FontU,
	FontV,
	FontW,
	FontX,
	FontY,
	FontZ,
};

#ifdef KANJI
// Pointers to kanji font data (4bit)
static void *pKanjiFont[]=
{
	Kanji00,
	Kanji01,
	Kanji02,
	Kanji03,
	Kanji04,
	Kanji05,
	Kanji06,
	Kanji07,
	Kanji08,
	Kanji09,
	Kanji0a,
	Kanji0b,
	Kanji0c,
	Kanji0d,
	Kanji0e,
	Kanji0f,
	Kanji10,
	Kanji11,
	Kanji12,
	Kanji13,
	Kanji14,
	Kanji15,
	Kanji16,
	Kanji17,
	Kanji18,
	Kanji19,
	Kanji1a,
	Kanji1b,
	Kanji1c,
	Kanji1d,
	Kanji1e,
	Kanji1f,
	Kanji20,
	Kanji21,
	Kanji22,
	Kanji23,
	Kanji24,
	Kanji25,
	Kanji26,
	Kanji27,
	Kanji28,
	Kanji29,
	Kanji2a,
	Kanji2b,
	Kanji2c,
	Kanji2d,
	Kanji2e,
	Kanji2f,
	Kanji30,
	Kanji31,
	Kanji32,
	Kanji33,
	Kanji34,
	Kanji35,
	Kanji36,
	Kanji37,
	Kanji38,
	Kanji39,
	Kanji3a,
	Kanji3b,
	Kanji3c,
	Kanji3d,
	Kanji3e,
	Kanji3f,
	Kanji40,
	Kanji41,
	Kanji42,
	Kanji43,
	Kanji44,
	Kanji45,
	Kanji46,
	Kanji47,
	Kanji48,
	Kanji49,
	Kanji4a,
	Kanji4b,
	Kanji4c,
	Kanji4d,
	Kanji4e,
	Kanji4f,
	Kanji50,
	Kanji51,
	Kanji52,
	Kanji53,
	Kanji54,
	Kanji55,
	Kanji56,
	Kanji57,
	Kanji58,
	Kanji59,
	Kanji5a,
	Kanji5b,
	Kanji5c,
	Kanji5d,
	Kanji5e,
	Kanji5f,
	Kanji60,
	Kanji61,
	Kanji62,
	Kanji63,
	Kanji64,
	Kanji65,
	Kanji66,
	Kanji67,
	Kanji68,
	Kanji69,
	Kanji6a,
	Kanji6b,
	Kanji6c,
	Kanji6d,
	Kanji6e,
	Kanji6f,
	Kanji70,
	Kanji71,
	Kanji72,
	Kanji73,
	Kanji74,
	Kanji75,
	Kanji76,
	Kanji77,
	Kanji78,
	Kanji79,
	Kanji7a,
	Kanji7b,
	Kanji7c,
	Kanji7d,
	Kanji7e,
	Kanji7f,
	Kanji80,
	Kanji81,
	Kanji82,
	Kanji83,
	Kanji84,
	Kanji85,
	Kanji86,
	Kanji87,
	Kanji88,
	Kanji89,
	Kanji8a,
	Kanji8b,
	Kanji8c,
	Kanji8d,
	Kanji8e,
	Kanji8f,
	Kanji90,
	Kanji91,
	Kanji92,
	Kanji93,
	Kanji94,
	Kanji95,
	Kanji96,
	Kanji97,
	Kanji98,
	Kanji99,
	Kanji9a,
	Kanji9b,
	Kanji9c,
	Kanji9d,
	Kanji9e,
	Kanji9f,
	Kanjia0,
	Kanjia1,
	Kanjia2,
	Kanjia3,
	Kanjia4,
	Kanjia5,
	Kanjia6,
	Kanjia7,
	Kanjia8,
	Kanjia9,
	Kanjiaa,
	Kanjiab,
	Kanjiac,
	Kanjiad,
	Kanjiae,
	Kanjiaf,
	Kanjib0,
	Kanjib1,
	Kanjib2,
	Kanjib3,
	Kanjib4,
	Kanjib5,
	Kanjib6,
	Kanjib7,
	Kanjib8,
	Kanjib9,
	Kanjiba,
	Kanjibb,
	Kanjibc,
	Kanjibd,
	Kanjibe,
	Kanjibf,
	Kanjic0,
	Kanjic1,
	Kanjic2,
	Kanjic3,
	Kanjic4,
	Kanjic5,
	Kanjic6,
	Kanjic7,
	Kanjic8,
	Kanjic9,
	Kanjica,
	Kanjicb,
	Kanjicc,
	Kanjicd,
	Kanjice,
	Kanjicf,
	Kanjid0,
	Kanjid1,
	Kanjid2,
	Kanjid3,
	Kanjid4,
	Kanjid5,
	Kanjid6,
	Kanjid7,
	Kanjid8,
	Kanjid9,
	Kanjida,
	Kanjidb,
	Kanjidc,
	Kanjidd,
	Kanjide,
	Kanjidf,
	Kanjie0,
	Kanjie1,
	Kanjie2,
	Kanjie3,
	Kanjie4,
	Kanjie5,
	Kanjie6,
	Kanjie7,
	Kanjie8,
	Kanjie9,
	Kanjiea,
	0,
	Kanjiec
};
#endif

int	FontType ;

// Pointers to walk & run mode icons
static void *pRunWalkIcons[2]=
{
	// 0 = walk mode icon
	// 1 = run mode icon
	WalkOverlay,
	RunOverlay
};



// Ammo overlay scripts
DEFINE_OVERLAY_SCRIPT(AmmoInitOverlayScript)
	OVERLAY_SCRIPT_ENTRY_SET_POS(20+32+68,240+96)
END_OVERLAY_SCRIPT

DEFINE_OVERLAY_SCRIPT(AmmoOnOverlayScript)
	OVERLAY_SCRIPT_ENTRY_ZOOM(20+32+68,192+20,2)
END_OVERLAY_SCRIPT

DEFINE_OVERLAY_SCRIPT(AmmoDropOffOverlayScript)
	OVERLAY_SCRIPT_ENTRY_DROP_OFF(6)
END_OVERLAY_SCRIPT



// Health overlay scripts
DEFINE_OVERLAY_SCRIPT(HealthInitOverlayScript)
	OVERLAY_SCRIPT_ENTRY_ZOOM(HEALTH_XPOS, HEALTH_YPOS, 2)
END_OVERLAY_SCRIPT

DEFINE_OVERLAY_SCRIPT(SwitchHealthArmourOverlayScript)
	OVERLAY_SCRIPT_ENTRY_ZOOM(HEALTH_XPOS, HEALTH_YPOS+32, 2)
END_OVERLAY_SCRIPT


// Lives overlay scripts
DEFINE_OVERLAY_SCRIPT(LivesInitOverlayScript)
	OVERLAY_SCRIPT_ENTRY_SET_POS(LIVES_START_XPOS, LIVES_YPOS)
END_OVERLAY_SCRIPT

DEFINE_OVERLAY_SCRIPT(LivesChangeOverlayScript)
	OVERLAY_SCRIPT_ENTRY_ZOOM(LIVES_XPOS, LIVES_YPOS,2)
	OVERLAY_SCRIPT_ENTRY_WAIT(LIVES_TIMER)
	OVERLAY_SCRIPT_ENTRY_HORZDROP_OFF(-4)
END_OVERLAY_SCRIPT

// Tokens overlay scripts
DEFINE_OVERLAY_SCRIPT(TokensInitOverlayScript)
	OVERLAY_SCRIPT_ENTRY_SET_POS(TOKENS_START_XPOS, TOKENS_YPOS)
END_OVERLAY_SCRIPT

DEFINE_OVERLAY_SCRIPT(TokensChangeOverlayScript)
	OVERLAY_SCRIPT_ENTRY_ZOOM(TOKENS_XPOS, TOKENS_YPOS,2)
	OVERLAY_SCRIPT_ENTRY_WAIT(TOKENS_TIMER)
	OVERLAY_SCRIPT_ENTRY_HORZDROP_OFF(4)
END_OVERLAY_SCRIPT




// Weapon Selection overlay scripts
DEFINE_OVERLAY_SCRIPT(WeaponInitOverlayScript)
	OVERLAY_SCRIPT_ENTRY_SET_POS(ONSCRN_WEAPONICON_SEL_X - 90,24)
END_OVERLAY_SCRIPT

DEFINE_OVERLAY_SCRIPT(WeaponOnOverlayScript)
	OVERLAY_SCRIPT_ENTRY_ZOOM(ONSCRN_WEAPONICON_SEL_X,ONSCRN_WEAPONICON_SEL_Y,2)
	OVERLAY_SCRIPT_ENTRY_WAIT(ONSCRN_WEAPONSELECTION_TIMER)
	OVERLAY_SCRIPT_ENTRY_HORZDROP_OFF(-4)
END_OVERLAY_SCRIPT

// Run / Walk Toggle overlay scripts
DEFINE_OVERLAY_SCRIPT(RunWalkInitOverlayScript)
	OVERLAY_SCRIPT_ENTRY_SET_POS(RUNWALK_XPOS, RUNWALK_START_YPOS)
END_OVERLAY_SCRIPT

DEFINE_OVERLAY_SCRIPT(RunWalkOnOverlayScript)
	OVERLAY_SCRIPT_ENTRY_ZOOM(RUNWALK_XPOS, RUNWALK_YPOS, 2)
	OVERLAY_SCRIPT_ENTRY_WAIT(ONSCRN_RUNWALKSELECTION_TIMER)
	OVERLAY_SCRIPT_ENTRY_DROP_OFF(-4)
END_OVERLAY_SCRIPT



CBarrel		WeaponSelectBarrel ;



/////////////////////////////////////////////////////////////////////////////
// Internal Prototypes
/////////////////////////////////////////////////////////////////////////////
//void COnScreen__DrawCompassGraphic(Gfx **ppDLP, C16BitGraphic *Grid, INT16 XPos, INT16 YPos) ;
void COnScreen__DrawBarGraphic(Gfx **ppDLP, s16 X, s16 Y, float pos, float opacity) ;

void COnScreen__Draw16BitScrollTexture(Gfx **ppDLP,
											 void *pTexture,
											 void *pOpacity,
											 int XPos, int YPos,
											 int TextureWidth, int TextureHeight,
											 int XOff, int YOff) ;

void COnScreen__Draw16BitClipTexture(Gfx **ppDLP,
											 void *pTexture,
											 void *pOpacity,
											 int XPos, int YPos,
											 int TextureWidth, int TextureHeight,
											 int XSize, int YSize) ;


void COnScreen__InitFontDraw(Gfx **ppDLP) ;
void COnScreen__DrawFontTexture(Gfx **ppDLP,
										void *pTexture,
										float XPos, float YPos,
										float XScale, float YScale) ;
void COnScreen__WriteText(Gfx **ppDLP, char *String, float nX, float nY, float XScale, float YScale);

/////////////////////////////////////////////////////////////////////////////
// Functions
/////////////////////////////////////////////////////////////////////////////

void COnScreen__Construct(COnScreen *pThis)
{
	// reset vars
	pThis->m_Ammo = 0 ;

	pThis->m_Lives = 0 ;
	pThis->m_Tokens = 0 ;

	pThis->m_Health = 0;
	pThis->m_Armor = 0;
	pThis->m_HealthArmourIcon = ONSCRN_HEALTH_ICON;

	pThis->m_HealthAlert = FALSE ;
	pThis->m_ArmorAlert = FALSE ;

//	pThis->m_CompassPos = 0;
//	pThis->m_CompassAccel = 0;

	pThis->m_SelectPosition = 0;
	pThis->m_BarrelDirection = 0;

	pThis->m_WalkRunIcon = ONSCRN_RUN_ICON ;

	pThis->m_FlashDraw = -1;
	pThis->m_FlashTimer = 0.0;


	COverlay__Construct(&pThis->m_AmmoOverlay, 24, 240+96) ;
	COverlay__RunScript(&pThis->m_AmmoOverlay, AmmoInitOverlayScript) ;

	COverlay__Construct(&pThis->m_HealthOverlay, HEALTH_XPOS, HEALTH_START_YPOS) ;
	COverlay__RunScript(&pThis->m_HealthOverlay, HealthInitOverlayScript) ;

	COverlay__Construct(&pThis->m_LivesOverlay, LIVES_START_XPOS, LIVES_YPOS) ;
	COverlay__RunScript(&pThis->m_LivesOverlay, LivesInitOverlayScript) ;
	COverlay__Construct(&pThis->m_TokensOverlay, TOKENS_START_XPOS, TOKENS_YPOS) ;
	COverlay__RunScript(&pThis->m_TokensOverlay, TokensInitOverlayScript) ;


	COverlay__Construct(&pThis->m_WeaponOverlay, -60, 24) ;
	COverlay__RunScript(&pThis->m_WeaponOverlay, WeaponInitOverlayScript) ;
	CBarrel__Construct(&WeaponSelectBarrel, 1,
							0, 0, 0, 48,
							4, 8) ;

	COverlay__Construct(&pThis->m_RunWalkOverlay, RUNWALK_XPOS, RUNWALK_START_YPOS) ;
	COverlay__RunScript(&pThis->m_RunWalkOverlay, RunWalkInitOverlayScript) ;

	COnScreen__Reset(pThis);
}

void COnScreen__Reset(COnScreen *pThis)
{
	pThis->m_AirMode = AIRMODE_NULL ;
	pThis->m_AirOpacity = 0 ;

	// Only reset boss bar if there isn't a boss
	if ((!GetApp()->m_BossLevel) || (!GetApp()->m_pBossActive))
	{
		pThis->m_BossBarMode = BOSSBARMODE_NULL ;
		pThis->m_BossBarOpacity = 0 ;
		pThis->m_pBoss = NULL ;
	}

	COnScreen__InitializeGameText() ;
}

void COnScreen__Update(COnScreen *pThis)
{
	// Update ammo icons movement
	COverlay__Update(&pThis->m_AmmoOverlay) ;

	// Update health icons movement
	COverlay__Update(&pThis->m_HealthOverlay) ;

	// Update lives and tokens icons movement
	COverlay__Update(&pThis->m_LivesOverlay) ;
	COverlay__Update(&pThis->m_TokensOverlay) ;

	// Update weapon icons movement
	COverlay__Update(&pThis->m_WeaponOverlay) ;

	// Update run / walk icon movement
	COverlay__Update(&pThis->m_RunWalkOverlay);
}



//--------------------------------------------------------------------------------------
// Draw ONSCREEN grafix
//--------------------------------------------------------------------------------------
char	textbuffer[8] ;

void COnScreen__Draw(COnScreen *pThis, Gfx **ppDLP)
{
	INT16				nRunWalkMode;
	INT32				Offset ;
	C16BitGraphic	*Grid ;
	int				xoff, yoff ;
	u32				time ;
	static float 	oxygen,
						health = 0.0;

#ifndef SHIP_IT
//	char			floatbuff[32] ;

	int				i;
	float				slowest, value;
	char				*string;

	CGameObjectInstance *pTurok = CEngineApp__GetPlayer(GetApp());

	if (!pTurok)
		return;
#endif



	//--------------------------------------------------------------------------------------
	// display enemy modify stuff
/*
	if ((GetApp()->m_dwCheatFlags & CHEATFLAG_MODIFYENEMY) && (CTurokMovement.pModifyEnemy))
	{
		COnScreen__InitFontDraw(ppDLP) ;

		sprintf(floatbuff, "x %.2f", AI_GetDyn(CTurokMovement.pModifyEnemy)->m_vLeashCoor.x / SCALING_FACTOR) ;
		COnScreen__DrawText(ppDLP, floatbuff, 64, 20, 255, FALSE, TRUE);
		sprintf(floatbuff, "z %.2f", AI_GetDyn(CTurokMovement.pModifyEnemy)->m_vLeashCoor.z / SCALING_FACTOR) ;
		COnScreen__DrawText(ppDLP, floatbuff, 64, 20+16, 255, FALSE, TRUE);
		sprintf(floatbuff, "yrot %.2f", ANGLE_RTOD(CTurokMovement.pModifyEnemy->m_RotY)) ;
		COnScreen__DrawText(ppDLP, floatbuff, 64, 20+32, 255, FALSE, TRUE);
	}
*/



	// Prepare for drawing texture graphics
	COnScreen__Init16BitDraw(ppDLP, GetApp()->m_Options.m_Opacity) ;


	if (GetApp()->m_Options.m_Opacity)
	{

		//--------------------------------------------------------------------------------------
		// Display ammo info
		if ((pThis->m_SelectPosition != (u8) -1) && COverlay__OnScreen(&pThis->m_AmmoOverlay))
		{
			// Calculate 1/2 of pixel width
			if (pThis->m_ExplosiveAmmo)
			{
				Grid = (C16BitGraphic *)(pExplosiveAmmoIcons[pThis->m_SelectPosition].Icon) ;
				xoff = pExplosiveAmmoIcons[pThis->m_SelectPosition].XOff ;
				yoff = pExplosiveAmmoIcons[pThis->m_SelectPosition].YOff ;
			}
			else
			{
				Grid = (C16BitGraphic *)(pAmmoIcons[pThis->m_SelectPosition].Icon) ;
				xoff = pAmmoIcons[pThis->m_SelectPosition].XOff ;

				yoff = pAmmoIcons[pThis->m_SelectPosition].YOff ;
			}

			if (Grid)
			{
				Offset = 32 ;

				// Draw ammo overlay
				COnScreen__Draw16BitGraphic(ppDLP,
													Grid,
													pThis->m_AmmoOverlay.m_X-Offset+xoff,
													pThis->m_AmmoOverlay.m_Y-8+yoff) ;

				// display rock piece for numbers
				COnScreen__Draw16BitGraphic(ppDLP,
													(C16BitGraphic *)RokOverlay,
													pThis->m_AmmoOverlay.m_X-Offset+18,
													pThis->m_AmmoOverlay.m_Y-8) ;


					// Display ammo numbers
				COnScreen__DrawDigits(ppDLP,
											 pThis->m_Ammo,
											 (int)pThis->m_AmmoOverlay.m_X-12,
											 (int)pThis->m_AmmoOverlay.m_Y-4);
			}
		}

		//--------------------------------------------------------------------------------------
		// Display health info
		if (pThis->m_HealthArmourIcon == ONSCRN_HEALTH_ICON)
			Grid = (C16BitGraphic *)HealthOverlay ;
		else
			Grid = (C16BitGraphic *)ArmourOverlay ;
		Offset = 30 ;

		// Draw health overlay
		COnScreen__Draw16BitGraphic(ppDLP,
											Grid,
											pThis->m_HealthOverlay.m_X-Offset,
											pThis->m_HealthOverlay.m_Y-8) ;
		// draw rock
		COnScreen__Draw16BitGraphic(ppDLP,
											(C16BitGraphic *)RokOverlay,
											pThis->m_HealthOverlay.m_X-Offset+21,
											pThis->m_HealthOverlay.m_Y-8) ;

		// Display numbers - do we need to flash them ?
		#define	ONSCRN_FLASH_TIMER_HEALTH		0.3
		#define	ONSCRN_FLASH_TIMER_ARMOUR		0.3

		if (pThis->m_HealthArmourIcon == ONSCRN_HEALTH_ICON)
		{
			if ((pThis->m_Health <= LOWHEALTH_ALERT) && (pThis->m_HealthAlert))
			{
				//osSyncPrintf("health:%d\n", pThis->m_Health) ;
				COnScreen__AddGameText(text_low_health) ;
				pThis->m_HealthAlert = FALSE ;
			}

			// flash health if <=10
			if (pThis->m_Health > 10)
			{
				pThis->m_FlashDraw = -1;
				pThis->m_FlashTimer = 0.0;
			}
			else
			{
				pThis->m_FlashTimer += frame_increment*(1.0/FRAME_FPS);
				if (pThis->m_FlashTimer >= ONSCRN_FLASH_TIMER_HEALTH)
				{
					pThis->m_FlashTimer -= ONSCRN_FLASH_TIMER_HEALTH;
					pThis->m_FlashDraw = ~pThis->m_FlashDraw;
				}
			}
			if (pThis->m_FlashDraw)
				COnScreen__DrawDigits(ppDLP,
											 pThis->m_Health,
											 (int)pThis->m_HealthOverlay.m_X-6,
											 (int)pThis->m_HealthOverlay.m_Y-4) ;

		}
		else
		{
			if ((pThis->m_Armor <= LOWARMOR_ALERT) && (pThis->m_ArmorAlert))
			{
				COnScreen__AddGameText(text_low_armor) ;
				pThis->m_ArmorAlert = FALSE ;
			}

			//flash armor if <=5
			if (pThis->m_Armor > 5)
			{
				pThis->m_FlashDraw = -1;
				pThis->m_FlashTimer = 0.0;
			}
			else
			{
				pThis->m_FlashTimer += frame_increment*(1.0/FRAME_FPS);
				if (pThis->m_FlashTimer >= ONSCRN_FLASH_TIMER_ARMOUR)
				{
					pThis->m_FlashTimer -= ONSCRN_FLASH_TIMER_ARMOUR;
					pThis->m_FlashDraw = ~pThis->m_FlashDraw;
				}
			}
			if (pThis->m_FlashDraw)
				COnScreen__DrawDigits(ppDLP,
											 pThis->m_Armor,
											 (int)pThis->m_HealthOverlay.m_X-6,
											 (int)pThis->m_HealthOverlay.m_Y-4) ;

		}

		//--------------------------------------------------------------------------------------
		// display tokens info
		if (COverlay__OnScreen(&pThis->m_TokensOverlay))
		{
			xoff = pThis->m_TokensOverlay.m_X ;
			yoff = pThis->m_TokensOverlay.m_Y ;

			// draw icon overlay
			COnScreen__Draw16BitGraphic(ppDLP,
												(C16BitGraphic *)LifeForceOverlay,
												xoff,
												yoff);

			// display numbers
			Offset = (pThis->m_Tokens<10) ? -8 : -8-(ONSCRN_ALIGNEDWIDTH+ONSCRN_NUMERAL_SPACER);
			COnScreen__DrawDigits(ppDLP,
										 pThis->m_Tokens,
										 xoff + Offset,
										 yoff + 8);
		}

		//--------------------------------------------------------------------------------------
		// display lives info
		if (COverlay__OnScreen(&pThis->m_LivesOverlay))
		{
			xoff = pThis->m_LivesOverlay.m_X ;
			yoff = pThis->m_LivesOverlay.m_Y ;

			// draw icon overlay
			COnScreen__Draw16BitGraphic(ppDLP,
												(C16BitGraphic *)TurokHeadOverlay,
												xoff,
												yoff) ;

			// display numbers
			COnScreen__DrawDigits(ppDLP,
										 pThis->m_Lives,
										 xoff+30,
										 yoff+32) ;
		}

//#ifdef DISPLAY_FRAMERATE
#ifndef SHIP_IT
	if (GetApp()->m_bDebug)
	{
		// increase time, if not finished
		if (GetApp()->m_bPause == FALSE)
			GetApp()->m_LevelTime += frame_increment ;

		COnScreen__InitFontDraw(ppDLP) ;
		COnScreen__PrepareSmallFont(ppDLP) ;

		COnScreen__SetFontColor(ppDLP, 255, 55, 255, 255, 255, 255) ;
		COnScreen__DrawText(ppDLP, "time", 80, 22, 255, TRUE, TRUE) ;

		COnScreen__SetFontScale(1.0, 2.0) ;
		time = GetApp()->m_LevelTime / FRAME_FPS ;
		i = 192+(63 * cos((float)game_frame_number/3)) ;
		COnScreen__SetFontColor(ppDLP, i, i, i, i, i, i) ;
		sprintf(textbuffer, "%02d:%02d", time/60, time%60) ;
		COnScreen__DrawText(ppDLP, textbuffer, 80, 32, 255, TRUE, TRUE) ;

		COnScreen__Init16BitDraw(ppDLP, GetApp()->m_Options.m_Opacity) ;

//		if (!(GetApp()->m_dwCheatFlags & CHEATFLAG_MODIFYENEMY))
		{
			//--------------------------------------------------------------------------------------
			COnScreen__DrawDigits(ppDLP,
										 GetApp()->m_Scene.m_nActiveAnimInstances - 1,
										 60,
										 POSITION_YPOS + 40 + (0*16));

			ASSERT(frame_increment) ;
			COnScreen__DrawDigits(ppDLP,
										 (int) (FRAME_FPS/frame_increment),
										 60,
										 POSITION_YPOS + 40 + (1*16));

			COnScreen__DrawDigits(ppDLP,
										 (int) rsp_graphics_time,
										 60,
										 POSITION_YPOS + 50 + (2*16));

			COnScreen__DrawDigits(ppDLP,
										 (int) (rsp_audio_time*FRAME_INC_TO_REFRESHES(frame_increment)),
										 60,
										 POSITION_YPOS + 50 + (3*16));

			COnScreen__DrawDigits(ppDLP,
										 (int) rsp_total_time,
										 60,
										 POSITION_YPOS + 60 + (4*16));

			COnScreen__DrawDigits(ppDLP,
										 (int) rdp_time,
										 60,
										 POSITION_YPOS + 60 + (5*16));

			COnScreen__DrawDigits(ppDLP,
										 (int) cpu_time,
										 60,
										 POSITION_YPOS + 60 + (6*16));

			COnScreen__InitFontDraw(ppDLP) ;
			COnScreen__PrepareLargeFont(ppDLP);
			COnScreen__SetFontScale(0.8, 0.7) ;
			COnScreen__SetFontColor(ppDLP,
											255, 255, 255,
											255, 255, 255) ;

			COnScreen__DrawText(ppDLP, "ais", 25, POSITION_YPOS + 40 + (0*16), 255, FALSE, FALSE);
			COnScreen__DrawText(ppDLP, "fps", 25, POSITION_YPOS + 40 + (1*16), 255, FALSE, FALSE);

			COnScreen__DrawText(ppDLP, "spg", 25, POSITION_YPOS + 50 + (2*16), 255, FALSE, FALSE);
			COnScreen__DrawText(ppDLP, "spa", 25, POSITION_YPOS + 50 + (3*16), 255, FALSE, FALSE);

			slowest = max(rsp_total_time, max(rdp_time, cpu_time));
			for (i=0; i<3; i++)
			{
				switch (i)
				{
					case 0:
						string = "rsp";
						value = rsp_total_time;
						break;
					case 1:
						string = "rdp";
						value = rdp_time;
						break;
					case 2:
						string = "cpu";
						value = cpu_time;
						break;
				}

				if (value == slowest)
				{
					COnScreen__SetFontColor(ppDLP,
													255, 128, 128,
													255, 0, 0) ;
				}

				COnScreen__DrawText(ppDLP, string, 25, POSITION_YPOS + 60 + (4*16) + i*16, 255, FALSE, FALSE);

				if (value == slowest)
				{
					COnScreen__SetFontColor(ppDLP,
													255, 255, 255,
													255, 255, 255) ;
				}
			}

			COnScreen__Init16BitDraw(ppDLP, GetApp()->m_Options.m_Opacity) ;
		}
	}
#endif



//#ifdef DISPLAY_COORDINATES
#ifndef SHIP_IT
	if (GetApp()->m_bDebug)
	{
		//--------------------------------------------------------------------------------------
		// display world position
		COnScreen__DrawDigits(ppDLP,
									 (int)(pTurok->ah.ih.m_vPos.x/SCALING_FACTOR),
									 POSITION_XPOS,
									 POSITION_YPOS);
		COnScreen__DrawDigits(ppDLP,
									 (int)(pTurok->ah.ih.m_vPos.y/SCALING_FACTOR),
									 POSITION_XPOS,
									 POSITION_YPOS+16);
		COnScreen__DrawDigits(ppDLP,
									 (int)(pTurok->ah.ih.m_vPos.z/SCALING_FACTOR),
									 POSITION_XPOS,
									 POSITION_YPOS+32);
	}
#endif

		//--------------------------------------------------------------------------------------
		// Draw compass graphics
//		COnScreen__DrawCompassGraphic(ppDLP,
//											(C16BitGraphic *)NESWOverlay,
//											COMPASS_XPOS,
//											COMPASS_YPOS) ;


		//--------------------------------------------------------------------------------------
		// Display run / walk icon
#ifdef PLATFORM_PORT
		{ extern char *getenv(const char*); if (getenv("TUROK_FORCERUN")) pThis->m_RunWalkOverlay.m_OnScreen = 1; }
#endif
		if (COverlay__OnScreen(&pThis->m_RunWalkOverlay))
		{
			if (pThis->m_WalkRunIcon==ONSCRN_WALK_ICON)
				nRunWalkMode = 0;
			else
				nRunWalkMode = 1;

			COnScreen__Draw16BitGraphic(ppDLP,
												(C16BitGraphic *)pRunWalkIcons[nRunWalkMode],
												pThis->m_RunWalkOverlay.m_X,
												pThis->m_RunWalkOverlay.m_Y) ;
		}

	}

	//--------------------------------------------------------------------------------------
	// Draw weapon selection
	COnScreen__DrawWeaponSelection(pThis, ppDLP) ;


	//--------------------------------------------------------------------------------------
	// display bossbar last coz it changes opacity
	if (pThis->m_BossBarMode)
	{
		// Make boss bar vanish?
		if ((pThis->m_pBoss) && (pThis->m_pBoss->m_PercentageHealth <= 0))
		{
			pThis->m_pBoss = NULL ;
			COnScreen__SetBossBarMode(pThis, BOSSBARMODE_FADEOUT) ;
		}

		health = 0 ;	// Default
		switch(pThis->m_BossBarMode)
		{
			// fade up
			case BOSSBARMODE_FADEON:
				if (pThis->m_pBoss)
					health = ((float)(pThis->m_pBoss->m_PercentageHealth)) / 100.0 ;

				pThis->m_BossBarOpacity += GetApp()->m_Options.m_Opacity / BOSSBAR_TIMEIN ;
				if (pThis->m_BossBarOpacity >= GetApp()->m_Options.m_Opacity)
				{
					pThis->m_BossBarOpacity = GetApp()->m_Options.m_Opacity ;
					pThis->m_BossBarMode = BOSSBARMODE_WAIT ;
				}
				break ;

			case BOSSBARMODE_FADEOUT:
				pThis->m_BossBarOpacity -= GetApp()->m_Options.m_Opacity / BOSSBAR_TIMEOUT ;
				if (pThis->m_BossBarOpacity <= 0)
				{
					pThis->m_BossBarOpacity = 0 ;
					pThis->m_BossBarMode = BOSSBARMODE_NULL ;
				}
				break ;

			default:
				if (pThis->m_pBoss)
					health = ((float)(pThis->m_pBoss->m_PercentageHealth)) / 100.0;
				break ;
		}

		COnScreen__Init16BitDraw(ppDLP, pThis->m_BossBarOpacity) ;
		COnScreen__Draw16BitGraphic(ppDLP,
											(C16BitGraphic *)BossBarOverlay,
											BOSS_XPOS, BOSS_YPOS) ;
		COnScreen__DrawBarGraphic(ppDLP,
											BOSS_XPOS+11, BOSS_YPOS+15,
											health, pThis->m_BossBarOpacity) ;
	}


	//--------------------------------------------------------------------------------------
	// display airbar last coz it changes opacity
	if (pThis->m_AirMode)
	{
		switch(pThis->m_AirMode)
		{
			// fade up
			case AIRMODE_FADEON:
				oxygen = CTMove__GetOxygenStatus(&CTurokMovement) ;
				pThis->m_AirOpacity += GetApp()->m_Options.m_Opacity / AIR_TIMEIN ;
				if (pThis->m_AirOpacity >= GetApp()->m_Options.m_Opacity)
				{
					pThis->m_AirOpacity = GetApp()->m_Options.m_Opacity ;
					pThis->m_AirMode = AIRMODE_WAIT ;
				}
				break ;
			case AIRMODE_FADEOUT:
				pThis->m_AirOpacity -= GetApp()->m_Options.m_Opacity / AIR_TIMEOUT ;
				if (pThis->m_AirOpacity <= 0)
				{
					pThis->m_AirOpacity = 0 ;
					pThis->m_AirMode = AIRMODE_NULL ;
				}
				break ;
			default:
				oxygen = CTMove__GetOxygenStatus(&CTurokMovement) ;
				break ;
		}
		COnScreen__Init16BitDraw(ppDLP, pThis->m_AirOpacity) ;
		COnScreen__Draw16BitGraphic(ppDLP,
											(C16BitGraphic *)AirBarOverlay,
											AIR_XPOS, AIR_YPOS) ;
		COnScreen__DrawBarGraphic(ppDLP,
											AIR_XPOS+11, AIR_YPOS+15,
											oxygen, pThis->m_AirOpacity) ;
	}


	// draw all lens flares for all particles
	COnScreen__DrawParticleLensFlares(pThis, ppDLP);

	// draw lens flare for sun
	//COnScreen__DrawSunLensFlare(pThis, ppDLP);


	//--------------------------------------------------------------------------------------
}




// draw sun flare
//
void COnScreen__DrawSunLensFlare(COnScreen *pThis, Gfx **ppDLP)
{
	float				x, y, opacity;
	BOOL				visible;


	CSun__GetSunData(&sun, &visible, &x, &y, &opacity);

	if (visible)
		COnScreen__DrawLensFlare(pThis, ppDLP, x, y, opacity, TRUE, FALSE);
}



// draw all particle lens flares
//
void COnScreen__DrawParticleLensFlares(COnScreen *pThis, Gfx **ppDLP)
{
	CParticle		*pParticle;
	CROMBounds		bounds;
	float				diag, diagD2,
						ScreenX,
						ScreenY;


	// go through all particles looking for particle that has a lens flare
	COnScreen__Init16BitDraw(ppDLP, 100) ;		// not neccessarily alpha

	CGeometry__SetRenderMode(ppDLP, G_RM_PASS__G_RM_CLD_SURF2);
	TUROK_TEXFILTER(ppDLP, G_TF_BILERP);

	pParticle = GetApp()->m_Scene.m_ParticleSystem.m_pDrawHead;
	while (pParticle)
	{
		if (pParticle->m_pEffect->m_dwFlags & PARTICLE_BEHAVIOR_HASLENSFLARE)
		{
			diag =  1.414213562373*pParticle->m_Size;
			diagD2 = 0.5*diag;

			bounds.m_vMin.x = pParticle->ah.ih.m_vPos.x - diagD2;
			bounds.m_vMax.x = pParticle->ah.ih.m_vPos.x + diagD2;
			bounds.m_vMin.y = pParticle->ah.ih.m_vPos.y - diagD2;
			bounds.m_vMax.y = pParticle->ah.ih.m_vPos.y + diag;
			bounds.m_vMin.z = pParticle->ah.ih.m_vPos.z - diagD2;
			bounds.m_vMax.z = pParticle->ah.ih.m_vPos.z + diagD2;

			if (CBoundsRect__IsOverlappingBounds(&view_bounds_rect, &bounds))
			{
				if (CViewVolume__IsOverlappingBounds(&view_volume, &bounds))
				{
					CEngineApp__GetScreenCoordinates(GetApp(), &pParticle->ah.ih.m_vPos, &ScreenX, &ScreenY);
					COnScreen__DrawLensFlare(pThis, ppDLP, ScreenX, ScreenY, 1, FALSE, FALSE);
				}
			}
		}

		pParticle = pParticle->m_pDrawNext;
	}
}

void COnScreen__DrawSun(Gfx **ppDLP)
{
	float				x, y, opacity,
						size, scaler;
	BOOL				visible;

	CSun__GetSunData(&sun, &visible, &x, &y, &opacity);
	if (!visible)
		return;

	COnScreen__Init16BitDraw(ppDLP, 255*(1 - opacity));

	CGeometry__SetRenderMode(ppDLP, G_RM_PASS__G_RM_CLD_SURF2);
	TUROK_TEXFILTER(ppDLP, G_TF_BILERP);

	scaler = 2;

	scaler *= 1.1;

	size = 32*scaler/2;

	if (		(x > (          - size))
			&& (x < (SCREEN_WD + size))
			&&	(y > (          - size))
			&& (y < (SCREEN_HT + size)) )
	{

		COnScreen__Draw16BitScaledGraphic(ppDLP,
													(C16BitGraphic *)SunFlareOverlay,
													x-size, y-size, scaler, scaler) ;

	}

	TUROK_TEXPERSP(ppDLP, G_TP_PERSP);
}

// draw a single lens flare
//
void COnScreen__DrawLensFlare(COnScreen *pThis, Gfx **ppDLP, float sx, float sy, float Opacity, BOOL Sun, BOOL Blocked)
{
	float				dx,
						dy,
						xstep,
						ystep,
						distance,
						size,
						scaler;
	int				cnt;

	float				lens[]	=	{16, 16, 24, 32, 16, 32, 48};
	int				alpha[]	=	{24, 24, 24, 24, 24, 24, 24};
	int				color[]	=	{255,150,150,
										 255,255,150,
										 150,255,150,
										 150,255,255,
										 150,150,255,
										 200,150,255,
										 255,150,255};

#define	MAXLENS		7


	if (Opacity == 0)
		return;

	TUROK_TEXFILTER(ppDLP, G_TF_BILERP);

	dx = SCREEN_WD/2 - sx;
	dy = SCREEN_HT/2 - sy;

	distance = sqrt(dx*dx + dy*dy) * 0.4;

	if (fabs(dx) > fabs(dy))
	{
		if (dx>0)
			xstep = 1;
		else
			xstep = -1;

		ystep = dy/fabs(dx);
	}
	else
	{
		xstep = dx/fabs(dy);

		if (dy>0)
			ystep = 1;
		else
			ystep = -1;
	}

	if (Sun)
	{
		scaler = 2*1.1;				// size scaler for sun
		size = 32*scaler/2;

		Opacity *=

		max(0,
		min(size,
		min(sx + size,
		min(sy + size,
		min(SCREEN_WD + size - sx,
			 SCREEN_HT + size - sy))))) / size;

		Opacity = max(0, min(1, Opacity));
	}

	for (cnt=0; cnt<MAXLENS; cnt++)
	{
		if (Sun && !cnt)
			scaler = 2;				// size scaler for sun
		else
			scaler = lens[cnt]/32;	// lens flare graphic is 32x32 pixels

		scaler *= 1.1;
		size = 32*scaler/2;

		if (		(sx > (          - size))
				&& (sx < (SCREEN_WD + size))
				&&	(sy > (          - size))
				&& (sy < (SCREEN_HT + size)) )
		{
			// draw lens artifact centered around the point
			if (Sun && !cnt)
			{
				/* ★ P5 (TUROK_GBI_DL=0): publish-first latch — the emit below is the S10 reference
				 * arm's copy; `on16_env` on the next line is the NATIVE arm's input (`on16_tex`
				 * folds `s_on16_env` into the precombined texels, and `Draw16BitScaledGraphic`
				 * below stages through that), so with the display-list build off nothing reads it. */
#if TUROK_GBI_DL
				gDPSetEnvColor((*ppDLP)++,
									 255, 255, 255,		// rgb
									 (BYTE) (255*Opacity));					// alpha
#endif
#ifdef PLATFORM_PORT
				on16_env(255, 255, 255, (int) (BYTE) (255*Opacity));
				s_on16_tex_point = 0;	/* the G_TF_BILERP DrawSun emits (:1335) */
#endif

				COnScreen__Draw16BitScaledGraphic(ppDLP,
															(C16BitGraphic *)SunFlareOverlay,
															sx-size, sy-size, scaler, scaler) ;
			}
			else
			{
				if (		(Blocked)
						|| (		(CTurokMovement.WaterFlag == PLAYER_BELOW_WATERSURFACE)
								&&	(!CTurokMovement.InAntiGrav) ) )
				{
					break;
				}

				/* ★ P5 (TUROK_GBI_DL=0): same publish-first latch as the sun flare above. */
#if TUROK_GBI_DL
				gDPSetEnvColor((*ppDLP)++,
									 color[cnt*3+0],
									 color[cnt*3+1],
									 color[cnt*3+2],
									 (BYTE) (alpha[cnt]*Opacity));
#endif
#ifdef PLATFORM_PORT
				on16_env(color[cnt*3+0], color[cnt*3+1], color[cnt*3+2],
						 (int) (BYTE) (alpha[cnt]*Opacity));
				s_on16_tex_point = 0;	/* DrawLensFlare emits G_TF_BILERP (:1387) */
#endif

				COnScreen__Draw16BitScaledGraphic(ppDLP,
															(C16BitGraphic *)LensFlareOverlay,
															sx-size, sy-size, scaler, scaler) ;
			}
		}
		else
		{
			break;
		}

		sx += xstep*distance;
		sy += ystep*distance;
	}
}



//------------------------------------------------------------------------------------
//
// New Improved weapon selection, using the CBarrel class(structure!)
//
//------------------------------------------------------------------------------------

int	WeaponBuffer[TWEAPON_TOTAL] ;

void InitWeaponSelectDraw(Gfx **ppDLP)
{
	COnScreen__Init16BitDraw(ppDLP, 0) ;
	TUROK_TEXFILTER(ppDLP, G_TF_BILERP);
	CGeometry__SetRenderMode(ppDLP, G_RM_CLD_SURF__G_RM_CLD_SURF2);
}
void DrawWeaponSelectItem(Gfx **ppDLP, int index, float x, float y, float xscale, float yscale, int alpha)
{
	C16BitGraphic	*ppIcon ;
	int xoff, yoff ;
	float	mod ;

	mod = 64.0*cos((FLOAT)frame_number/2.0) ;
	if (WeaponSelectBarrel.m_Selected == index)
	{
		/* ★ P5 (TUROK_GBI_DL=0): publish-first latch — the same class as the text/box colours
		 * (iter 321). Each env emit here has its `on16_env` twin on the next line, which is what
		 * the S10-staged icon (`Draw16BitScaledGraphic`) folds into its precombine, so with the
		 * display-list build off the env word has no consumer. */
#if TUROK_GBI_DL
		gDPSetEnvColor((*ppDLP)++,
							 192+mod,192+mod,192+mod,	// rgb
							 alpha);				// a
#endif
#ifdef PLATFORM_PORT
		on16_env((int) (192+mod), (int) (192+mod), (int) (192+mod), alpha);
#endif
	}
	else
	{
#if TUROK_GBI_DL
		gDPSetEnvColor((*ppDLP)++,
							 alpha/2, alpha/2, alpha/2,	// rgb
							 alpha);				// a
#endif
#ifdef PLATFORM_PORT
		on16_env(alpha/2, alpha/2, alpha/2, alpha);
#endif
	}

	ppIcon = (C16BitGraphic *)pWeaponIcons[WeaponBuffer[index]].Icon ;
		xoff = pWeaponIcons[WeaponBuffer[index]].XOff ;
		yoff = pWeaponIcons[WeaponBuffer[index]].YOff ;

		COnScreen__Draw16BitScaledGraphic(ppDLP,
												ppIcon,
												x+xoff, y+yoff,
												xscale, yscale) ;
}


void COnScreen__DrawWeaponSelection(COnScreen *pThis, Gfx **ppDLP)
{
	BOOL	*pWeaponFlag ;
	int	i ;
	int	newweapon, maxweapons;

	// Display weapon selection info
	newweapon = 0 ;
	if (pThis->m_WeaponOverlay.m_OnScreen)
	{
		// create a list of currently owned weapons
		pWeaponFlag = &CTurokMovement.KnifeFlag ;
		maxweapons = 0;
		for (i= 0; i< TWEAPON_TOTAL; i++)
		{
			// weapon is owned, add to buffer
			if (*pWeaponFlag)
			{
				WeaponBuffer[maxweapons] = i ;
				if (i == pThis->m_SelectPosition)
					newweapon = maxweapons ;

				maxweapons++ ;
			}
			pWeaponFlag++ ;
		}


		WeaponSelectBarrel.InitGraphics = &InitWeaponSelectDraw ;
		WeaponSelectBarrel.DrawItem = &DrawWeaponSelectItem ;

		WeaponSelectBarrel.m_X = pThis->m_WeaponOverlay.m_X + ONSCRN_WEAPONICON_XOFF ;
		WeaponSelectBarrel.m_Y = pThis->m_WeaponOverlay.m_Y + ONSCRN_WEAPONICON_YOFF ;
		WeaponSelectBarrel.m_Selected = newweapon ;
		WeaponSelectBarrel.m_Buffersize = maxweapons ;
		CBarrel__Update(&WeaponSelectBarrel) ;

		CBarrel__Draw(&WeaponSelectBarrel, ppDLP) ;
	}
}


//----------------------------------------------------------------------------------------
// set on screen health
//
void COnScreen__SetHealth(COnScreen *pThis, int nHealth)
{
	if (CTurokMovement.ArmorFlag)
	{
		if (pThis->m_HealthArmourIcon == ONSCRN_HEALTH_ICON)
		{
			COverlay__RunScript(&pThis->m_HealthOverlay, SwitchHealthArmourOverlayScript) ;
			if (pThis->m_HealthOverlay.m_Y == pThis->m_HealthOverlay.m_FinalY)
			{
				pThis->m_HealthArmourIcon = ONSCRN_ARMOUR_ICON;
				COverlay__RunScript(&pThis->m_HealthOverlay, HealthInitOverlayScript) ;
			}
		}
		else
		{
			pThis->m_Armor = CTurokMovement.ArmorAmount /3;
			if (pThis->m_Armor > LOWARMOR_ALERT)
				pThis->m_ArmorAlert = TRUE ;
		}
	}
	else
	{
		if (pThis->m_HealthArmourIcon == ONSCRN_ARMOUR_ICON)
		{
			COverlay__RunScript(&pThis->m_HealthOverlay, SwitchHealthArmourOverlayScript) ;
			if (pThis->m_HealthOverlay.m_Y == pThis->m_HealthOverlay.m_FinalY)
			{
				pThis->m_HealthArmourIcon = ONSCRN_HEALTH_ICON;
				COverlay__RunScript(&pThis->m_HealthOverlay, HealthInitOverlayScript) ;
			}
		}
		else
		{
			pThis->m_Health = nHealth;
			if (nHealth > LOWHEALTH_ALERT)
				pThis->m_HealthAlert = TRUE ;
		}
	}
}


//----------------------------------------------------------------------------------------
// set on screen lives
//
//char	lifebuffer[32] ;

void COnScreen__SetLives(COnScreen *pThis, int nLives)
{
	if (CCamera__InCinemaMode(&GetApp()->m_Camera))
		return ;

	if (pThis->m_Lives != nLives)
	{
		COverlay__RunScript(&pThis->m_LivesOverlay, LivesChangeOverlayScript) ;
		//COverlay__RunScript(&pThis->m_TokensOverlay, TokensChangeOverlayScript) ;
		pThis->m_Lives = nLives;

		//if (nLives ==1)
		//	COnScreen__AddGameText("1 life left") ;
	  	//else if (nLives ==0)
		//	COnScreen__AddGameText("last life") ;
		//else
	  	//{
		//	sprintf(lifebuffer, "%d lives left", nLives) ;
		//	COnScreen__AddGameText(lifebuffer) ;
		//}
	}
}

//----------------------------------------------------------------------------------------
// set on screen tokens
//
void COnScreen__SetTokens(COnScreen *pThis, int nTokens)
{
	if (pThis->m_Tokens != nTokens)
	{
		COverlay__RunScript(&pThis->m_TokensOverlay, TokensChangeOverlayScript) ;
		pThis->m_Tokens = nTokens ;
	}
}



//----------------------------------------------------------------------------------------
// set on screen ammo count
//
void COnScreen__SetAmmo(COnScreen *pThis, int nAmmo, BOOL explosive)
{
	// Bring Ammo overlay onto screen?
	if ((nAmmo >= 0) && (pThis->m_Health > 0))
	{
		// Only bring on if ammo number is different!
		if ((!COverlay__OnScreen(&pThis->m_AmmoOverlay)) && (pThis->m_Ammo != nAmmo))
			COverlay__RunScript(&pThis->m_AmmoOverlay, AmmoOnOverlayScript) ;
	}
	else if ((COverlay__OnScreen(&pThis->m_AmmoOverlay)) &&
				(!COverlay__Active(&pThis->m_AmmoOverlay)))
	{
		// Make ammo drop off
		COverlay__RunScript(&pThis->m_AmmoOverlay, AmmoDropOffOverlayScript) ;
	}

	pThis->m_Ammo = nAmmo ;

	pThis->m_ExplosiveAmmo = explosive ;
}



//----------------------------------------------------------------------------------------
// set on screen boss bar mode
//


void COnScreen__SetBossBarMode(COnScreen *pThis, int mode)
{
	if (pThis->m_BossBarMode != mode)
	{
		switch(mode)
		{
			case BOSSBARMODE_FADEOUT:
				if (pThis->m_BossBarMode != BOSSBARMODE_NULL)
					pThis->m_BossBarMode = mode ;
				break ;

			default:
				pThis->m_BossBarMode = mode ;
		}
	}
}
BOOL COnScreen__BossHasBar(COnScreen *pThis, CBoss *pBoss)
{
	return (pThis->m_pBoss == pBoss) ;
}

void COnScreen__AddBossBar(COnScreen *pThis, CBoss *pBoss)
{
	pThis->m_pBoss = pBoss ;
	COnScreen__SetBossBarMode(pThis, BOSSBARMODE_FADEON) ;
}




//----------------------------------------------------------------------------------------
// set on screen air mode
//
void COnScreen__SetAirMode(COnScreen *pThis, int mode)
{
	if (pThis->m_AirMode != mode)
	{
		switch(mode)
		{
			case AIRMODE_FADEOUT:
				if (pThis->m_AirMode != AIRMODE_NULL)
					pThis->m_AirMode = mode ;
				break ;

			default:
				pThis->m_AirMode = mode ;
		}
	}
}



//----------------------------------------------------------------------------------------
// Set walk or run icon
//
void COnScreen__SetWalkRunIcon(COnScreen *pThis, INT32 nIcon)
{
	// Alive?
	if (pThis->m_Health > 0)
	{
		// bring run / walk selection icon on screen
		COverlay__RunScript(&pThis->m_RunWalkOverlay, RunWalkOnOverlayScript) ;
		pThis->m_WalkRunIcon = nIcon ;
	}
}


//----------------------------------------------------------------------------------------
// bring on weapon icons for weapon selection
//
void COnScreen__DisplayWeaponChoice(COnScreen *pThis, int SelectPosition, BOOL Direction)
{
	// Alive?
	if (pThis->m_Health > 0)
	{
		// bring weapon selection icons on screen
		COverlay__RunScript(&pThis->m_WeaponOverlay, WeaponOnOverlayScript) ;
		pThis->m_SelectPosition = SelectPosition;
		pThis->m_SelectionTimer = 0 ;

		pThis->m_BarrelDirection = Direction ;
		WeaponSelectBarrel.m_Direction = Direction ;
	}
}

void COnScreen__QuickWeaponChange(COnScreen *pThis, int SelectPosition)
{
	pThis->m_SelectPosition = SelectPosition;
	pThis->m_BarrelDirection = 1 ;

	// force the current weapon selection to be setup...
//	if (COnScreen__IsWeaponOverlayOn(pThis) == FALSE)
//	{
//		WeaponSelectBarrel.m_Selected = pThis->m_SelectPosition ;
//		WeaponSelectBarrel.m_SelectedAngle = pThis->m_SelectPosition * WeaponSelectBarrel.m_DisplayStep ;
//		WeaponSelectBarrel.m_Current = WeaponSelectBarrel.m_Selected ;
//		WeaponSelectBarrel.m_CurrentAngle = WeaponSelectBarrel.m_SelectedAngle ;
//	}
	// make start at 0 and spin down to correct weapon
	if (COnScreen__IsWeaponOverlayOn(pThis) == FALSE)
	{
		WeaponSelectBarrel.m_Selected = 0 ;
		WeaponSelectBarrel.m_SelectedAngle = 0 ;
		WeaponSelectBarrel.m_Current = WeaponSelectBarrel.m_Selected ;
		WeaponSelectBarrel.m_CurrentAngle = WeaponSelectBarrel.m_SelectedAngle ;
	}


	if (pThis->m_Ammo > 0)
	{
		if (!COverlay__OnScreen(&pThis->m_AmmoOverlay))
			COverlay__RunScript(&pThis->m_AmmoOverlay, AmmoOnOverlayScript) ;

	}
}

// is weapon overlay on screen ?
//
BOOL COnScreen__IsWeaponOverlayOn(COnScreen *pThis)
{
	return COverlay__OnScreen(&pThis->m_WeaponOverlay);
}








/////////////////////////////////////////////////////////////////////////////
// Overlay code
/////////////////////////////////////////////////////////////////////////////

void COverlay__Construct(COverlay *pThis, INT16 nScreenX, INT16 nScreenY)
{
	// reset vars
	pThis->m_OnScreen = FALSE ;
	pThis->m_Mode = OVERLAY_INACTIVE_MODE,
	pThis->m_X = (FLOAT)nScreenX ;
	pThis->m_Y = (FLOAT)nScreenY ;
}



// Start script into action
//
void COverlay__RunScript(COverlay *pThis, INT32 *pScript)
{
	pThis->m_pScript = pScript ;
	pThis->m_Mode = OVERLAY_READ_SCRIPT_MODE ;
	COverlay__Update(pThis) ;
}



// Update overlay movement
//
void COverlay__Update(COverlay *pThis)
{
	BOOL	DoNextCommand ;
	FLOAT	XVel, YVel ;

	// Update movement
	do
	{
		DoNextCommand = FALSE ;
		switch(pThis->m_Mode)
		{
			case OVERLAY_INACTIVE_MODE:
				break ;

			case OVERLAY_READ_SCRIPT_MODE:

				// Script active?
				if (pThis->m_pScript)
				{
					// Process new script command
					switch(*pThis->m_pScript++)
					{
						case OVERLAY_SCRIPT_SET_POS:
							pThis->m_X = (FLOAT)*pThis->m_pScript++ ;
							pThis->m_Y = (FLOAT)*pThis->m_pScript++ ;
							DoNextCommand = TRUE ;
							break ;

						case OVERLAY_SCRIPT_WAIT:
							pThis->m_Mode = OVERLAY_WAIT_MODE ;
							pThis->m_Time = *pThis->m_pScript++ ;
							break ;

						case OVERLAY_SCRIPT_ZOOM:
							pThis->m_OnScreen = TRUE ;
							pThis->m_Mode = OVERLAY_ZOOM_MODE ;
							pThis->m_FinalX = (FLOAT)*pThis->m_pScript++ ;
							pThis->m_FinalY = (FLOAT)*pThis->m_pScript++ ;
							pThis->m_ZoomFactor = 1.0 / (FLOAT)*pThis->m_pScript++ ;
							break ;

						case OVERLAY_SCRIPT_DROP_OFF:
							pThis->m_OnScreen = TRUE ;
							pThis->m_Mode = OVERLAY_DROP_OFF_MODE ;
							pThis->m_YVel = 0.0 ;
							pThis->m_YAccel = ((FLOAT)*pThis->m_pScript++) / 65536.0 ;
							break ;

						case OVERLAY_SCRIPT_HORZDROP_OFF:
							pThis->m_OnScreen = TRUE ;
							pThis->m_Mode = OVERLAY_HORZDROP_OFF_MODE ;
							pThis->m_XVel = 0.0 ;
							pThis->m_XAccel = ((FLOAT)*pThis->m_pScript++) / 65536.0 ;
							break ;

						default:
							pThis->m_Mode = OVERLAY_INACTIVE_MODE ;
							pThis->m_pScript = NULL ;
							break ;
					}
				}
				else
					pThis->m_Mode = OVERLAY_INACTIVE_MODE ;

				break ;

			case OVERLAY_WAIT_MODE:

				// Timer ran out?
				if (pThis->m_Time-- <= 0)
					DoNextCommand = TRUE ;

				break ;

			case OVERLAY_ZOOM_MODE:

				// Calculate zoom vels
				XVel = (pThis->m_FinalX - pThis->m_X) * pThis->m_ZoomFactor ;
				YVel = (pThis->m_FinalY - pThis->m_Y) * pThis->m_ZoomFactor ;

				// Move overlay
				pThis->m_X += XVel ;
				pThis->m_Y += YVel ;

				// Snap to final target
				if ((abs(XVel) < 0.25) && (abs(YVel) < 0.25))
				{
					pThis->m_X = pThis->m_FinalX ;
					pThis->m_Y = pThis->m_FinalY ;
					DoNextCommand = TRUE ;
				}
			  	break ;

			case OVERLAY_DROP_OFF_MODE:

				// Move
				pThis->m_Y += pThis->m_YVel ;
				pThis->m_YVel += pThis->m_YAccel ;

				// Off bottom of screen?
				if ((pThis->m_Y > (240+96)) || (pThis->m_Y<-90))
				{
					pThis->m_OnScreen = FALSE ;
					DoNextCommand = TRUE ;
				}

				break ;

			case OVERLAY_HORZDROP_OFF_MODE:

				// Move
				pThis->m_X += pThis->m_XVel ;
				pThis->m_XVel += pThis->m_XAccel ;

				// Off left / right of screen?
				if ((pThis->m_X > (320+96)) || (pThis->m_X<-90))
				{
					pThis->m_OnScreen = FALSE ;
					DoNextCommand = TRUE ;
				}

				break ;
		}

		// Process next command?
		if (DoNextCommand)
			pThis->m_Mode = OVERLAY_READ_SCRIPT_MODE ;

	}
	while(DoNextCommand) ;
}





/////////////////////////////////////////////////////////////////////////////
// Texture draw functions
/////////////////////////////////////////////////////////////////////////////
#if 0
// Prepare for a texture draw
//
void COnScreen__InitTextureDraw(Gfx **ppDLP, int Opacity)
{
	CTextureLoader__InvalidateTextureCache();

	gDPPipeSync((*ppDLP)++);

	gSPTexture((*ppDLP)++,
				  0x8000,
				  0x8000,
				  0, 0, G_ON);
	gDPSetTextureLUT((*ppDLP)++, G_TT_NONE);

	gDPSetCycleType((*ppDLP)++, G_CYC_1CYCLE);

	CGeometry__SetRenderMode(ppDLP, G_RM_XLU_SURF__G_RM_XLU_SURF2);

	CGeometry__SetCombineMode(ppDLP, G_CC_ROB_DECALRGBA_PRIMALPHA__G_CC_ROB_DECALRGBA_PRIMALPHA);
	gDPSetPrimColor((*ppDLP)++,
						 0, 0,				// lod for mip-mapping
						 255, 255, 255,	// rgb
						 Opacity);			// a


	TUROK_TEXPERSP(ppDLP, G_TP_NONE);
}



// Draw texture
//
void COnScreen__DrawTexture(Gfx **ppDLP,
									 void *pTexture,
									 int XPos, int YPos,
									 int TextureWidth, int TextureHeight)
{
	gDPLoadTextureBlock(((*ppDLP)++),
							  RDP_ADDRESS(pTexture), G_IM_FMT_RGBA, G_IM_SIZ_32b,
							  TextureWidth, TextureHeight, 0,
							  G_TX_NOMIRROR, G_TX_NOMIRROR,
							  G_TX_NOMASK, G_TX_NOMASK,
							  G_TX_NOLOD, G_TX_NOLOD);

   gSPTextureRectangle((*ppDLP)++,
							  (XPos << 2), (YPos << 2),
							  ((XPos + TextureWidth) << 2), ((YPos + TextureHeight) << 2),
							  G_TX_RENDERTILE,
							  0, 0, (1 << 10), (1 << 10));
}


void COnScreen__DrawScaledTexture(Gfx **ppDLP,
											void *pTexture,
											float XPos, float YPos,
											int TextureWidth, int TextureHeight,
											float XScale, float YScale)
{
	int	xstep ;
	int	ystep ;

	int xPosInt, xRightPosInt;
	int yPosInt, yBottomPosInt;

	xstep = (1<<10) ;
	if (XScale != 0.0)
		xstep *= (1/XScale) ;
	ystep = (1<<10) ;
	if (YScale != 0.0)
		ystep *= (1/YScale) ;

	xPosInt = (int) (XPos * (1 << 2));
	xRightPosInt = (int) ((XPos + TextureWidth*XScale) * (1 << 2));
	yPosInt = (int) (YPos * (1 << 2));
	yBottomPosInt = (int) ((YPos + TextureHeight*YScale) * (1 << 2));

	gDPLoadTextureBlock(((*ppDLP)++),
							  RDP_ADDRESS(pTexture), G_IM_FMT_RGBA, G_IM_SIZ_32b,
							  TextureWidth, TextureHeight, 0,
							  G_TX_NOMIRROR, G_TX_NOMIRROR,
							  G_TX_NOMASK, G_TX_NOMASK,
							  G_TX_NOLOD, G_TX_NOLOD);

   gSPTextureRectangle((*ppDLP)++,
							  xPosInt, yPosInt,
							  xRightPosInt, yBottomPosInt,
							  G_TX_RENDERTILE,
							  0, 0, xstep, ystep);
}


void COnScreen__DrawScrollTexture(Gfx **ppDLP,
										 void *pTexture,
										 int XPos, int YPos,
										 int TextureWidth, int TextureHeight,
										 int XOff, int YOff)
{
	gDPLoadTextureBlock(((*ppDLP)++),
							  RDP_ADDRESS(pTexture), G_IM_FMT_RGBA, G_IM_SIZ_32b,
							  TextureWidth, TextureHeight, 0,
							  G_TX_WRAP, G_TX_WRAP,
							  4, 4,
							  G_TX_NOLOD, G_TX_NOLOD);

   gSPTextureRectangle((*ppDLP)++,
							  (XPos << 2), (YPos << 2),
							  ((XPos + (TextureWidth-XOff)) << 2), ((YPos + (TextureHeight-YOff)) << 2),
							  G_TX_RENDERTILE,
							  (XOff<<5), (YOff<<5), (1 << 10), (1 << 10));
}

void COnScreen__DrawClipTexture(Gfx **ppDLP,
										 void *pTexture,
										 int XPos, int YPos,
										 int TextureWidth, int TextureHeight,
										 int XSize, int YSize)
{
	gDPLoadTextureBlock(((*ppDLP)++),
							  RDP_ADDRESS(pTexture), G_IM_FMT_RGBA, G_IM_SIZ_32b,
							  TextureWidth, TextureHeight, 0,
							  G_TX_NOMIRROR, G_TX_NOMIRROR,
							  G_TX_NOMASK, G_TX_NOMASK,
							  G_TX_NOLOD, G_TX_NOLOD);

   gSPTextureRectangle((*ppDLP)++,
							  (XPos << 2), (YPos << 2),
							  ((XPos + XSize) << 2), ((YPos + YSize) << 2),
							  G_TX_RENDERTILE,
							  0, 0, (1 << 10), (1 << 10));
}

#endif





/////////////////////////////////////////////////////////////////////////////
// Box draw functions
/////////////////////////////////////////////////////////////////////////////

// Prepare for box draw
//
void COnScreen__InitBoxDraw(Gfx **ppDLP)
{
	TUROK_PIPE_SYNC(ppDLP);
	TUROK_CYCLE(ppDLP, G_CYC_1CYCLE);

	CGeometry__SetRenderMode(ppDLP, G_RM_XLU_SURF__G_RM_XLU_SURF2);

	CGeometry__SetCombineMode(ppDLP, G_CC_PRIMITIVE__G_CC_PRIMITIVE);
}


// Draw box
//
#ifdef PLATFORM_PORT
/* ONE solid on-screen rect: staged on the native path (S10) or the GBI fill otherwise. Both
 * C0nScreen__DrawBox and C0nScreen__DrawBoxOutLine go through here so no fill can be left behind
 * on the GBI path when Fast3D is removed in Phase 5. */
static void onbox_fill(Gfx **ppDLP, INT32 X1, INT32 Y1, INT32 X2, INT32 Y2,
					   UINT8 Red, UINT8 Green, UINT8 Blue, UINT8 Alpha)
{
	if (on16_native_on())
		onbox_stage(ppDLP, X1, Y1, X2, Y2, Red, Green, Blue, Alpha);
#if TUROK_GBI_DL
	else
		gDPScisFillRectangle((*ppDLP)++, X1,Y1,X2,Y2) ;
#endif
}
#define	ONBOX_FILL(dl,x1,y1,x2,y2,r,g,b,a)	onbox_fill(dl,x1,y1,x2,y2,r,g,b,a)
#else
#define	ONBOX_FILL(dl,x1,y1,x2,y2,r,g,b,a)	gDPScisFillRectangle((*(dl))++, x1,y1,x2,y2)
#endif

void COnScreen__DrawBox(Gfx **ppDLP, INT32 X1, INT32 Y1, INT32 X2, INT32 Y2,
								UINT8 Red, UINT8 Green, UINT8 Blue, UINT8 Alpha)
{
	// Setup color
#if TUROK_GBI_DL
	gDPPipeSync((*ppDLP)++);
#endif
#if TUROK_GBI_DL /* ★ P5 — the fill's colour rides the staged quad's material (onbox_stage args) */
	gDPSetPrimColor((*ppDLP)++,
						 255, 255,				// LOD stuff
						 Red, Green, Blue,	// R,G,B
						 Alpha);					// Alpha
#endif

	ONBOX_FILL(ppDLP, X1,Y1,X2,Y2, Red, Green, Blue, Alpha) ;
}


// Draw box
//
void COnScreen__DrawBoxOutLine(Gfx **ppDLP, INT32 X1, INT32 Y1, INT32 X2, INT32 Y2, INT32 Thickness,
										 UINT8 Red, UINT8 Green, UINT8 Blue, UINT8 Alpha)
{
	// Setup color
#if TUROK_GBI_DL
	gDPPipeSync((*ppDLP)++);
#endif
#if TUROK_GBI_DL /* ★ P5 — see COnScreen__DrawBox */
	gDPSetPrimColor((*ppDLP)++,
						 255, 255,				// LOD stuff
						 Red, Green, Blue,	// R,G,B
						 Alpha);					// Alpha
#endif

	// Top edge
	ONBOX_FILL(ppDLP, X1,Y1, X2,Y1+Thickness, Red, Green, Blue, Alpha) ;

	// Bottom edge
	ONBOX_FILL(ppDLP, X1,Y2-Thickness, X2,Y2, Red, Green, Blue, Alpha) ;

	// Left edge
	ONBOX_FILL(ppDLP, X1,Y1+Thickness, X1+Thickness,Y2-Thickness, Red, Green, Blue, Alpha) ;

	// Right edge
	ONBOX_FILL(ppDLP, X2-Thickness,Y1+Thickness, X2,Y2-Thickness, Red, Green, Blue, Alpha) ;
}

void COnScreen__DrawHilightBox(Gfx **ppDLP, INT32 x1, INT32 y1, INT32 x2, INT32 y2, INT32 thick, BOOL invert,
										 UINT8 red, UINT8 green, UINT8 blue, UINT8 alpha)
{
	int	lr, lg, lb ;
	int	dr, dg, db ;

	lr = (invert) ? red/2 : red*2 ;
	lg = (invert) ? green/2 : green*2 ;
	lb = (invert) ? blue/2 : blue*2 ;
	dr = (invert) ? red*2 : red/2 ;
	dg = (invert) ? green*2 : green/2 ;
	db = (invert) ? blue*2 : blue/2 ;
	// draw main box
	COnScreen__DrawBox(ppDLP,
							 x1, y1,
							 x2, y2,
							 red, green, blue, alpha) ;

	// draw lines around boxes
	COnScreen__DrawBox(ppDLP,
							 x1, y1,
							 x2, y1+thick,
							 lr,lg,lb, alpha) ;
	COnScreen__DrawBox(ppDLP,
							 x2-thick, y1,
							 x2, y2,
							 lr,lg,lb, alpha) ;
	COnScreen__DrawBox(ppDLP,
							 x1, y2-thick,
							 x2, y2,
							 dr,dg,db, alpha) ;
	COnScreen__DrawBox(ppDLP,
							 x1, y1,
							 x1+thick, y2,
							 dr,dg,db, alpha) ;
}





/////////////////////////////////////////////////////////////////////////////
// Misc draw functions
/////////////////////////////////////////////////////////////////////////////
#if 0
void COnScreen__DrawGridGraphic(Gfx **ppDLP, CGridGraphic *Grid, INT16 XPos, INT16 YPos)
{
	UINT32 	X, XCount, YCount, Size ;
	UINT8		*Data = Grid->m_pData ;

	ASSERT((Grid->m_BlocksAcross > 0) && (Grid->m_BlocksDown > 0)) ;
	ASSERT((Grid->m_BlockWidth == 16) && (Grid->m_BlockHeight == 16)) ;

	Size = Grid->m_BlockWidth * Grid->m_BlockHeight * 4 ;
	YCount = Grid->m_BlocksDown;
	while(YCount--)
	{
		XCount = Grid->m_BlocksAcross ;
		X = XPos ;
		while(XCount--)
		{
			COnScreen__DrawTexture(ppDLP, (void *)Data,
										  X, YPos,
										  Grid->m_BlockWidth, Grid->m_BlockHeight) ;

			X += Grid->m_BlockWidth ;
			Data += Size ;
		}

		YPos += Grid->m_BlockHeight ;
	}
}


void COnScreen__DrawScaledGridGraphic(Gfx **ppDLP, CGridGraphic *Grid, float XPos, float YPos, float XScale, float YScale)
{
	float 	X, XCount, YCount ;
	INT32		Size ;
	UINT8		*Data = Grid->m_pData ;


//	rmonPrintf("w:%d h:%d pw:%d ph:%d\r\n", Grid->m_BlocksAcross, Grid->m_BlocksDown,
//					Grid->m_BlockWidth, Grid->m_BlockHeight) ;

	ASSERT((Grid->m_BlocksAcross > 0) && (Grid->m_BlocksDown > 0)) ;
	ASSERT((Grid->m_BlockWidth == 16) && (Grid->m_BlockHeight == 16)) ;

	Size = Grid->m_BlockWidth * Grid->m_BlockHeight * 4 ;
	YCount = Grid->m_BlocksDown;
	while(YCount--)
	{
		XCount = Grid->m_BlocksAcross ;
		X = XPos ;
		while(XCount--)
		{
			COnScreen__DrawScaledTexture(ppDLP, (void *)Data,
												 X, YPos,
												Grid->m_BlockWidth, Grid->m_BlockHeight,
												XScale, YScale) ;

			X += Grid->m_BlockWidth * XScale ;
			Data += Size ;
		}

		YPos += Grid->m_BlockHeight * YScale ;
	}
}
#endif



#if 0
// --------------------------------------------------------------------------
// --------------------------------------------------------------------------
// --------------------------------------------------------------------------
// --------------------------------------------------------------------------
// based on 8 32x16 blocks (256 wide texture), single block high
// effectively displaying 2 32x16 blocks with correct shift
#define		COMPASS_WIDTH		(2*32)
#define		COMPASS_MAXBLOCKS	(8)

void COnScreen__DrawCompassGraphic(Gfx **ppDLP, C16BitGraphic *Grid, INT16 XPos, INT16 YPos)
{
	UINT32 	x, pixels ;
	void		*image, *opacity ;
	int		block = 0;
	UINT8		*Part = Grid->m_pPart ;

	CGameObjectInstance	*pTurok ;
	FLOAT						yrot, delta ;
	INT32						Shift ;

	COnScreen		*pThis = &GetApp()->m_OnScreen ;


	// get a pointer to the player and extract the view direction (in radians)
	pTurok = CEngineApp__GetPlayer(GetApp());
	yrot = pTurok->m_RotY ;

	// convert radian direction to texel coordinates (-pi to pi)
	yrot += (3.141592654) ;
	Shift = yrot * (COMPASS_MAXBLOCKS * 32) / (2*3.141592654) ;


	// work out difference and check for wrapping wrong direction
	delta = Shift - pThis->m_CompassPos;
	if (delta > 128)
		delta = delta - (COMPASS_MAXBLOCKS*32) ;
	else if (delta < -128)
		delta = delta + (COMPASS_MAXBLOCKS*32) ;
	delta -= pThis->m_CompassAccel;

	// dampen the acceleration to stop it looking crap
	pThis->m_CompassAccel += (delta /8) ;
	if (fabs(pThis->m_CompassAccel) < 0.1)
		pThis->m_CompassAccel = 0 ;

	pThis->m_CompassPos += pThis->m_CompassAccel ;
	if (pThis->m_CompassPos > (COMPASS_MAXBLOCKS*32))
		pThis->m_CompassPos -= (COMPASS_MAXBLOCKS*32) ;
	else if (pThis->m_CompassPos < 0)
		pThis->m_CompassPos += (COMPASS_MAXBLOCKS*32) ;


	// use correct shift value
	Shift = pThis->m_CompassPos ;



	// make this be the centre of the compass
	Shift -= (COMPASS_WIDTH / 2) ;
	Shift += 8 ;							// take a bit more of to centre letter (16wide)
	if (Shift <0)
		Shift += (COMPASS_MAXBLOCKS *32) ;


	Shift %= 256 ;
	while (Shift > 32)
	{
		Part += (32*16*2) + (32*16/2) ;
		Part += 8 ;
		block++ ;
		Shift -= 32 ;
	}
	x = XPos ;

	// loop through each block
	pixels = 0;
	while (pixels < (COMPASS_WIDTH-32))
	{
		image = ((C16BitPart *)Part)->m_pData ;
		opacity = ((C16BitPart *)Part)->m_pData + (32*16*2);
		COnScreen__Draw16BitScrollTexture(ppDLP,
									  image, opacity,
									  x, YPos,
									  32, 16,				// width , height
									  Shift, 0) ;

		// move along to next x position
		x += (32-Shift) ;

		// point to next block to draw, wrap to start if necessary
		Part += (32*16*2) + (32*16/2) ;
		Part += 8 ;
		block++ ;
		if (block >= COMPASS_MAXBLOCKS)
		{
			Part = Grid->m_pPart ;
			block = 0 ;
		}

		// advance pixels drawn
		pixels += (32-Shift) ;

		// amount of next block to skip
		Shift = 0 ;
	}

	// last block is special case to clip right edge
	// 16 or less pixels left to draw
	pixels = COMPASS_WIDTH - pixels ;

	image = ((C16BitPart *)Part)->m_pData ;
	opacity = ((C16BitPart *)Part)->m_pData + (32*16*2);
	COnScreen__Draw16BitClipTexture(ppDLP,
								  image, opacity,
								  x, YPos,
								  32, 16,				// width, height
								  pixels, 16) ;		// height
}
#endif



// --------------------------------------------------------------------------
// --------------------------------------------------------------------------
// --------------------------------------------------------------------------
// draw a bar for health etc..
#define	ACTUALBAR_WIDTH		108
#define	BAR_WIDTH		112
#define	BAR_HEIGHT		9

void COnScreen__DrawBarGraphic(Gfx **ppDLP, s16 X, s16 Y, float pos, float opacity)
{
	s16	width = ACTUALBAR_WIDTH * pos ;

	// make sure something is drawn...
	if ((width == 0) && (pos !=0.0))
		width = 1 ;

#ifdef PLATFORM_PORT
	/* ★★ S10 (iter 304) — THE BAR IS STAGED (it was the LAST 2-D GBI draw).
	 *
	 * The bar is the same two-tile `G_CC_MULTIBIT_ALPHA` pair the font uses (geometry.h:102-104), so
	 * it rides the TWO-UNIT stager that already exists for glyphs (`onfont_tex2` + `s_on16_tex1`,
	 * onscrn.c:3530 / :3594): tile0 = `GradientOverlay` (the coverage, i.e. the alpha row
	 * `TEXEL0*ENV`) and tile1 = `BarGradient` (the `(ENV-PRIM)*TEXEL1+PRIM` rgb ramp). Which block
	 * is which tile is not guessed: `_gDPLoadTextureBlock_4b` takes the TMEM address as its 4th
	 * argument (lib/ultralib/include/PR/gbi.h:3762), the first call parks BarGradient at 256, the
	 * manual `gDPSetTile(tile 1, tmem 256)` (:2569) re-declares that same tile 1, and the second
	 * load (the plain `gDPLoadTextureBlock_4b`, TMEM 0) becomes tile 0 — and Fast3D indexes loaded
	 * images by TMEM address (`rdp.loaded_texture[tmem]`, port/fast3d/gfx_pc.cpp:1384), so the
	 * reference's TEXEL1 really is BarGradient.
	 *
	 * ★ THE MISSING STATE HALF: this function re-sets PRIM (139,78,59) and ENV (193,172,106,opacity)
	 * but had never published them to the native latches, so a staged bar inherited whatever
	 * `COnScreen__Init16BitDraw` left (`on16_env(255,255,255,opacity)`, onscrn.c:1057) — a white ramp.
	 * The reference's own DL state after these two emits IS the bar's pair, so latching them here is
	 * the correct mirror, not an override (every later 2-D consumer latches its own first).
	 *
	 * `u1 = width/BAR_WIDTH` because the texrect spans `X .. X+width` (108*pos px) across a 112-wide
	 * block at 1 texel/pixel, i.e. it draws a CLIPPED LEFT part of the gradient (the `u1` contract
	 * documented at onscrn.c:3571). */
	on16_prim(139, 78, 59);
	on16_env(193, 172, 106, (int) opacity);
	if (on16_native_on() && on16_font_on())
	{
		TGfxTex	t0, t1;

		if (onfont_tex2(RDP_ADDRESS(GradientOverlay), RDP_ADDRESS(BarGradient),
		                BAR_WIDTH, BAR_HEIGHT, &t0, &t1))
		{
			s_on16_tex1 = t1;
			if (on16_stage_uv(ppDLP, t0, (float) X, (float) Y,
			                  (float) width, (float) BAR_HEIGHT,
			                  (float) width / (float) BAR_WIDTH))
				return;
			s_on16_tex1 = TGFX_NULL;
		}
	}
#endif /* PLATFORM_PORT */

/* ★ P5 (TUROK_GBI_DL=0): with the bar staged above, this whole body is a dead GBI consumer and
 * compiles out. It was the LAST one — unstaging it is what lets `CGeometry__SetCombineMode`'s emit
 * be gated too (iter 303 measured that deleting that emit while this texrect survived dropped the
 * boss bar: AE 3888 on `walk6000`). */
#if TUROK_GBI_DL
	gDPPipeSync((*ppDLP)++);
	CGeometry__SetCombineMode(ppDLP, G_CC_MULTIBIT_ALPHA__G_CC_PASS2);
	CGeometry__SetRenderMode(ppDLP, G_RM_XLU_SURF__G_RM_XLU_SURF2);

	_gDPLoadTextureBlock_4b((*ppDLP)++,
									RDP_ADDRESS(BarGradient), 256, G_IM_FMT_I,
									BAR_WIDTH, BAR_HEIGHT, 0,
									G_TX_NOMIRROR, G_TX_NOMIRROR,
								   G_TX_NOMASK, G_TX_NOMASK,
									G_TX_NOLOD, G_TX_NOLOD);

	gDPSetTile((*ppDLP)++,
				  G_IM_FMT_I, G_IM_SIZ_4b, BAR_WIDTH/16, 256, 1,
				  0,
				  0, 0, 0,
				  0, 0, 0);
	gDPSetTileSize((*ppDLP)++,
						1, 0, 0,
						(BAR_WIDTH-1)<< 2, (BAR_HEIGHT-1)<< 2);


	gDPSetPrimColor((*ppDLP)++,
						 0, 0,
						 139, 78, 59,			//0, 200, 200,				// right rgb
						 255);			// unused a
	gDPSetEnvColor((*ppDLP)++,
						 193, 172, 106,		//200, 0, 200, 	// left rgb
						opacity);	  				// a

	gDPLoadTextureBlock_4b((*ppDLP)++,
							  RDP_ADDRESS(GradientOverlay), G_IM_FMT_I,
							  BAR_WIDTH, BAR_HEIGHT, 0,
							  G_TX_NOMIRROR, G_TX_NOMIRROR,
							  G_TX_NOMASK, G_TX_NOMASK,
							  G_TX_NOLOD, G_TX_NOLOD);
#ifdef PLATFORM_PORT
	/* ★★ S10 (iter 95) — THE MEASUREMENT THAT KEPT THIS BAR ON THE GBI PATH FOR 200 ITERATIONS.
 * ★ SUPERSEDED (iter 304): the bar IS staged now — the block at the head of this function. The
 * observation below stands (the iter-95 fold really did render a flat bar) but its INFERENCE did
 * not survive: the fold was fed the WRONG PRIM/ENV (the bar never published its own pair to
 * `s_on16_prim`/`s_on16_env`, so it inherited `COnScreen__Init16BitDraw`'s white), and it was the
 * single-texture precombine rather than the two-unit combiner the reference evaluates. Both are
 * fixed; the numbers are re-measured in findings/p5-the-bar-is-staged-and-the-gbi-2d-layer-is-complete.md.
 * OLD NOTE, KEPT VERBATIM AS THE RECORD:
 * `COnScreen__DrawBarGraphic` is the health / boss / air bar: the SAME `G_CC_MULTIBIT_ALPHA` pair as
 * the font (:2500), with tile1 = `BarGradient` (the PRIM->ENV ramp) and tile0 = `GradientOverlay`
 * (the coverage), so `onfont_tex(GradientOverlay, BarGradient, BAR_WIDTH, BAR_HEIGHT, ...)` folds it
 * and `on16_stage_uv(..., u1 = width/BAR_WIDTH)` expresses the texrect's `X .. X+width` clip.
 *
 *	MEASURED (w6000, frame 120, `w6000`'s boss bar: 971 px differ, max 169): the GBI arm draws the
 *	bar with a proper horizontal ramp (the middle row reaches ENV.r = 193 at full coverage), while
 *	the folded quad is FLAT at ~40 across all 108 px. `TUROK_TEX_CENSUS=1` proves the texture IS
 *	created and IS re-created per opacity step of the fade-in (three distinct 112x9 creations), so
 *	the fold RUNS — and the font path proves the QUADS_NDC uv advance works (a glyph's coverage can
 *	only appear if u AND v advance). The open question is therefore inside the fold's inputs for the
 *	bar: the latched ENV.a (the bar's `opacity` is a per-frame fade, unlike the font's 255) and/or
 *	`GradientOverlay`'s runtime nibbles vs the header's. Next probes: `TUROK_NATIVE_ALPHALOG` /
 *	`TUROK_TEX_CENSUS` on a frame where the boss bar is fully faded in, or a texture-dump lever.
 * Leaving it on the GBI path is the honest state: a faint-but-wrong bar is worse than the measured
 * 0.05 mae the GBI arm already delivers.
 *
 * ★ CONSEQUENCE (iter 303, RESOLVED iter 304): while this texrect was still a raw GBI draw it
 * CONSUMED the interpreter's combine word, so `CGeometry__SetCombineMode`'s emit was NOT gateable by
 * `TUROK_GBI_DL` (gating it made the boss bar disappear from a `TUROK_GBI_DL=0` build, AE 3888).
 * The bar is staged now (the block at the head of this function), so this body is dead under
 * `TUROK_GBI_DL=0` and the combine emit is the next deletable (DONE iter 305) — see
 * findings/p5-the-bar-is-staged-and-the-gbi-2d-layer-is-complete.md. */
#endif
   gSPTextureRectangle((*ppDLP)++,
							  X<<2, Y<<2,
							  (X+width)<<2, (Y+BAR_HEIGHT)<<2,
							  G_TX_RENDERTILE,
							  0, 0, 1<<10, 1<<10);
#endif /* TUROK_GBI_DL */

}



// --------------------------------------------------------------------------
// draw digits
//
void COnScreen__DrawDigits(Gfx **ppDLP,
									int nNumber,
									int nX,
									int nY)
{
	// declare vars
	int	num1000,
			num100,
		   num10,
			num1,
			num,
			negative ;

	int	cnt,
		   maxcnt;


	// make sure correct sign
	negative = FALSE ;
	if (nNumber < 0)
	{
		nNumber = -nNumber ;
		negative = TRUE ;
	}

	// valid number count ?
	if (nNumber >= 0)
	{
		// calculate digits for number
		num1000 =  nNumber * 0.001;
		num100  = (nNumber - (num1000*1000)) * 0.01;
		num10   = (nNumber - (num1000*1000) - (num100*100)) * 0.1;
		num1    =  nNumber - (num1000*1000) - (num100*100) - (num10*10);

		// how many digits to draw (remove leading zeros)
// made left justified by carl, on the basis of it looking nicer!
// I just took out all this nx +- stuff here...
//		nX -= (4-nDigits) * (nNumWidth+nNumSpacer);
		maxcnt = 4-1;
		if (num1000==0)
		{
			maxcnt--;
//			nX += (nNumWidth+nNumSpacer);
			if (num100==0)
			{
				maxcnt--;
//				nX += (nNumWidth+nNumSpacer);
				if (num10==0)
				{
					maxcnt--;
//					nX += (nNumWidth+nNumSpacer);
				}
			}
		}

		// draw negative sign if needed
		if (negative)
	  	{
			COnScreen__Draw16BitGraphic(ppDLP, (C16BitGraphic *)FontMinus, nX, nY) ;
	  		nX += (ONSCRN_ALIGNEDWIDTH+ONSCRN_NUMERAL_SPACER);
	  	}
		// draw number digits
		for (cnt=maxcnt; cnt>=0; cnt--)
		{
			switch (cnt)
			{
				case 3:
					num = num1000;
					break;

				case 2:
					num = num100;
					break;

				case 1:
					num = num10;
					break;

				case 0:
					num = num1;
					break;
			}

			if (num>=0 && num<=9)
				COnScreen__Draw16BitGraphic(ppDLP, (C16BitGraphic *)pNumbers[num], nX, nY) ;

	  		nX += (ONSCRN_ALIGNEDWIDTH+ONSCRN_NUMERAL_SPACER);
		}
	}
}


// -------------------------------------------------------------------------------------------------------------
//
// Prepare for a font draw
//
// -------------------------------------------------------------------------------------------------------------
void COnScreen__InitFontDraw(Gfx **ppDLP)
{
/* ★ P5 (TUROK_GBI_DL=0): the font prologue is PURE emit — the three state words below
 * (`gSPTexture` / texture-LUT / perspective / filter) have no native reader (the staged glyph
 * quad carries its sampler in `TGfxMaterial.key.flags`, onscrn.c:3745), and the FontRamp TMEM
 * load is only ever read by the GBI glyph texrect, which is gated out below. What STAYS is the
 * decision half: the two `Set*Mode` calls (they set `current_combine_mode`/`current_render_mode`,
 * which the staged 2-D quads copy), the `s_on16_tex_point` latch (the native twin of
 * `G_TF_BILERP`), `FontType` and the default colour/scale. */
#if TUROK_GBI_DL
	gDPPipeSync((*ppDLP)++);
	gDPSetCycleType((*ppDLP)++, G_CYC_2CYCLE);
#endif

	CGeometry__SetCombineMode(ppDLP, G_CC_MULTIBIT_ALPHA__G_CC_PASS2);
	CGeometry__SetRenderMode(ppDLP, G_RM_XLU_SURF__G_RM_XLU_SURF2);

#if TUROK_GBI_DL
	gSPTexture((*ppDLP)++,
				  0x8000,
				  0x8000,
				  0, 0, G_ON);
	gDPSetTextureLUT((*ppDLP)++, G_TT_NONE);

	TUROK_TEXPERSP(ppDLP, G_TP_NONE);
	TUROK_TEXFILTER(ppDLP, G_TF_BILERP);
#endif
#ifdef PLATFORM_PORT
	s_on16_tex_point = 0;          /* the font path samples bilinear (the line above) */
#endif

#ifdef KANJI
	FontType = KANJI_FONT ;
#else
	FontType = LARGE_FONT ;
#endif

#if TUROK_GBI_DL
	/* The FontRamp TMEM tile-1 load: read ONLY by the GBI glyph texrect's `G_CC_MULTIBIT_ALPHA`
	 * (TILE1 = the ramp). The native glyph arms hand the same `FontRamp` to `onfont_tex` /
	 * `onfont_tex2` directly (onscrn.c:3410), so with the display-list build off this load has no
	 * consumer. */
	_gDPLoadTextureBlock_4b((*ppDLP)++,
									RDP_ADDRESS(FontRamp), 256, G_IM_FMT_I,
									16, 16, 0,
									G_TX_WRAP, G_TX_WRAP,
									4, 4,
									G_TX_NOLOD, G_TX_NOLOD);

	gDPSetTile((*ppDLP)++,
				  G_IM_FMT_I, G_IM_SIZ_4b, 1, 256, 1,
				  0,
				  0, 0, 0,
				  0, 0, 0);
	gDPSetTileSize((*ppDLP)++,
						1, 0, 0,
						15 << 2, 15 << 2);
#endif /* TUROK_GBI_DL */

	// set the default color
	COnScreen__SetFontColor(ppDLP, 200, 200, 138,
									86, 71,47) ;
	// set the default scale
	COnScreen__SetFontScale(1.0, 1.0) ;

	GetApp()->m_OnScreen.m_ShadowXOff = 2 ;
	GetApp()->m_OnScreen.m_ShadowYOff = 2 ;

}

void COnScreen__SetFontColor(Gfx **ppDLP, int tr, int tg, int tb, int br, int bg, int bb)
{
	GetApp()->m_OnScreen.m_TopR = tr ;
	GetApp()->m_OnScreen.m_TopG = tg ;
	GetApp()->m_OnScreen.m_TopB = tb ;
	GetApp()->m_OnScreen.m_BottomR = br ;
	GetApp()->m_OnScreen.m_BottomG = bg ;
	GetApp()->m_OnScreen.m_BottomB = bb ;
}

void COnScreen__SetFontScale(float XScale, float YScale)
{
	GetApp()->m_OnScreen.m_FontXScale = XScale ;
	GetApp()->m_OnScreen.m_FontYScale = YScale ;
}

/* ★ P5 (TUROK_GBI_DL=0): the three `Prepare*Font` calls are a ramp reload + a `FontType`
 * decision. Only the RELOAD is emit (the GBI glyph texrect's TILE1); `FontType` is read by every
 * text path (native included, onscrn.c:3070) so it stays unconditional. */
void COnScreen__PrepareLargeFont(Gfx **ppDLP)
{
	FontType = LARGE_FONT ;
#if TUROK_GBI_DL
	_gDPLoadTextureBlock_4b((*ppDLP)++,
									RDP_ADDRESS(FontRamp), 256, G_IM_FMT_I,
									16, 16, 0,
									G_TX_WRAP, G_TX_WRAP,
									4, 4,
									G_TX_NOLOD, G_TX_NOLOD);
#else
	(void)ppDLP;
#endif
}

void COnScreen__PrepareKanjiFont(Gfx **ppDLP)
{
	FontType = KANJI_FONT ;
#if TUROK_GBI_DL
	_gDPLoadTextureBlock_4b((*ppDLP)++,
									RDP_ADDRESS(FontRamp), 256, G_IM_FMT_I,
									16, 16, 0,
									G_TX_WRAP, G_TX_WRAP,
									4, 4,
									G_TX_NOLOD, G_TX_NOLOD);
#else
	(void)ppDLP;
#endif
}


void COnScreen__PrepareSmallFont(Gfx **ppDLP)
{
	FontType = SMALL_FONT ;
#if TUROK_GBI_DL
	_gDPLoadTextureBlock_4b((*ppDLP)++,
									RDP_ADDRESS(FontRamp), 256, G_IM_FMT_I,
									16, 8, 0,
									G_TX_WRAP, G_TX_WRAP,
									4, 3,
									G_TX_NOLOD, G_TX_NOLOD);
#else
	(void)ppDLP;
#endif
}

void COnScreen__PrepareNintendoFont(Gfx **ppDLP)
{
	COnScreen__PrepareSmallFont(ppDLP) ;
	FontType = NINTENDO_FONT ;
}




// --------------------------------------------------------------------------
// Draw 4bit texture combined with 4bit opacity for font
// --------------------------------------------------------------------------

/* ★ P5 (TUROK_GBI_DL=0): this static display list is the GBI glyph's ramp/tile ramp — its only
 * reference is the gated fall-back body in `COnScreen__DrawFontTexture`, so it leaves with it. */
#if TUROK_GBI_DL
#if TUROK_GBI_DL
Gfx font_texture_load_16x16_dl[] =
{
	gsDPSetTile(G_IM_FMT_I, G_IM_SIZ_16b, 0, 0, G_TX_LOADTILE, 0,
		G_TX_CLAMP, 4, G_TX_NOLOD, G_TX_CLAMP, 4, G_TX_NOLOD),
	gsDPLoadSync(),
	gsDPLoadBlock(G_TX_LOADTILE, 0, 0, (((16)*(16)+3)>>2)-1, CALC_DXT_4b(16)),
	gsDPPipeSync(),
	gsDPSetTile(G_IM_FMT_I, G_IM_SIZ_4b, ((((16)>>1)+7)>>3), 0,
		G_TX_RENDERTILE, 0, G_TX_CLAMP, 4, G_TX_NOLOD, G_TX_CLAMP, 4,
		G_TX_NOLOD),
	gsDPSetTileSize(G_TX_RENDERTILE, 0, 0,
		((16)-1) << G_TEXTURE_IMAGE_FRAC,
		((16)-1) << G_TEXTURE_IMAGE_FRAC),

	gsSPEndDisplayList(),
};
#endif /* TUROK_GBI_DL */
#endif /* TUROK_GBI_DL */
void COnScreen__DrawFontTexture(Gfx **ppDLP,
										void *pTexture,
										float XPos, float YPos,
										float XScale, float YScale)
{
#ifdef PLATFORM_PORT
	/* ★ S10 (iter 95): one precombined RGBA32 quad replaces the two-tile (glyph x FontRamp) GBI
	 * texrect below. No texture-image/load/texrect is emitted on this path, so nothing downstream
	 * can inherit tile 0 — every other 2-D consumer sets its own texture image before drawing. If
	 * anything refuses (cache full, seam off), fall through to the untouched GBI path. */
	if (on16_native_on() && on16_font_on())
	{
		TGfxTex tnat;
		/* `TUROK_NATIVE_FONT=2` = the EXACT two-unit glyph: TWO tiles, so the combiner performs the
		 * reference's own two bilinear samples (findings/s10-glyph-residual-is-the-precombine-not-
		 * the-placement.md). `=1` keeps the single-texture precombine as the A/A control. */
		if (on16_font_on() == 2)
		{
			TGfxTex tnat1;
			if (onfont_tex2(pTexture, FontRamp, 16, 16, &tnat, &tnat1))
			{
				s_on16_tex1 = tnat1;
				if (on16_stage_texrect(ppDLP, tnat, XPos, YPos, 16.0f * XScale, 16.0f * YScale))
					return;
				s_on16_tex1 = TGFX_NULL;
			}
		}
		else
		{
			tnat = onfont_tex(pTexture, FontRamp, 16, 16, s_on16_prim, s_on16_env);
			if (on16_stage_texrect(ppDLP, tnat, XPos, YPos, 16.0f * XScale, 16.0f * YScale))
				return;
		}
	}
#endif
/* ★ P5 (TUROK_GBI_DL=0): the fall-back below is a PURE GBI glyph texrect (texture image + the
 * static ramp/tile display list + one `gSPTextureRectangle`). Its native twin is the staged
 * two-unit glyph above, which rebuilds the SAME information from `pTexture` + `FontRamp` +
 * the latched PRIM/ENV (`s_on16_prim`/`s_on16_env`), so with the display-list build off nothing
 * reads these words and the whole body compiles out. Last-resort bail: if the stager refuses
 * (texture cache full) the glyph is simply not drawn, exactly like `Draw16BitTexture`. */
#if TUROK_GBI_DL
	int	xstep ;
	int	ystep ;

	int xPosInt, xRightPosInt;
	int yPosInt, yBottomPosInt;

	xstep = (1<<10) ;
	if (XScale != 0.0)
		xstep *= (1/XScale) ;
	ystep = (1<<10) ;
	if (YScale != 0.0)
		ystep *= (1/YScale) ;

	xPosInt = (int) (XPos * (1 << 2));
	xRightPosInt = (int) ((XPos + 16*XScale) * (1 << 2));
	yPosInt = (int) (YPos * (1 << 2));
	yBottomPosInt = (int) ((YPos + 16*YScale) * (1 << 2));



	// detail tile uses first mip-map level tiled 4x4

/*
	gDPLoadTextureBlock_4b((*ppDLP)++,
							  RDP_ADDRESS(pTexture), G_IM_FMT_I,
							  16, 16, 0,
							  G_TX_CLAMP, G_TX_CLAMP,
							  4, 4,
							  G_TX_NOLOD, G_TX_NOLOD);
*/

	// make shadows efficient!!!
	// do this type thing for all on screen draw stuff!

	gDPSetTextureImage((*ppDLP)++, G_IM_FMT_I, G_IM_SIZ_16b, 1, RDP_ADDRESS(pTexture));
	gSPDisplayList((*ppDLP)++,	RSP_ADDRESS(font_texture_load_16x16_dl));

   gSPTextureRectangle((*ppDLP)++,
							  xPosInt, yPosInt,
							  xRightPosInt, yBottomPosInt,
							  G_TX_RENDERTILE,
							  0, 0, xstep, ystep);
#else
	(void)ppDLP; (void)pTexture; (void)XPos; (void)YPos; (void)XScale; (void)YScale;
#endif /* TUROK_GBI_DL */
}

void COnScreen__DrawSmallFontTexture(Gfx **ppDLP,
										void *pTexture,
										float XPos, float YPos,
										float XScale, float YScale)
{
#ifdef PLATFORM_PORT
	/* ★ S10 (iter 95): the small font is a 16x8 I4 glyph against the SAME 16x16 FontRamp, so the
	 * precombine is the same helper at (16,8) — tile 1 samples the same s/t for a 16x8 rect. */
	if (on16_native_on() && on16_font_on())
	{
		TGfxTex tnat;
		if (on16_font_on() == 2)
		{
			TGfxTex tnat1;
			if (onfont_tex2(pTexture, FontRamp, 16, 8, &tnat, &tnat1))
			{
				s_on16_tex1 = tnat1;
				if (on16_stage_texrect(ppDLP, tnat, XPos, YPos, 16.0f * XScale, 8.0f * YScale))
					return;
				s_on16_tex1 = TGFX_NULL;
			}
		}
		else
		{
			tnat = onfont_tex(pTexture, FontRamp, 16, 8, s_on16_prim, s_on16_env);
			if (on16_stage_texrect(ppDLP, tnat, XPos, YPos, 16.0f * XScale, 8.0f * YScale))
				return;
		}
	}
#endif
#if TUROK_GBI_DL /* ★ P5 — same class as `DrawFontTexture`: pure GBI glyph emit, native twin staged */
	int	xstep ;
	int	ystep ;

	int xPosInt, xRightPosInt;
	int yPosInt, yBottomPosInt;

	xstep = (1<<10) ;
	if (XScale != 0.0)
		xstep *= (1/XScale) ;
	ystep = (1<<10) ;
	if (YScale != 0.0)
		ystep *= (1/YScale) ;

	xPosInt = (int) (XPos * (1 << 2));
	xRightPosInt = (int) ((XPos + 16*XScale) * (1 << 2));
	yPosInt = (int) (YPos * (1 << 2));
	yBottomPosInt = (int) ((YPos + 8*YScale) * (1 << 2));

	gDPLoadTextureBlock_4b((*ppDLP)++,
							  RDP_ADDRESS(pTexture), G_IM_FMT_I,
							  16, 8, 0,
							  G_TX_CLAMP, G_TX_CLAMP,
							  4, 3,
							  G_TX_NOLOD, G_TX_NOLOD);
   gSPTextureRectangle((*ppDLP)++,
							  xPosInt, yPosInt,
							  xRightPosInt, yBottomPosInt,
							  G_TX_RENDERTILE,
							  0, 0, xstep, ystep);
#else
	(void)ppDLP; (void)pTexture; (void)XPos; (void)YPos; (void)XScale; (void)YScale;
#endif /* TUROK_GBI_DL */
}






// --------------------------------------------------------------------------
// write string in current format
// --------------------------------------------------------------------------
void COnScreen__WriteText(Gfx **ppDLP, char *String, float nX, float nY, float XScale, float YScale)
{
	int	c ;
	CGridGraphic	*font ;

	while (*String)
	{
		c = *String ;

		if (c>=0x30 && c<=0x39)
			COnScreen__DrawFontTexture(ppDLP, (CGridGraphic *)pNumbers4Bit[c-0x30], nX, nY, XScale, YScale) ;
		else
		{
			font = NULL ;

			if (c == '.')
				font = (CGridGraphic *)FontPeriod ;
			else if (c == ',')
				font = (CGridGraphic *)FontComma ;
			else if (c == '(')
				font = (CGridGraphic *)FontQuoteL ;
			else if (c == ')')
				font = (CGridGraphic *)FontQuoteR ;
			else if (c == '@')
				font = (CGridGraphic *)FontCopyRight ;
			else if (c == '^')
				font = (CGridGraphic *)FontLittleC ;
			else if (c == '#')
				font = (CGridGraphic *)FontTrademark ;
#ifdef GERMAN
			else if (c == '<')
				font = (CGridGraphic *)FontGermanA ;
			else if (c == '>')
				font = (CGridGraphic *)FontGermanO ;
			else if (c == '/')
				font = (CGridGraphic *)FontGermanU ;
#endif
			else
			{
				c &= 0x1f ;
				if (c)
					font = (CGridGraphic *)pFont[c-1] ;
			}

			if (font)
				COnScreen__DrawFontTexture(ppDLP, font, nX, nY, XScale, YScale) ;
		}
  		nX += (12 *XScale);

		String++ ;
	}
}

void COnScreen__WriteKanjiText(Gfx **ppDLP, u8 *String, float nX, float nY, float XScale, float YScale)
{
#ifdef KANJI
	int	c ;
	CGridGraphic	*font ;

	while (*String != 255)
	{
		c = *String ;

		if (c != 0xeb)
		{
			font = (CGridGraphic *)pKanjiFont[c] ;

			if (font)
				COnScreen__DrawFontTexture(ppDLP, font, nX, nY, XScale, YScale) ;
		}
  		nX += (16 *XScale);

		String++ ;
	}
#else
	ASSERT(FALSE);
#endif
}


void COnScreen__WriteSmallText(Gfx **ppDLP, char *String, float nX, float nY, float XScale, float YScale)
{
	int	c ;

	while (*String)
	{
		c = *String ;

		if (FontType == SMALL_FONT)
		{
			if (c==' ')
				c = 0;
			else if (c>=0x30 && c<=0x39)
				c -= 0x20 ;
			else if ((c>='a' && c<='z') || (c>='A' && c<='Z'))
				c = (c &0x1f) + 0x19 ;
			else
			{
				switch (c)
				{
					case '!':	c = 0x34 ; break ;
					case '"':	c = 0x35 ; break ;
					case '#':	c = 0x36 ; break ;
					case 0x27:	c = 0x37 ; break ;	// '
					case '*':	c = 0x38 ; break ;
					case '+':	c = 0x39 ; break ;
					case ',':	c = 0x3a ; break ;
					case '-':	c = 0x3b ; break ;
					case '.':	c = 0x3c ; break ;
					case '/':	c = 0x3d ; break ;
					case ':':	c = 0x3e ; break ;
					case '=':	c = 0x3f ; break ;
					case '?':	c = 0x40 ; break ;
					case '@':	c = 0x41 ; break ;
					case '(':	c = 0x0d ; break ;
					case ')':	c = 0x0e ; break ;
					case '{':	c = 0x0b ; break ;
					case '}':	c = 0x0c ; break ;
					case '&':	c = 0x0a ; break ;


					default:		c = 0 ;

				}
			}
			if (c)
				COnScreen__DrawSmallFontTexture(ppDLP, &SmallFont[c*64], nX, nY, XScale, YScale) ;
		}
		// nintendo format
		else
		{
			if ((c > 0x09) && (c!=15))
				COnScreen__DrawSmallFontTexture(ppDLP, &SmallFont[c*64], nX, nY, XScale, YScale) ;
		}

  		nX += (8 *XScale);

		String++ ;
	}
}



// --------------------------------------------------------------------------
// Draw a string with drop shadow, in the desired colors
// --------------------------------------------------------------------------
void COnScreen__DrawText(Gfx **ppDLP,
								 char *String,
								 int nX, int nY,
								 int Opacity, BOOL centre, BOOL shadow)
{
	float	x, y ;
	float	len ;
	char	*Source ;

	u8	*string ;

	COnScreen	*pThis = &GetApp()->m_OnScreen ;

	if (centre)
	{
		if (FontType == LARGE_FONT)
			/* Centre on the 12px advance width — this is CORRECT (measured), and identical on N64 and PC.
			 * NOTE: a prior PC-only "fix" (5a8d602) added a 4*scale overhang here on the theory that LARGE_FONT
			 * glyphs draw into a 16px cell but advance 12px, so the ink overhangs the advance by 4px. That is
			 * FALSE: decoding the I4 glyph atlas (overlay/font/*.h, 16x16 4bpp) shows the ink of every glyph
			 * lives in cell columns 0..12 — the rightmost ~4 columns (12..15) are always blank padding, so the
			 * ink never spills past the 12px advance. The correct centring addend beyond strlen*12 is the first
			 * glyph's left-ink column + the last glyph's right-ink edge - 12, which across the option strings is
			 * 0 +/- 1 px (mean +0.2). So strlen*12 already centres to sub-pixel accuracy; the +4 overcorrected,
			 * shifting every centred string 2*scale (~2 N64px, ~10 screen px at 1600w) LEFT of the box centre. */
			len = strlen(String) *(12*pThis->m_FontXScale) ;
		else if (FontType == KANJI_FONT)
		{
			string = String ;
			len = 0 ;
			while (*string++ != 255)
				len++ ;
			len *= (16*pThis->m_FontXScale) ;
		}
		else
			len = strlen(String) *(8*pThis->m_FontXScale) ;
		nX -= len /2 ;
	}

	x = nX ;
	y = nY ;
	Source = String ;

	if (shadow)
	{
		// ---------------------- draw shadow
		// top color
#if TUROK_GBI_DL
		gDPSetEnvColor((*ppDLP)++,
							pThis->m_TopR/4, pThis->m_TopG/4, pThis->m_TopB/4,						// rgb
							Opacity);	// a
#endif
#ifdef PLATFORM_PORT
		on16_env(pThis->m_TopR/4, pThis->m_TopG/4, pThis->m_TopB/4, Opacity);
#endif

		// bottom
#if TUROK_GBI_DL
		gDPSetPrimColor((*ppDLP)++,
							 0, 0,
							 pThis->m_BottomR/4, pThis->m_BottomG/4, pThis->m_BottomB/4,		// rgb
							 255);		// unused a
#endif
#ifdef PLATFORM_PORT
		on16_prim(pThis->m_BottomR/4, pThis->m_BottomG/4, pThis->m_BottomB/4);
#endif

		nX += GetApp()->m_OnScreen.m_ShadowXOff ;
		nY += GetApp()->m_OnScreen.m_ShadowYOff ;
		if (FontType == LARGE_FONT)
			COnScreen__WriteText(ppDLP, String, nX, nY, pThis->m_FontXScale, pThis->m_FontYScale) ;
		else if (FontType == KANJI_FONT)
			COnScreen__WriteKanjiText(ppDLP, String, nX, nY, pThis->m_FontXScale, pThis->m_FontYScale) ;
		else
			COnScreen__WriteSmallText(ppDLP, String, nX, nY, pThis->m_FontXScale, pThis->m_FontYScale) ;
	}

	// ---------------------- draw normal text
	// top color
#if TUROK_GBI_DL
	gDPSetEnvColor((*ppDLP)++,
						pThis->m_TopR, pThis->m_TopG, pThis->m_TopB,						// rgb
						Opacity);	// a
#endif
#ifdef PLATFORM_PORT
		on16_env(pThis->m_TopR, pThis->m_TopG, pThis->m_TopB, Opacity);
#endif

	// bottom
#if TUROK_GBI_DL
	gDPSetPrimColor((*ppDLP)++,
						 0, 0,
						 pThis->m_BottomR, pThis->m_BottomG, pThis->m_BottomB,		// rgb
						 255);		// unused a
#endif
#ifdef PLATFORM_PORT
	on16_prim(pThis->m_BottomR, pThis->m_BottomG, pThis->m_BottomB);
#endif

	String = Source ;
	nX = x ;
	nY = y ;
	if (FontType == LARGE_FONT)
		COnScreen__WriteText(ppDLP, String, nX, nY, pThis->m_FontXScale, pThis->m_FontYScale) ;
	else if (FontType == KANJI_FONT)
		COnScreen__WriteKanjiText(ppDLP, String, nX, nY, pThis->m_FontXScale, pThis->m_FontYScale) ;
	else
		COnScreen__WriteSmallText(ppDLP, String, nX, nY, pThis->m_FontXScale, pThis->m_FontYScale) ;
}

// -------------------------------------------------------------------------------------------------------------
//
// Prepare for 16bit texture 4bit opacity draw
//
// --------------------------------------------------------------------------------------------------------------
#ifdef PLATFORM_PORT
/* ★ S10 (HUD/2D) native path — the on-screen half of the GBI-free HAL.
 *
 * The 16-bit HUD graphics are `gSPTextureRectangle` quads over TWO tiles: an RGBA16 image and a
 * 4bpp `I` opacity block, combined by `G_CC_16RGBA_4A__G_CC_PASS2` (COnScreen__Init16BitDraw below,
 * geometry.h:97-99) whose ALPHA row is `(TEXEL1-0)*ENV+0` — RGB = the image, A = the opacity nibble
 * x ENV.a, where ENV.a is the `opacity` argument of COnScreen__Init16BitDraw. That is a pure
 * RGB/alpha SPLIT, so it collapses to a single CPU precombine into one RGBA32 texture: no second
 * texture unit, no new combiner preset (findings/s10-hud-2d-seam-design.md).
 *
 * Two facts decide the shape of the emit:
 *  - ORDERING. This runs in the DL BUILD phase, when Fast3D has drawn nothing yet (it batches up to
 *    255 triangles first), so a quad is STAGED and replayed at its own `gDPNoOpTag` marker — the
 *    same transport S6/S8/S11 use, one marker per block so the strict 1..N replay assertion in
 *    tgfx_common.c holds.
 *  - NO MATRIX. A texrect has no MVP in the DL at all: `gfx_dp_texture_rectangle` builds its four
 *    verts straight from the U10.2 coordinates (port/fast3d/gfx_pc.cpp:2801-2816), which is why the
 *    prim kind is TGFX_PRIM_QUADS_NDC (screen-space, identity MVP) and why the X goes through
 *    tgfx_hud_ndc() to pick up the very same aspect + pillarbox factors.
 *
 * `opacity` (and the tint) is DL state, never a draw argument, so the live ENVIRONMENT colour is
 * latched in s_on16_env (above) at every gDPSetEnvColor that can precede a staged block. Getting
 * it wrong scales the whole HUD's alpha uniformly — and drops a flare's tint entirely. */
#define	ONSCRN_NATIVE_TEXES		96
#define	ONSCRN_NATIVE_MAXPIX	(320*128)          /* texels; the widest HUD block is a bar row */

static TGfxTex	s_on16_tex[ONSCRN_NATIVE_TEXES];
static uint64_t	s_on16_hash[ONSCRN_NATIVE_TEXES];
static int			s_on16_ntex;
static uint8_t	s_on16_pix[ONSCRN_NATIVE_MAXPIX * 4];
static int			s_on16_state;			/* 0 = untested, 1 = native, -1 = GBI */

static int on16_native_on(void)
{
	if (s_on16_state == 0)
		s_on16_state = (tgfx_native_seam(TGFX_SEAM_S10) && tgfx_native_seam_supported(TGFX_SEAM_S10)) ? 1 : -1;
	return s_on16_state > 0;
}

/* Content hash over BOTH source blocks + the block dims + the live ENV.a: the HUD re-draws the
 * same overlays every frame, so this makes the precombine a one-time cost per distinct block. */
static uint64_t on16_hash(const void *img, const void *op, int w, int h, const int *env)
{
	uint64_t x = 1469598103934665603ULL;
	const uint8_t *p = (const uint8_t *) img;
	int i, n;

	for (i = 0, n = w * h * 2; i < n; i++) x = (x ^ p[i]) * 1099511628211ULL;
	p = (const uint8_t *) op;
	for (i = 0, n = (w * h) / 2; i < n; i++) x = (x ^ p[i]) * 1099511628211ULL;
	x = (x ^ (uint64_t) w)     * 1099511628211ULL;
	x = (x ^ (uint64_t) h)     * 1099511628211ULL;
	for (i = 0; i < 4; i++) x = (x ^ (uint64_t) env[i]) * 1099511628211ULL;
	return x ? x : 1ULL;
}

/* Image RGBA16 (big-endian, 5/5/5/1) + 4bpp `I` opacity -> one RGBA32 texel per pixel: RGB is the
 * image expanded to 8 bits then scaled by ENV.rgb, A is `nibble*17 * ENV.a / 255` — what the RDP's
 * `(TEXEL0-0)*ENV+0` / `(TEXEL1-0)*ENV+0` rows produce once the live ENV is folded in. */
static TGfxTex on16_tex(void *image, void *opacity, int w, int h, const int *env)
{
	uint64_t hash;
	int i, k;
	TGfxTex t;

	if (w <= 0 || h <= 0 || (w * h) > ONSCRN_NATIVE_MAXPIX)
		return TGFX_NULL;
	hash = on16_hash(image, opacity, w, h, env);
	for (i = 0; i < s_on16_ntex; i++)
		if (s_on16_hash[i] == hash)
			return s_on16_tex[i];
	{
		const uint8_t *img = (const uint8_t *) image;
		const uint8_t *op  = (const uint8_t *) opacity;
		const uint32_t er = (uint32_t) env[0], eg = (uint32_t) env[1];
		const uint32_t eb = (uint32_t) env[2], ea = (uint32_t) env[3];
		for (k = 0; k < w * h; k++)
		{
			uint32_t hi = img[k * 2 + 0], lo = img[k * 2 + 1];
			uint32_t r5 = hi >> 3;
			uint32_t g5 = ((hi & 0x07u) << 2) | (lo >> 6);
			/* ★ 5/5/5/1 packing: the low byte's bits 7..6 are G's low two bits, so BLUE is
			 * bits 5..1 — `lo >> 1`, not `lo >> 2`. The `>>2` form (iter 83's residual) let
			 * G bit 0 bleed in as b5 bit 4 AND halved every blue step: for the reference
			 * pixel (41,41,49) = 0x294C it produced b5=19 -> 156 (exactly the measured
			 * native arm), and for 0x318E/0x39D0 -> 24/165 (also exact). Matches Fast3D's
			 * own importer, `b = (col16 >> 1) & 0x1f` (port/fast3d/gfx_pc.cpp:988). */
			uint32_t b5 = (lo >> 1) & 0x1fu;
			uint32_t n4 = (uint32_t) ((k & 1) ? (op[k >> 1] & 0x0fu) : (op[k >> 1] >> 4));
			/* ★ `(a-b)*c+d` with c = ENVIRONMENT on BOTH rows (geometry.h:97-99): the texel's
			 * expanded RGB times ENV.rgb, and the 4bpp nibble times ENV.a. For the plain HUD
			 * blocks ENV is 255,255,255,opacity, so this is the identity there (every R/G/B
			 * byte is unchanged and A stays `nibble*17*opacity/255`); for the flare /
			 * weapon-icon / font draws it now carries their tint and their own alpha. */
			uint32_t r8 = (r5 << 3) | (r5 >> 2);
			uint32_t g8 = (g5 << 3) | (g5 >> 2);
			uint32_t b8 = (b5 << 3) | (b5 >> 2);
			uint8_t *d = &s_on16_pix[k * 4];
			d[0] = (uint8_t) ((r8 * er) / 255u);
			d[1] = (uint8_t) ((g8 * eg) / 255u);
			d[2] = (uint8_t) ((b8 * eb) / 255u);
			d[3] = (uint8_t) ((n4 * 17u * ea) / 255u);
		}
	}
	{   /* TEMP PROBE (TUROK_NATIVE_TEXDUMP=<dir>): write the precombined texel block out as
	     * raw RGBA32 (row-major, w*h*4 bytes) so the native texture CONTENT can be compared
	     * against the block the GBI arm draws on screen. The A/B residual for `pause` is a
	     * per-texel disagreement (some texels match, some show the background), which cannot
	     * be told apart from a draw-state/blend problem in the final PNG — this can. */
		extern char *getenv(const char *);
		extern void *fopen(const char *, const char *);
		extern int fwrite(const void *, int, int, void *);
		extern int fclose(void *);
		extern int fprintf(void *, const char *, ...);
		extern void *stderr;
		const char *dir = getenv("TUROK_NATIVE_TEXDUMP");
		static int s_seq = 0;
		if (dir != 0 && dir[0] != 0)
		{
			char path[256];
			void *fp;
			sprintf(path, "%s/on16_%03d_%dx%d.rgba", dir, s_seq++, w, h);
			fp = fopen(path, "wb");
			if (fp != 0)
			{
				fwrite(s_on16_pix, 1, w * h * 4, fp);
				fclose(fp);
				fprintf(stderr, "[texdump] %s hash=%llu envA=%d\n", path,
						(unsigned long long) hash, env[3]);
			}
		}
	}
	t = tgfx_tex_create(w, h, TGFX_TF_RGBA32, s_on16_pix, hash);
	if (t == TGFX_NULL)
		return TGFX_NULL;
	if (s_on16_ntex < ONSCRN_NATIVE_TEXES)
	{
		s_on16_tex[s_on16_ntex]  = t;
		s_on16_hash[s_on16_ntex] = hash;
		s_on16_ntex++;
	}
	return t;
}

/* ================================ S10 — font / small font ================================
 * `COnScreen__DrawFontTexture` (:2790) and `COnScreen__DrawSmallFontTexture` (:2830) are the last
 * two GBI-only 2-D consumers: a 16x16 (or 16x8) `G_IM_FMT_I` 4bpp glyph texrect under
 * `G_CC_MULTIBIT_ALPHA__G_CC_PASS2` (:2650) — the menu text, the HUD numerals, the boss/air labels.
 *
 * The combine has TWO tiles, both authored I4: TILE0 is the glyph (coverage), TILE1 is `FontRamp`
 * (the 16x16 gradient loaded once by `COnScreen__InitFontDraw`, :2644). Decoding `(a-b)*c+d` per
 * row (geometry.h:102-104):
 *     RGB = (ENV.rgb - PRIM.rgb) * ramp + PRIM.rgb      <- the bottom->top colour ramp
 *     A   = glyph * ENV.a                              <- coverage x the font `opacity`
 * Both tiles are sampled at the same texel coordinate (one `gSPTextureRectangle`, s/t from 0, so
 * TEXEL1's nibble is the ramp at the SAME index as the glyph's), which is what makes this a pure
 * CPU precombine into one RGBA32 texel — no second texture unit, no new combiner preset. It is
 * the font-shaped sibling of `on16_tex` above (RGBA16 x I4) with I4 on both tiles.
 *
 * ★ ORDER MATTERS: `MULTIBIT_ALPHA`'s alpha row is the only carrier of the glyph coverage, so the
 * precombine must put the ramp colour in RGB and the glyph nibble in A (exactly as `on16_tex` puts
 * the block in RGB and the opacity nibble in A), and the quad must then use TGFX_CC_MODULATERGBA
 * (TGFX_CC_MODULATERGB's alpha row is `0,0,0,SHADE` = opaque — the iter-83 regression).
 *
 * ★ THIS IS WHAT MAKES `pause` / `w0` PARITY NON-VACUOUS FOR TEXT: until now those pixels were
 * drawn by Fast3D in BOTH arms (findings/s10-solid-2d-fills-staged-and-the-text-parity-was-vacuous.md). */
#define	ONSCRN_NATIVE_FONT_TEXES	2048
#define	ONSCRN_NATIVE_FONT_MAXPIX	(112*16)

static TGfxTex	s_onfont_tex[ONSCRN_NATIVE_FONT_TEXES];
static uint64_t	s_onfont_hash[ONSCRN_NATIVE_FONT_TEXES];
static int			s_onfont_ntex;
static uint8_t	s_onfont_pix[ONSCRN_NATIVE_FONT_MAXPIX * 4];
/* ★ TWO-UNIT GLYPH CACHE (iter 103): the same glyph/ramp pair uploaded as TWO tiles, so the
 * combiner evaluates the reference's own two bilinear samples instead of one product. Keyed on the
 * BLOCK BYTES ONLY (unlike the precombine, whose key must carry the tint) because the tint rides the
 * PRIM/ENV uniforms here — the pixel data no longer depends on it. Kept in SEPARATE arrays from the
 * precombine cache so one can never answer for the other. */
static TGfxTex	s_onfont2_tex0[ONSCRN_NATIVE_FONT_TEXES];
static TGfxTex	s_onfont2_tex1[ONSCRN_NATIVE_FONT_TEXES];
static uint64_t	s_onfont2_hash[ONSCRN_NATIVE_FONT_TEXES];
static int			s_onfont2_ntex;
static uint8_t	s_onfont2_pix[ONSCRN_NATIVE_FONT_MAXPIX * 4];

static uint32_t onfont_nib(const uint8_t *blk, int i)
{
	return (uint32_t) ((i & 1) ? (blk[i >> 1] & 0x0fu) : (blk[i >> 1] >> 4));
}

/* `tile0` = the coverage/opacity block (the glyph, or the bar's GradientOverlay), `tile1` = the ramp
 * (FontRamp, or the bar's BarGradient). Both are `gw` x `gh` 4bpp `I` blocks whose ROW STRIDE is
 * `gw/2` bytes (the tile's `line` field is `gw/16` 64-bit words), so texel `k` of either block is at
 * nibble `k` — the same indexing the RDP's two-tile texrect uses, since both tiles are sampled at
 * the same s/t. (For the 16x8 small font, tile1 is the 16x16 FontRamp and the rect only covers rows
 * 0..7, which is still nibble `k` for `gw = 16`.) */
static TGfxTex onfont_tex(void *tile0, void *tile1, int gw, int gh, const int *prim, const int *env)
{
	uint64_t	x = 1469598103934665603ULL;
	const uint8_t *g = (const uint8_t *) tile0;
	const uint8_t *r = (const uint8_t *) tile1;
	TGfxTex		t;
	int			i, n, k;

	if (g == 0 || r == 0 || gw <= 0 || gh <= 0 || (gw * gh) > ONSCRN_NATIVE_FONT_MAXPIX)
		return TGFX_NULL;

	/* Content hash over both blocks + dims + the live PRIM/ENV pair. The font redraws the same
	 * glyphs every frame at the same colour, so this is a one-time cost per distinct (glyph, tint)
	 * pair; the shadow pass is a DIFFERENT tint (the /4 pair) and so gets its own entry, which is
	 * correct. */
	n = (gw * gh) / 2;
	for (i = 0; i < n; i++) x = (x ^ g[i]) * 1099511628211ULL;
	for (i = 0; i < n; i++) x = (x ^ r[i]) * 1099511628211ULL;
	x = (x ^ (uint64_t) gw) * 1099511628211ULL;
	x = (x ^ (uint64_t) gh) * 1099511628211ULL;
	for (i = 0; i < 3; i++) x = (x ^ (uint64_t) prim[i]) * 1099511628211ULL;
	for (i = 0; i < 4; i++) x = (x ^ (uint64_t) env[i])  * 1099511628211ULL;
	if (x == 0) x = 1ULL;

	for (i = 0; i < s_onfont_ntex; i++)
		if (s_onfont_hash[i] == x)
			return s_onfont_tex[i];

	/* ★ Full cache -> TGFX_NULL -> the caller keeps the GBI draw. Never create a texture the cache
	 * will not own: an unbounded create would leak one GL texture per glyph per frame. */
	if (s_onfont_ntex >= ONSCRN_NATIVE_FONT_TEXES)
		return TGFX_NULL;

	{
		const uint32_t pr = (uint32_t) prim[0], pg = (uint32_t) prim[1], pb = (uint32_t) prim[2];
		const uint32_t er = (uint32_t) env[0],  eg = (uint32_t) env[1],  eb = (uint32_t) env[2];
		const uint32_t ea = (uint32_t) env[3];
		for (k = 0; k < gw * gh; k++)
		{
			uint32_t ramp = onfont_nib(r, k) * 17u;                          /* 0..255 */
			uint32_t cov  = onfont_nib(g, k) * 17u;                          /* 0..255 */
			uint8_t *d = &s_onfont_pix[k * 4];
			/* `(a-b)*c+d` with a=ENV, b=PRIM, c=ramp, d=PRIM, evaluated per channel: the 2-D path
			 * runs G_CYC_2CYCLE through Fast3D's float combiner, so an 8-bit lerp here is inside
			 * the texel's own precision. */
			d[0] = (uint8_t) ((pr * (255u - ramp) + er * ramp) / 255u);
			d[1] = (uint8_t) ((pg * (255u - ramp) + eg * ramp) / 255u);
			d[2] = (uint8_t) ((pb * (255u - ramp) + eb * ramp) / 255u);
			d[3] = (uint8_t) ((cov * ea) / 255u);
		}
	}

	t = tgfx_tex_create(gw, gh, TGFX_TF_RGBA32, s_onfont_pix, x);
	if (t == TGFX_NULL)
		return TGFX_NULL;
	s_onfont_tex[s_onfont_ntex]  = t;
	s_onfont_hash[s_onfont_ntex] = x;
	s_onfont_ntex++;
	return t;
}

/* ============================ S10 — the EXACT two-tile glyph ============================
 * The precombine above cannot be pixel-exact, and that is a property of the maths, not of the
 * implementation: the RDP samples TILE0 and TILE1 SEPARATELY with bilinear and the combiner
 * multiplies the two results, i.e. `bilinear(ramp) * bilinear(cov)`, while a single-texture
 * precombine necessarily evaluates `bilinear(ramp * cov)`. Those agree only when the sample lands on
 * a texel centre for both tiles; the font's pen advances by a fractional amount, so the kernel
 * straddles two texels and the two expressions differ by a few LSB over a glyph body and by a large
 * delta where a coverage step meets the fractional position (measured: `pause` mae 0.93 /
 * bad_pct 0.2428 % for the precombine vs 0.73 / 0.0000 % for the GBI draw it replaces —
 * findings/s10-glyph-residual-is-the-precombine-not-the-placement.md).
 *
 * This returns the SAME glyph/ramp pair as two textures so the GPU performs both interpolations.
 * Each tile is expanded to RGBA32 with only the channels the combiner reads carrying information:
 *   TILE0 (glyph): alpha = coverage; rgb = the same value (a stray TEXEL0 read then looks like the
 *                  glyph rather than black). MULTIBIT_ALPHA reads TEXEL0 only for `A = TEXEL0 * ENV`.
 *   TILE1 (ramp):  rgb = the ramp; alpha = 255 (opaque, so a stray TEXEL1.a read is harmless).
 * Both nibbles are `n * 17` — the same expansion the RDP's I4 import performs (a 4-bit channel maps
 * 0..15 onto 0..255 linearly), so the two arms decode the tile identically.
 * The tint is NOT baked in: it rides `mat.prim`/`mat.env` (the combiner's PRIM/ENV selectors), which
 * is why this cache can key on the block bytes alone. Returns 1 on success. */
static int onfont_tex2(void *tile0, void *tile1, int gw, int gh, TGfxTex *o0, TGfxTex *o1)
{
	uint64_t	x = 1469598103934665603ULL;
	const uint8_t *g = (const uint8_t *) tile0;
	const uint8_t *r = (const uint8_t *) tile1;
	int			i, n, k;

	if (o0 == 0 || o1 == 0 || g == 0 || r == 0 || gw <= 0 || gh <= 0
		|| (gw * gh) > ONSCRN_NATIVE_FONT_MAXPIX)
		return 0;

	n = (gw * gh) / 2;
	for (i = 0; i < n; i++) x = (x ^ g[i]) * 1099511628211ULL;
	for (i = 0; i < n; i++) x = (x ^ r[i]) * 1099511628211ULL;
	x = (x ^ (uint64_t) gw) * 1099511628211ULL;
	x = (x ^ (uint64_t) gh) * 1099511628211ULL;
	if (x == 0) x = 1ULL;

	for (i = 0; i < s_onfont2_ntex; i++)
		if (s_onfont2_hash[i] == x) {
			*o0 = s_onfont2_tex0[i];
			*o1 = s_onfont2_tex1[i];
			return 1;
		}

	if (s_onfont2_ntex >= ONSCRN_NATIVE_FONT_TEXES)
		return 0;

	for (k = 0; k < gw * gh; k++) {
		uint32_t cov = onfont_nib(g, k) * 17u;
		uint8_t *d = &s_onfont2_pix[k * 4];
		d[0] = d[1] = d[2] = d[3] = (uint8_t) cov;
	}
	*o0 = tgfx_tex_create(gw, gh, TGFX_TF_RGBA32, s_onfont2_pix, x ^ 0x11ULL);
	if (*o0 == TGFX_NULL)
		return 0;

	for (k = 0; k < gw * gh; k++) {
		uint32_t ramp = onfont_nib(r, k) * 17u;
		uint8_t *d = &s_onfont2_pix[k * 4];
		d[0] = d[1] = d[2] = (uint8_t) ramp;
		d[3] = 255;
	}
	*o1 = tgfx_tex_create(gw, gh, TGFX_TF_RGBA32, s_onfont2_pix, x ^ 0x22ULL);
	if (*o1 == TGFX_NULL) {
		tgfx_tex_release(*o0);
		*o0 = TGFX_NULL;
		return 0;
	}

	s_onfont2_tex0[s_onfont2_ntex] = *o0;
	s_onfont2_tex1[s_onfont2_ntex] = *o1;
	s_onfont2_hash[s_onfont2_ntex] = x;
	s_onfont2_ntex++;
	return 1;
}

/* Stage ONE block as a screen-space quad and emit its marker. `x`/`y`/`w`/`h` are N64 on-screen
 * PIXELS (already de-scaled out of the U10.2 texrect units). Returns 1 when staged.
 * `u1` is the U coordinate at the quad's RIGHT edge. It exists for the health/boss/air BAR, whose
 * `gSPTextureRectangle` spans `X .. X+width` with `width = ACTUALBAR_WIDTH * pos` (:2487) while the
 * texture it samples is the full `BAR_WIDTH`-wide gradient block — i.e. it draws a CLIPPED left part
 * of the block, so the quad must carry `u 0 .. width/BAR_WIDTH`, not `0 .. 1`. Every other consumer
 * (glyphs, HUD blocks, flares, icons) draws the whole block and passes 1.0. */
static int on16_stage_uv(Gfx **ppDLP, TGfxTex tex, float x, float y, float w, float h, float u1)
{	TGfxVtxDyn		v[4];
	TGfxMaterial	mat;
	uint32_t		idx;
	float			x0, x1, y0, y1;
	int				i;
	/* consume the pending second tile (two-unit glyph path) — read once, clear immediately so no
	 * early return can leave it armed for the next quad. */
	TGfxTex			tex1;

	tex1 = s_on16_tex1;
	s_on16_tex1 = TGFX_NULL;
	if (tex == TGFX_NULL)
		return 0;
	tgfx_hud_ndc(x,     y,     &x0, &y0);
	tgfx_hud_ndc(x + w, y + h, &x1, &y1);

	{   /* TEMP PROBE (TUROK_NATIVE_HUDLOG=1): the rect + texture identity of each staged 2-D
	     * block, so the A/B residual can be attributed to a wrong RECT vs a wrong PIXEL. */
		extern char *getenv(const char *);
		extern int atoi(const char *);
		extern int fprintf(void *, const char *, ...);
		extern void *stderr;
		static int s_on = -1, s_n = 0, s_cap = 0;
		if (s_on < 0) {
			const char *v = getenv("TUROK_NATIVE_HUDLOG");
			s_on = v ? 1 : 0;
			/* the value may carry the line cap (e.g. TUROK_NATIVE_HUDLOG=20000) so a single
			 * captured FRAME's staged list can be dumped; a bare `1` keeps the old cap of 40. */
			s_cap = (v && v[0] >= '1' && v[0] <= '9') ? atoi(v) : 0;
			if (s_cap < 40) s_cap = 40;
		}
		if (s_on && s_n++ < s_cap)
			fprintf(stderr, "[hud] tex=%u px=(%.0f,%.0f %.0fx%.0f) ndc=(%.3f..%.3f, %.3f..%.3f)\n",
				(unsigned) tex, (double) x, (double) y, (double) w, (double) h,
				(double) x0, (double) x1, (double) y0, (double) y1);
	}

	/* ul, ll, ur, lr — a TRIANGLE_STRIP of (ul,ll,ur) + (ll,ur,lr), the same two triangles the
	 * interpreter submits as (ul,ll,ur) + (ll,lr,ur) (gfx_pc.cpp:2847-2848); culling is off, so the
	 * reversed winding of the second triangle is not observable. */
	v[0].x = x0; v[0].y = y0; v[0].z = -1.0f; v[0].u = 0.0f; v[0].v = 0.0f;
	v[1].x = x0; v[1].y = y1; v[1].z = -1.0f; v[1].u = 0.0f; v[1].v = 1.0f;
	v[2].x = x1; v[2].y = y0; v[2].z = -1.0f; v[2].u = u1; v[2].v = 0.0f;
	v[3].x = x1; v[3].y = y1; v[3].z = -1.0f; v[3].u = u1; v[3].v = 1.0f;
	for (i = 0; i < 4; i++)
		v[i].rgba[0] = v[i].rgba[1] = v[i].rgba[2] = v[i].rgba[3] = 255;

	/* ★ A = TEXEL0.a * SHADE.a, NOT MODULATERGB. The precombine folded the block's 4bpp I opacity
	 * into the RGBA32 texel alpha, so the combiner's alpha row is the ONLY thing that can deliver
	 * it — and G_CC_MODULATERGB's alpha row is `0,0,0,SHADE` (G_CC_MODULATEI), i.e. A = shade alpha
	 * = 1.0 for these white-shaded verts. That rendered every staged block fully OPAQUE (measured:
	 * the pause frame's staged quads read (106,107,104) over a (28,34,46) background where the
	 * reference blended the same texel at ~zero alpha). MODULATERGBA keeps the alpha row.
	 * Reference combiner: G_CC_16RGBA_4A = TEXEL0*ENV rgb + TEXEL1.a*ENV.a alpha (geometry.h:97-99). */
	mat.key.combine = (uint16_t) TGFX_CC_MODULATERGBA;   /* TEXEL0 * SHADE, rgb AND alpha */
	mat.key.render  = (uint16_t) TGFX_RM_PASS_XLU_SURF_2D;
	/* ★ INITIALISE `flags` — it is OR-ed into below, so it must not start as stack garbage.
	 * Iter 106 deleted the `mat.key.flags = (TGFX_MF_CLAMP_S|TGFX_MF_CLAMP_T)` assignment while
	 * replacing its body with the NO_MIP refutation comment, so `flags` became UNINITIALISED and the
	 * `flags |= TGFX_MF_TEX_POINT` below then OR-ed into whatever the stack held. That is invisible
	 * in a diff and deterministic on a given build (the same call site always inherits the same
	 * leftovers), and it is the WHOLE `pause`/`map` residual: with garbage bits set, individual
	 * blocks take the TEXGEN uv path (uv from the vertex NORMAL, so the quad collapses onto one
	 * texel — alpha 0, i.e. the block renders as the background behind it), or the TEX1 path (a
	 * second texture unit is sampled with no tile bound), or lose CLAMP. MEASURED on the `pause`
	 * frame: quads 43/46/47 draw the background instead of the block while 44/45/48/49/50 are
	 * pixel-exact against the reference; `TUROK_NATIVE_TEXDUMP` proves the precombined texture
	 * bytes themselves match the reference block. Restoring the assignment takes both scenes to
	 * 0.0000 % coverage. findings/p4-the-residual-was-an-uninitialised-material-key-flags.md */
	mat.key.flags = (uint32_t) (TGFX_MF_CLAMP_S | TGFX_MF_CLAMP_T);
	/* ★ NO UV CENTRE BIAS — already handled downstream, not here: the TGFX_PRIM_QUADS_NDC branch
	 * of tgfx_draw_dyn_mvp forces `u_uvBias = 0` (port/src/tgfx_gl.c:2417), which is the right
	 * answer for a gSPTextureRectangle twin (the interpreter's `u += 0.5f` sits inside `if
	 * (!is_rect)`, gfx_pc.cpp:2131-2145). Measured in iter 82: forcing it here as well changes
	 * nothing (byte-identical PNGs), so there is no bias to remove.
	 * The sampler lever stays (it is measurably inert, see below) so the claim is re-testable. */
	{
		int pt = on16_force_point();
		if (pt < 0) pt = s_on16_tex_point;   /* the DL-state latch (Init16BitDraw = point, InitFontDraw = bilerp) */
		/* ★ CLAMP is set above (in the flags initialiser) because the DL says so and the default is
		 * REPEAT. Every onscreen block is loaded
		 * with `G_TX_CLAMP, G_TX_CLAMP` — the font glyph tile (onscrn.c:2936-2944, and the large-font
		 * `font_texture_load_16x16_dl` at onscrn.c:2803) and the 16-bit graphic blocks alike — while
		 * `apply_wrap` (port/src/tgfx_gl.c:1457-1465) maps "no flag" to GL_REPEAT. The staged quad's uv
		 * spans exactly 0..1, so a REPEAT binding wraps in the two half-texel edge bands and blends the
		 * OPPOSITE edge column into the quad's first/last pixel — the interpreter's own texrect copy of
		 * the same draw is CLAMPed and does not. That asymmetry is identical for both staged glyph arms
		 * (precombine and two-unit), which is exactly the "common to every staged 2-D quad" shape the
		 * iter-103 residual had. */
		/* ★ REFUTED (iter 106): adding `TGFX_MF_NO_MIP` here, on the theory that the large font's
		 * 16x16 -> 16x12 rect (YScale 0.75, `[texrect] … rect=196,193..212,205 wh=16x16`) makes the
		 * staged POT texture pick a mip level the reference does not, was MEASURED and made parity
		 * WORSE: the font lever (`TUROK_NATIVE_FONT=0` vs `=2`, same binary, `title` frame 1500) went
		 * from AE 13932 / max 6 to AE 17999 / max 10 per channel, with the two staged arms still
		 * agreeing to +-1. So the staged sampler's default (mip-capable, tgfx_gl.c:1500-1505) is the
		 * arm that matches the interpreter here and the min filter is NOT this residual. Left unset.
		 * findings/p4-acceptance-text-parity-is-measured.md. */
		if (pt) mat.key.flags |= (uint32_t) TGFX_MF_TEX_POINT;
	}
	mat.tex         = tex;
	/* ★ TWO-UNIT GLYPH (iter 103): when the two-unit font stager set the pending tile1, this quad
	 * uses the REAL two-tile combiner instead of the precombine's MODULATERGBA. `G_CC_MULTIBIT_ALPHA`
	 * (geometry.h:102-104) is `(ENV-PRIM)*TEXEL1 + PRIM` on rgb and `TEXEL0 * ENV` on alpha — exactly
	 * what the reference evaluates, with the same two independent bilinear samples. The
	 * `_PASS2` id is the game's own mode id (cycle 2 = PASS2 = identity), so this is correct whether
	 * the interpreter reports the draw as 1- or 2-cycle. */
	if (tex1 != TGFX_NULL) {
		mat.tex1 = tex1;
		mat.key.flags |= (uint32_t) TGFX_MF_TEX1;
		mat.key.combine = (uint16_t) TGFX_CC_MULTIBIT_ALPHA_PASS2;
	} else {
		mat.tex1 = TGFX_NULL;
	}
	mat.prim[0] = mat.prim[1] = mat.prim[2] = mat.prim[3] = 255;
	mat.env[0]  = mat.env[1]  = mat.env[2]  = mat.env[3]  = 255;
	/* ★ THE TWO-UNIT PATH NEEDS THE LIVE PRIM/ENV — the precombine BAKED them into the texels and
	 * then set both uniforms to white (MODULATERGBA reads neither). MULTIBIT_ALPHA reads both, so
	 * leaving them white draws the font in white at full opacity instead of the latched ramp/opacity
	 * (measured: `pause` mae 14.55 / bad_pct 11.95 % — every glyph quad). ENV.a is the font opacity
	 * (`COnScreen__DrawText`'s `gDPSetEnvColor(..., opacity)`), so it must be the latched value too. */
	if (tex1 != TGFX_NULL) {
		mat.prim[0] = (uint8_t) s_on16_prim[0];
		mat.prim[1] = (uint8_t) s_on16_prim[1];
		mat.prim[2] = (uint8_t) s_on16_prim[2];
		mat.env[0]  = (uint8_t) s_on16_env[0];
		mat.env[1]  = (uint8_t) s_on16_env[1];
		mat.env[2]  = (uint8_t) s_on16_env[2];
		mat.env[3]  = (uint8_t) s_on16_env[3];
	}
	mat.prim_lod    = 0;
	mat.tex_scale_s = 1.0f; mat.tex_scale_t = 1.0f;
	/* ★ MUST stay initialised even though the QUADS_NDC path never quantises: `mat` is an
	 * uninitialised stack struct and `upload_uv_uniforms` (tgfx_gl.c:1349) reads `tex_q_s/t`
	 * unconditionally for the bound material, so leaving them unset feeds garbage into a
	 * uniform. The 2-D quad has no integer-UV quantizer (measured inert, iter 82), so zero is
	 * both correct and required. */
	mat.tex_q_s     = 0.0f; mat.tex_q_t     = 0.0f;
	idx = tgfx_native_stage_dyn(v, 4, &mat, TGFX_PRIM_QUADS_NDC);
	if (idx == 0)
		return 0;
	#if TUROK_GBI_DL
	gDPNoOpTag((*ppDLP)++, TGFX_NATIVE_TAG_MASK | (idx & 0xffffu));
	#endif
	return 1;
}

/* The whole-block case (every consumer but the bar): `u 0..1` across the quad. */
static int on16_stage(Gfx **ppDLP, TGfxTex tex, float x, float y, float w, float h)
{
	return on16_stage_uv(ppDLP, tex, x, y, w, h, 1.0f);
}

/* The staged twin of a texrect whose destination the GBI path builds from `(int)(pos * 4)` —
 * i.e. every `gSPTextureRectangle` emitter in this file (the font at :2845, the small font at
 * :2903). The DL is in 10.2 pixels, so the reference SNAPS its rect to a quarter pixel before the
 * RDP ever sees it; staging the raw float would put the quad up to a quarter pixel away from where
 * the interpreter put the rect — which is exactly the distance at which a bilinear sample of a
 * glyph edge straddles two texels instead of landing on one texel centre. Quantise the same way
 * the texrect does and stage THAT rect, so both arms place the quad identically. */
static int on16_stage_texrect(Gfx **ppDLP, TGfxTex tex, float x, float y, float w, float h)
{
	int x0 = (int) (x * (1 << 2));
	int x1 = (int) ((x + w) * (1 << 2));
	int y0 = (int) (y * (1 << 2));
	int y1 = (int) ((y + h) * (1 << 2));

	return on16_stage_uv(ppDLP, tex, x0 * 0.25f, y0 * 0.25f,
	                     (x1 - x0) * 0.25f, (y1 - y0) * 0.25f, 1.0f);
}

/* ================================ S10 — solid 2-D fills ================================
 * `COnScreen__DrawBox` is the other half of the 2-D layer: not a textured block but a
 * `gDPScisFillRectangle` under COnScreen__InitBoxDraw's pair — `G_CC_PRIMITIVE__G_CC_PRIMITIVE`
 * and `G_RM_XLU_SURF__G_RM_XLU_SURF2` (:2148-2156). It draws the pause menu's selection bar and
 * its highlight border, the options box, and the HUD's borders.
 *
 * ★ WHY THIS WAS INVISIBLE TO THE A/B UNTIL NOW. Nothing in this function emitted a GBI *draw* the
 * native path could disagree with — the fill is a `G_FILLRECT`, and the interpreter renders it
 * through its own shared `gfx_draw_rectangle` (gfx_pc.cpp:3175-3186). Both arms therefore called
 * the SAME code and the `pause` scene's 0.73 mae was, for the box specifically, VACUOUS: parity
 * was guaranteed by the pixels being drawn by Fast3D in both arms. Staging the fill is what makes
 * that scene's verdict mean something for the menu body (the text/graphics/blocks were already
 * staged — 13 blocks/frame — the box was the last GBI-only 2-D consumer).
 *
 * The material KEY is copied straight from the engine's mode globals rather than re-derived, the
 * same rule S2/S12 use (geometry.c:608-612, fx.c:823) — one decision tree, no drift. The vertex
 * colour is deliberately NOT used: `G_CC_PRIMITIVE` reads PRIM alone (`gfx_pc.cpp` hands the rect
 * verts `rdp.fill_color`, which a PRIMITIVE combine never reaches), so the quad carries the
 * box's own RGBA in `mat.prim` and flags stay 0 (no texture, and TGFX_MF_FOG off — the reference
 * combine has no FOG selector, so the interpreter mixes no fog either). */
static int onbox_stage(Gfx **ppDLP, INT32 x1, INT32 y1, INT32 x2, INT32 y2,
					   int r, int g, int b, int a)
{
	TGfxVtxDyn		v[4];
	TGfxMaterial	mat;
	uint32_t		idx;
	float			x0, y0, x1f, y1f;
	int				i;

	tgfx_hud_ndc((float) x1, (float) y1, &x0, &y0);
	tgfx_hud_ndc((float) x2, (float) y2, &x1f, &y1f);

	{   /* same probe/env as the block stager, so a capture's staged 2-D list covers both kinds */
		extern char *getenv(const char *);
		extern int atoi(const char *);
		extern int fprintf(void *, const char *, ...);
		extern void *stderr;
		static int s_on = -1, s_n = 0, s_cap = 0;
		if (s_on < 0) {
			const char *e = getenv("TUROK_NATIVE_HUDLOG");
			s_on = e ? 1 : 0;
			s_cap = (e && e[0] >= '1' && e[0] <= '9') ? atoi(e) : 0;
			if (s_cap < 40) s_cap = 40;
		}
		if (s_on && s_n++ < s_cap)
			fprintf(stderr, "[hud] box px=(%d,%d %dx%d) rgba=(%d,%d,%d,%d) cmb=%lu rm=%lu\n",
					(int) x1, (int) y1, (int) (x2 - x1), (int) (y2 - y1), r, g, b, a,
					(unsigned long) current_combine_mode, (unsigned long) current_render_mode);
	}

	v[0].x = x0;  v[0].y = y0;  v[0].z = -1.0f; v[0].u = 0.0f; v[0].v = 0.0f;
	v[1].x = x0;  v[1].y = y1f; v[1].z = -1.0f; v[1].u = 0.0f; v[1].v = 1.0f;
	v[2].x = x1f; v[2].y = y0;  v[2].z = -1.0f; v[2].u = 1.0f; v[2].v = 0.0f;
	v[3].x = x1f; v[3].y = y1f; v[3].z = -1.0f; v[3].u = 1.0f; v[3].v = 1.0f;
	for (i = 0; i < 4; i++)
		v[i].rgba[0] = v[i].rgba[1] = v[i].rgba[2] = v[i].rgba[3] = 255;

	mat.key.combine = (uint16_t) current_combine_mode;
	mat.key.render  = (uint16_t) current_render_mode;
	mat.key.flags   = 0;
	mat.tex         = TGFX_NULL;
	mat.prim[0] = (uint8_t) r; mat.prim[1] = (uint8_t) g;
	mat.prim[2] = (uint8_t) b; mat.prim[3] = (uint8_t) a;
	mat.env[0]  = mat.env[1]  = mat.env[2]  = mat.env[3]  = 255;
	mat.prim_lod    = 0;
	mat.tex_scale_s = 1.0f; mat.tex_scale_t = 1.0f;
	mat.tex_q_s     = 0.0f; mat.tex_q_t     = 0.0f;

	idx = tgfx_native_stage_dyn(v, 4, &mat, TGFX_PRIM_QUADS_NDC);
	if (idx == 0)
		return 0;
	#if TUROK_GBI_DL
	gDPNoOpTag((*ppDLP)++, TGFX_NATIVE_TAG_MASK | (idx & 0xffffu));
	#endif
	return 1;
}
#endif /* PLATFORM_PORT */

void COnScreen__Init16BitDraw(Gfx **ppDLP, int opacity)
{
#ifdef PLATFORM_PORT
	on16_env(255, 255, 255, opacity);
	/* Mirror the gDPSetTextureFilter(G_TF_POINT) this function emits (:3292) into the native
	 * latch, exactly as the font path mirrors its G_TF_BILERP (:2613). With the blue decode fixed
	 * (iter 84) point sampling IS the reference: `pause` nearest mae 0.88 / bad_pct 0.0127 %
	 * vs bilinear 1.48 / 0.5615 %. */
	s_on16_tex_point = 1;
#endif
/* ★ P5 (iter 305) — the rest of this prologue is a PURE texrect emitter: with the HUD/text layer
 * fully staged (iter 304) no GBI texrect is emitted under `TUROK_GBI_DL=0`, so the point-sampling
 * / no-perspective / 2-cycle RDP state only ever fed the interpreter. The two `Set*Mode` calls
 * STAY — they are the DECISION half (they set `current_combine_mode`/`current_render_mode`, which
 * every staged 2-D quad copies into its `TGfxMaterial`), and so do the two latches above
 * (`on16_env`, `s_on16_tex_point`) which mirror the opacity + `G_TF_POINT` into the native arm. */
#if TUROK_GBI_DL
	gDPPipeSync((*ppDLP)++);
	gDPSetCycleType((*ppDLP)++, G_CYC_2CYCLE);
#endif

	CGeometry__SetCombineMode(ppDLP, G_CC_16RGBA_4A__G_CC_PASS2);
	CGeometry__SetRenderMode(ppDLP, G_RM_PASS__G_RM_XLU_SURF2);

#if TUROK_GBI_DL
  gDPSetEnvColor((*ppDLP)++,
						 255, 255, 255,	// rgb
						 opacity);			// a

	gSPTexture((*ppDLP)++,
				  0x8000,
				  0x8000,
				  0, 0, G_ON);
	gDPSetTextureLUT((*ppDLP)++, G_TT_NONE);

	TUROK_TEXPERSP(ppDLP, G_TP_NONE);
	TUROK_TEXFILTER(ppDLP, G_TF_POINT);
#endif
}

// --------------------------------------------------------------------------
// Draw 16bit texture 4bit opacity
// --------------------------------------------------------------------------
void COnScreen__Draw16BitTexture(Gfx **ppDLP,
										void *pTexture,
										void *pOpacity,
										int XPos, int YPos,
										int TextureWidth, int TextureHeight)
{
/* ★ P5 (TUROK_GBI_DL): this function is a PURE GBI texrect emitter — its only callers are the
 * `else` of the native 2-D staging branch in COnScreen__Draw16BitGraphic (:4083), so with the S10
 * seam on it is never called. Gating the body removes the GBI instructions from the TU; the
 * default build keeps them (gate=1) so the GBI arm is intact for the A/B. */
#if TUROK_GBI_DL
//	if (((DWORD) pTexture) & 7)
//		rmonPrintf("pTexture:%x\n", pTexture);
//	if (((DWORD) pOpacity) & 7)
//	{
//		rmonPrintf("pOpacity:%x\n", pOpacity);
//		rmonPrintf("width:%d height:%d\n", TextureWidth, TextureHeight);
//	}

	ASSERT(!((DWORD)pTexture & 0x07));
	ASSERT(!((DWORD)pOpacity & 0x07));

	_gDPLoadTextureBlock_4b((*ppDLP)++,
									RDP_ADDRESS(pOpacity), 256, G_IM_FMT_I,
									TextureWidth, TextureHeight, 0,
									G_TX_NOMIRROR, G_TX_NOMIRROR,
								   G_TX_NOMASK, G_TX_NOMASK,
									G_TX_NOLOD, G_TX_NOLOD);

  gDPLoadTextureBlock(((*ppDLP)++),
							  RDP_ADDRESS(pTexture), G_IM_FMT_RGBA, G_IM_SIZ_16b,
							  TextureWidth, TextureHeight, 0,
							  G_TX_NOMIRROR, G_TX_NOMIRROR,
							  G_TX_NOMASK, G_TX_NOMASK,
							  G_TX_NOLOD, G_TX_NOLOD);

	gDPSetTile((*ppDLP)++,
				  G_IM_FMT_I, G_IM_SIZ_4b, (TextureWidth/16), 256, 1,
				  0,
				  0, 0, 0,
				  0, 0, 0);
	gDPSetTileSize((*ppDLP)++,
						1, 0, 0,
						(TextureWidth-1) << 2, (TextureHeight-1) << 2);


	gSPTextureRectangle((*ppDLP)++,
							  (XPos << 2), (YPos << 2),
							  ((XPos + TextureWidth) << 2), ((YPos + TextureHeight) << 2),
							  G_TX_RENDERTILE,
							  0, 0, (1 << 10), (1 << 10));
#else
	(void)ppDLP; (void)pTexture; (void)pOpacity; (void)XPos; (void)YPos;
	(void)TextureWidth; (void)TextureHeight;
#endif
}

void COnScreen__Draw16BitScaledTexture(Gfx **ppDLP,
												void *pTexture,
												void *pOpacity,
												float XPos, float YPos,
												int TextureWidth, int TextureHeight,
												float XScale, float YScale)
{
	int	xstep ;
	int	ystep ;

	int xPosInt, xRightPosInt;
	int yPosInt, yBottomPosInt;

	xstep = (1<<10) ;
	if (XScale != 0.0)
		xstep /= XScale;
	ystep = (1<<10) ;
	if (YScale != 0.0)
		ystep /= YScale;

	xPosInt = (int) (XPos * (1 << 2));
	xRightPosInt = (int) ((XPos + TextureWidth*XScale) * (1 << 2));
	yPosInt = (int) (YPos * (1 << 2));
	yBottomPosInt = (int) ((YPos + TextureHeight*YScale) * (1 << 2));

/* ★ P5 (TUROK_GBI_DL): same class as COnScreen__Draw16BitTexture — pure GBI emit, only caller is
 * the native `else` at :4128. Gate only the emit half; the rect arithmetic above is cheap and
 * left in place so the `#else` below can reference every parameter. */
#if TUROK_GBI_DL
	_gDPLoadTextureBlock_4b((*ppDLP)++,
									RDP_ADDRESS(pOpacity), 256, G_IM_FMT_I,
									TextureWidth, TextureHeight, 0,
									G_TX_NOMIRROR, G_TX_NOMIRROR,
								   G_TX_NOMASK, G_TX_NOMASK,
									G_TX_NOLOD, G_TX_NOLOD);

	gDPLoadTextureBlock(((*ppDLP)++),
							  RDP_ADDRESS(pTexture), G_IM_FMT_RGBA, G_IM_SIZ_16b,
							  TextureWidth, TextureHeight, 0,
							  G_TX_NOMIRROR, G_TX_NOMIRROR,
							  G_TX_NOMASK, G_TX_NOMASK,
							  G_TX_NOLOD, G_TX_NOLOD);


	gDPSetTile((*ppDLP)++,
				  G_IM_FMT_I, G_IM_SIZ_4b, (TextureWidth/16), 256, 1,
				  0,
				  0, 0, 0,
				  0, 0, 0);
	gDPSetTileSize((*ppDLP)++,
						1, 0, 0,
						(TextureWidth-1) << 2, (TextureHeight-1) << 2);

   gSPScisTextureRectangle((*ppDLP)++,
							  xPosInt, yPosInt,
							  xRightPosInt, yBottomPosInt,
							  G_TX_RENDERTILE,
							  0, 0, xstep, ystep);
#else
	(void)ppDLP; (void)pTexture; (void)pOpacity; (void)XPos; (void)YPos;
	(void)TextureWidth; (void)TextureHeight; (void)XScale; (void)YScale;
#endif
}


// must be 32 wide!!!
/* ★ P5 (TUROK_GBI_DL=0): DEAD-CODE class, not just dead-emit. The only two callers of this and
 * `COnScreen__Draw16BitClipTexture` sit inside `#if 0` (`COnScreen__DrawCompassGraphic`,
 * onscrn.c:2423), so the whole pair is unreachable in every build. Gating the bodies keeps their
 * GBI texrect/tile ramp out of the native-only TU without deleting any reachable pixel. */
void COnScreen__Draw16BitScrollTexture(Gfx **ppDLP,
											void *pTexture,
											void *pOpacity,
											int XPos, int YPos,
											int TextureWidth, int TextureHeight,
											int XOff, int YOff)
{
#if TUROK_GBI_DL
	_gDPLoadTextureBlock_4b((*ppDLP)++,
									RDP_ADDRESS(pOpacity), 256, G_IM_FMT_I,
									TextureWidth, TextureHeight, 0,
								   G_TX_WRAP, G_TX_WRAP,
								   5, 5,
									G_TX_NOLOD, G_TX_NOLOD);

	gDPLoadTextureBlock(((*ppDLP)++),
							  RDP_ADDRESS(pTexture), G_IM_FMT_RGBA, G_IM_SIZ_16b,
							  TextureWidth, TextureHeight, 0,
							  G_TX_WRAP, G_TX_WRAP,
							  5, 5,
							  G_TX_NOLOD, G_TX_NOLOD);

	gDPSetTile((*ppDLP)++,
				  G_IM_FMT_I, G_IM_SIZ_4b, (TextureWidth/16), 256, 1,
				  0,
				  0, 0, 0,
				  0, 0, 0);
	gDPSetTileSize((*ppDLP)++,
						1, 0, 0,
						(TextureWidth-1) << 2, (TextureHeight-1) << 2);


   gSPTextureRectangle((*ppDLP)++,
							  (XPos << 2), (YPos << 2),
							  ((XPos + (TextureWidth-XOff)) << 2), ((YPos + (TextureHeight-YOff)) << 2),
							  G_TX_RENDERTILE,
							  (XOff<<5), (YOff<<5), (1 << 10), (1 << 10));
#else
	(void)ppDLP; (void)pTexture; (void)pOpacity; (void)XPos; (void)YPos;
	(void)TextureWidth; (void)TextureHeight; (void)XOff; (void)YOff;
#endif /* TUROK_GBI_DL */
}

void COnScreen__Draw16BitClipTexture(Gfx **ppDLP,
											 void *pTexture,
											 void *pOpacity,
											 int XPos, int YPos,
											 int TextureWidth, int TextureHeight,
											 int XSize, int YSize)
{
#if TUROK_GBI_DL
	_gDPLoadTextureBlock_4b((*ppDLP)++,
									RDP_ADDRESS(pOpacity), 256, G_IM_FMT_I,
									TextureWidth, TextureHeight, 0,
									G_TX_NOMIRROR, G_TX_NOMIRROR,
									G_TX_NOMASK, G_TX_NOMASK,
									G_TX_NOLOD, G_TX_NOLOD);

	gDPLoadTextureBlock(((*ppDLP)++),
							  RDP_ADDRESS(pTexture), G_IM_FMT_RGBA, G_IM_SIZ_16b,
							  TextureWidth, TextureHeight, 0,
							  G_TX_NOMIRROR, G_TX_NOMIRROR,
							  G_TX_NOMASK, G_TX_NOMASK,
							  G_TX_NOLOD, G_TX_NOLOD);

	gDPSetTile((*ppDLP)++,
				  G_IM_FMT_I, G_IM_SIZ_4b, (TextureWidth/16), 256, 1,
				  0,
				  0, 0, 0,
				  0, 0, 0);
	gDPSetTileSize((*ppDLP)++,
						1, 0, 0,
						(TextureWidth-1) << 2, (TextureHeight-1) << 2);



   gSPTextureRectangle((*ppDLP)++,
							  (XPos << 2), (YPos << 2),
							  ((XPos + XSize) << 2), ((YPos + YSize) << 2),
							  G_TX_RENDERTILE,
							  0, 0, (1 << 10), (1 << 10));
#else
	(void)ppDLP; (void)pTexture; (void)pOpacity; (void)XPos; (void)YPos;
	(void)TextureWidth; (void)TextureHeight; (void)XSize; (void)YSize;
#endif /* TUROK_GBI_DL */
}


// --------------------------------------------------------------------------
// Draw 16bit graphic blocks
// --------------------------------------------------------------------------
void COnScreen__Draw16BitGraphic(Gfx **ppDLP, C16BitGraphic *Graphic, INT16 X, INT16 Y)
{
	UINT32 		curx, XCount, YCount ;
	UINT32		width, height ;
	void			*image, *opacity ;
	UINT8			*Part ;

	Part = (UINT8 *)Graphic->m_pPart ;
	YCount = ONSCRN_SW16(Graphic->m_BlocksDown);
	while(YCount--)
	{
		XCount = ONSCRN_SW16(Graphic->m_BlocksAcross) ;

		curx = X ;
		while(XCount--)
		{
			width = ONSCRN_SW32(((C16BitPart *)Part)->m_BlockWidth) ;
			height = ONSCRN_SW32(((C16BitPart *)Part)->m_BlockHeight) ;
		//rmonPrintf("width %08x height %08x\n", width, height) ;
		//rmonPrintf("Part:%08x\n", Part);
		//rmonPrintf("m_pData:%08x\n", ((C16BitPart*) Part)->m_pData);

			image = ((C16BitPart *)Part)->m_pData ;
			opacity = ((C16BitPart *)Part)->m_pData + (width*height*2);
#ifdef PLATFORM_PORT
			if (on16_native_on() && on16_block_on())
			{
				/* the native twin of the COnScreen__Draw16BitTexture texrect: same block, same
				 * pixel rect, staged instead of emitted (see the S10 note above). */
				/* ★ `curx` is UINT32 while X is INT16 (`curx = X;` above), so a block positioned
				 * at a NEGATIVE x — the pause box slides in from off-screen — stages as 2^32
				 * and lands at ndc 2.6e7 instead of -0.1 (observed: one capture, x=4294967296).
				 * The GBI arm passes the same accumulator as an `int`, so cast back through
				 * INT32 to reproduce it. */
				on16_stage(ppDLP, on16_tex(image, opacity, (int) width, (int) height, s_on16_env),
							(float) (INT32) curx, (float) Y, (float) width, (float) height);
			}
			else
#endif
			COnScreen__Draw16BitTexture(ppDLP, image, opacity,
												curx, Y,
												width, height) ;

			curx += width ;
			Part += (width*height*2) + (width*height/2) ;

			// skip 2 long header
			Part += 8 ;
		}
		Y += height ;
	}
}

void COnScreen__Draw16BitScaledGraphic(Gfx **ppDLP, C16BitGraphic *Graphic, float X, float Y, float XScale, float YScale)
{
	float 		curx, XCount, YCount ;
	UINT32		width, height ;
	void			*image, *opacity ;
	UINT8			*Part ;

	Part = (UINT8 *)Graphic->m_pPart ;
	YCount = ONSCRN_SW16(Graphic->m_BlocksDown);
	while(YCount--)
	{
		XCount = ONSCRN_SW16(Graphic->m_BlocksAcross) ;

		curx = X ;
		while(XCount--)
		{
			width = ONSCRN_SW32(((C16BitPart *)Part)->m_BlockWidth) ;
			height = ONSCRN_SW32(((C16BitPart *)Part)->m_BlockHeight) ;
			image = ((C16BitPart *)Part)->m_pData ;
			opacity = ((C16BitPart *)Part)->m_pData + (width*height*2);
#ifdef PLATFORM_PORT
			if (on16_native_on())
			{
				/* Same staged quad, scaled: the reference varies only the texrect's step
				 * (COnScreen__Draw16BitScaledTexture), so the rect is (w,h)*scale at the same
				 * origin while the texture still spans 0..1. */
				on16_stage(ppDLP, on16_tex(image, opacity, (int) width, (int) height, s_on16_env),
						curx, Y, (float) width * XScale, (float) height * YScale);
			}
			else
#endif
			COnScreen__Draw16BitScaledTexture(ppDLP, image, opacity,
														curx, Y,
														width, height,
														XScale, YScale) ;

			curx += width * XScale ;
			Part += (width*height*2) + (width*height/2) ;

			// skip 2 long header
			Part += 8 ;
		}
		Y += height * YScale ;
	}
}

// -------------------------------------------------------------------------------------------------------------
/*

void COnScreen__DrawCompass(UINT16 *pBuffer, COnScreen *pThis)
{
	INT16			x1, y1 ;
	INT16			x2, y2 ;
	INT16			ax1, ay1 ;

	CGameObjectInstance	*pTurok ;
	FLOAT						yrot ;

  	//pFBuffer = CEngineApp__GetFrameData(GetApp())->m_pFrameBuffer ;

	// get a pointer to the player and extract the view direction
	pTurok = CEngineApp__GetPlayer(GetApp());
	yrot = pTurok->m_RotY ;
	x1 = pThis->m_CompassOverlay.m_X+8 ;
	y1 = pThis->m_CompassOverlay.m_Y+8 ;
	x2 = x1 - (20 * sin(yrot)) ;
	y2 = y1 + (20 * cos(yrot)) ;
	COnScreen__DrawFrameBufferLine(pBuffer, x1, y1, x2, y2, (31<<11)|31) ;

	ax1 = x1 - (16 * sin(yrot-.2)) ;
	ay1 = y1 + (16 * cos(yrot-.2)) ;
	COnScreen__DrawFrameBufferLine(pBuffer, ax1, ay1, x2, y2, (31<<11)|31) ;
	ax1 = x1 - (16 * sin(yrot+.2)) ;
	ay1 = y1 + (16 * cos(yrot+.2)) ;
	COnScreen__DrawFrameBufferLine(pBuffer, ax1, ay1, x2, y2, (31<<11)|31) ;
}
*/



// -------------------------------------------------------------------------------------------------------------
//
// ONSCREEN TEXT DISPLAY
// featuring 'Carl Slam (tm)'
//
// -------------------------------------------------------------------------------------------------------------

#define MAX_GAMETEXT		8

int			GameTextIndex ;
t_GameText	GameTextArray[MAX_GAMETEXT] ;

// setup array to be clear
void COnScreen__InitializeGameText(void)
{
	int	i ;

	GameTextIndex = 0;
	for (i=0; i<MAX_GAMETEXT; i++)
	{
		GameTextArray[i].Mode = GAMETEXT_NULL ;
		GameTextArray[i].Id = 0 ;
	}
}


// put entry in next position
t_GameText *COnScreen__AddGameText(char *String)
{
	t_GameText	*active ;

	active = &GameTextArray[GameTextIndex++] ;
	GameTextIndex &= (MAX_GAMETEXT-1) ;

	active->Mode = GAMETEXT_FADEUP ;
	active->String = String ;
	active->Alpha = 0 ;
	active->Scale = 1.0 ;
	active->DisplayTime = 1*FRAME_FPS ;
	active->Id = 0 ;

	return active ;
}


t_GameText *COnScreen__AddGameTextForTime(char *String, FLOAT Secs)
{
	t_GameText	*Active = COnScreen__AddGameText(String) ;
	if (Active)
		Active->DisplayTime = Secs*FRAME_FPS ;
	return Active ;
}


t_GameText	*activeID ;

// add an entry only if this id does not exist
t_GameText *COnScreen__AddGameTextWithId(char *String, int id)
{
	if (COnScreen__SearchForId(id) == FALSE)
	{
		t_GameText	*Active = COnScreen__AddGameText(String) ;
		if (Active)
		{
			Active->Id = id ;
		}
		return Active ;
	}
	else
	{
		activeID->Time = 2 ;	//activeID->DisplayTime ;
		activeID->String = String ;
	}
	return NULL ;
}

BOOL COnScreen__SearchForId(int id)
{
	int	i ;
	t_GameText	*active ;


	for (i=0; i<MAX_GAMETEXT; i++)
	{
		active = &GameTextArray[i] ;
		if (active->Mode != GAMETEXT_NULL)
		{
			if (active->Id == id)
			{
				activeID = active ;
				return TRUE ;
			}
		}
	}
	return FALSE ;
}




void COnScreen__UpdateGameText(Gfx **ppDLP)
{
	int	i, index ;
	int	y ;
	t_GameText	*active ;

	// move text up slightly in cinema modes (key cinema!)
	if (CCamera__InCinemaMode(&GetApp()->m_Camera))
		y = 192 - (MAX_GAMETEXT*18);
	else
		y = 200 - (MAX_GAMETEXT*18);

	index = GameTextIndex ;

	// using billinear interpolation for scaled bitmaps
	COnScreen__InitFontDraw(ppDLP) ;
	CGeometry__SetRenderMode(ppDLP, G_RM_XLU_SURF__G_RM_XLU_SURF2);

	for (i=0; i<MAX_GAMETEXT; i++)
	{
		active = &GameTextArray[index] ;
		if (active->Mode != GAMETEXT_NULL)
		{
			switch (active->Mode)
			{
				case GAMETEXT_FADEUP:
					//active->Scale += (1.0/5) ;
					active->Alpha += (255/8) ;
					if (active->Alpha >=255)
					{
						active->Alpha = 255 ;
						active->Mode = GAMETEXT_DISPLAY ;
						//active->Scale = 2.0 ;
						active->Time = active->DisplayTime ;
					}
					active->Scale = sin(active->Alpha * (M_PI/2)/255) ;
					break ;

				case GAMETEXT_DISPLAY:
					//active->Scale -= .3 ;
				  	//if (active->Scale < 1.0)
					active->Scale = 1.0 ;

					active->Time -= frame_increment ;
					if (active->Time <0)
						active->Mode = GAMETEXT_FADEDOWN ;
					break ;

				case GAMETEXT_FADEDOWN:
					active->Scale -= sin(255-(active->Alpha * M_PI/255))/3 ;
					//active->Scale -= .1 ;
					if (active->Scale <0)
						active->Scale = 0 ;
					active->Alpha -= 24 ;
					if (active->Alpha <0)
					{
						active->Alpha = 0 ;
						active->Mode = GAMETEXT_NULL ;
						//active->Mode = GAMETEXT_FADEUP ;
					}
					break ;

			}
#ifdef GERMAN
			COnScreen__SetFontScale(active->Scale*.8, active->Scale) ;
#else
			COnScreen__SetFontScale(active->Scale, active->Scale) ;
#endif
			COnScreen__DrawText(ppDLP, active->String, 320/2, y, active->Alpha, TRUE, TRUE) ;
		}

		index++ ;
		index &= (MAX_GAMETEXT-1) ;
		y += 18 ;

	}
}


//-----------------------------------------------------------------------------------------------------
//
// Barrel Scroll o'rama
//
// Spin stuff around a barrel, fading and scaling for distance
//-----------------------------------------------------------------------------------------------------
//#define	BARREL_DISPLAYED		12
//#define	BARREL_STEP				((M_PI*2)/BARREL_DISPLAYED)

void CBarrel__Construct(CBarrel *pThis, int items,
								int x, int y, int xstep, int ystep,
								float speed, int display)
{
	pThis->m_Current = 0 ;				// internally selected item
	pThis->m_Selected = 0 ;				// user chosen item
	pThis->m_CurrentAngle = 0;			// angle of internally chosen item
	pThis->m_SelectedAngle = 0 ;		// angle of chosen item to move to
	pThis->m_delta = 0 ;					// angle difference
	pThis->m_AngleAccel = 0 ;			// acceleration
	pThis->m_ViewAngleOffset = 0 ;	// angle to add to sin position of drawn object to make it spin

	pThis->m_Buffersize = items ;			// items in buffer

	pThis->m_X = x ;
	pThis->m_Y = y ;
	pThis->m_XStep = xstep ;
	pThis->m_YStep = ystep ;
	pThis->m_SpinSpeed = speed ;

	pThis->m_Display = display ;
	pThis->m_DisplayStep = (M_PI*2)/(float)display ;

	pThis->m_Direction = BARREL_UP ;

}

void CBarrel__Update(CBarrel *pThis)
{
	pThis->m_SelectedAngle = pThis->m_Selected * pThis->m_DisplayStep ;
	// if current is different from selected, find angle difference,
	// and interpolate to it.
	if (pThis->m_SelectedAngle != pThis->m_CurrentAngle)
	{
		// get difference in radians
		pThis->m_delta = pThis->m_SelectedAngle - pThis->m_CurrentAngle ;

		// if direction was DOWN, make sure accel correct sign
		if (pThis->m_Direction == BARREL_DOWN)
		{
			while (pThis->m_delta < 0)
				pThis->m_delta += (pThis->m_Buffersize * pThis->m_DisplayStep) ;
		}
		// direction was UP, make sure accel correct sign
		else
		{
			while (pThis->m_delta > 0)
				pThis->m_delta -= (pThis->m_Buffersize * pThis->m_DisplayStep) ;
		}


		pThis->m_AngleAccel = pThis->m_delta / pThis->m_SpinSpeed ;
		pThis->m_CurrentAngle += pThis->m_AngleAccel ;
		pThis->m_ViewAngleOffset += pThis->m_AngleAccel ;

		// normalize rotation (no negatives!)
		if (pThis->m_CurrentAngle < 0)
			pThis->m_CurrentAngle += (pThis->m_Buffersize * pThis->m_DisplayStep) ;
		else if (pThis->m_CurrentAngle > (pThis->m_Buffersize * pThis->m_DisplayStep))
			pThis->m_CurrentAngle -= (pThis->m_Buffersize * pThis->m_DisplayStep) ;


		// reached selected item (or very close to it), stop it
		if (fabs(pThis->m_delta) < 0.01)
		{
			pThis->m_CurrentAngle = pThis->m_SelectedAngle ;
			pThis->m_Current = pThis->m_Selected ;
			pThis->m_AngleAccel = 0;
			pThis->m_ViewAngleOffset = 0;
		}
	}

	// move along array to avoid 'popping'
	while (pThis->m_ViewAngleOffset >= pThis->m_DisplayStep)
	{
		pThis->m_ViewAngleOffset -= pThis->m_DisplayStep ;
		pThis->m_Current++ ;
		if (pThis->m_Current >= pThis->m_Buffersize)
			pThis->m_Current = 0 ;
	}
	while (pThis->m_ViewAngleOffset <= -pThis->m_DisplayStep)
	{
		pThis->m_ViewAngleOffset += pThis->m_DisplayStep ;
		pThis->m_Current-- ;
		if (pThis->m_Current < 0)
			pThis->m_Current = pThis->m_Buffersize-1 ;
	}
}


void CBarrel__Draw(CBarrel *pThis, Gfx **ppDLP)
{
	float	XPos, YPos ;
	int	i, index ;
	float	angle, alpha ;

	// draw list, starting with current
	pThis->InitGraphics(ppDLP) ;

	// item to start with
	i = pThis->m_Display/2 ;
	index = pThis->m_Current ;
	while (i--)
	{
		index-- ;
		if (index <0)
			index += pThis->m_Buffersize ;
	}

//	index = pThis->m_Current -4;
//	if (index <0)
//		index += pThis->m_Buffersize ;

	// check incase not enough items!
//	if (index == -2)
//		index = 0 ;
//	else if ((index <0) || (index > pThis->m_Buffersize-1))
//		index = pThis->m_Buffersize-1 ;

	for (i=0 ; i<pThis->m_Display; i++)
	{
		angle = i*(3.141592654*2) / pThis->m_Display ;
		angle += 3.141592654 ;
		angle -= pThis->m_ViewAngleOffset ;

		XPos = pThis->m_X ;
		YPos = pThis->m_Y ;
		XPos += pThis->m_XStep * cos(angle) ;
		YPos += pThis->m_YStep * sin(angle) ;

		alpha = 128+(127*cos(angle)) ;

		if (alpha >0)
		{
			pThis->DrawItem(ppDLP,
								 index, XPos, YPos,
								 0.6+(0.4*cos(angle)), 0.6+(0.4*cos(angle)),
								 alpha) ;
		}
		index++ ;
		if (index > pThis->m_Buffersize-1)
			index = 0 ;
	}
}


//-----------------------------------------------------------------------------------------------------
// an attempt at a map
//-----------------------------------------------------------------------------------------------------
/*
#define CLIP_LEFT		0
#define CLIP_RIGHT 	319
#define CLIP_TOP		0
#define CLIP_BOTTOM	239
// draw a line into the frame buffer
void COnScreen__DrawFrameBufferLine(UINT16 *pBuffer, INT16 x1, INT16 y1, INT16 x2, INT16 y2, UINT16 Color)
{
	INT32	yadd ;					// add for line bias
	INT32	dx, dy ;					// signed delta x and y
	INT32	i ;						// temporary var
	INT32	error_term ;			// bresnham decision var


	//---	Swap endpoints if necessary to make line go left to right
	if (x2 < x1)
	{
		i = x1 ;
		x1 = x2 ;
		x2 = i ;
		i = y1 ;
		y1 = y2 ;
		y2 = i ;
	}

	//---	Do a Trivial rejection clip test
	if ((x1 > CLIP_RIGHT) || (x2 < CLIP_LEFT))
		return ;
	if (y1 < y2)
	{
		if ((y1 > CLIP_BOTTOM) || (y2 < CLIP_TOP))
			return ;
	}
	else
	{
		if ((y2 > CLIP_BOTTOM) || (y1 < CLIP_TOP))
			return ;
	}

	//---	Get DeltaX & DeltaY for line in current orientation
	dx = x2 - x1 ;
	dy = y2 - y1 ;

	//---	Clip the line against each edge of the screen in turn
	if (x1 < CLIP_LEFT)
	{
		y1 += dy * (CLIP_LEFT - x1) / dx ;
		x1 = CLIP_LEFT ;
	}
	if (y1 < CLIP_TOP)
	{
		x1 += dx * (CLIP_TOP - y1) / dy ;
		y1 = CLIP_TOP ;
	}
	if (y1 > CLIP_BOTTOM)
	{
		x1 += dx * (CLIP_BOTTOM - y1) / dy ;
		y1 = CLIP_BOTTOM ;
	}
	if (x2 > CLIP_RIGHT)
	{
		y2 += dy * (CLIP_RIGHT - x2) / dx ;
		x2 = CLIP_RIGHT ;
	}
	if (y2 < CLIP_TOP)
	{
		x2 += dx * (CLIP_TOP - y2) / dy ;
		y2 = CLIP_TOP ;
	}
	if (y2 > CLIP_BOTTOM)
	{
		x2 += dx * (CLIP_BOTTOM - y2) / dy ;
		y2 = CLIP_BOTTOM ;
	}

	//---	Get new DeltaX & DeltaY for clipped line
	dx = x2 - x1 ;
	dy = y2 - y1 ;

	if ( ((dx <  0) && ((x1 > CLIP_RIGHT) || (x2 < CLIP_LEFT))) ||
		 ((dx >= 0) && ((x2 > CLIP_RIGHT) || (x1 < CLIP_LEFT))) ||
		 ((dy <  0) && ((y1 > CLIP_BOTTOM) || (y2 < CLIP_TOP))) ||
		 ((dy >= 0) && ((y2 > CLIP_BOTTOM) || (y1 < CLIP_TOP))))
		 return ;

	//---	Get modulos & pointers to the first pixels
	pBuffer +=	(y1 * 320) + x1 ;

	if (dy < 0)
	{
		dy = -dy ;
		yadd = -320 ;
	}
	else
		yadd = 320 ;

	if (dx < dy)
	{
		error_term = -dy / 2 ;
		for (i = dy ; i >= 0 ; i--)
		{
			*pBuffer = Color ;
			pBuffer += yadd ;

			error_term += dx ;

			if (error_term > 0)
			{
				error_term -= dy ;
				pBuffer++ ;
			}
		}
	}
	else
	{
		error_term = -dx / 2 ;
		for (i = dx ; i >= 0 ; i--)
		{
			*pBuffer++ = Color ;

			error_term += dy ;

			if (error_term > 0)
			{
				error_term -= dx ;
				pBuffer += yadd ;
			}
		}
	}
}


#define LINESCALE		10
#define MIDX			(SCREEN_WD/2)
#define MIDY			(SCREEN_HT/2)

void COnScreen__DrawMap(UINT16 *framebuffer)
{
	CGameRegion		*regions, *pRegion;
	int				cRegion, nRegions;
	CIndexedSet		isCollision;
	CUnindexedSet	usRegions;
	void				*pbRegions;

	int				x1, y1,
						x2, y2,
						cx, cy ;
	CGameObjectInstance	*pTurok ;
	FLOAT						yrot ;


	if (!cache_is_valid)
		return ;

	// get a pointer to the player and extract the view direction
	pTurok = CEngineApp__GetPlayer(GetApp());
	cx = pTurok->ah.ih.m_vPos.x ;
	cy = pTurok->ah.ih.m_vPos.z ;


	// use CCacheEntry__GetDataPtr() if accessing cache in higher priority thread
	CIndexedSet__ConstructFromRawData(&isCollision,
												 //CCacheEntry__GetData(GetApp()->m_Scene.m_pceCollision),
												 CCacheEntry__GetDataPtr(GetApp()->m_Scene.m_pceCollision),
												 FALSE);

	pbRegions = CIndexedSet__GetBlock(&isCollision, CART_COLLISION_usRegions);

	CUnindexedSet__ConstructFromRawData(&usRegions, pbRegions, FALSE);

	regions = (CGameRegion*) CUnindexedSet__GetBasePtr(&usRegions);
	nRegions = CUnindexedSet__GetBlockCount(&usRegions);

	for (cRegion=0; cRegion<nRegions; cRegion++)
	{
		pRegion = &regions[cRegion];

		if ((!pRegion->m_pNeighbors[0]) || (pRegion->m_pNeighbors[0]->m_nRegionSet != pRegion->m_nRegionSet))
		{
			x1 = (pRegion->m_pCorners[0]->m_vCorner.x - cx) / LINESCALE;
			y1 = (cy - pRegion->m_pCorners[0]->m_vCorner.z) / LINESCALE;
			x2 = (pRegion->m_pCorners[1]->m_vCorner.x - cx) / LINESCALE;
			y2 = (cy - pRegion->m_pCorners[1]->m_vCorner.z)/ LINESCALE;
			COnScreen__DrawFrameBufferLine(framebuffer, x1+MIDX, y1+MIDY, x2+MIDX, y2+MIDY, 31) ;
		}
		if ((!pRegion->m_pNeighbors[1]) || (pRegion->m_pNeighbors[1]->m_nRegionSet != pRegion->m_nRegionSet))
		{
			x1 = (pRegion->m_pCorners[1]->m_vCorner.x - cx) / LINESCALE;
			y1 = (cy - pRegion->m_pCorners[1]->m_vCorner.z) / LINESCALE;
			x2 = (pRegion->m_pCorners[2]->m_vCorner.x - cx) / LINESCALE;
			y2 = (cy - pRegion->m_pCorners[2]->m_vCorner.z)/ LINESCALE;
			COnScreen__DrawFrameBufferLine(framebuffer, x1+MIDX, y1+MIDY, x2+MIDX, y2+MIDY, 31) ;
		}
		if ((!pRegion->m_pNeighbors[2]) || (pRegion->m_pNeighbors[2]->m_nRegionSet != pRegion->m_nRegionSet))
		{
			x1 = (pRegion->m_pCorners[2]->m_vCorner.x - cx) / LINESCALE;
			y1 = (cy - pRegion->m_pCorners[2]->m_vCorner.z) / LINESCALE;
			x2 = (pRegion->m_pCorners[0]->m_vCorner.x - cx) / LINESCALE;
			y2 = (cy - pRegion->m_pCorners[0]->m_vCorner.z)/ LINESCALE;
			COnScreen__DrawFrameBufferLine(framebuffer, x1+MIDX, y1+MIDY, x2+MIDX, y2+MIDY, 31) ;
		}
	}

	CUnindexedSet__Destruct(&usRegions);
	CIndexedSet__Destruct(&isCollision);


	// draw a pointer in direction player facing
	yrot = pTurok->m_RotY ;

	x1 = (8 * sin(yrot-.3)) ;
	y1 = -(8 * cos(yrot-.3)) ;
	COnScreen__DrawFrameBufferLine(framebuffer, MIDX, MIDY, x1+MIDX, y1+MIDY, (31<<11)|31) ;
	x1 = (8 * sin(yrot+.3)) ;
	y1 = -(8 * cos(yrot+.3)) ;
	COnScreen__DrawFrameBufferLine(framebuffer, MIDX, MIDY, x1+MIDX, y1+MIDY, (31<<11)|31) ;


}
*/
