/**
 * The port's Direct3D 8: the game's Direct3D calls, answered here.
 *
 * The game was linked with the Xbox Direct3D 8 library (the XBE's D3D, D3DX
 * and XGRPH sections), which turned each call into commands for the Xbox
 * GPU. There is no such GPU here: the native renderer (buffy_native.c) draws
 * with Vulkan or Direct3D 11. So every entry point of the library that the
 * game calls is answered by a function in this file, buffy_native.c (the
 * draws, Clear, the render target and viewport calls) or buffy_d3dx.c
 * (manual_functions.json names each by its address), and none of the
 * library's code runs: no pushbuffer is written (tools/d3d_left.py checks).
 *
 * Resources -- textures, surfaces, vertex buffers, vertex shaders -- are
 * small headers the game can read and even build itself (from a file:
 * XGSetTextureHeader, then D3DResource_Register), so they stay what they
 * were, in the game's memory:
 *
 *     +0x00 Common   reference count (low 16 bits), type (bits 16..18),
 *                    internal references (bits 19..22), bit 31: the data
 *                    was allocated by Direct3D
 *     +0x04 Data     the texels or vertices (an offset into the game's
 *                    memory; | 0x80000000 as a pointer)
 *     +0x08 Lock
 *     +0x0C Format   textures and surfaces: format, mip levels, log2 sizes
 *     +0x10 Size     linear (not swizzled) ones: width, height, pitch
 *     +0x14 Parent   surfaces: the texture this is a level of
 *
 * Nothing here waits: the library's locks and releases blocked until the
 * GPU had finished with the resource (D3D::BlockOnResource).
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "recomp/gen/recomp_types.h"
#include "buffy_d3d.h"

/* The game's allocator (XAPI, not Direct3D): XMemAlloc(Size, Flags) and
 * XMemFree(Address, Flags), both stdcall. */
void XMemAlloc_0012B8E2(void);
void XMemFree_0012B982(void);

static uint32_t game_call2(void (*fn)(void), uint32_t a, uint32_t b)
{
    uint32_t esp0 = g_esp;
    g_esp -= 4; MEM32(g_esp) = b;
    g_esp -= 4; MEM32(g_esp) = a;
    g_esp -= 4; MEM32(g_esp) = 0;                      /* return address */
    fn();
    g_esp = esp0;
    return g_eax;
}

/* XMemAlloc's flags, as the library passed them. */
#define MEM_HEADER   0x64800000u     /* a resource header: the heap, zeroed */
#define MEM_TEXELS   0xB7800000u     /* texels: contiguous memory */
#define MEM_FREE_HDR 0x24800000u
#define MEM_FREE_DAT 0xA1800000u

/* Common */
#define RES_REFS(c)      ((c) & 0xFFFFu)
#define RES_TYPE(c)      (((c) >> 16) & 7u)
#define RES_INTERNAL     (0xFu << 19)                   /* set in the device */
#define RES_D3D_DATA     0x80000000u
enum { RT_VERTEXBUFFER = 0, RT_INDEXBUFFER = 1, RT_PUSHBUFFER = 2, RT_PALETTE = 3, RT_TEXTURE = 4,
       RT_SURFACE = 5, RT_FIXUP = 6 };
#define COMMON_TEXTURE   ((1u << 24) | ((uint32_t)RT_TEXTURE << 16) | 1u)   /* one reference */
#define COMMON_SURFACE   ((1u << 24) | ((uint32_t)RT_SURFACE << 16) | 1u)

/* A byte per texture format: bits per texel (& 0x3C), bit 0 swizzled. The
 * two libraries each carry one in their read-only data (D3D::g_TextureFormat,
 * XGRAPHICS::g_TextureFormat). */
#define D3D_FORMAT_TABLE 0x143178u
#define XG_FORMAT_TABLE  0x149058u

static int fmt_is_dxt(uint32_t fmt)
{
    return fmt == 0xC || fmt == 0xE || fmt == 0xF;
}

static uint32_t log2_of(uint32_t v)                    /* (a power of two) */
{
    uint32_t n = 0;
    if (!v)
        return 0;
    while (!(v & 1)) { v >>= 1; n++; }
    return n;
}

static uint32_t umax(uint32_t a, uint32_t b) { return a > b ? a : b; }

/* The bytes of one mip level of 2^lw x 2^lh x 2^ld texels (a DXT level is
 * never smaller than one 4x4 block). */
static uint32_t level_bytes(uint32_t fmt, uint32_t bpp, uint32_t lw, uint32_t lh, uint32_t ld)
{
    uint32_t mn = fmt_is_dxt(fmt) ? 2 : 0;
    return ((1u << (umax(lw, mn) + umax(lh, mn) + ld)) * bpp) >> 3;
}

/* A texture's Format and Size words, and the bytes its texels take
 * (D3D::PixelJar::EncodeFormat, XGRAPHICS::EncodeFormat). */
static uint32_t encode_format(uint32_t table, uint32_t w, uint32_t h, uint32_t d, uint32_t levels,
                              uint32_t fmt, uint32_t pitch, int cube, int volume,
                              uint32_t *format, uint32_t *size)
{
    uint32_t t = MEM8(table + (fmt & 0xFF)), bpp = t & 0x3C, bytes = 0;
    uint32_t lw = 0, lh = 0, ld = 0, sw = 0, sh = 0;
    if (!(t & 1) && !fmt_is_dxt(fmt)) {                /* linear: one level, rows `pitch` apart */
        if (!levels)
            levels = 1;
        if (!pitch)
            pitch = (((bpp * w) >> 3) + 0x3F) & ~0x3Fu;
        sw = w;
        sh = h;
        bytes = h * pitch;
    } else {
        uint32_t a, b, c, i;
        lw = log2_of(w);
        lh = log2_of(h);
        ld = log2_of(d);
        if (!levels)
            levels = umax(lw, umax(lh, ld)) + 1;        /* down to 1x1 */
        for (a = lw, b = lh, c = ld, i = 0; i < levels; i++) {
            bytes += level_bytes(fmt, bpp, a, b, c);
            if (a) a--;
            if (b) b--;
            if (c) c--;
        }
        if (cube)                                      /* six faces, each from a 128-byte boundary */
            bytes = ((bytes + 0x7F) & ~0x7Fu) * 6;
    }
    *format = (ld << 28) | (lh << 24) | (lw << 20) | (levels << 16) | (fmt << 8)
            | ((volume ? 3u : 2u) << 4) | (cube ? 4u : 0u) | 9u;
    *size = sw ? ((((pitch >> 6) - 1) << 24) | ((sh - 1) << 12) | (sw - 1)) : 0;
    return bytes;
}

/* One level (and cube face) of a texture: where its texels are, its row and
 * slice pitch, and the Format and Size words of a surface over it
 * (D3D::PixelJar::FindSurfaceWithinTexture). */
typedef struct { uint32_t data, row, slice, format, size; } SurfaceAt;

