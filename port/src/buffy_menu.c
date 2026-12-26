/**
 * PC entries in the game's own book menus.
 *
 *   Options page:  PC Settings -- after Sound Volume: a page of its own
 *                  (the Options page opened again as a popup, its lines
 *                  rewritten by buffy_mods.c) with Resolution, VSync,
 *                  Display (windowed, borderless, fullscreen), FPS Limit,
 *                  Overlay (off, FPS, debug) and Language, each changed
 *                  with Left / Right / A.
 *   Main menu:     Exit -- after Extras; "By Kaiko Clanworth" in the
 *                  bottom right corner (a line that cannot be selected).
 *
 * The menus are HUD scripts: each line is an XHudScriptButton the script
 * builds through XHudScriptWnd::AddButton(template). A button's place on the
 * page is its animator (+0x24, an EXItemAnimator_Script placed in the book
 * scene); its label is a string id (+0x9C) or text set with SetText; what it
 * does is its type (+0x64), dispatched in XHudScriptButton::OnPress.
 *
 * When the script adds the last line of a page (Sound Volume, Extras) this
 * adds more lines built from that line's template: the same look, a copy of
 * its animator moved down by the page's own line spacing, a label of our own,
 * and a type the game does not use (0x46FF00xx), which OnPress hands to us.
 * The copied animators are kept in step with the line they were copied from
 * each frame (page turns, fades) before the button draws.
 *
 * Button layout (0xE4 bytes): +0x1C window, +0x20 item, +0x24 animator,
 * +0x5C/+0x60 type data, +0x64 type, +0x68 flags (bit 0 jump to +0x70, bit 1
 * popup +0x6C, bit 2 has text), +0x90 text display, +0x9C label string id.
 * Window: selectable buttons at +0x190 (count) / +0x194 (array).
 */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "recomp/gen/recomp_types.h"
#include "buffy_settings.h"

void XHudScriptWnd_AddButton_00051590_orig(void);
void XHudScriptButton_OnPress_0004D2E0_orig(void);
void XHudScriptButton_Draw_00047DC0_orig(void);
void XHudScriptButton_SetText_000486D0(void);     /* SetText(unsigned short *) */
void XPlaySound_00091780(void);
uint32_t xbox_HeapAlloc(uint32_t size, uint32_t alignment);
uint32_t xbox_ContiguousAllocatedBytes(void);

#define BTN_SIZE        0xE4
#define ANIM_SIZE       0x110              /* EXItemAnimator_Script */
#define TYPE_SOUND_VOL  0x46000084u
#define TYPE_MUSIC_VOL  0x46000085u
#define LABEL_EXTRAS    0x450004D7u        /* main menu "Extras" */

enum { E_RESOLUTION, E_VSYNC, E_FULLSCREEN, E_EXIT, E_COOP, E_P1CHANGE, E_PCSET, E_PCSIXTH, E_CREDIT, E_COUNT };
#define TYPE_OURS(e)    (0x46FF0001u + (uint32_t)(e))

#define PAD_LEFT   0x40u
#define PAD_RIGHT  0x80u
#define PAD_A      0x2000u

typedef struct {
    uint32_t anim;          /* our copy of an animator (guest VA, allocated once) */
    uint32_t src_anim;      /* the animator it follows */
    float    dx, dy, dz;    /* offset from src_anim */
    uint32_t text;          /* guest buffer for the label */
    DWORD    last_press;
} Entry;

static Entry s_e[E_COUNT];
static uint32_t s_tmpl;     /* guest scratch for a button template */
static void gothic(uint32_t btn);
static uint32_t s_coop_wnd; /* the pause page that has the Co-op line */
static int s_last_line = 4; /* the lowest line added to it (E_COOP / E_P1CHANGE) */
#define CREDIT_DX     1.05f              /* the credit line, from the Extras line (the book scene's units): */
#define CREDIT_DY     (-0.76f)           /* the screen's bottom right corner, under the button hints */
#define CREDIT_SCALE  0.55f              /* its lettering's size, of a menu line's */
static float s_credit_scale = CREDIT_SCALE;

/* ── calling guest code ──────────────────────────────────────────────── */

static void push32(uint32_t v)
{
    g_esp -= 4;
    MEM32(g_esp) = v;
}

/* thiscall f(this, a): callee pops the argument (ret 4). */
static uint32_t call_this1(void (*f)(void), uint32_t self, uint32_t a)
{
    uint32_t esp0 = g_esp;
    push32(a);
    push32(0);                              /* return address */
    g_ecx = self;
    f();
    g_esp = esp0;
    return g_eax;
}

/* cdecl f(a) */
static void call_cdecl1(void (*f)(void), uint32_t a)
{
    uint32_t esp0 = g_esp;
    push32(a);
    push32(0);
    f();
    g_esp = esp0;
}

static float fget(uint32_t va) { uint32_t u = MEM32(va); float f; memcpy(&f, &u, 4); return f; }
static void  fset(uint32_t va, float f) { uint32_t u; memcpy(&u, &f, 4); MEM32(va) = u; }

/* ── labels ──────────────────────────────────────────────────────────── */

static void label_for(int e, wchar_t *out, size_t n)
{
    switch (e) {
    case E_RESOLUTION:
        swprintf(out, n, L"Resolution  %d x %d", buffy_settings_res_width(), buffy_settings_res_height());
        break;
    case E_VSYNC:      swprintf(out, n, L"VSync  %ls", buffy_settings_vsync() ? L"On" : L"Off"); break;
    case E_FULLSCREEN: {
        static const wchar_t *const k_modes[3] = { L"Windowed", L"Borderless", L"Fullscreen" };
        swprintf(out, n, L"Display  %ls", k_modes[buffy_settings_fullscreen() % 3]);
        break;
    }
    case E_COOP:       swprintf(out, n, L"Co-op"); break;
    case E_P1CHANGE:   swprintf(out, n, L"Change Character"); break;
    case E_PCSET:      swprintf(out, n, L"PC Settings"); break;
    case E_CREDIT:     swprintf(out, n, L"By Kaiko Clanworth"); break;
    case E_PCSIXTH: {
        void buffy_pc_line_text(int line, wchar_t *out, size_t n);
        buffy_pc_line_text(5, out, n);
        break;
    }
    default:           swprintf(out, n, L"Exit"); break;
    }
}

