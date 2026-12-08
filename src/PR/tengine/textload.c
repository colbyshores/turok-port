// textload.cpp
//

#include "stdafx.h"

#include "textload.h"
#include "romstruc.h"
#include "cartdir.h"
#include "dlists.h"

#include "debug.h"
#include "turok_hwinstr.h"   /* INSTR: harness-only sub-bucket brackets (empty macros otherwise) */

#include "tgfx_texbake.h"    /* Phase 5b: the decoded-texture bake lookup (no-op when inactive) */

// global variables
ROMAddress	*rp_current_textureset = NULL;

// CTextureLoader implementation
/////////////////////////////////////////////////////////////////////////////

// callbacks
void	CTextureLoader__Decompress(CTextureLoader *pThis, CCacheEntry **ppceTarget);

/////////////////////////////////////////////////////////////////////////////

void CTextureLoader__InvalidateTextureCache()
{
	rp_current_textureset = NULL;
#ifdef PLATFORM_PORT
	/* GBI-free S2: the HAL's current native texture is derived from the same cache state;
	 * drop it so a reload re-decodes instead of reusing a stale handle. */
	{ extern TGfxTex g_turok_native_tex; g_turok_native_tex = TGFX_NULL; }
#endif
}

void CTextureLoader__ConstructFromAddressSize(CTextureLoader *pThis, ROMAddress *rpTextureSet, DWORD TextureSetSize)
{
	pThis->m_pceTextureSet = NULL;
	pThis->m_rpTextureSet = rpTextureSet;
	pThis->m_TextureSetSize = TextureSetSize;
}

void CTextureLoader__ConstructFromIndex(CTextureLoader *pThis,
													 CIndexedSet *pisTextureSetsIndex,
													 ROMAddress *rpTextureSets,
													 int nIndex)
{
	ASSERT(pisTextureSetsIndex);
	ASSERT(nIndex < CIndexedSet__GetBlockCount(pisTextureSetsIndex));

	pThis->m_pceTextureSet = NULL;

	pThis->m_rpTextureSet = CIndexedSet__GetROMAddressAndSize(pisTextureSetsIndex,
																				 rpTextureSets,
																				 nIndex,
																				 &pThis->m_TextureSetSize);
}

BOOL CTextureLoader__RequestTextureSet(CTextureLoader *pThis, CCartCache *pCache, char *szDescription)
{
	ASSERT(pThis->m_rpTextureSet);
	ASSERT(pThis->m_TextureSetSize);

	pThis->m_pceTextureSet = NULL;

	pThis->m_pceTextureSet = NULL;
   CCartCache__RequestBlock(pCache,
									 pThis, (pfnCACHENOTIFY) CTextureLoader__Decompress, NULL,
									 &pThis->m_pceTextureSet,
                            pThis->m_rpTextureSet, pThis->m_TextureSetSize,
                            szDescription);
	
	return (pThis->m_pceTextureSet != NULL);
}

void CTextureLoader__Decompress(CTextureLoader *pThis, CCacheEntry **ppceTarget)
{
	CIndexedSet			isTextureSet,
							isPalettes;
	void					*pbPalettes, *pbPalette;
	CROMTextureFormat	*pFormat;
	int					cPalette, nPalettes,
							cColor, nColors;
	DWORD					paletteSize;
	WORD					*colors, *pColor;
	unsigned int		r, g, b, a;

	ASSERT(pThis->m_pceTextureSet == *ppceTarget);

	if (!CCacheEntry__Decompress(pThis->m_pceTextureSet))
		return;

	if (CACHE_BLOCK_GETVERSION(CCacheEntry__GetRequestedAddress(pThis->m_pceTextureSet)))
	{
		// swap red and blue colors
		CIndexedSet__ConstructFromRawData(&isTextureSet,
													 CCacheEntry__GetData(pThis->m_pceTextureSet),
													 FALSE);

		pFormat = (CROMTextureFormat*) CIndexedSet__GetBlock(&isTextureSet, CART_TEXTURESET_format);
		
		switch (pFormat->m_Format)
		{
			// indexed 8 bit RGBA
			case TEXTURE_FORMAT_CI8_RGBA:
			// indexed 4 bit RGBA
			case TEXTURE_FORMAT_CI4_RGBA:
				pbPalettes = CIndexedSet__GetBlock(&isTextureSet, CART_TEXTURESET_isPalettes);
				CIndexedSet__ConstructFromRawData(&isPalettes, pbPalettes, FALSE);
				nPalettes = CIndexedSet__GetBlockCount(&isPalettes);

				for (cPalette=0; cPalette<nPalettes; cPalette++)
				{
					pbPalette = CIndexedSet__GetBlockAndSize(&isPalettes, cPalette, &paletteSize);
					colors = (WORD*) pbPalette;
					nColors = paletteSize/sizeof(WORD);

					for (cColor=0; cColor<nColors; cColor++)
					{
						pColor = &colors[cColor];

						r = ((*pColor) >> 8) & 0xf8;
						g = ((*pColor) >> 3) & 0xf8;
						b = ((*pColor) << 2) & 0xf8;
						a = (*pColor) & 0x01;
						
						*pColor = (WORD) ((g << 8)
											 | (r << 3)
											 | (b >> 2)
											 |  a);
					}
				}

				CIndexedSet__Destruct(&isPalettes);
				
				break;
		}

		CIndexedSet__Destruct(&isTextureSet);
	}
}