static void find_surface(uint32_t tex, uint32_t face, uint32_t level, SurfaceAt *s)
{
    uint32_t fw = MEM32(tex + 0xC), sz = MEM32(tex + 0x10), fmt = (fw >> 8) & 0xFF;
    uint32_t bpp = MEM8(D3D_FORMAT_TABLE + fmt) & 0x3C;
    uint32_t lw, lh, ld, mn, i, w, h;
    s->data = MEM32(tex + 4) | 0x80000000u;
    if (sz) {                                          /* linear */
        s->format = fw;
        s->size = sz;
        s->row = ((sz >> 24) + 1) << 6;
        s->slice = (((sz >> 12) & 0xFFF) + 1) * s->row;
        return;
    }
    lw = (fw >> 20) & 0xF;
    lh = (fw >> 24) & 0xF;
    ld = fw >> 28;
    mn = fmt_is_dxt(fmt) ? 2 : 0;
    if (face) {                                        /* cube: whole faces before this one */
        uint32_t levels = (fw >> 16) & 0xF, a = lw, b = lh, bytes = 0;
        for (i = 0; i < levels; i++) {
            bytes += level_bytes(fmt, bpp, a, b, 0);
            if (a) a--;
            if (b) b--;
        }
        s->data += ((bytes + 0x7F) & ~0x7Fu) * face;
    }
    for (i = 0; i < level; i++) {                      /* the levels before this one */
        s->data += level_bytes(fmt, bpp, lw, lh, ld);
        if (lw) lw--;
        if (lh) lh--;
        if (ld) ld--;
    }
    s->format = (ld << 28) | (lh << 24) | (lw << 20) | (fw & 0xFFFFFu);
    s->size = sz;
    w = umax(lw, mn);
    h = umax(lh, mn);
    s->row = fmt == 0xC ? (1u << w) << 1               /* DXT1: 8 bytes a 4x4 block */
           : fmt_is_dxt(fmt) ? (1u << w) << 2          /* DXT3, DXT5: 16 */
           : ((1u << w) * bpp) >> 3;
    s->slice = ((1u << (h + w)) * bpp) >> 3;
}

/* ── reference counts ──────────────────────────────────────────────────── */

/* (D3DResource_AddRef: a surface with no references of its own takes one on
 * its texture.) */
static uint32_t res_addref(uint32_t r)
{
    uint32_t c = MEM32(r);
    if (!RES_REFS(c) && RES_TYPE(c) == RT_SURFACE && MEM32(r + 0x14))
        res_addref(MEM32(r + 0x14));
    MEM32(r) = MEM32(r) + 1;
    return RES_REFS(MEM32(r));
}

/* The resource's memory back to the game's allocator (D3D::DestroyResource).
 * Whose the data is follows the type: an index buffer's and a fixup's are
 * the game's; a surface's only when Direct3D allocated it. */
static void res_destroy(uint32_t r)
{
    uint32_t c = MEM32(r), type = RES_TYPE(c), data = MEM32(r + 4);
    if (type == RT_SURFACE) {
        if (c & RES_D3D_DATA)
            game_call2(XMemFree_0012B982, data | 0x80000000u, MEM_FREE_DAT);
    } else if (type == RT_PUSHBUFFER) {
        if (!(c & RES_D3D_DATA))
            game_call2(XMemFree_0012B982, data, MEM_FREE_DAT);
    } else if (type != RT_INDEXBUFFER && type != RT_FIXUP) {
        game_call2(XMemFree_0012B982, data | 0x80000000u, MEM_FREE_DAT);
    }
    game_call2(XMemFree_0012B982, r, MEM_FREE_HDR);
}

static uint32_t res_release(uint32_t r)
{
    uint32_t c = MEM32(r);
    if (RES_REFS(c) == 1) {
        if (RES_TYPE(c) == RT_SURFACE && MEM32(r + 0x14))
            res_release(MEM32(r + 0x14));
        if (!(MEM32(r) & RES_INTERNAL)) {              /* not set in the device: gone */
            res_destroy(r);
            return 0;
        }
    }
    MEM32(r) = MEM32(r) - 1;
    return RES_REFS(MEM32(r));
}

/* ULONG D3DResource_Release(D3DResource *) */
void D3DResource_Release_0013AE20(void)
{
    uint32_t r = MEM32(g_esp + 4), n = res_release(r);
    g_eax = n;
    g_esp += 8;                                          /* ret 4 */
}

/* void D3DResource_Register(D3DResource *, PVOID pBase): a resource loaded
 * from a file holds its data as an offset; make it an address. */
void D3DResource_Register_0013AF00(void)
{
    uint32_t r = MEM32(g_esp + 4), base = MEM32(g_esp + 8), d = MEM32(r + 4) + base;
    if (RES_TYPE(MEM32(r)) != RT_PUSHBUFFER)
        d &= 0x0FFFFFFFu;
    MEM32(r + 4) = d;
    g_eax = d;
    g_esp += 12;                                         /* ret 8 */
}

/* void D3DResource_BlockUntilNotBusy(D3DResource *): no GPU is using it. */
void D3DResource_BlockUntilNotBusy_0013AF30(void)
{
    g_esp += 8;                                          /* ret 4 */
}

/* ── textures and surfaces ─────────────────────────────────────────────── */

/* D3DBaseTexture *D3DDevice_CreateTexture2(Width, Height, Depth, Levels,
 * Usage, Format, D3DRESOURCETYPE): the header from the heap, the texels from
 * contiguous memory. NULL when either is out. */
void D3DDevice_CreateTexture2_0013A220(void)
{
    uint32_t w = MEM32(g_esp + 4), h = MEM32(g_esp + 8), d = MEM32(g_esp + 12), levels = MEM32(g_esp + 16);
    uint32_t usage = MEM32(g_esp + 20), fmt = MEM32(g_esp + 24), type = MEM32(g_esp + 28);
    uint32_t format, size, bytes, hdr, data;
    bytes = encode_format(D3D_FORMAT_TABLE, w, h, d, levels, fmt, 0, type == 5, type == 4, &format, &size);
    if (usage & (1u << 16))                            /* D3DUSAGE_BORDERSOURCE_TEXTURE */
        format &= ~8u;
    hdr = game_call2(XMemAlloc_0012B8E2, 0x14, MEM_HEADER);
    if (hdr) {
        data = game_call2(XMemAlloc_0012B8E2, bytes, MEM_TEXELS);
        if (!data) {
            game_call2(XMemFree_0012B982, hdr, MEM_FREE_HDR);
            hdr = 0;
        } else {
            MEM32(hdr) = COMMON_TEXTURE;
            MEM32(hdr + 4) = data & 0x0FFFFFFFu;
            MEM32(hdr + 8) = 0;
            MEM32(hdr + 0xC) = format;
            MEM32(hdr + 0x10) = size;
        }
    }
    g_eax = hdr;
    g_esp += 0x20;                                       /* ret 0x1C */
}

/* D3DSurface *D3DTexture_GetSurfaceLevel2(D3DTexture *, UINT Level): a
 * surface header over that level's texels, holding a reference on the
 * texture. */