static void set_label(int e, uint32_t btn)
{
    wchar_t w[64];
    int i;
    if (!s_e[e].text)
        s_e[e].text = xbox_HeapAlloc(64 * 2, 16);
    if (!s_e[e].text)
        return;
    label_for(e, w, 64);
    for (i = 0; i < 63 && w[i]; i++)
        MEM16(s_e[e].text + i * 2) = (uint16_t)w[i];
    MEM16(s_e[e].text + i * 2) = 0;
    call_this1(XHudScriptButton_SetText_000486D0, btn, s_e[e].text);
}

/* ── animators ───────────────────────────────────────────────────────── */

/* Copy the source animator into ours and move it by the entry's offset.
 * Position is the translation at +0xAC and the matrix's fourth row at +0x9C;
 * the list links (+4, +8) point at the copy itself, so nothing that walks or
 * unlinks the scene's list can reach it. */
static void sync_anim(Entry *en)
{
    uint32_t a = en->anim, s = en->src_anim;
    int i;
    if (!a || !s)
        return;
    for (i = 0; i < ANIM_SIZE; i += 4)
        MEM32(a + i) = MEM32(s + i);
    MEM32(a + 4) = a;
    MEM32(a + 8) = a;
    fset(a + 0xAC, fget(s + 0xAC) + en->dx);
    fset(a + 0xB0, fget(s + 0xB0) + en->dy);
    fset(a + 0xB4, fget(s + 0xB4) + en->dz);
    fset(a + 0x9C, fget(s + 0x9C) + en->dx);
    fset(a + 0xA0, fget(s + 0xA0) + en->dy);
    fset(a + 0xA4, fget(s + 0xA4) + en->dz);
    if (en == &s_e[E_CREDIT]) {
        /* smaller lettering: the text is fitted to the line's box, which is
         * its model's by the placement's scale (+0xCC x, y, z; flags +0x68
         * bit 1 "scaled") */
        MEM8(a + 0x68) |= 3;
        fset(a + 0xCC, fget(a + 0xCC) * s_credit_scale);
        fset(a + 0xD0, fget(a + 0xD0) * s_credit_scale);
        fset(a + 0xD4, fget(a + 0xD4) * s_credit_scale);
    }
}

/* ── adding the lines ────────────────────────────────────────────────── */

/* Add entry `e` to window `wnd`, `steps` page lines below the template's line,
 * using `prev_anim` (the line above the template) for the spacing. */
static void add_entry(uint32_t wnd, uint32_t src_tmpl, uint32_t prev_anim, int e, float steps,
                      uint32_t flags_clear)
{
    Entry *en = &s_e[e];
    uint32_t src_anim = MEM32(src_tmpl + 0x24), n, btn;
    int i;

    if (!src_anim || !prev_anim)
        return;
    if (!s_tmpl)
        s_tmpl = xbox_HeapAlloc(BTN_SIZE, 16);
    if (!en->anim)
        en->anim = xbox_HeapAlloc(ANIM_SIZE, 16);
    if (!s_tmpl || !en->anim)
        return;
    en->src_anim = src_anim;
    en->dx = (fget(src_anim + 0xAC) - fget(prev_anim + 0xAC)) * steps;
    en->dy = (fget(src_anim + 0xB0) - fget(prev_anim + 0xB0)) * steps;
    en->dz = (fget(src_anim + 0xB4) - fget(prev_anim + 0xB4)) * steps;
    if (e == E_COOP || e == E_P1CHANGE)
        en->dx = en->dz = 0.0f;   /* straight down: the pause page's line models have their own origins,
                                     so their step sideways is not a slant to follow */
    if (e == E_CREDIT) {
        /* the bottom right corner of the screen, from the Extras line (the
         * book scene's units; BUFFY_CREDIT_POS=dx,dy,dz,scale for testing) */
        en->dx = CREDIT_DX;
        en->dy = CREDIT_DY;
        en->dz = 0.0f;
        s_credit_scale = CREDIT_SCALE;
        if (getenv("BUFFY_CREDIT_POS"))
            sscanf(getenv("BUFFY_CREDIT_POS"), "%f,%f,%f,%f", &en->dx, &en->dy, &en->dz, &s_credit_scale);
    }
    sync_anim(en);

    for (i = 0; i < BTN_SIZE; i += 4)
        MEM32(s_tmpl + i) = MEM32(src_tmpl + i);
    MEM32(s_tmpl + 0x24) = en->anim;
    MEM32(s_tmpl + 0x64) = TYPE_OURS(e);
    MEM32(s_tmpl + 0x68) &= ~flags_clear;
    MEM32(s_tmpl + 0x5C) = 0;
    MEM32(s_tmpl + 0x60) = 0;              /* volume lines point at their bar */
    MEM32(s_tmpl + 0x6C) = 0;
    MEM32(s_tmpl + 0x70) = 0;
    MEM32(s_tmpl + 0x9C) = 0;
    /* +0x7C: the pad buttons the line reacts to. The volume line this is
     * copied from takes only Left/Right; ours take A as well. */
    MEM32(s_tmpl + 0x7C) |= PAD_A;
    if (e == E_COOP) {
        /* the pause page's lines are drawn artwork: this one is text, and
         * opens the Options page as a popup (buffy_mods.c makes it the
         * co-op page) */
        MEM32(s_tmpl + 0x68) |= 0x4u | 0x2u | 0x8000u | 0x40000u;   /* text, popup; fit to the line's box, centred */
        MEM32(s_tmpl + 0x6C) = 0x0400039Bu;
    }
    if (e == E_P1CHANGE)
        MEM32(s_tmpl + 0x68) |= 0x4u | 0x8000u | 0x40000u;          /* text, fit to the line's box, centred */
    if (e == E_PCSET) {
        /* opens the Options page again as a popup: buffy_mods.c makes it
         * the PC settings page */
        MEM32(s_tmpl + 0x68) |= 0x2u;
        /* the page: in the front end its main menu page (plain lines, no
         * values or bars); in play the pause menu's Options page (the main
         * menu is not in the in-game files) */
        MEM32(s_tmpl + 0x6C) = MEM32(wnd + 0x174) == 0x040000F5u ? 0x0400011Cu : MEM32(wnd + 0x174);
    }

    if (e == E_CREDIT) {
        /* a line that reacts to no pad button cannot be selected: AddButton
         * keeps it in the window's other list (+0x1A0 count, +0x1A4 array) */
        MEM32(s_tmpl + 0x78) = 0;
        MEM32(s_tmpl + 0x7C) = 0;
        MEM32(s_tmpl + 0x80) = 0;
        n = MEM32(wnd + 0x1A0);
        call_this1(XHudScriptWnd_AddButton_00051590_orig, wnd, s_tmpl);
        if (MEM32(wnd + 0x1A0) != n + 1)
            return;
        btn = MEM32(MEM32(wnd + 0x1A4) + n * 4);
        set_label(e, btn);
        if (getenv("BUFFY_MENU_LOG"))
            fprintf(stderr, "[MENU] credit line %08X (offset %.3f %.3f %.3f, scale %.2f, text %08X)\n", btn, en->dx, en->dy,
                    en->dz, s_credit_scale, MEM32(btn + 0x90));
        return;
    }
    n = MEM32(wnd + 0x190);
    call_this1(XHudScriptWnd_AddButton_00051590_orig, wnd, s_tmpl);
    if (MEM32(wnd + 0x190) != n + 1)
        return;
    btn = MEM32(MEM32(wnd + 0x194) + n * 4);
    if (e == E_COOP || e == E_P1CHANGE)
        gothic(btn);
    set_label(e, btn);
    if (e == E_COOP && MEM32(btn + 0x90))
        MEMF(MEM32(btn + 0x90) + 0x38) = 0.8f;      /* the text's scale: the page's lines' size */
    if (getenv("BUFFY_MENU_LOG"))
        fprintf(stderr, "[MENU] added entry %d as %08X (offset %.3f %.3f %.3f)\n", e, btn, en->dx, en->dy, en->dz);
}