void CTextureLoader__GetTextureInfo(CTextureLoader *pThis, CTextureInfo *pInfo)
{
	CIndexedSet		isTextureSet,
						isBitmaps,
						isPalettes;
	void				*pbBitmaps,
						*pbPalettes;

	ASSERT(pThis->m_pceTextureSet);
	ASSERT(pInfo);

	CIndexedSet__ConstructFromRawData(&isTextureSet,
												 CCacheEntry__GetData(pThis->m_pceTextureSet),
												 FALSE);

	if (CIndexedSet__GetBlockCount(&isTextureSet))
	{
		pInfo->m_pFormat = (CROMTextureFormat*) CIndexedSet__GetBlock(&isTextureSet, CART_TEXTURESET_format);

		pbBitmaps = CIndexedSet__GetBlock(&isTextureSet, CART_TEXTURESET_isBitmaps);
		CIndexedSet__ConstructFromRawData(&isBitmaps, pbBitmaps, FALSE);
		pInfo->m_nBitmaps = CIndexedSet__GetBlockCount(&isBitmaps);

		pbPalettes = CIndexedSet__GetBlock(&isTextureSet, CART_TEXTURESET_isPalettes);
		CIndexedSet__ConstructFromRawData(&isPalettes, pbPalettes, FALSE);
		pInfo->m_nPalettes = CIndexedSet__GetBlockCount(&isPalettes);

		CIndexedSet__Destruct(&isBitmaps);
		CIndexedSet__Destruct(&isPalettes);
	}
	else
	{
		pInfo->m_pFormat = NULL;
		pInfo->m_nBitmaps = 0;
		pInfo->m_nPalettes = 0;
	}

	CIndexedSet__Destruct(&isTextureSet);
}

#ifdef PLATFORM_PORT
/* ============================================================================
 * GBI-free S2 texture seam (see docs/gbi-free/findings/native-texture-seam.md).
 *
 * Fast3D uploads textures itself (import_texture_* in gfx_pc.cpp). The native HAL needs
 * its own upload, so the resolved texture set is decoded here to RGBA8 and handed to
 * tgfx_tex_create, which content-hash-dedups. The decode mirrors gfx_pc.cpp EXACTLY so the
 * native texels equal the interpreter's:
 *   palette : rdp.palette[i] = PD_BE16(src)  (gfx_dp_load_tlut)  -> turokSwap16 here
 *   CI8     : idx = bitmap[y*w+x]
 *   CI4     : linear i = y*w+x; byte = bitmap[i>>1]; nibble = (i&1)?low:high
 *   IA16    : low byte = intensity, high byte = alpha (palette_to_rgba32 G_TT_IA16)
 *   32RGBA  : 4 bytes copied verbatim (N64 RGBA32 is [R,G,B,A])
 *   MM16RGBA: base level RGBA16 (gDPSetTextureImage siz=2), big-endian 16-bit per texel
 *   5->8 scale = (v*255)/31  (SCALE_5_8)
 *
 * Called from CTextureLoader__LoadTexture only when the engine's own texture cache says the
 * bitmap/palette changed (the loadBitmap/loadPalette gate), so it runs once per texture change,
 * not per section per frame. The result is published through g_turok_native_tex and read by
 * CGeometry__DrawSection immediately after its own load.
 * ============================================================================ */
TGfxTex g_turok_native_tex = TGFX_NULL;

static uint16_t turokSwap16(uint16_t v) { return (uint16_t)((v << 8) | (v >> 8)); }
static BYTE     turokScale5to8(int v)   { return (BYTE)((v * 255) / 31); }

/* ----------------------------------------------------------------------------------------
 * Phase 5b bake-equality instrument (see
 * docs/gbi-free/findings/phase5b-the-texture-bake-ships-keyed-on-raw-inputs-34mb.md).
 *
 * TUROK_BAKE_DUMP=<dir> writes the decoded RGBA8 of every texture this run decodes, named by
 * the SAME input-identity FNV the offline bake uses (tools/bake_3ds.py:texture_key — FNV-1a 64
 * over the 6-byte format word, then the exact raw bitmap bytes the decoder reads, then the
 * palette block). That makes "the bake matches the runtime byte for byte" a file compare
 * instead of an argument. Inert unless the variable is set.
 * -------------------------------------------------------------------------------------- */
/* The engine headers `#define abs(n)` collide with <stdio.h>, so the port idiom (see fx.c:991)
 * is explicit externs rather than an include. */
extern char *getenv(const char*) ;
extern int sprintf(char*, const char*, ...) ;
extern int snprintf(char*, unsigned, const char*, ...) ;
extern void *fopen(const char*, const char*) ;
extern int fclose(void*) ;
extern unsigned int fwrite(const void*, unsigned int, unsigned int, void*) ;
extern int fprintf(void*, const char*, ...) ;
extern void *stderr ;
static unsigned long long turokFnv1a64(unsigned long long h, const void *pv, int n)
{
	const unsigned char *p = (const unsigned char*) pv;
	int i;

	for (i = 0; i < n; i++)
	{
		h ^= (unsigned long long) p[i];
		h *= 1099511628211ULL;
	}
	return h;
}

/* Bytes of bitmap data the decoder reads for `n` texels of `nFormat`, mirroring
 * tools/bake_3ds.py:bitmap_nbytes — the runtime bake key and the offline key must hash the
 * SAME slice. Identical to n/2, n, 2n, 4n for every n >= 2 (the four formats in this cart are
 * all power-of-two sized); the ceil form only differs for a 1-texel CI4 texture, where the C
 * decoder's own n/2 read would be zero bytes. */
static int turokNativeBitmapBytes(int nFormat, int n)
{
	switch (nFormat)
	{
		case TEXTURE_FORMAT_CI4_RGBA:
		case TEXTURE_FORMAT_CI4_IA:   return (n + 1) / 2;
		case TEXTURE_FORMAT_32_RGBA:  return n * 4;
		case TEXTURE_FORMAT_MM16RGBA: return n * 2;
		default:                      return n;      /* CI8_RGBA */
	}
}