void D3DTexture_GetSurfaceLevel2_0013A2D0(void)
{
    uint32_t tex = MEM32(g_esp + 4), level = MEM32(g_esp + 8), s;
    SurfaceAt at;
    find_surface(tex, 0, level, &at);
    s = game_call2(XMemAlloc_0012B8E2, 0x18, MEM_HEADER);
    if (s) {
        MEM32(s) = COMMON_SURFACE;
        MEM32(s + 4) = at.data & 0x0FFFFFFFu;
        MEM32(s + 8) = 0;
        MEM32(s + 0xC) = at.format;
        MEM32(s + 0x10) = at.size;
        MEM32(s + 0x14) = tex;
        res_addref(tex);
    }
    g_eax = s;
    g_esp += 12;                                         /* ret 8 */
}

/* void D3DTexture_LockRect(D3DTexture *, UINT Level, D3DLOCKED_RECT *,
 * CONST RECT *, DWORD Flags): the level's texels, where the game reads and
 * writes them directly. { INT Pitch; void *pBits; } */
void D3DTexture_LockRect_0013A320(void)
{
    uint32_t tex = MEM32(g_esp + 4), level = MEM32(g_esp + 8), out = MEM32(g_esp + 12);
    uint32_t rect = MEM32(g_esp + 16), flags = MEM32(g_esp + 20), bits;
    SurfaceAt at;
    find_surface(tex, 0, level, &at);
    bits = at.data;
    if (flags & 0x40) {                                /* D3DLOCK_TILED: the GPU's tiled view of memory */
        static int said;
        if (!said++)
            fprintf(stderr, "[D3D] LockRect: a tiled lock (texture %08X), answered with the plain address\n", tex);
    }
    if (rect) {
        uint32_t bpp = MEM8(D3D_FORMAT_TABLE + ((MEM32(tex + 0xC) >> 8) & 0xFF)) & 0x3C;
        bits += MEM32(rect + 4) * at.row + ((MEM32(rect) * bpp) >> 3);     /* top, left */
    }
    MEM32(out) = at.row;
    MEM32(out + 4) = bits;
    g_esp += 0x18;                                       /* ret 0x14 */
}

/* BYTE *D3DVertexBuffer_Lock2(D3DVertexBuffer *, DWORD Flags): its vertices. */
void D3DVertexBuffer_Lock2_0013AFB0(void)
{
    uint32_t vb = MEM32(g_esp + 4);
    g_eax = MEM32(vb + 4) | 0x80000000u;
    g_esp += 12;                                         /* ret 8 */
}

/* ── XGRAPHICS ─────────────────────────────────────────────────────────── */

/* void XGSetTextureHeader(Width, Height, Levels, Usage, Format, Pool,
 * D3DTexture *pTexture, UINT Data, UINT Pitch): fills in a header the game
 * owns, for texels it loads itself (Data is their offset, made an address by
 * D3DResource_Register). */
void XGSetTextureHeader_0014902D(void)
{
    uint32_t w = MEM32(g_esp + 4), h = MEM32(g_esp + 8), levels = MEM32(g_esp + 12), usage = MEM32(g_esp + 16);
    uint32_t fmt = MEM32(g_esp + 20), tex = MEM32(g_esp + 28), data = MEM32(g_esp + 32), pitch = MEM32(g_esp + 36);
    uint32_t format, size;
    encode_format(XG_FORMAT_TABLE, w, h, 1, levels, fmt, pitch, 0, 0, &format, &size);
    if (usage & (1u << 16))
        format &= ~8u;
    MEM32(tex) = ((uint32_t)RT_TEXTURE << 16) | 1u;
    MEM32(tex + 4) = data;
    MEM32(tex + 8) = 0;
    MEM32(tex + 0xC) = format;
    MEM32(tex + 0x10) = size;
    g_esp += 0x28;                                       /* ret 0x24 */
}

/* A texel's place in a swizzled 2^lw x 2^lh texture: the bits of x and y
 * interleaved, x first, and the longer one's remaining bits after. */
static uint32_t swizzle_index(uint32_t x, uint32_t y, uint32_t lw, uint32_t lh)
{
    uint32_t r = 0, shift = 0, i;
    for (i = 0; i < lw || i < lh; i++) {
        if (i < lw) r |= ((x >> i) & 1) << shift++;
        if (i < lh) r |= ((y >> i) & 1) << shift++;
    }
    return r;
}

/* void XGSwizzleRect(LPCVOID pSource, DWORD Pitch, LPCRECT pRect,
 * LPVOID pDest, DWORD Width, DWORD Height, CONST LPPOINT pPoint,
 * DWORD BytesPerPixel): rows of texels (pRect of them, or all) into a
 * swizzled Width x Height texture, at pPoint (or its corner). */
void XGSwizzleRect_001486C2(void)
{
    uint32_t src = MEM32(g_esp + 4), pitch = MEM32(g_esp + 8), rect = MEM32(g_esp + 12), dst = MEM32(g_esp + 16);
    uint32_t w = MEM32(g_esp + 20), h = MEM32(g_esp + 24), point = MEM32(g_esp + 28), bpp = MEM32(g_esp + 32);
    uint32_t l = 0, t = 0, r = w, b = h, px = 0, py = 0, lw = log2_of(w), lh = log2_of(h), x, y;
    if (rect) {
        l = MEM32(rect); t = MEM32(rect + 4); r = MEM32(rect + 8); b = MEM32(rect + 12);
    }
    if (point) {
        px = MEM32(point); py = MEM32(point + 4);
    }
    if (!pitch)
        pitch = (r - l) * bpp;
    for (y = t; y < b; y++)
        for (x = l; x < r; x++)
            memcpy((void *)XBOX_PTR(dst + swizzle_index(px + x - l, py + y - t, lw, lh) * bpp),
                   (const void *)XBOX_PTR(src + (y - t) * pitch + (x - l) * bpp), bpp);
    g_esp += 0x24;                                       /* ret 0x20 */
}

/* ── state ─────────────────────────────────────────────────────────────────
 *
 * Most render and texture-stage states never come here: the compiler inlined
 * SetRenderState and SetTextureStageState into the game, which writes the
 * values into D3D__RenderState and D3D__TextureState itself. Those two
 * arrays (and D3D__DirtyFlags, D3D__IndexData) are at fixed addresses in the
 * game's image for that reason, and are where the renderer reads them. The
 * calls below are the parts the game left to the library, which sent each
 * to the GPU as a command as well; here they only keep the value. */
BuffyD3D g_d3d;

#define D3D_INDEX_DATA     0x145034u        /* D3D__IndexData: the index buffer's data */
#define D3D_TEXTURE_STATE  0x145040u        /* D3D__TextureState [4][32] */
#define D3D_RENDER_STATE   0x145240u        /* D3D__RenderState */
#define D3D_DIRTY_FLAGS    0x145038u        /* D3D__DirtyFlags: the game's own setters mark what changed */
enum { RS_PSTEXTUREMODES = 136, RS_FOGCOLOR = 138, RS_ZENABLE = 143, RS_CULLMODE = 147, RS_YUVENABLE = 160,
       RS_OCCLUSIONCULLENABLE = 161, RS_DONOTCULLUNCOMPRESSED = 165, TS_BORDERCOLOR = 29 };
#define RS(i) MEM32(D3D_RENDER_STATE + (i) * 4)

/* A resource set in the device holds an internal reference (bits 19..22 of
 * Common), so it outlives the game's Release until it is unset. */