/* The last selectable line before this one, for the page's line spacing. */
static uint32_t prev_line_anim(uint32_t wnd)
{
    uint32_t n = MEM32(wnd + 0x190);
    return n ? MEM32(MEM32(MEM32(wnd + 0x194) + (n - 1) * 4) + 0x24) : 0;
}

/* void XHudScriptWnd::AddButton(XHudScriptButton *tmpl) -- wrapped. */
int buffy_coop_pause_button(uint32_t wnd, uint32_t tmpl, const wchar_t **text);
int buffy_coop_menu_line(void);
int buffy_coop_p1_change_line(void);
void buffy_coop_p1_change_pressed(uint32_t btn);
void buffy_coop_page_opening(void);

/* A line in the book menus' lettering: font 0x07000005 of the front end's
 * text file ([0x1B7F68]) -- in play the pages use the in-game file's plain
 * font. Set on the made button, before its text (SetText hands the button's
 * font to its text display); set in the template, the line's setup fails.
 * Only while the front end's files are loaded (after player 2 has joined). */
static void gothic(uint32_t btn)
{
    void EXGeoFile_GetGeoFile_000C6960(void);
    uint32_t esp0 = g_esp, file = MEM32(0x1B7F68);
    g_esp -= 4; MEM32(g_esp) = file;
    g_esp -= 4; MEM32(g_esp) = 0;
    EXGeoFile_GetGeoFile_000C6960();
    g_esp = esp0;
    if (!g_eax || getenv("BUFFY_NO_GOTHIC"))
        return;
    MEM32(btn + 0x94) = 0x07000005u;
    MEM32(btn + 0x98) = file;
    if (MEM32(btn + 0x1C) && MEM32(MEM32(btn + 0x1C) + 0x174) == 0x04000184u) {
        /* on the pause page: the captions' cream, not the lettering's gold
         * (the line's colour scale, +0x48.. red, green, blue; the result is
         * held to 255) */
        float t[4] = { 0.88f, 1.0f, 1.065f, 1.31f };
        if (getenv("BUFFY_TEXT_TINT"))
            sscanf(getenv("BUFFY_TEXT_TINT"), "%f,%f,%f,%f", &t[0], &t[1], &t[2], &t[3]);
        MEMF(btn + 0x48) = t[0];
        MEMF(btn + 0x4C) = t[1];
        MEMF(btn + 0x50) = t[2];
        MEMF(btn + 0x54) = t[3];
    }
}

/* The gothic font's texture record (0x4C bytes; EXBaseWnd::SelectFont's
 * lookup), or 0. */