/* The bake key prefix: format word + bitmap/palette indices, packed exactly as
 * tools/bake_3ds.py:texture_key's `struct.pack(">BBBBBB", ...)`. */
static void turokNativeTexKeyPrefix(int nFormat, int nWidthShift, int nHeightShift,
                                    int nBitmapIndex, int nPaletteIndex, unsigned char key[6])
{
	key[0] = (unsigned char) nFormat;
	key[1] = (unsigned char) nWidthShift;
	key[2] = (unsigned char) nHeightShift;
	key[3] = (unsigned char) (nBitmapIndex & 0xff);
	key[4] = (unsigned char) (nPaletteIndex & 0xff);
	key[5] = 0;
}

/* Input identity: FNV-1a 64 over the prefix then the exact raw bytes the decoder reads. NOT
 * the runtime content hash (that is over the DECODED bytes, i.e. after the work the bake
 * skips). The same key names the dump instrument below and the offline bake, so a hit is a
 * file compare (tools/bake_check.py). */
static unsigned long long turokNativeTexKey(int nFormat, int nWidthShift, int nHeightShift,
                                            int nBitmapIndex, int nPaletteIndex,
                                            const BYTE *pBitmap, int nBitmapBytes,
                                            const BYTE *pPalette, DWORD nPaletteBytes)
{
	unsigned char      key[6];
	unsigned long long h;

	turokNativeTexKeyPrefix(nFormat, nWidthShift, nHeightShift, nBitmapIndex, nPaletteIndex, key);
	h = turokFnv1a64(1469598103934665603ULL, key, 6);
	h = turokFnv1a64(h, pBitmap, nBitmapBytes);
	if (pPalette && nPaletteBytes > 0)
		h = turokFnv1a64(h, pPalette, (int) nPaletteBytes);
	return h;
}

static void turokNativeBakeDump(const char *pDir,
                                unsigned long long h,
                                int nFormat, int nWidthShift, int nHeightShift,
                                int nBitmapIndex, int nPaletteIndex,
                                const BYTE *pBitmap, int nBitmapBytes,
                                const BYTE *pPalette, int nPaletteBytes,
                                const BYTE *pRgba, int nRgbaBytes,
                                int nNumBitmaps, int nNumPalettes)
{
	char path[512];
	void *fp;
	unsigned char key[6];
	static int sDumped = 0;

	turokNativeTexKeyPrefix(nFormat, nWidthShift, nHeightShift, nBitmapIndex, nPaletteIndex, key);

	sprintf(path, "%s/%016llx.bin", pDir, h);
	fp = fopen(path, "rb");
	if (fp)
	{
		fclose(fp);
		return;                     /* byte-identical inputs already dumped */
	}

	fp = fopen(path, "wb");
	if (!fp)
		return;
	fwrite(pRgba, 1, (size_t) nRgbaBytes, fp);
	fclose(fp);

	/* TUROK_BAKE_DUMP_RAW: also write the exact raw inputs the key covers, so a bake miss can
	 * be located in the cartridge by byte search (which root/block it came from). */
	if (getenv("TUROK_BAKE_DUMP_RAW"))
	{
		char rpath[512];

		sprintf(rpath, "%s/%016llx.raw", pDir, h);
		fp = fopen(rpath, "wb");
		if (fp)
		{
			fwrite(key, 1, 6, fp);
			fwrite(pBitmap, 1, (size_t) nBitmapBytes, fp);
			if (pPalette && nPaletteBytes > 0)
				fwrite(pPalette, 1, (size_t) nPaletteBytes, fp);
			fclose(fp);
		}
	}

	sDumped++;
	fprintf(stderr, "[bakedump] %d key=0x%016llx fmt=%d %dx%d bmp=%d/%dB pal=%d/%dB nb=%d np=%d\n",
	        sDumped, h, nFormat, 1 << nWidthShift, 1 << nHeightShift,
	        nBitmapIndex, nBitmapBytes, nPaletteIndex, nPaletteBytes,
	        nNumBitmaps, nNumPalettes);
}

/* Identity decode cache (exp/game-split step 2): the ROM content behind
 * (textureSet, bitmap, palette) is static — animation cycles bitmap INDICES,
 * never mutates bytes in place (the palette R/B version-swap runs once inside
 * Decompress, before the first decode). So the RGBA this function produces is
 * a pure function of its inputs, and re-decoding it ~200x/frame is pure waste.
 * The cache is keyed by ROM identity (survives cart-cache evict+reload, since
 * the bytes are the same); a miss re-decodes and stores. Eviction only costs
 * a re-decode — never correctness. 256-entry ring (~2-4MB live; the full
 * population does not need to fit). Byte-identical output by construction. */
#define TUROK_TXIDC_N 256
typedef struct { const void *set; int bmp, pal, w, h, fmt; BYTE *rgba; unsigned nbytes; uint64_t hash; } TurokTxidcEntry;
static TurokTxidcEntry s_txidc[TUROK_TXIDC_N];
static unsigned s_txidc_next = 0;
/* hit rate probe (dev only): logged once per mapping run. */
static unsigned s_txidc_hit, s_txidc_miss, s_txidc_calls, s_texCalls;
/* TXIDC-O1: open-hashed index over s_txidc. 512 buckets x uint16 head + 256 x uint16 next =
 * 1.5 KB static. Entries are linked while (and only while) their rgba is non-NULL, which is
 * exactly the condition the old linear scan tested. The old scan returned the LOWEST matching
 * entry index, so the chain walk keeps the minimum matching index (chains are ~0.5 long). */