static void bind_ref(uint32_t r)
{
    if (r)
        MEM32(r) = MEM32(r) + (1u << 19);
}

static void bind_unref(uint32_t r)
{
    uint32_t c;
    if (!r)
        return;
    c = MEM32(r) - (1u << 19);
    MEM32(r) = c;
    if (!(c & (RES_INTERNAL | 0xFFFFu)))
        res_destroy(r);
}

/* void __fastcall D3DDevice_SetRenderState_Simple(DWORD Method, DWORD Value):
 * the states whose values are GPU register values. The caller stores the
 * value in D3D__RenderState itself; the library only sent it to the GPU. */
void D3DDevice_SetRenderState_Simple_00135D10(void)
{
    g_esp += 4;                                          /* ret */
}

/* void D3DDevice_SetRenderState_FogColor(DWORD Value) */
void D3DDevice_SetRenderState_FogColor_00136090(void)
{
    RS(RS_FOGCOLOR) = MEM32(g_esp + 4);
    g_esp += 8;                                          /* ret 4 */
}

/* void D3DDevice_SetRenderState_CullMode(DWORD Value) */
void D3DDevice_SetRenderState_CullMode_001360E0(void)
{
    RS(RS_CULLMODE) = MEM32(g_esp + 4);
    g_esp += 8;
}

/* void D3DDevice_SetRenderState_YuvEnable(DWORD Value) */
void D3DDevice_SetRenderState_YuvEnable_00137190(void)
{
    RS(RS_YUVENABLE) = MEM32(g_esp + 4);
    g_esp += 8;
}

/* void D3DDevice_SetRenderState_OcclusionCullEnable(DWORD Value) */
void D3DDevice_SetRenderState_OcclusionCullEnable_001371C0(void)
{
    RS(RS_OCCLUSIONCULLENABLE) = MEM32(g_esp + 4);
    g_esp += 8;
}

/* void D3DDevice_SetRenderState_DoNotCullUncompressed(DWORD Value) */
void D3DDevice_SetRenderState_DoNotCullUncompressed_001372E0(void)
{
    RS(RS_DONOTCULLUNCOMPRESSED) = MEM32(g_esp + 4);
    g_esp += 8;
}

/* void D3DDevice_SetTextureState_BorderColor(DWORD Stage, DWORD Value) */
void D3DDevice_SetTextureState_BorderColor_00136700(void)
{
    uint32_t stage = MEM32(g_esp + 4);
    MEM32(D3D_TEXTURE_STATE + stage * 128 + TS_BORDERCOLOR * 4) = MEM32(g_esp + 8);
    g_esp += 12;                                         /* ret 8 */
}

/* void D3DDevice_SetTexture(DWORD Stage, D3DBaseTexture *) */
void D3DDevice_SetTexture_00138CE0(void)
{
    uint32_t stage = MEM32(g_esp + 4) & 3, tex = MEM32(g_esp + 8);
    uint32_t old = g_d3d.texture[stage];
    g_d3d.texture[stage] = tex;
    bind_ref(tex);
    bind_unref(old);
    g_esp += 12;                                         /* ret 8 */
}

/* void D3DDevice_SetIndices(D3DIndexBuffer *, UINT BaseVertexIndex). The
 * game's draw reads the indices through D3D__IndexData. */
void D3DDevice_SetIndices_00138E90(void)
{
    uint32_t ib = MEM32(g_esp + 4), base = MEM32(g_esp + 8);
    uint32_t old = g_d3d.indices;
    bind_ref(ib);
    MEM32(D3D_INDEX_DATA) = ib ? MEM32(ib + 4) : 0;
    g_d3d.indices = ib;
    g_d3d.index_base = base;
    bind_unref(old);
    g_esp += 12;                                         /* ret 8 */
}

/* void D3DDevice_SetStreamSource(UINT Stream, D3DVertexBuffer *, UINT Stride) */
void D3DDevice_SetStreamSource_00137CE0(void)
{
    uint32_t n = MEM32(g_esp + 4) & 15, vb = MEM32(g_esp + 8), stride = MEM32(g_esp + 12);
    uint32_t old = g_d3d.stream[n].vb;
    bind_ref(vb);
    g_d3d.stream[n].vb = vb;
    g_d3d.stream[n].stride = stride;
    bind_unref(old);
    g_esp += 16;                                         /* ret 12 */
}

/* void D3DDevice_SetPixelShader(DWORD Handle): a pixel shader is a set of
 * register-combiner values (D3DPIXELSHADERDEF, at [Handle + 8]), which are
 * render states 0..56 and D3DRS_PSTEXTUREMODES: setting one copies them
 * there, where the renderer compiles them from. 0: the texture stages. */
void D3DDevice_SetPixelShader_0013B030(void)
{
    uint32_t h = MEM32(g_esp + 4);
    g_d3d.pixel_shader = h;
    if (h) {
        uint32_t def = MEM32(h + 8), i;
        for (i = 0; i < 57; i++)
            RS(i) = MEM32(def + i * 4);
        RS(RS_PSTEXTUREMODES) = MEM32(def + 0xD8);
    }
    g_esp += 8;                                          /* ret 4 */
}

/* ── render target, viewport and depth range ─────────────────────────────
 *
 * A vertex program ends in screen space: the library keeps the viewport's
 * scale in constant c58 and its offset in c59, and clips depth to a range
 * it sends the GPU. Both follow from the render target, the viewport, the
 * Z mode and the game's own depth clip planes, kept here. */

/* The depth buffer's largest value, by its format (D3D::GetDepthBufferScale). */
static float depth_scale(uint32_t ds)
{
    switch ((MEM8(ds + 0xD) - 0x2A) & 3) {
    case 0:  return 16777215.0f;            /* D24S8 */
    case 1:  return 1.0e30f;                /* F24S8 */
    case 2:  return 65535.0f;               /* D16 */
    default: return 511.9375f;              /* F16 */
    }
}

static void surface_size(uint32_t s, uint32_t *w, uint32_t *h)
{
    uint32_t sz = MEM32(s + 0x10), fw = MEM32(s + 0xC);
    if (sz) {
        *w = (sz & 0xFFF) + 1;
        *h = ((sz >> 12) & 0xFFF) + 1;
    } else {
        *w = 1u << ((fw >> 20) & 0xF);
        *h = 1u << ((fw >> 24) & 0xF);
    }
}

/* A render target's surface holds an internal reference, and through it
 * its texture (D3D::InternalAddRefSurface / InternalReleaseSurface). */
static void surface_bind(uint32_t s)
{
    uint32_t c = MEM32(s);
    if (!(c & RES_INTERNAL) && RES_TYPE(c) == RT_SURFACE && MEM32(s + 0x14))
        MEM32(MEM32(s + 0x14)) = MEM32(MEM32(s + 0x14)) + (1u << 19);
    MEM32(s) = MEM32(s) + (1u << 19);
}