static uint32_t gothic_texrec(void)
{
    void EXGeoFile_GetGeoFile_000C6960(void);
    void EXGeoCommonArray_FindIndex_000CBFB0(void);
    uint32_t esp0 = g_esp, ecx0 = g_ecx, geo, hdr, arr, ent, font, idx, tbl;
    int i;
    g_esp -= 4; MEM32(g_esp) = MEM32(0x1B7F68);
    g_esp -= 4; MEM32(g_esp) = 0;
    EXGeoFile_GetGeoFile_000C6960();
    g_esp = esp0;
    geo = g_eax;
    if (!geo || !(hdr = MEM32(geo + 0x28))) { g_ecx = ecx0; return 0; }
    arr = hdr + 0xB4;
    g_esp -= 4; MEM32(g_esp) = 0x10;
    g_esp -= 4; MEM32(g_esp) = arr;
    g_esp -= 4; MEM32(g_esp) = 0x07000005u;
    g_esp -= 4; MEM32(g_esp) = 0;
    EXGeoCommonArray_FindIndex_000CBFB0();
    g_esp = esp0;
    g_ecx = ecx0;
    i = (int)g_eax;
    if (i < 0 || !MEM32(arr + 4))
        return 0;
    ent = MEM32(arr + 4) + arr + 4 + (uint32_t)i * 16;
    font = MEM32(ent + 0xC);
    if (!font)
        return 0;
    idx = MEM32(font);
    tbl = MEM32(MEM32(hdr + 0x48) + 4);
    return MEM32(tbl + (idx >> 6) * 4) + (idx & 63) * 0x4C;
}

/* ── ivory lettering for the pause page ──────────────────────────────────
 * The pause page's own lines are drawn artwork, flat ivory with a dark edge;
 * the gothic font is gold with a bevel, and no tint gets from one to the
 * other (the game's text colour scales green by the blue factor, so the two
 * cannot be set apart, and nothing brightens past the texture). So Co-op and
 * Change Character are drawn from an ivory copy of the font's texture. Text
 * is batched and drawn at the end of its window's redraw, so the font's D3D
 * header points at the copy from the first of those lines until that redraw
 * is over (buffy_menu_ivory_restore, from EXBaseDisplay::RedrawWindow in
 * buffy_mods.c). Nothing else on player 1's pause page uses the gothic font. */

#define XBOX_CONTIG_BASE 0x80000000u
uint32_t xbox_ContiguousAlloc(uint32_t size, uint32_t alignment);

/* One RGB565 colour: gold fill -> flat ivory, darker texels in proportion
 * (the edge stays dark). */
static uint16_t ivory565(uint16_t c)
{
    static const float iv[3] = { 255.0f, 250.0f, 206.0f };
    float r = (float)((c >> 11) & 31) * 255.0f / 31.0f;
    float g = (float)((c >> 5) & 63) * 255.0f / 63.0f;
    float b = (float)(c & 31) * 255.0f / 31.0f;
    float t = (0.3f * r + 0.59f * g + 0.11f * b) / 175.0f;
    if (t > 1.0f)
        t = 1.0f;
    return (uint16_t)(((uint32_t)(iv[0] * t * 31.0f / 255.0f + 0.5f) << 11) |
                      ((uint32_t)(iv[1] * t * 63.0f / 255.0f + 0.5f) << 5) |
                      (uint32_t)(iv[2] * t * 31.0f / 255.0f + 0.5f));
}

/* The physical address of an ivory copy of DXT3 texture `res` (one copy per
 * source, kept), or 0. */
static uint32_t ivory_texels(uint32_t res)
{
    static uint32_t s_src[4], s_copy[4];
    uint32_t data = MEM32(res + 4), fmt = MEM32(res + 0xC), w, h, levels, l, bytes = 0, va, i;
    int k;
    for (k = 0; k < 4 && s_src[k]; k++)
        if (s_src[k] == data)
            return s_copy[k];
    if (k == 4 || ((fmt >> 8) & 0xFF) != 0x0E || !data)          /* DXT3 */
        return 0;
    w = 1u << ((fmt >> 20) & 0xF);
    h = 1u << ((fmt >> 24) & 0xF);
    levels = (fmt >> 16) & 0xF;
    if (!levels) levels = 1;
    for (l = 0; l < levels; l++) {
        uint32_t lw = w >> l ? w >> l : 1, lh = h >> l ? h >> l : 1;
        bytes += ((lw + 3) / 4) * ((lh + 3) / 4) * 16;
    }
    s_src[k] = data;
    va = xbox_ContiguousAlloc(bytes, 4096);
    if (!va)
        return 0;
    for (i = 0; i < bytes; i += 4)
        MEM32(va + i) = MEM32(XBOX_CONTIG_BASE + data + i);
    for (i = 0; i < bytes; i += 16) {                   /* 8 bytes alpha, then c0 c1 */
        MEM16(va + i + 8) = ivory565(MEM16(va + i + 8));
        MEM16(va + i + 10) = ivory565(MEM16(va + i + 10));
    }
    s_copy[k] = va - XBOX_CONTIG_BASE;
    if (getenv("BUFFY_MENU_LOG"))
        fprintf(stderr, "[MENU] ivory font: %ux%u x%u levels, %u bytes at %08X\n", w, h, levels, bytes, s_copy[k]);
    return s_copy[k];
}

static uint32_t s_swap_res, s_swap_data;   /* the font header while it points at the ivory texels */

/* After a window's redraw (its text drawn): the font's own texels again. */
void buffy_menu_ivory_restore(void)
{
    if (s_swap_res) {
        MEM32(s_swap_res + 4) = s_swap_data;
        s_swap_res = 0;
    }
}

/* Draw one of our pause lines (after sync_anim): ivory, full brightness
 * when highlighted, as the page's own lines are. */