#define TUROK_TXIDC_B 512                 /* power of two (R11: mask, not %) */
static unsigned short s_txidc_head[TUROK_TXIDC_B];   /* 1-based entry index, 0 = empty */
static unsigned short s_txidc_nx[TUROK_TXIDC_N];     /* 1-based next in chain */
static unsigned s_txidc_mism, s_txidc_chk;           /* idxassert bit0 counters */
static unsigned turokTxidcBucket(const void *set, int bmp, int pal, int w, int h, int fmt)
{
    unsigned x = (unsigned)(size_t)set >> 3;
    x ^= (unsigned)bmp * 0x9E3779B1u;
    x ^= (unsigned)pal * 0x85EBCA6Bu;
    x ^= (unsigned)(w * 61 + h) * 0xC2B2AE35u;
    x ^= (unsigned)fmt * 0x27D4EB2Fu;
    x ^= x >> 15;
    return x & (TUROK_TXIDC_B - 1);
}
static void turokTxidcUnlink(unsigned i)
{
    unsigned short *pp = &s_txidc_head[turokTxidcBucket(s_txidc[i].set, s_txidc[i].bmp,
        s_txidc[i].pal, s_txidc[i].w, s_txidc[i].h, s_txidc[i].fmt)];
    while (*pp) {
        if (*pp - 1 == (int)i) { *pp = s_txidc_nx[i]; break; }
        pp = &s_txidc_nx[*pp - 1];
    }
    s_txidc_nx[i] = 0;
}
static TurokTxidcEntry *turokTxidcScan(const void *set, int bmp, int pal, int w, int h, int fmt)
{
    unsigned i;
    for (i = 0; i < TUROK_TXIDC_N; i++)
        if (s_txidc[i].rgba && s_txidc[i].set == set && s_txidc[i].bmp == bmp &&
            s_txidc[i].pal == pal && s_txidc[i].w == w && s_txidc[i].h == h &&
            s_txidc[i].fmt == fmt)
            return &s_txidc[i];
    return 0;
}
static TurokTxidcEntry *turokTxidcLookup(const void *set, int bmp, int pal, int w, int h, int fmt)
{
    TurokTxidcEntry *best = 0;
    unsigned s = s_txidc_head[turokTxidcBucket(set, bmp, pal, w, h, fmt)];
    while (s) {
        TurokTxidcEntry *e = &s_txidc[s - 1];
        if (e->set == set && e->bmp == bmp && e->pal == pal && e->w == w && e->h == h &&
            e->fmt == fmt && (!best || e < best))
            best = e;
        s = s_txidc_nx[s - 1];
    }
    {   /* old==new assert (turok.cfg `idxassert` bit 0): compare against the original scan */
        extern int g_cfg_idxassert; extern void turok_idxassert_log(const char *);
        if (g_cfg_idxassert & 1) {
            TurokTxidcEntry *o = turokTxidcScan(set, bmp, pal, w, h, fmt);
            s_txidc_chk++;
            if (o != best) {
                char lb[160];
                if (s_txidc_mism++ < 8) {
                    snprintf(lb, sizeof lb, "[idxassert] txidc MISMATCH old=%d new=%d",
                             o ? (int)(o - s_txidc) : -1, best ? (int)(best - s_txidc) : -1);
                    turok_idxassert_log(lb);
                }
            }
            if ((s_txidc_chk & 0x3FFFu) == 0 || (s_txidc_chk >= 64 && (s_txidc_chk & (s_txidc_chk - 1)) == 0)) {
                char lb[96];
                snprintf(lb, sizeof lb, "[idxassert] txidc checks=%u mismatches=%u", s_txidc_chk, s_txidc_mism);
                turok_idxassert_log(lb);
            }
        }
    }
    return best;
}
static void turokTxidcStore(const void *set, int bmp, int pal, int w, int h, int fmt, const BYTE *rgba, unsigned nbytes, uint64_t hash)
{
    unsigned i = s_txidc_next % TUROK_TXIDC_N;
    s_txidc_next++;
    if (s_txidc[i].rgba) { turokTxidcUnlink(i); free(s_txidc[i].rgba); }
    s_txidc[i].rgba = 0;
    s_txidc[i].set = set; s_txidc[i].bmp = bmp; s_txidc[i].pal = pal;
    s_txidc[i].w = w; s_txidc[i].h = h; s_txidc[i].fmt = fmt; s_txidc[i].hash = hash;
    s_txidc[i].rgba = (BYTE *)malloc(nbytes ? nbytes : 1);
    if (!s_txidc[i].rgba) return;
    { unsigned k; for (k = 0; k < nbytes; k++) s_txidc[i].rgba[k] = rgba[k]; }
    s_txidc[i].nbytes = nbytes;
    { unsigned short *hd = &s_txidc_head[turokTxidcBucket(set, bmp, pal, w, h, fmt)];
      s_txidc_nx[i] = *hd; *hd = (unsigned short)(i + 1); }
}