static void surface_unbind(uint32_t s)
{
    uint32_t c = MEM32(s);
    if ((c & RES_INTERNAL) == (1u << 19)) {            /* its last */
        uint32_t parent = RES_TYPE(c) == RT_SURFACE ? MEM32(s + 0x14) : 0;
        if (parent) {
            uint32_t pc = MEM32(parent) - (1u << 19);
            MEM32(parent) = pc;
            if (!(pc & (RES_INTERNAL | 0xFFFFu)))
                res_destroy(parent);
        }
        if (!RES_REFS(MEM32(s))) {
            res_destroy(s);
            return;
        }
    }
    MEM32(s) = MEM32(s) - (1u << 19);
}

/* HRESULT D3DDevice_SetRenderTarget(D3DSurface *pRenderTarget,
 * D3DSurface *pNewZStencil): NULL keeps the colour target; the depth buffer
 * may be none. (The call itself is buffy_native.c's, which draws there.) */
void buffy_d3d_set_render_target(uint32_t rt, uint32_t ds)
{
    uint32_t old_rt = g_d3d.render_target, old_ds = g_d3d.depth;
    if (!rt)
        rt = old_rt;
    if (rt)
        surface_bind(rt);
    if (old_rt)
        surface_unbind(old_rt);
    g_d3d.render_target = rt;
    if (ds)
        surface_bind(ds);
    if (old_ds)
        surface_unbind(old_ds);
    g_d3d.depth = ds;
    if (ds)
        g_d3d.depth_scale = depth_scale(ds);
}

/* D3DSurface *D3DDevice_GetRenderTarget2(void), with a reference */
void D3DDevice_GetRenderTarget2_00138A70(void)
{
    if (g_d3d.render_target)
        res_addref(g_d3d.render_target);
    g_eax = g_d3d.render_target;
    g_esp += 4;                                          /* ret */
}

/* D3DSurface *D3DDevice_GetDepthStencilSurface2(void), with a reference */
void D3DDevice_GetDepthStencilSurface2_00138A90(void)
{
    if (g_d3d.depth)
        res_addref(g_d3d.depth);
    g_eax = g_d3d.depth;
    g_esp += 4;                                          /* ret */
}

/* HRESULT D3DDevice_SetViewport(CONST D3DVIEWPORT8 *): { X, Y, Width,
 * Height; float MinZ, MaxZ }, kept inside the render target. NULL: as it is.
 * (The call itself is buffy_native.c's.) */
void buffy_d3d_set_viewport(uint32_t vp)
{
    uint32_t tw, th, x, y, right, bottom;
    if (!vp || !g_d3d.render_target)
        return;
    surface_size(g_d3d.render_target, &tw, &th);
    x = MEM32(vp);
    y = MEM32(vp + 4);
    right = x + MEM32(vp + 8);
    bottom = y + MEM32(vp + 12);
    if (right >= tw) right = tw;
    if (bottom >= th) bottom = th;
    g_d3d.vp_x = x;
    g_d3d.vp_y = y;
    g_d3d.vp_w = right - x;
    g_d3d.vp_h = bottom - y;
    g_d3d.vp_minz = MEMF(vp + 16);
    g_d3d.vp_maxz = MEMF(vp + 20);
}

/* c58 (scale) and c59 (offset): screen = clip * scale + offset, with the
 * Xbox's pixel centres (0.53125 off the corner, so a vertex on a pixel
 * boundary rounds as its GPU did), depth in depth-buffer units
 * (D3DDevice_GetViewportOffsetAndScale). */
#define SCREEN_SPACE_OFFSET 0.53125f

void buffy_d3d_viewport_consts(float scale[4], float offset[4])
{
    float ox = (float)g_d3d.vp_x + SCREEN_SPACE_OFFSET, oy = (float)g_d3d.vp_y + SCREEN_SPACE_OFFSET;
    float sx = (float)g_d3d.vp_w * 0.5f, sy = (float)g_d3d.vp_h * -0.5f;
    scale[0] = sx;
    scale[1] = sy;
    scale[2] = (g_d3d.vp_maxz - g_d3d.vp_minz) * g_d3d.depth_scale;
    scale[3] = 0.0f;
    offset[0] = sx + ox;
    offset[1] = oy - sy;
    offset[2] = g_d3d.vp_minz * g_d3d.depth_scale;
    offset[3] = 0.0f;
}

/* The depth range draws are clipped to in W-buffer mode (D3DRS_ZENABLE =
 * D3DZB_USEW): the game's own planes (SetDepthClipPlanes), in depth-buffer
 * units, for the kind of shader in use; kept from the last time the mode
 * was on with planes set. */
void buffy_d3d_w_clip(float *mn, float *mx)
{
    if (RS(RS_ZENABLE) == 2) {
        uint32_t vs = g_d3d.vertex_shader;
        int program = vs && (MEM32(vs + 4) & 0x12);
        if (g_d3d.clip_set & (program ? 2u : 1u)) {
            float a = g_d3d.clip[program][0], b = g_d3d.clip[program][1];
            if (a > 0.0f && b > a) {
                g_d3d.w_clip[0] = a;
                g_d3d.w_clip[1] = b;
            }
        }
    }
    *mn = g_d3d.w_clip[0];
    *mx = g_d3d.w_clip[1];
}

/* void D3DDevice_SetRenderState_ZEnable(DWORD Value): 0 off, 1 Z, 2 W */
void D3DDevice_SetRenderState_ZEnable_00137000(void)
{
    RS(RS_ZENABLE) = MEM32(g_esp + 4);
    g_esp += 8;                                          /* ret 4 */
}

/* void D3DDevice_SetDepthClipPlanes(float Near, float Far, DWORD Flags):
 * 1 sets the planes for vertex programs, 2 for the fixed pipeline; 3 and 4
 * go back to the default for each. */
void D3DDevice_SetDepthClipPlanes_00136F60(void)
{
    uint32_t flags = MEM32(g_esp + 12);
    if (flags == 1 || flags == 2) {
        g_d3d.clip[flags == 1][0] = MEMF(g_esp + 4);
        g_d3d.clip[flags == 1][1] = MEMF(g_esp + 8);
        g_d3d.clip_set |= flags == 1 ? 2 : 1;
    } else if (flags == 3) {
        g_d3d.clip_set &= ~2u;
    } else if (flags == 4) {
        g_d3d.clip_set &= ~1u;
    }
    g_esp += 16;                                         /* ret 12 */
}

/* ── vertex shaders ───────────────────────────────────────────────────────
 *
 * A vertex shader on the Xbox is a small object the game holds by handle
 * (its address | 1), or an FVF code (even) for the usual fixed layouts:
 *
 *     +0x00  reference count
 *     +0x04  flags: 1 writes constants, 2 screen-space positions (XYZRHW),
 *            8 state shader, 0x10 has a program; 0x400.. which of
 *            diffuse / specular / back colours the vertices carry
 *     +0x08  program length, instructions
 *     +0x0C  the load block's length, DWORDs
 *     +0x10  texture coordinate counts, a byte a stage
 *     +0x14  16 attribute slots x { stream, offset, format, source }:
 *            format = type | count << 4 (2: not in the vertex)
 *     +0x114 the load block: the program's words in runs of up to 32
 *            (each after a header 0x0B00 | count << 18), then the
 *            declaration's constants (0x1EA4: slot; 0x0B80 | count << 18:
 *            values)
 *
 * built from a declaration (D3DVSD tokens) and the program's microcode, or
 * from an FVF code. The renderer reads the slots and translates the program
 * (nv2a_native.inc). */