static void ivory_line_draw(uint32_t btn, Entry *en)
{
    uint32_t a = en->anim, rec, iv;
    int lit = ((MEM32(btn + 8) | MEM32(btn + 0xC) | MEM32(btn + 0x10) | MEM32(btn + 0x14)) & 1) != 0;
    float k = lit ? 1.0f : 0.875f;
    if (MEM32(btn + 0x94) == 0x07000005u && MEM32(btn + 0x1C) && MEM32(MEM32(btn + 0x1C) + 0x174) == 0x04000184u
        && !getenv("BUFFY_NO_IVORY") && (rec = gothic_texrec()) != 0 && (iv = ivory_texels(rec + 0x2C)) != 0) {
        fset(a + 0x48, 1.0f); fset(a + 0x4C, 1.0f); fset(a + 0x50, 1.0f);
        MEMF(btn + 0x48) = k; MEMF(btn + 0x4C) = k; MEMF(btn + 0x50) = k;
        if (!s_swap_res) {
            s_swap_res = rec + 0x2C;
            s_swap_data = MEM32(s_swap_res + 4);
            MEM32(s_swap_res + 4) = iv;
        }
    }
    XHudScriptButton_Draw_00047DC0_orig();
}

/* A line's text, from a string of ours (kept in a guest buffer per line). */
void buffy_menu_set_text(uint32_t btn, const wchar_t *w);
static void set_text(uint32_t btn, const wchar_t *w) { buffy_menu_set_text(btn, w); }
void buffy_menu_set_text(uint32_t btn, const wchar_t *w)
{
    static uint32_t bufs[16];
    static uint32_t owners[16];
    uint32_t buf = 0;
    int i, k;
    for (k = 0; k < 16 && owners[k] && owners[k] != btn; k++)
        ;
    if (k == 16)
        k = 15;
    if (!bufs[k])
        bufs[k] = xbox_HeapAlloc(64 * 2, 16);
    owners[k] = btn;
    buf = bufs[k];
    if (!buf)
        return;
    {
        /* the book lettering's space is narrow: two for one */
        int wide = MEM32(btn + 0x94) == 0x07000005u, j = 0;
        for (i = 0; j < 62 && w[i]; i++) {
            MEM16(buf + j++ * 2) = (uint16_t)w[i];
            if (wide && w[i] == L' ')
                MEM16(buf + j++ * 2) = (uint16_t)' ';
        }
        i = j;
    }
    MEM16(buf + i * 2) = 0;
    call_this1(XHudScriptButton_SetText_000486D0, btn, buf);
}

void XHudScriptWnd_AddButton_00051590(void)
{
    uint32_t wnd = g_ecx, tmpl = MEM32(g_esp + 4);
    uint32_t type = MEM32(tmpl + 0x64), label = MEM32(tmpl + 0x9C);
    uint32_t prev = prev_line_anim(wnd), eax;
    int options = type == TYPE_SOUND_VOL && prev;
    int mainmenu = label == LABEL_EXTRAS && (MEM32(tmpl + 0x68) & 1) && prev;
    int pause = MEM32(wnd + 0x174) == 0x04000184u && type == 0x4600001Au && prev
                && (buffy_coop_menu_line() || buffy_coop_p1_change_line());
    uint32_t saved[BTN_SIZE / 4];
    int i;

    if (getenv("BUFFY_MENU_LOG"))
        fprintf(stderr, "[MENU] button: window %08X script %08X type %08X label %08X flags %08X jump %08X popup %08X\n",
                wnd, MEM32(wnd + 0x174), type, label, MEM32(tmpl + 0x68), MEM32(tmpl + 0x70), MEM32(tmpl + 0x6C));
    {
        /* co-op: player 2's pause menu has its own lines */
        const wchar_t *text = NULL;
        switch (buffy_coop_pause_button(wnd, tmpl, &text)) {
        case 1:
            g_esp += 4 + 4;                     /* left out: ret 4 */
            g_eax = 0;
            return;
        case 2: {
            uint32_t n = MEM32(wnd + 0x190);
            g_ecx = wnd;
            XHudScriptWnd_AddButton_00051590_orig();
            eax = g_eax;
            if (MEM32(wnd + 0x190) == n + 1)
            {
                uint32_t b = MEM32(MEM32(wnd + 0x194) + n * 4);
                gothic(b);
                set_text(b, text);
            }
            {
                /* the PC settings page on the main menu page: its sixth
                 * line, a line below the fifth, from the fifth's template */
                int buffy_pc_take_sixth(void);
                if (buffy_pc_take_sixth() && MEM32(wnd + 0x190) == n + 1) {
                    static uint32_t src6;
                    uint32_t prev6 = n ? MEM32(MEM32(MEM32(wnd + 0x194) + (n - 1) * 4) + 0x24) : 0;
                    if (!src6)
                        src6 = xbox_HeapAlloc(BTN_SIZE, 16);
                    if (src6 && prev6) {
                        int k;
                        for (k = 0; k < BTN_SIZE; k += 4)
                            MEM32(src6 + k) = MEM32(tmpl + k);
                        MEM32(src6 + 0x24) = MEM32(MEM32(MEM32(wnd + 0x194) + n * 4) + 0x24);
                        add_entry(wnd, src6, prev6, E_PCSIXTH, 1.0f, 0x3u);
                    }
                }
            }
            g_eax = eax;
            return;
        }
        }
    }
    if (getenv("BUFFY_MENU_DUMP") && (type == 0x4600001Au || type == 0x4600003Fu || type == 0x4600007Cu || type == 0x46000078u
                                      || type == 0x46000088u || type == 0x46000087u)) {
        int k;
        fprintf(stderr, "[MENU] template type %08X label %08X:", type, label);
        for (k = 0; k < BTN_SIZE; k += 4)
            fprintf(stderr, "%s%08X", k % 32 ? " " : "\n   ", MEM32(tmpl + k));
        fprintf(stderr, "\n");
    }
    if (options || mainmenu || pause)       /* the template lives in the caller's frame */
        for (i = 0; i < BTN_SIZE / 4; i++)
            saved[i] = MEM32(tmpl + i * 4);
    XHudScriptWnd_AddButton_00051590_orig();
    if (!options && !mainmenu && !pause)
        return;
    eax = g_eax;
    if (!s_tmpl)
        s_tmpl = xbox_HeapAlloc(BTN_SIZE, 16);
    if (s_tmpl) {
        /* Build from the saved copy: AddButton may have touched the original. */
        static uint32_t src;
        if (!src)
            src = xbox_HeapAlloc(BTN_SIZE, 16);
        if (src) {
            for (i = 0; i < BTN_SIZE / 4; i++)
                MEM32(src + i * 4) = saved[i];
            if (pause) {
                /* under Quit Game: Co-op (story co-op), Change Character
                 * (its own mod), each a line lower */
                float step = 1.0f;
                if (buffy_coop_menu_line()) {
                    add_entry(wnd, src, prev, E_COOP, step, 0x1u);
                    s_last_line = E_COOP;
                    step += 1.0f;
                }
                if (buffy_coop_p1_change_line()) {
                    add_entry(wnd, src, prev, E_P1CHANGE, step, 0x3u);
                    s_last_line = E_P1CHANGE;
                }
                s_coop_wnd = wnd;
            } else if (options) {
                /* one line under Sound Volume: the PC settings page */
                add_entry(wnd, src, prev, E_PCSET, 1.0f, 0);
            } else {
                void buffy_input_menu_ready(void);
                add_entry(wnd, src, prev, E_EXIT, 1.0f, 1);   /* no jump: we handle A */
                if (!getenv("BUFFY_NO_CREDIT"))
                    add_entry(wnd, src, prev, E_CREDIT, 0.0f, 1);
                buffy_input_menu_ready();
            }
        }
    }
    g_eax = eax;
}