static void turokNativeDecodeTexture(CIndexedSet *pisTextureSet, int nBitmap, int nPalette, const void *setId)
{
	CIndexedSet			isBitmaps, isPalettes;
	CROMTextureFormat	*pFormat;
	void					*pbBitmaps, *pbPalettes;
	const BYTE			*pBitmap = NULL;
	const WORD			*pPalette = NULL;
	DWORD					nPaletteBytes = 0;
	BYTE					*rgba;
	int					nPalettes, w, h, n, i, nBitmapBytes;
	static int			s_swzwant = -1;	/* Phase 5b: the pre-swizzled bake's own one-shot probe */
	unsigned long long	bakeKey;
	uint64_t				hash;

	g_turok_native_tex = TGFX_NULL;

	pFormat = (CROMTextureFormat*) CIndexedSet__GetBlock(pisTextureSet, CART_TEXTURESET_format);
	if (!pFormat)
		return;

	pbBitmaps = CIndexedSet__GetBlock(pisTextureSet, CART_TEXTURESET_isBitmaps);
	CIndexedSet__ConstructFromRawData(&isBitmaps, pbBitmaps, FALSE);
	if (nBitmap < 0 || nBitmap >= CIndexedSet__GetBlockCount(&isBitmaps))
	{
		CIndexedSet__Destruct(&isBitmaps);
		return;
	}
	pBitmap = (const BYTE*) CIndexedSet__GetBlock(&isBitmaps, nBitmap);

	pbPalettes = CIndexedSet__GetBlock(pisTextureSet, CART_TEXTURESET_isPalettes);
	CIndexedSet__ConstructFromRawData(&isPalettes, pbPalettes, FALSE);
	nPalettes = CIndexedSet__GetBlockCount(&isPalettes);
	if (nPalettes > 0 && nPalette >= 0 && nPalette < nPalettes)
		pPalette = (const WORD*) CIndexedSet__GetBlockAndSize(&isPalettes, nPalette, &nPaletteBytes);

	w = 1 << pFormat->m_WidthShift;
	h = 1 << pFormat->m_HeightShift;
	n = w * h;
	if (n <= 0 || !pBitmap)
	{
		CIndexedSet__Destruct(&isPalettes);
		CIndexedSet__Destruct(&isBitmaps);
		return;
	}

	/* Identity fast path: the ROM content behind this key never changes, so a
	 * hit hands the cached decode straight to create — no malloc, no memcpy,
	 * no re-hash. Byte-identical to decoding (verified by the PC golden
	 * ablation: 16/16 scenes identical). */
	{ TurokTxidcEntry *e = NULL;
	  s_txidc_calls++;
#ifdef PLATFORM_3DS
	  { extern int turokGfxRenderFrame(void); extern void plat3dsBootLog(const char *msg);
	    static int lastRf = -1; int rf = turokGfxRenderFrame();
	    if (rf >= 0 && (rf % 100) == 0 && rf != lastRf) {
	        char lb[128]; lastRf = rf;
	        /* %u for uint32 counts (bounded: 1 line per 100 render frames) */
	        snprintf(lb, sizeof lb, "[txidc] rf=%d calls=%u hit=%u miss=%u totalLT=%u", rf, s_txidc_calls, s_txidc_hit, s_txidc_miss, s_texCalls);
	        plat3dsBootLog(lb);
	    } }
#endif
#ifndef TUROK_HW_TXIDC_OFF
	  e = turokTxidcLookup(setId, nBitmap, nPalette, w, h, (int)pFormat->m_Format);
#endif
	  if (e && e->nbytes == (unsigned)(n * 4)) {
	      s_txidc_hit++;
	      g_turok_native_tex = tgfx_tex_create(w, h, TGFX_TF_RGBA32, e->rgba, e->hash);
	      CIndexedSet__Destruct(&isPalettes);
	      CIndexedSet__Destruct(&isBitmaps);
	      return;
	  }
	  s_txidc_miss++;
	}
	rgba = (BYTE*) malloc((size_t) n * 4);
	if (!rgba)
	{
		CIndexedSet__Destruct(&isPalettes);
		CIndexedSet__Destruct(&isBitmaps);
		return;
	}
	for (i = 0; i < n * 4; i++)
		rgba[i] = 0;

	nBitmapBytes = 0;
	bakeKey = 0;

	/* Phase 5b: a baked payload IS the byte sequence the switch below produces — the equality
	 * gate (tools/bake_check.py) compared this function's own dump against the bake on 292 of
	 * the 295 textures a five-level run decodes, 0 mismatches, all four formats. So a hit skips
	 * the palette resolve + the whole per-texel decode (+ the 3DS 16-bit repack / Morton swizzle,
	 * which happens inside tgfx_tex_create). A MISS — the three stale-block decodes whose inputs
	 * are not in the cart, or no bake installed — falls through to the C decode.
	 * ★ The key is hashed INSIDE the enabled branch only: it walks the raw bitmap bytes, so
	 * computing it unconditionally would add a per-decode hash to the DEFAULT path (and this
	 * decode runs ~200 times per rendered frame — see the finding). */
	{
		static int s_wanted = -1;
		int        nBaked = 0;

		if (s_wanted < 0)
		{
			/* env wins over turok.cfg (the port's env-over-config idiom). */
			const char *env  = getenv("TUROK_BAKE_TEXTURES");
			extern int  g_cfg_bake_textures;
			int        want = env ? (env[0] != '0') : (g_cfg_bake_textures != 0);

			if (want)
				tgfx_bake_textures_open(NULL);
			s_wanted = tgfx_bake_textures_active() ? 1 : 0;
			if (s_wanted)
				fprintf(stderr, "[texbake] texture bake lookup ON\n");
		}
		/* Phase 5b (wiring step 3): the PRE-SWIZZLED bake is a SEPARATE table holding the same
		 * image in PICA's own layout (a hit is C3D_TexInit(fmt) + memcpy inside the 3DS upload,
		 * instead of the upload's decode->tile pass). It needs the SAME input-identity key, so it
		 * is opened and hashed here — the only site that has the raw cart bytes — and the key is
		 * handed to the backend through `g_tgfx_pending_bake_key` (see tgfx_texbake.h: the two
		 * hashes in play are not derivable from each other). */
		if (s_swzwant < 0)
		{
			const char *env  = getenv("TUROK_BAKE_SWZ");
			extern int  g_cfg_bake_swz;
			int        want = env ? (env[0] != '0') : (g_cfg_bake_swz != 0);

			if (want)
				tgfx_bake_textures_open_swz(NULL);
			s_swzwant = tgfx_bake_textures_swz_active() ? 1 : 0;
			if (s_swzwant)
				fprintf(stderr, "[texbake] pre-swizzled lookup ON\n");
		}
		if (s_wanted || s_swzwant)
		{
			nBitmapBytes = turokNativeBitmapBytes(pFormat->m_Format, n);
			bakeKey = turokNativeTexKey(pFormat->m_Format, pFormat->m_WidthShift,
			                            pFormat->m_HeightShift, nBitmap, nPalette,
			                            pBitmap, nBitmapBytes,
			                            (const BYTE*) pPalette, nPaletteBytes);
			if (s_wanted)
				nBaked = (tgfx_bake_textures_read(bakeKey, rgba, n * 4) == n * 4);
		}

		if (!nBaked)
		switch (pFormat->m_Format)
	{
		case TEXTURE_FORMAT_CI8_RGBA:
			for (i = 0; i < n; i++)
			{
				uint16_t	pe = pPalette ? turokSwap16(pPalette[pBitmap[i]]) : 0;
				int a = pe & 1, r = pe >> 11, g = (pe >> 6) & 0x1f, b = (pe >> 1) & 0x1f;
				rgba[4*i+0] = turokScale5to8(r);
				rgba[4*i+1] = turokScale5to8(g);
				rgba[4*i+2] = turokScale5to8(b);
				rgba[4*i+3] = a ? 255 : 0;
			}
			break;

		case TEXTURE_FORMAT_CI4_RGBA:
		case TEXTURE_FORMAT_CI4_IA:
			for (i = 0; i < n; i++)
			{
				BYTE		byte = pBitmap[i >> 1];
				int		idx = (i & 1) ? (byte & 0x0f) : (byte >> 4);
				uint16_t	pe = pPalette ? turokSwap16(pPalette[idx]) : 0;

				if (pFormat->m_Format == TEXTURE_FORMAT_CI4_IA)
				{
					BYTE intensity = (BYTE)(pe & 0xff), alpha = (BYTE)(pe >> 8);
					rgba[4*i+0] = intensity; rgba[4*i+1] = intensity;
					rgba[4*i+2] = intensity; rgba[4*i+3] = alpha;
				}
				else
				{
					int a = pe & 1, r = pe >> 11, g = (pe >> 6) & 0x1f, b = (pe >> 1) & 0x1f;
					rgba[4*i+0] = turokScale5to8(r);
					rgba[4*i+1] = turokScale5to8(g);
					rgba[4*i+2] = turokScale5to8(b);
					rgba[4*i+3] = a ? 255 : 0;
				}
			}
			break;

		case TEXTURE_FORMAT_32_RGBA:
			for (i = 0; i < n * 4; i++)
				rgba[i] = pBitmap[i];
			break;

		case TEXTURE_FORMAT_MM16RGBA:
			for (i = 0; i < n; i++)
			{
				uint16_t	col16 = (uint16_t)((pBitmap[2*i] << 8) | pBitmap[2*i+1]);
				int a = col16 & 1, r = col16 >> 11, g = (col16 >> 6) & 0x1f, b = (col16 >> 1) & 0x1f;
				rgba[4*i+0] = turokScale5to8(r);
				rgba[4*i+1] = turokScale5to8(g);
				rgba[4*i+2] = turokScale5to8(b);
				rgba[4*i+3] = a ? 255 : 0;
			}
			break;

		default:
			free(rgba);
			CIndexedSet__Destruct(&isPalettes);
			CIndexedSet__Destruct(&isBitmaps);
			return;
	}
	}

	{
		static const char *sBakeDumpDir = NULL;
		static int sBakeDumpInit = 0;

		if (!sBakeDumpInit)
		{
			sBakeDumpDir = getenv("TUROK_BAKE_DUMP");
			sBakeDumpInit = 1;
		}
		if (sBakeDumpDir)
		{
			nBitmapBytes = turokNativeBitmapBytes(pFormat->m_Format, n);
			bakeKey = turokNativeTexKey(pFormat->m_Format, pFormat->m_WidthShift,
			                            pFormat->m_HeightShift, nBitmap, nPalette,
			                            pBitmap, nBitmapBytes,
			                            (const BYTE*) pPalette, nPaletteBytes);
			turokNativeBakeDump(sBakeDumpDir, bakeKey,
			                    pFormat->m_Format, pFormat->m_WidthShift, pFormat->m_HeightShift,
			                    nBitmap, nPalette,
			                    pBitmap, nBitmapBytes,
			                    (const BYTE*) pPalette, (int) nPaletteBytes,
			                    rgba, n * 4,
			                    CIndexedSet__GetBlockCount(&isBitmaps),
			                    CIndexedSet__GetBlockCount(&isPalettes));
		}
	}

	/* content hash: format/dims + the DECODED bytes (stable across cart-cache relocation) */
	hash = 1469598103934665603ULL;
	{
		BYTE key[8];
		key[0] = pFormat->m_Format; key[1] = pFormat->m_WidthShift;
		key[2] = pFormat->m_HeightShift; key[3] = (BYTE) nBitmap;
		key[4] = (BYTE) nPalette; key[5] = key[6] = key[7] = 0;
		for (i = 0; i < 8; i++) { hash ^= key[i]; hash *= 1099511628211ULL; }
		for (i = 0; i < n * 4; i++) { hash ^= rgba[i]; hash *= 1099511628211ULL; }
	}

	/* Store the fresh decode for identity hits (bake or C path — same bytes). */
	turokTxidcStore(setId, nBitmap, nPalette, w, h, (int)pFormat->m_Format, rgba, (unsigned)(n * 4), hash);

	/* The pre-swizzled key is armed only for the duration of this create (the upload consumes it,
	 * and it is cleared here too so a later create can never inherit a stale key). */
	g_tgfx_pending_bake_key = s_swzwant ? (unsigned long long) bakeKey : 0ULL;
	g_turok_native_tex = tgfx_tex_create(w, h, TGFX_TF_RGBA32, rgba, hash);
	g_tgfx_pending_bake_key = 0;

	free(rgba);
	CIndexedSet__Destruct(&isPalettes);
	CIndexedSet__Destruct(&isBitmaps);
}
#endif /* PLATFORM_PORT */