#define VS_SIZE      0x118u
#define VS_BLOCK     0x114u
#define VS_SLOT(o, i) ((o) + 5 + (i) * 4)             /* -> { stream, offset, format, source } */

static const uint8_t k_vsd_type_bytes[8] = { 1, 2, 4, 0, 1, 2, 4, 0 };
static const uint8_t k_vsd_count[16] = { 0, 1, 2, 3, 4, 0, 0, 3 };

/* The program's words as the load block has them. */
static uint32_t *vs_program_block(uint32_t *dst, uint32_t src, uint32_t dwords)
{
    while (dwords) {
        uint32_t n = dwords < 0x20 ? dwords : 0x20, i;
        *dst++ = (n << 18) + 0x0B00;
        for (i = 0; i < n; i++)
            *dst++ = MEM32(src + i * 4);
        src += n * 4;
        dwords -= n;
    }
    return dst;
}

/* The declaration's constants (D3DVSD_CONST(register, count), four floats
 * each) as the load block has them; dst NULL: only their length. */
static uint32_t vs_decl_constants(uint32_t decl, uint32_t *dst)
{
    uint32_t n = 0, last = 0xDEADBEEFu, tok;
    for (; (tok = MEM32(decl)) != 0xFFFFFFFFu; ) {
        decl += 4;
        if ((tok & 0xE0000000u) == 0x80000000u) {
            uint32_t count = (tok >> 25) & 0xF, addr = tok & 0xFF, i;
            if (addr != last + 1) {                    /* not the slot after the last run's first */
                if (dst) {
                    *dst++ = 0x41EA4;
                    *dst++ = addr;
                }
                n += 2;
            }
            last = addr;
            while (count) {
                uint32_t k = count < 8 ? count : 8;
                if (dst) {
                    *dst++ = (k << 20) + 0x0B80;
                    for (i = 0; i < k * 4; i++)
                        *dst++ = MEM32(decl + i * 4);
                }
                decl += k * 16;
                n += k * 4 + 1;
                count -= k;
            }
        }
    }
    return n;
}

/* The declaration's vertex layout into the slots (D3DVSD_STREAM, _REG,
 * _SKIP, _TESSUV...). Without a program the register numbers are the fixed
 * pipeline's (3 diffuse, 4 specular, 9..12 texture coordinates). */
static void vs_decl_stream(uint32_t *o, uint32_t decl, int no_program)
{
    uint32_t stream = 0, off = 0;
    for (;;) {
        uint32_t tok = MEM32(decl), kind = tok & 0xE0000000u, reg = tok & 0x1F;
        decl += 4;
        if (kind == 0x80000000u) {                     /* constants: after the layout */
            decl += ((tok >> 25) & 0xF) * 16;
        } else if (kind > 0x60000000u) {               /* the end */
            return;
        } else if (kind == 0x60000000u) {              /* generated by the tessellator */
            uint32_t *s = VS_SLOT(o, reg);
            s[0] = 0;
            s[1] = 0;
            s[2] = 2;
            ((uint8_t *)s)[13] = (uint8_t)((tok >> 20) & 0xF);
            ((uint8_t *)s)[12] = (tok & 0x10000000u) ? 2 : 1;
        } else if (kind == 0x20000000u) {
            stream = tok & 0xF;
            off = 0;
        } else if (kind == 0x40000000u) {
            if (tok & 0x10000000u) {                   /* skip: DWORDs, or bytes */
                uint32_t n = (tok >> 16) & 0xF;
                off += (tok & 0x08000000u) ? n : n * 4;
            } else {
                uint32_t fmt = (tok >> 16) & 0xFF, *s = VS_SLOT(o, reg);
                s[0] = stream;
                s[1] = off;
                s[2] = fmt;
                ((uint8_t *)s)[12] = 0;
                if (no_program) {
                    if (reg >= 9 && reg <= 12) {
                        uint32_t n = (fmt >> 4) & 0xF;
                        if (n == 7) n = 4;
                        else if (fmt == 0x16) n = 3;
                        o[4] |= n << (reg * 8 - 0x48);
                    }
                    if (reg == 3) o[1] |= 0x400;
                    else if (reg == 4) o[1] |= 0x800;
                    else if (reg == 7) o[1] |= 0x1000;
                    else if (reg == 8) o[1] |= 0x2000;
                }
                off += k_vsd_count[(fmt >> 4) & 0xF] * k_vsd_type_bytes[fmt & 7];
            }
        }
    }
}

/* A vertex shader object: VS_SIZE bytes and its load block, in `o`. Returns
 * the load block's length in DWORDs. */
static uint32_t vs_block_dwords(uint32_t decl, uint32_t func)
{
    uint32_t n = 0;
    if (func) {
        uint32_t bytes = MEM16(func + 2) * 16u;
        n += (bytes + ((bytes + 0x7F) >> 7) * 4) / 4;
    }
    if (decl)
        n += vs_decl_constants(decl, NULL);
    return n;
}

static void vs_build(uint32_t *o, uint32_t decl, uint32_t func, uint32_t usage)
{
    uint32_t i, *p = o + VS_BLOCK / 4;
    memset(o, 0, VS_SIZE);
    o[0] = 1;
    o[1] = usage;
    for (i = 0; i < 16; i++)
        VS_SLOT(o, i)[2] = 2;
    if (decl)
        vs_decl_stream(o, decl, !func);
    if (func) {
        uint32_t type = MEM16(func), len = MEM16(func + 2);
        o[1] |= 0x10;
        if (type != 0x2078)                            /* not a plain vertex shader: it writes constants */
            o[1] |= 1;
        if (type == 0x7378)                            /* a state shader */
            o[1] |= 8;
        o[2] = len;
        p = vs_program_block(p, func + 4, len * 4);
    }
    if (decl)
        vs_decl_constants(decl, p);
    o[3] = vs_block_dwords(decl, func);
}

/* The object for an FVF code: position (and blend weights), normal, diffuse,
 * specular, texture coordinates, one after the other in stream 0. */
static void vs_build_fvf(uint32_t *o, uint32_t fvf)
{
    static const uint32_t tex_floats[4] = { 2, 3, 4, 1 };
    uint32_t pos = fvf & 0xE, off = 0, ntex = (fvf >> 8) & 0xF, bits = fvf >> 16, i;
    memset(o, 0, VS_SIZE);
    for (i = 0; i < 16; i++)
        VS_SLOT(o, i)[2] = 2;
    if (pos == 4) {                                    /* XYZRHW: already in screen space */
        o[1] |= 2;
        VS_SLOT(o, 0)[2] = 0x42;
        off = 16;
    } else if (pos) {
        VS_SLOT(o, 0)[2] = 0x32;
        off = 12;
        if (pos >= 6) {                                /* blend weights */
            uint32_t n = ((pos - 6) >> 1) + 1;
            VS_SLOT(o, 1)[1] = 12;
            VS_SLOT(o, 1)[2] = (n << 4) | 2;
            off = n * 4 + 12;
        }
    }
    if (fvf & 0x10) {
        VS_SLOT(o, 2)[1] = off;
        VS_SLOT(o, 2)[2] = 0x32;
        off += 12;
    }
    if (fvf & 0x40) {
        o[1] |= 0x400;
        VS_SLOT(o, 3)[1] = off;
        VS_SLOT(o, 3)[2] = 0x40;
        off += 4;
    }
    if (fvf & 0x80) {
        o[1] |= 0x800;
        VS_SLOT(o, 4)[1] = off;
        VS_SLOT(o, 4)[2] = 0x40;
        off += 4;
    }
    for (i = 0; i < ntex; i++, bits >>= 2) {
        uint32_t n = tex_floats[bits & 3];
        VS_SLOT(o, 9 + i)[1] = off;
        VS_SLOT(o, 9 + i)[2] = (n << 4) | 2;
        o[4] |= n << (i * 8);
        off += n * 4;
    }
}