/* ── pressing them ───────────────────────────────────────────────────── */

static void press(int e, uint32_t btn, uint32_t mask)
{
    DWORD now = GetTickCount();
    /* Held Left/Right repeats every frame (the volume bars want that). */
    if (now - s_e[e].last_press < 250 || !(mask & (PAD_LEFT | PAD_RIGHT | PAD_A)))
        return;
    s_e[e].last_press = now;
    if (getenv("BUFFY_MENU_WATCH")) {
        void buffy_menu_watch(uint32_t guest_va);
        buffy_menu_watch(MEM32(btn + 0x1C) + 0x1A8);
    }
    if (getenv("BUFFY_MENU_LOG"))
        fprintf(stderr, "[MENU] entry %d pressed, mask %08X\n", e, mask);
    switch (e) {
    case E_RESOLUTION:
        buffy_settings_step_res((mask & PAD_LEFT) ? -1 : 1);
        break;
    case E_VSYNC:
        buffy_settings_set_vsync(!buffy_settings_vsync());
        break;
    case E_FULLSCREEN:
        buffy_settings_set_fullscreen((buffy_settings_fullscreen() + ((mask & PAD_LEFT) ? 2 : 1)) % 3);
        break;
    case E_EXIT:
        if (!(mask & PAD_A))
            return;
        call_cdecl1(XPlaySound_00091780, 0x1A00013Eu);
        fprintf(stderr, "[MENU] Exit chosen: quitting\n");
        fflush(stderr);
        buffy_settings_save();
        Sleep(150);
        ExitProcess(0);
        return;
    }
    call_cdecl1(XPlaySound_00091780, 0x1A00013Du);
    set_label(e, btn);
}

/* ── the PC settings page's lines (the page: buffy_mods.c) ────────────── */

#define PC_LINES 6

void buffy_pc_line_text(int line, wchar_t *out, size_t n)
{
    switch (line) {
    case 0: swprintf(out, n, L"Resolution  %dx%d", buffy_settings_res_width(), buffy_settings_res_height()); break;
    case 1: label_for(E_VSYNC, out, n); break;
    case 2: label_for(E_FULLSCREEN, out, n); break;
    case 3: swprintf(out, n, L"FPS Limit  %d", buffy_settings_fps_limit()); break;
    case 4:
        swprintf(out, n, L"Overlay  %ls", buffy_settings_overlay() ? L"Debug" : buffy_settings_show_fps() ? L"FPS" : L"Off");
        break;
    default: {
        /* the game reads its language as it starts: a change is for the next start */
        static const wchar_t k_fr[] = { 'F', 'r', 'a', 'n', 0xE7, 'a', 'i', 's', 0 };
        static const wchar_t k_es[] = { 'E', 's', 'p', 'a', 0xF1, 'o', 'l', 0 };
        static const wchar_t *const k_names[4] = { L"English", k_fr, L"Deutsch", k_es };
        int i = buffy_settings_language_index();
#if defined(BUFFY_RELEASE_USA)
        swprintf(out, n, L"Language  English (US release)");
#else
        swprintf(out, n, L"Language  %ls%ls", k_names[i], i != buffy_settings_language_running() ? L" (on restart)" : L"");
#endif
        break;
    }
    }
}

/* A press on line `line` (Left / Right / A; the game's pad bits). */
int buffy_pc_line_press(uint32_t btn, int line, uint32_t mask, int left, int any)
{
    static DWORD last;
    wchar_t w[64];
    void buffy_menu_set_text(uint32_t btn, const wchar_t *text);
    if (!any || GetTickCount() - last < 250)
        return 1;
    last = GetTickCount();
    switch (line) {
    case 0: buffy_settings_step_res(left ? -1 : 1); break;
    case 1: buffy_settings_set_vsync(!buffy_settings_vsync()); break;
    case 2: buffy_settings_set_fullscreen((buffy_settings_fullscreen() + (left ? 2 : 1)) % 3); break;
    case 3: {
        /* the next listed limit up (Right / A) or down (Left), wrapping */
        static const int k_fps[] = { 30, 60, 90, 120, 144, 165, 240, 360 };
        int n = (int)(sizeof k_fps / sizeof k_fps[0]), i = 0, cur = buffy_settings_fps_limit();
        while (i < n - 1 && k_fps[i] < cur)
            i++;
        if (left)
            i = k_fps[i] < cur ? i : (i + n - 1) % n;
        else
            i = k_fps[i] > cur ? i : (i + 1) % n;
        buffy_settings_set_fps_limit(k_fps[i]);
        break;
    }
    case 4: {
        /* off -> FPS -> debug panel -> off (Left goes back) */
        int cur = buffy_settings_overlay() ? 2 : buffy_settings_show_fps() ? 1 : 0;
        cur = (cur + (left ? 2 : 1)) % 3;
        buffy_settings_set_overlay(cur == 2);
        buffy_settings_set_show_fps(cur == 1);
        break;
    }
    default:
#if !defined(BUFFY_RELEASE_USA)
        buffy_settings_step_language(left ? -1 : 1);
#endif
        break;
    }
    (void)mask;
    call_cdecl1(XPlaySound_00091780, 0x1A00013Du);
    buffy_pc_line_text(line, w, 64);
    buffy_menu_set_text(btn, w);
    return 1;
}