#if defined(PLATFORM_3DS) && defined(TUROK_HW_HARNESS)
#define CTextureLoader__LoadTexture CTextureLoader__LoadTexture_hwinner   /* INSTR: the real body keeps its name via this rename; wrapper below */
#endif
void CTextureLoader__LoadTexture(CTextureLoader *pThis, Gfx **ppDLP,
											int nBitmap, int nPalette,
											int MultU, int MultV,
											unsigned int TileFlagsU, unsigned int TileFlagsV,
											unsigned int Shift)
{
	{ extern unsigned s_texCalls; s_texCalls++; }
	CIndexedSet				isTextureSet,
								isBitmaps,
								isPalettes;
	CROMTextureFormat		*pFormat;
	void						*pbBitmaps, *pBitmap,
								*pbPalettes, *pPalette;
	int						nPalettes, detail;
	Gfx						*pDL;
	unsigned int			tileU, tileV;
	BOOL						loadBitmap, loadPalette;
	static int				currentBitmap;
	static int				currentPalette;
	static unsigned int	currentTileFlagsU;
	static unsigned int	currentTileFlagsV;

	// texture hasn't been requested or isn't here yet
	ASSERT(pThis->m_pceTextureSet);

	CIndexedSet__ConstructFromRawData(&isTextureSet,
												 CCacheEntry__GetData(pThis->m_pceTextureSet),
												 FALSE);

	pFormat = (CROMTextureFormat*) CIndexedSet__GetBlock(&isTextureSet, CART_TEXTURESET_format);

	pbBitmaps = CIndexedSet__GetBlock(&isTextureSet, CART_TEXTURESET_isBitmaps);
	CIndexedSet__ConstructFromRawData(&isBitmaps, pbBitmaps, FALSE);
	ASSERT(nBitmap < CIndexedSet__GetBlockCount(&isBitmaps));
	pBitmap = CIndexedSet__GetBlock(&isBitmaps, nBitmap);

	pbPalettes = CIndexedSet__GetBlock(&isTextureSet, CART_TEXTURESET_isPalettes);
	CIndexedSet__ConstructFromRawData(&isPalettes, pbPalettes, FALSE);
	nPalettes = CIndexedSet__GetBlockCount(&isPalettes);
	if (nPalettes)
	{
		ASSERT(nPalette < nPalettes);
		pPalette = CIndexedSet__GetBlock(&isPalettes, nPalette);
	}

	loadBitmap  = (	(rp_current_textureset != pThis->m_rpTextureSet)
						|| (currentBitmap != nBitmap)
						|| (currentTileFlagsU != TileFlagsU)
						|| (currentTileFlagsV != TileFlagsV) );

	loadPalette = (	(rp_current_textureset != pThis->m_rpTextureSet)
						|| (currentPalette != nPalette) );

#ifdef PLATFORM_PORT
	/* The statics above are the engine's "current texture" cache: when neither the
	 * bitmap nor the palette changed, the decode below is skipped and the previously
	 * published HAL handle is reused. That handle can outlive its registry slot —
	 * the texture's creating owner can be evicted and the slot freed while sections
	 * sharing this set keep publishing the dead handle, and their draws then sample
	 * nothing (the key-intro black rectangle, ownmat dim=0x0 on a live handle).
	 * Validate the published handle and force the decode when it no longer
	 * resolves; the decode re-creates it under this set's ownership. */
	if ((g_turok_native & TGFX_SEAM_TEXTURE_USERS) && !tgfx_tex_alive(g_turok_native_tex))
		loadBitmap = TRUE;
#endif

	if (loadBitmap || loadPalette)
	{
		// update static variables that keep track of current texture in cache
		rp_current_textureset = pThis->m_rpTextureSet;
		currentBitmap = nBitmap;
		currentPalette = nPalette;
		currentTileFlagsU = TileFlagsU;
		currentTileFlagsV = TileFlagsV;

#ifdef PLATFORM_PORT
		/* ★ 3DS-6 (iter 171) — THE ENGINE-SIDE TEXTURE-CHANGE EVENT CENSUS, and it lives HERE
		 * because this block is the one thing BOTH arms run. The two arm-specific censuses
		 * (`[gbitx]` at the reference upload, `[nattx]` at the native create) count different
		 * populations BY CONSTRUCTION — the reference uploads at DRAW time through its own
		 * source-address cache, the native path creates at this event — so their counts cannot
		 * be compared (findings/3ds6-the-uploaded-texel-bytes-and-the-pica-lane-are-identical.md
		 * §4 read a 36-vs-28 distinct-content gap off them). This line fires on the ENGINE's
		 * decision (`loadBitmap || loadPalette`), which is arm-independent: if the two arms walk
		 * the same sections in the same order, the token sequence and the running hash are
		 * identical, and any divergence is located by its index. `tok` hashes the identity a
		 * comparison needs — format, dims, bitmap/palette INDEX and the first 4 bytes of each
		 * block (NOT the texture-set POINTER: cart addresses differ between arms) — and `h` is
		 * the cumulative FNV so one mismatched token shifts every later line.
		 * Volume is bounded (every event for i<64, then every 8th): boot.log is opened/closed
		 * per line on the 3DS, so an unbounded per-event log would change the very timing the
		 * capture depends on. TUROK_TRACE is a no-op off-3DS and gated on `debug 1` there.
	 * Gated on nocensus==0 (exp/game-split): the attribution work is banked in the
	 * vault; per-event snprintf+log has no place in a pace run.
	 * ★ HARNESS-ONLY: this census writes a boot.log line (SD fflush) per texture switch;
	 * measured on the appliance temple cinematic it cost ~500ms/frame of the ~1500ms
	 * present (texd 500-770ms -> 10-13ms with it muted). A dev instrument has no place
	 * in a release build's inner texture path, whatever the cfg says. */
#ifdef TUROK_HW_HARNESS
		{ extern int g_cfg_nocensus; if (!g_cfg_nocensus) {
			static unsigned int	s_ev_n, s_ev_h = 2166136261u;
			unsigned int		tok, w1 = 0;
			int				i2;

			tok = (unsigned int) pFormat->m_Format
				^ ((unsigned int) pFormat->m_WidthShift << 8)
				^ ((unsigned int) pFormat->m_HeightShift << 12)
				^ ((unsigned int) nBitmap << 16)
				^ ((unsigned int) nPalette << 20)
				^ ((unsigned int) loadBitmap << 24)
				^ ((unsigned int) loadPalette << 25);
			for (i2 = 0; i2 < 4; i2++) w1 = (w1 << 8) | ((const unsigned char *) pBitmap)[i2];
			tok = (tok * 16777619u) ^ w1;
			if (nPalettes)
				for (i2 = 0; i2 < 4; i2++) tok = (tok * 16777619u) ^ ((const unsigned char *) pPalette)[i2];
			s_ev_h = (s_ev_h ^ tok) * 16777619u;
			if (s_ev_n < 64 || (s_ev_n & 7u) == 0)
			{
				char line[112];
				snprintf(line, sizeof line, "[gbitex] i=%u tok=%08x h=%08x bmp=%d pal=%d",
						s_ev_n, tok, s_ev_h, nBitmap, nPalette);
				TUROK_TRACE(line);
			}
			s_ev_n++;
		} }
#endif /* TUROK_HW_HARNESS */

		/* GBI-free S2: the engine's own cache just decided the bitmap/palette changed —
		 * decode to RGBA8 and publish to the HAL. Runs once per texture change.
		 * PD-revision 4: the texture is owned by the texture-set cache entry, so it is
		 * released when that block leaves the cart cache (not leaked for the session). */
		if (g_turok_native & TGFX_SEAM_TEXTURE_USERS) {
			tgfx_owner_begin(pThis->m_pceTextureSet);
#if defined(PLATFORM_3DS) && defined(TUROK_HW_HARNESS)
			{ extern unsigned long long plat3dsTick(void); extern void plat3dsHwTexDecodeAdd(unsigned long long);
			  unsigned long long t0 = plat3dsTick();
			  turokNativeDecodeTexture(&isTextureSet, nBitmap, nPalette, (const void *)pThis->m_rpTextureSet);
			  plat3dsHwTexDecodeAdd(plat3dsTick() - t0); }
#else
			turokNativeDecodeTexture(&isTextureSet, nBitmap, nPalette, (const void *)pThis->m_rpTextureSet);
#endif
			tgfx_owner_end();
		}
#endif

		/* ★ P5 (TUROK_GBI_DL) — everything below is the RDP TEXTURE-UPLOAD half of this call and it is
		 * the FALLBACK arm's only job here: the native arm decoded+published the texture above
		 * (`turokNativeDecodeTexture` under `g_turok_native & TGFX_SEAM_TEXTURE_USERS`, gated by the
		 * engine's own `loadBitmap/loadPalette` decision, which is NOT in this block) and carries its
		 * own tile scale in the material (`tex_scale_s/t`, geometry.c:842-853, computed from the SAME
		 * MultU/MultV this function receives). Nothing in the block below is a DECISION: `tileU/tileV`
		 * feed only these emits, `detail`/`pDL` only the MM16RGBA mip-map DL, and the trailing
		 * `gSPTexture` only the RSP's tile scale. The two cache statics above (`rp_current_textureset`,
		 * `currentBitmap`, …) were already updated for BOTH arms, so the Fast3D texture cache keeps its
		 * hit/miss behaviour and no engine state changes. Hence the emits can be compiled out wholesale
		 * (findings/p5-the-gbi-delete-is-a-compile-time-gate-and-one-file-proves-the-method.md §2). */
		tileU = (TileFlagsU & G_TX_CLAMP) ? G_TX_NOMASK : pFormat->m_WidthShift;
		tileV = (TileFlagsV & G_TX_CLAMP) ? G_TX_NOMASK : pFormat->m_HeightShift;
		
		ASSERT(((1 << pFormat->m_WidthShift) * (1 << pFormat->m_HeightShift)) <= (64*64));
		ASSERT(pFormat->m_WidthShift <= 8);
		ASSERT(pFormat->m_HeightShift <= 8);

	}
	else
	{
	}


	/* Kept UNGATED: these destruct the CIndexedSet views of a cache block that is still the
	 * authority for both arms (the native texture handle is owned by the texture-set cache entry,
	 * PD-revision 4). */
	CIndexedSet__Destruct(&isBitmaps);
	CIndexedSet__Destruct(&isPalettes);
	CIndexedSet__Destruct(&isTextureSet);
}
#if defined(PLATFORM_3DS) && defined(TUROK_HW_HARNESS)
#undef CTextureLoader__LoadTexture
void CTextureLoader__LoadTexture(CTextureLoader *pThis, Gfx **ppDLP,
											int nBitmap, int nPalette,
											int MultU, int MultV,
											unsigned int TileFlagsU, unsigned int TileFlagsV,
											unsigned int Shift)
{
	HWI_BEGIN(_hw_w)
	CTextureLoader__LoadTexture_hwinner(pThis, ppDLP, nBitmap, nPalette, MultU, MultV, TileFlagsU, TileFlagsV, Shift);
	HWI_END(HWB_LTEX, _hw_w);
}
#endif