void nv2a_native_vp_load(uint32_t slot, const uint32_t *code, uint32_t dwords);   /* nv2a_native.inc */
uint32_t xbox_HeapAlloc(uint32_t size, uint32_t alignment);

/* The shader the draws use from now on, and where its program starts in
 * program memory. */
static void vs_select(uint32_t obj, uint32_t handle, uint32_t start)
{
    g_d3d.vertex_shader = obj;
    g_d3d.vs_handle = handle;
    g_d3d.vp_start = start;
}

/* HRESULT D3DDevice_CreateVertexShader(CONST DWORD *pDeclaration,
 * CONST DWORD *pFunction, DWORD *pHandle, DWORD Usage). pFunction: a word
 * of type ("x " vertex, "xs" state, "xw" read/write), a word of length in
 * instructions, then the microcode, four DWORDs an instruction. */
void D3DDevice_CreateVertexShader_00137980(void)
{
    uint32_t decl = MEM32(g_esp + 4), func = MEM32(g_esp + 8), ph = MEM32(g_esp + 12), usage = MEM32(g_esp + 16);
    uint32_t n = vs_block_dwords(decl, func), obj;
    obj = game_call2(XMemAlloc_0012B8E2, n * 4 + VS_SIZE, MEM_FREE_HDR);
    if (!obj) {
        g_eax = 0x8007000Eu;                           /* E_OUTOFMEMORY */
    } else {
        uint32_t *o = (uint32_t *)XBOX_PTR(obj);
        vs_build(o, decl, func, usage);
        o[VS_BLOCK / 4 + n] = 0;                       /* the load block's end */
        MEM32(ph) = obj | 1;
        g_eax = 0;
    }
    g_esp += 0x14;                                       /* ret 0x10 */
}

/* void D3DDevice_LoadVertexShader(DWORD Handle, DWORD Address): the
 * shader's program (and its declaration's constants) into program memory
 * at Address. */
void D3DDevice_LoadVertexShader_00137D70(void)
{
    uint32_t obj = MEM32(g_esp + 4) - 1, addr = MEM32(g_esp + 8);
    nv2a_native_vp_load(addr, (const uint32_t *)XBOX_PTR(obj + VS_BLOCK), MEM32(obj + 0xC));
    g_esp += 12;                                         /* ret 8 */
}

/* void D3DDevice_SetVertexShader(DWORD Handle): a shader object with a
 * program is loaded at 0 and run from there; one without (only a layout),
 * or an FVF code, draws with the fixed pipeline. */
static void vs_set(uint32_t h)
{
    static uint32_t fvf_obj, fvf_code = 0xFFFFFFFFu;
    uint32_t obj;
    if (h & 1) {
        obj = h - 1;
        if (MEM32(obj + 4) & 0x10)
            nv2a_native_vp_load(0, (const uint32_t *)XBOX_PTR(obj + VS_BLOCK), MEM32(obj + 0xC));
    } else {
        if (!fvf_obj && !(fvf_obj = xbox_HeapAlloc(VS_SIZE, 16)))
            return;
        if (fvf_code != h) {
            vs_build_fvf((uint32_t *)XBOX_PTR(fvf_obj), h);
            fvf_code = h;
        }
        obj = fvf_obj;
    }
    vs_select(obj, h, 0);
}

void D3DDevice_SetVertexShader_001380C0(void)
{
    vs_set(MEM32(g_esp + 4));
    g_esp += 8;                                          /* ret 4 */
}

/* void D3DDevice_SetVertexShaderInputDirect(D3DVERTEXATTRIBUTEFORMAT *pVAF,
 * UINT StreamCount, CONST D3DSTREAM_INPUT *pStreamInputs): the vertex layout
 * and buffers given directly, over the shader's own and SetStreamSource's,
 * until called with NULL. pVAF: 16 x { stream, offset, format, source };
 * a stream: { vertex buffer, stride, offset }. */
void D3DDevice_SetVertexShaderInputDirect_00137CA0(void)
{
    uint32_t vaf = MEM32(g_esp + 4), count = MEM32(g_esp + 8), streams = MEM32(g_esp + 12), i;
    uint32_t old[16], nold = g_d3d.input_streams;
    for (i = 0; i < nold; i++)
        old[i] = g_d3d.input_stream[i].vb;
    if (!vaf)
        count = 0;
    if (count > 16)
        count = 16;
    for (i = 0; i < count; i++) {
        g_d3d.input_stream[i].vb = MEM32(streams + i * 12);
        g_d3d.input_stream[i].stride = MEM32(streams + i * 12 + 4);
        g_d3d.input_stream[i].offset = MEM32(streams + i * 12 + 8);
        bind_ref(g_d3d.input_stream[i].vb);
    }
    for (i = 0; vaf && i < 16; i++) {
        g_d3d.input_slot[i].stream = MEM32(vaf + i * 16);
        g_d3d.input_slot[i].offset = MEM32(vaf + i * 16 + 4);
        g_d3d.input_slot[i].format = MEM32(vaf + i * 16 + 8);
    }
    g_d3d.input_streams = count;
    g_d3d.input_on = vaf != 0;
    for (i = 0; i < nold; i++)
        bind_unref(old[i]);
    g_esp += 16;                                         /* ret 12 */
}

/* -- the device ---------------------------------------------------------
 *
 * One device, 640x480 with a 24-bit depth and 8-bit stencil buffer: what
 * the game asks for. Its frame is the native renderer's (buffy_native.c),
 * drawn at the output size; the two surfaces here are the headers the game
 * gets from GetRenderTarget2 / GetDepthStencilSurface2 and sets back. */

/* Direct3D's defaults for every render state and texture-stage state, in
 * the Xbox library's order and encoding (the game's inlined setters compare
 * against what is there before they set). */