/* char XHudScriptButton::OnPress(int pad, int, unsigned mask) -- wrapped. */
int buffy_coop_menu_press(uint32_t btn, uint32_t mask);

void XHudScriptButton_OnPress_0004D2E0(void)
{
    uint32_t btn = g_ecx, type = MEM32(btn + 0x64), mask = MEM32(g_esp + 12);
    int e = (int)(type - TYPE_OURS(0));

    if (getenv("BUFFY_MENU_LOG"))
        fprintf(stderr, "[MENU] press: button %08X type %08X mask %08X args %08X %08X\n", btn, type, mask,
                MEM32(g_esp + 4), MEM32(g_esp + 8));
    switch (buffy_coop_menu_press(btn, mask)) {   /* co-op pages */
    case 1:
        g_esp += 4 + 12;                        /* ret 0Ch */
        g_eax = 0;
        return;
    case 2:
        XHudScriptButton_OnPress_0004D2E0_orig();   /* the game's, as the line now is */
        return;
    }
    if (type < TYPE_OURS(0) || e >= E_COUNT) {
        XHudScriptButton_OnPress_0004D2E0_orig();
        return;
    }
    if (e == E_P1CHANGE) {
        /* player 1's Change Character: the pause closes and Character
         * Select opens (buffy_mods.c) */
        if (MEM32(g_esp + 12) & PAD_A)
            buffy_coop_p1_change_pressed(btn);
        g_esp += 4 + 12;
        g_eax = 0;
        return;
    }
    if (e == E_PCSIXTH) {
        /* the PC settings page's sixth line (on the main menu page) */
        int buffy_pc_line_press(uint32_t btn, int line, uint32_t mask, int left, int any);
        uint32_t m = MEM32(g_esp + 12);
        buffy_pc_line_press(btn, 5, m, (m & 0x44u) != 0, (m & (PAD_A | 0x44u | 0x88u)) != 0);
        g_esp += 4 + 12;
        g_eax = 0;
        return;
    }
    if (e == E_PCSET) {
        /* PC Settings: the game opens the line's popup (the Options page),
         * which buffy_mods.c turns into the PC settings page */
        int buffy_pc_page_pending(void);
        if ((MEM32(g_esp + 12) & PAD_A) && !buffy_pc_page_pending()) {
            void buffy_pc_page_opening(void), buffy_pc_page_opened(void);
            buffy_pc_page_opening();
            XHudScriptButton_OnPress_0004D2E0_orig();
            buffy_pc_page_opened();
            return;
        }
        g_esp += 4 + 12;
        g_eax = 0;
        return;
    }
    if (e == E_COOP) {
        /* Co-op: the game opens the line's popup (the Options page), which
         * buffy_mods.c turns into the co-op page */
        if (MEM32(g_esp + 12) & PAD_A) {
            buffy_coop_page_opening();
            XHudScriptButton_OnPress_0004D2E0_orig();
            return;
        }
        g_esp += 4 + 12;
        g_eax = 0;
        return;
    }
    g_esp += 4 + 12;                        /* ret 0Ch */
    press(e, btn, mask);
    /* Returned last: the guest calls above leave their own results in eax.
     * Nonzero means "this line was activated", and the page script then
     * closes the page -- with no page to go back to, the front end restarts. */
    g_eax = 0;
}

/* void XHudScriptButton::Draw(EXMatrix, EXRenderInfo) -- wrapped: keep our
 * animator copies moving with the lines they were copied from. */
int buffy_coop_hide_line(uint32_t btn);
void XHudScriptButton_Draw_00047DC0(void)
{
    uint32_t btn = g_ecx, type = MEM32(btn + 0x64);
    if (buffy_coop_hide_line(btn)) {
        g_esp += 4 + 0x60;                      /* not drawn: ret 60h (EXMatrix, EXRenderInfo) */
        g_eax = 1;
        return;
    }
    int e = (int)(type - TYPE_OURS(0));
    if (type >= TYPE_OURS(0) && e < E_COUNT && MEM32(btn + 0x24) == s_e[e].anim) {
        sync_anim(&s_e[e]);
        if (e == E_COOP || e == E_P1CHANGE) {
            ivory_line_draw(btn, &s_e[e]);
            return;
        }
    }
    if (type == 0x4600007Cu && s_coop_wnd && MEM32(btn + 0x1C) == s_coop_wnd && MEM32(btn + 0x24)) {
        /* the pause page's "Press START to continue", a line lower to make
         * room for Co-op */
        uint32_t a = MEM32(btn + 0x24);
        float dx = s_e[s_last_line].dx, dy = s_e[s_last_line].dy, dz = s_e[s_last_line].dz;
        fset(a + 0xAC, fget(a + 0xAC) + dx); fset(a + 0xB0, fget(a + 0xB0) + dy); fset(a + 0xB4, fget(a + 0xB4) + dz);
        fset(a + 0x9C, fget(a + 0x9C) + dx); fset(a + 0xA0, fget(a + 0xA0) + dy); fset(a + 0xA4, fget(a + 0xA4) + dz);
        XHudScriptButton_Draw_00047DC0_orig();
        fset(a + 0xAC, fget(a + 0xAC) - dx); fset(a + 0xB0, fget(a + 0xB0) - dy); fset(a + 0xB4, fget(a + 0xB4) - dz);
        fset(a + 0x9C, fget(a + 0x9C) - dx); fset(a + 0xA0, fget(a + 0xA0) - dy); fset(a + 0xA4, fget(a + 0xA4) - dz);
        return;
    }
    XHudScriptButton_Draw_00047DC0_orig();
}

#if defined(_WIN32) /* guard */
/* ── debugging: BUFFY_MENU_WATCH=1 puts a hardware write watchpoint on the
 * pressed line's window flags (+0x1A8) and names every function that writes
 * them afterwards. ─────────────────────────────────────────────────────── */
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")

static volatile LONG s_watch_hits;

static LONG CALLBACK watch_veh(EXCEPTION_POINTERS *ep)
{
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_SINGLE_STEP && (ep->ContextRecord->Dr6 & 1)) {
        char buf[sizeof(SYMBOL_INFO) + 256];
        SYMBOL_INFO *sym = (SYMBOL_INFO *)buf;
        DWORD64 disp = 0;
        memset(buf, 0, sizeof buf);
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 255;
        if (SymFromAddr(GetCurrentProcess(), (DWORD64)(uintptr_t)ep->ExceptionRecord->ExceptionAddress, &disp, sym))
            fprintf(stderr, "[WATCH] write by %s+0x%llX, value now %08X\n", sym->Name,
                    (unsigned long long)disp, *(uint32_t *)(uintptr_t)ep->ContextRecord->Dr0);
        ep->ContextRecord->Dr6 = 0;
        if (InterlockedIncrement(&s_watch_hits) > (getenv("BUFFY_WATCH_MAX") ? atoi(getenv("BUFFY_WATCH_MAX")) : 40))
            ep->ContextRecord->Dr7 = 0;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

typedef struct { HANDLE th; uintptr_t addr; } WatchReq;

static DWORD WINAPI watch_arm(LPVOID p)
{
    WatchReq *r = (WatchReq *)p;
    CONTEXT c;
    SuspendThread(r->th);
    memset(&c, 0, sizeof c);
    c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    GetThreadContext(r->th, &c);
    c.Dr0 = r->addr;
    c.Dr7 = 1 | (1u << 16) | (3u << 18);        /* local, write, 4 bytes */
    SetThreadContext(r->th, &c);
    ResumeThread(r->th);
    return 0;
}

void buffy_menu_watch(uint32_t guest_va)
{
    static int armed;
    static WatchReq r;
    HANDLE t;
    if (armed++)
        return;
    SymSetOptions(SYMOPT_DEFERRED_LOADS | SYMOPT_UNDNAME);
    SymInitialize(GetCurrentProcess(), NULL, TRUE);
    AddVectoredExceptionHandler(1, watch_veh);
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &r.th, 0, FALSE,
                    DUPLICATE_SAME_ACCESS);
    r.addr = (uintptr_t)XBOX_PTR(guest_va);
    t = CreateThread(NULL, 0, watch_arm, &r, 0, NULL);
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    fprintf(stderr, "[WATCH] armed on %08X\n", guest_va);
}
#else
void buffy_menu_watch(uint32_t guest_va) { (void)guest_va; }
#endif

/* void XHudScriptWnd::SetScript(uint32_t script, uint32_t file) -- wrapped: the
 * page a script window shows (a script in the given geometry file). The
 * co-op join page backing out is stopped here (buffy_mods.c). */
void XHudScriptWnd_SetScript_000522A0_orig(void);
int  buffy_coop_set_script(uint32_t wnd, uint32_t script);

void XHudScriptWnd_SetScript_000522A0(void)
{
    if (getenv("BUFFY_MENU_LOG"))
        fprintf(stderr, "[MENU] t=%lu window %08X script %08X file %08X\n", GetTickCount() / 100 % 100000, g_ecx,
                MEM32(g_esp + 4), MEM32(g_esp + 8));
    if (buffy_coop_set_script(g_ecx, MEM32(g_esp + 4))) {
        g_esp += 4 + 8;                         /* ret 8 */
        return;
    }
    XHudScriptWnd_SetScript_000522A0_orig();
}

/* EXGeoFile *LoadGeoFile(uint32_t hash, char queue), char DeLoadGeoFile(uint32_t
 * hash, char now) -- wrapped (BUFFY_GEO_LOG: which files come and go). */
void EXGeoFile_LoadGeoFile_000C69C0_orig(void);
void EXGeoFile_DeLoadGeoFile_000C6B50_orig(void);

void EXGeoFile_LoadGeoFile_000C69C0(void)
{
    uint32_t hash = MEM32(g_esp + 4);
    EXGeoFile_LoadGeoFile_000C69C0_orig();
    if (getenv("BUFFY_GEO_LOG"))
        fprintf(stderr, "[GEO] t=%lu load %08X -> %08X (contiguous %u KB)\n", GetTickCount() / 100 % 100000, hash,
                g_eax, xbox_ContiguousAllocatedBytes() / 1024);
}

void EXGeoFile_DeLoadGeoFile_000C6B50(void)
{
    if (getenv("BUFFY_GEO_LOG"))
        fprintf(stderr, "[GEO] t=%lu unload %08X now %u\n", GetTickCount() / 100 % 100000, MEM32(g_esp + 4),
                MEM8(g_esp + 8));
    EXGeoFile_DeLoadGeoFile_000C6B50_orig();
}