static const uint32_t k_default_rs[166] = {
    0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0,
    0, 0x203, 0x207, 0, 0, 0, 0x1, 0,
    0x1, 0, 0x1D01, 0x1010101, 0x1E00, 0x1E00, 0x207, 0,
    0xFFFFFFFF, 0xFFFFFFFF, 0x8006, 0, 0x4, 0x80000000, 0x80000000, 0,
    0, 0, 0x1, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0x3F800000,
    0x3F800000, 0, 0, 0, 0, 0, 0x1, 0,
    0x1, 0x1, 0x2, 0x1, 0, 0, 0x2, 0x1,
    0, 0, 0, 0, 0x3F800000, 0, 0, 0,
    0x3F800000, 0, 0, 0x42800000, 0, 0x3F800000, 0x2, 0x1,
    0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0x1B02, 0x1B02, 0, 0, 0x1,
    0, 0x1E00, 0x900, 0x901, 0xFFFFFFFF, 0, 0, 0,
    0x1, 0xFFFFFFFF, 0, 0, 0x200, 0x3F800000, 0, 0x1,
    0, 0x1, 0x1, 0, 0, 0,
};
static const uint32_t k_default_ts[128] = {
    0x1, 0x1, 0x1, 0x1, 0x1, 0, 0, 0,
    0x1, 0, 0, 0, 0x4, 0x1, 0x2, 0x1,
    0x2, 0x1, 0x2, 0x1, 0x1, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0,
    0x1, 0x1, 0x1, 0x1, 0x1, 0, 0, 0,
    0x1, 0, 0, 0, 0x1, 0x1, 0x2, 0x1,
    0x1, 0x1, 0x2, 0x1, 0x1, 0, 0, 0,
    0, 0, 0, 0, 0x1, 0, 0, 0,
    0x1, 0x1, 0x1, 0x1, 0x1, 0, 0, 0,
    0x1, 0, 0, 0, 0x1, 0x1, 0x2, 0x1,
    0x1, 0x1, 0x2, 0x1, 0x1, 0, 0, 0,
    0, 0, 0, 0, 0x2, 0, 0, 0,
    0x1, 0x1, 0x1, 0x1, 0x1, 0, 0, 0,
    0x1, 0, 0, 0, 0x1, 0x1, 0x2, 0x1,
    0x1, 0x1, 0x2, 0x1, 0x1, 0, 0, 0,
    0, 0, 0, 0, 0x3, 0, 0, 0,
};

#define D3D_DEVICE_TOKEN   0x1454E0u        /* what the game gets as its IDirect3DDevice8 *: never read */
#define FMT_BACK_BUFFER    0x00011229u      /* a surface's Format word: linear X8R8G8B8 */
#define FMT_DEPTH_BUFFER   0x00012E29u      /* linear D24S8 */
#define SIZE_640x480       0x271DF27Fu      /* a surface's Size word: 640 x 480, pitch 2560 */

void buffy_native_render_target(uint32_t rt);          /* buffy_native.c */

/* IDirect3D8 *Direct3DCreate8(UINT SDKVersion) */
void Direct3DCreate8_00135AF0(void)
{
    g_eax = 1;
    g_esp += 8;                                          /* ret 4 */
}

/* HRESULT Direct3D_GetAdapterDisplayMode(UINT Adapter, D3DDISPLAYMODE *):
 * { Width, Height, RefreshRate, Flags, Format }; zeroes before there is a
 * device, as the library answered. */
void Direct3D_GetAdapterDisplayMode_00135B50(void)
{
    uint32_t adapter = MEM32(g_esp + 4), mode = MEM32(g_esp + 8);
    if (adapter) {
        g_eax = 0x8876086Cu;                           /* D3DERR_INVALIDCALL */
    } else {
        memset((void *)XBOX_PTR(mode), 0, 20);
        if (g_d3d.back_buffer) {
            MEM32(mode) = 640;
            MEM32(mode + 4) = 480;
            MEM32(mode + 8) = 60;
            MEM32(mode + 16) = (FMT_BACK_BUFFER >> 8) & 0xFF;
        }
        g_eax = 0;
    }
    g_esp += 12;                                         /* ret 8 */
}

/* void Direct3D_SetPushBufferSize(DWORD, DWORD): there is no pushbuffer. */
void Direct3D_SetPushBufferSize_00135C10(void)
{
    g_esp += 12;                                         /* ret 8 */
}

/* HRESULT Direct3D_CreateDevice(Adapter, DeviceType, hFocusWindow,
 * BehaviorFlags, D3DPRESENT_PARAMETERS *, IDirect3DDevice8 **) */
void Direct3D_CreateDevice_00135C30(void)
{
    uint32_t ppdev = MEM32(g_esp + 24), i, s;
    g_esp += 0x1C;                                       /* ret 0x18 */
    if (!g_d3d.back_buffer) {
        if (!(s = xbox_HeapAlloc(0x30, 16))) {
            g_eax = 0x8007000Eu;
            return;
        }
        memset((void *)XBOX_PTR(s), 0, 0x30);
        g_d3d.back_buffer = s;
        g_d3d.depth_buffer = s + 0x18;
        MEM32(s) = COMMON_SURFACE + 1;                 /* (a reference of the device's own: never freed) */
        MEM32(s + 0xC) = FMT_BACK_BUFFER;
        MEM32(s + 0x10) = SIZE_640x480;
        MEM32(s + 0x18) = COMMON_SURFACE + 1;
        MEM32(s + 0x18 + 0xC) = FMT_DEPTH_BUFFER;
        MEM32(s + 0x18 + 0x10) = SIZE_640x480;
    }
    for (i = 0; i < 166; i++)
        RS(i) = k_default_rs[i];
    for (i = 0; i < 128; i++)
        MEM32(D3D_TEXTURE_STATE + i * 4) = k_default_ts[i];
    MEM32(D3D_DIRTY_FLAGS) = 0x00FF7F7Fu;              /* everything */
    MEM32(D3D_INDEX_DATA) = 0;
    buffy_d3d_set_render_target(g_d3d.back_buffer, g_d3d.depth_buffer);
    buffy_native_render_target(g_d3d.back_buffer);
    g_d3d.vp_x = g_d3d.vp_y = 0;
    g_d3d.vp_w = 640;
    g_d3d.vp_h = 480;
    g_d3d.vp_minz = 0.0f;
    g_d3d.vp_maxz = 1.0f;
    g_d3d.clip_set = 0;
    vs_set(2);                                         /* D3DFVF_XYZ */
    if (ppdev)
        MEM32(ppdev) = D3D_DEVICE_TOKEN;
    g_eax = 0;
}

/* ULONG D3DDevice_Release(void): the device lasts as long as the game. */
void D3DDevice_Release_00138530(void)
{
    g_eax = 0;
    g_esp += 4;                                          /* ret */
}

/* DWORD D3DDevice_Swap(DWORD Flags): the frame is shown by buffy_frame.c's
 * D3DDevice_Swap, which ends with this: the count of frames shown. */
uint32_t buffy_d3d_swap(void)
{
    return ++g_d3d.swaps;
}

/* void D3DDevice_BlockUntilVerticalBlank(void): frames are paced at Swap
 * (buffy_frame.c). */
void D3DDevice_BlockUntilVerticalBlank_00138580(void)
{
    g_esp += 4;                                          /* ret */
}

/* void D3DDevice_InsertCallback(D3DCALLBACKTYPE, D3DCALLBACK, DWORD
 * Context): a function for the Xbox GPU's interrupt to call when it reached
 * this point in its commands. Never called: it never was in this port,
 * whose library ran without a GPU. */
void D3DDevice_InsertCallback_00135470(void)
{
    g_esp += 16;                                         /* ret 12 */
}
