/**
 * How much memory the game is given.
 *
 * The game is 32-bit Xbox code: every pointer it holds is 32 bits, so 4 GB of
 * addresses is all it can ever name. Inside that the kernel stand-in
 * (xboxrecomp/src/kernel/xbox_memory_layout.c) lays out
 *
 *   0x00000000  low memory: the game's code and data, its stack, the heap the
 *               kernel serves (NtAllocateVirtualMemory, pool). May grow to 2 GB.
 *   0x80000000  contiguous memory ("physical" memory: address - 0x80000000 is
 *               the physical address the Xbox's GPU would be given), 2000 MB
 *               of address space, up to the GPU registers at 0xFD000000:
 *                 the arena    MmAllocateContiguousMemory -- the Xbox Direct3D
 *                              library's own memory (its pushbuffer, the
 *                              surfaces and textures it creates)
 *                 above it     the engine's two heaps (below)
 *
 * None of it costs anything until it is used: address space is reserved, and
 * memory is committed as it is handed out -- the engine's heaps a megabyte at
 * a time, as the game first touches each (xbox_ContiguousFault, from main.c's
 * fault handler; on Android the system does the same by itself).
 *
 * The engine (EngineX) never asks how much memory there is. It takes two
 * heaps of fixed size at boot (_initalize_heap_memory, 0x10E390), each one
 * XPhysicalAlloc, and everything it loads lives in them:
 *
 *   "Default Heap"      6 MB, size word at 0x1B7F80: EXAlloc -- objects,
 *                       scripts, fonts, textures made at run time, and the
 *                       caches of decompressed animation frames and face
 *                       normals (EXMemHeap::Cache), which are thrown away
 *                       only when the heap is full
 *   "Large Data Heap"  38 MB, size word at 0x1B7F84: the level's files and
 *                       the vertex buffers made from them
 *
 * So "more memory" is those two words: here they are as large as fits
 * ([Game] HeapMB in buffy_settings.ini or BUFFY_HEAP_MB asks for less, the
 * two heaps together in MB; BUFFY_NO_HEAP_PATCH=1 keeps the console's 6 + 38).
 *
 * WHAT FITS, TODAY: 256 MB OF PHYSICAL ADDRESSES. Both heaps hold what the
 * engine registers with Direct3D (D3DResource_Register, 0x13AF00: vertex
 * buffers, textures, the font, movie frames), and the Xbox Direct3D library
 * keeps a registered resource's address in 28 bits (`and eax, 0x0FFFFFFF` at
 * 0x13AF1D; the same mask on its own pushbuffer and textures at 0x135562,
 * 0x135588, 0x135622, 0x1358D0, 0x139000, 0x13A2A6, 0x13BF09, 0x13C094). A
 * heap above physical 256 MB works until the first vertex buffer in it is
 * locked: the address comes back without its top bits. So while that library
 * is in the build (D3D_28BIT_ADDRESSES), the arena and both heaps share the
 * first 256 MB: 48 MB of arena, 208 MB of heaps (34 + 174) -- against 6 + 38
 * on the console and 6 + 62 in v1.0.3.
 *
 * Without that mask (BUFFY_HEAPS_ABOVE=1 to try it) the heaps go above
 * physical 256 MB instead, the arena gets all of the first 256 MB, and the
 * heaps may be 1744 MB: the address space the window has left. Everything
 * else here is ready for that.
 *
 * EXMemHeap::Init fills a new heap with 0x51 bytes, every byte of it -- which
 * would touch, and so cost, all of a large heap the moment the game starts.
 * The fill is kept, but done as the heap is used: a block's bytes get it when
 * the block is first handed out (the heap's own records when they are made),
 * so the game finds in its memory exactly what it always did, and memory the
 * game never reaches is never touched.
 */
#include "recomp/gen/recomp_types.h"
#include "buffy_settings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

void xbox_SetContigSize(uint32_t bytes);
int  xbox_ContiguousClaim(uint32_t phys, uint32_t size);
int  xbox_ContiguousCommit(uint32_t phys, uint32_t size);
int  xbox_ContiguousFree(uint32_t va);
uint32_t xbox_ContiguousUsedBytes(void);
uint64_t xbox_ContiguousCommittedBytes(void);

/* The Xbox Direct3D library is in the build, and with it the 28-bit physical
 * addresses above. Its replacement sets this to 0. */
#define D3D_28BIT_ADDRESSES 1

#define MB(n)            ((uint32_t)(n) << 20)
#define HEAP_TABLE       0x26EA48u          /* EXMemHeap *[8], by heap number */
#define SIZE_DEFAULT     0x1B7F80u          /* "Default Heap" size */
#define SIZE_LARGE       0x1B7F84u          /* "Large Data Heap" size */
#define CONTIG_VA        0x80000000u
#define WINDOW_MB        2000u              /* the contiguous window (XBOX_CONTIG_WINDOW) */
#define D3D_REACH_MB     256u               /* 28 bits of physical address */
#define ARENA_SHARED_MB  48u                /* the arena, when the heaps share the first 256 MB */
#define RETAIL_MB        44u                /* 6 + 38 */

static uint32_t s_arena_mb, s_heaps_most_mb;        /* the layout chosen (heaps_layout) */
static uint32_t s_given_size[2], s_given_phys[2];   /* the two heaps: default, large */
static int s_given_out[2];

/* Where the heaps go: beside the arena inside Direct3D's reach, or above it. */
static void heaps_layout(void)
{
    int above = !D3D_28BIT_ADDRESSES;
    const char *e = getenv("BUFFY_HEAPS_ABOVE");
    if (e)
        above = e[0] == '1';
    if (getenv("BUFFY_NO_HEAP_PATCH"))
        above = 1;                      /* (the console's heaps come out of the arena itself) */
    s_arena_mb = above ? D3D_REACH_MB : ARENA_SHARED_MB;
    s_heaps_most_mb = (above ? WINDOW_MB : D3D_REACH_MB) - s_arena_mb;
}

/* The two heaps together, in MB. */
static uint32_t heaps_wanted_mb(void)
{
    const char *e = getenv("BUFFY_HEAP_MB"), *ini = buffy_settings_path();
    uint32_t mb = e ? (uint32_t)strtoul(e, NULL, 10) : 0;
    if (!mb && ini && ini[0])
        mb = GetPrivateProfileIntA("Game", "HeapMB", 0, ini);
    if (!mb) {
        /* Automatic: all there is room for, up to an eighth of the machine's
         * memory (a sixteenth on a phone, where the system closes the largest
         * program first) -- which only matters once the heaps can be above
         * Direct3D's reach; inside it, it is the 208 MB on any machine. */
        MEMORYSTATUSEX ms;
        uint32_t ram_mb = 8192;
        ms.dwLength = sizeof ms;
        if (GlobalMemoryStatusEx(&ms) && ms.ullTotalPhys)
            ram_mb = (uint32_t)(ms.ullTotalPhys >> 20);
#if defined(BUFFY_ANDROID)
        mb = ram_mb / 16;
        if (mb < 256) mb = 256;
        if (mb > 512) mb = 512;
#else
        mb = ram_mb / 8;
        if (mb < 256) mb = 256;
        if (mb > 1536) mb = 1536;
#endif
    }
    if (mb < RETAIL_MB) mb = RETAIL_MB;
    if (mb > s_heaps_most_mb) mb = s_heaps_most_mb;
    return mb;
}

/* Before the memory layout: the arena's size. */
void buffy_memory_early(void)
{
    heaps_layout();
    xbox_SetContigSize(MB(s_arena_mb));
}

/* After it (the game's data is loaded, nothing has run): the heap sizes. */
void buffy_memory_patch(void)
{
    uint32_t mb, def_mb, large_mb;

    if (getenv("BUFFY_NO_HEAP_PATCH")) {
        fprintf(stderr, "[MEMORY] heaps as on the console: default %u MB, large data %u MB\n",
                MEM32(SIZE_DEFAULT) >> 20, MEM32(SIZE_LARGE) >> 20);
        return;
    }
    /* A sixth for the default heap, as on the console (6 of 44). Claimed,
     * not committed: only address space so far. */
    for (mb = heaps_wanted_mb(); mb >= RETAIL_MB; mb /= 2) {
        def_mb = mb / 6 < 6 ? 6 : mb / 6;
        large_mb = mb - def_mb;
        if (!xbox_ContiguousClaim(MB(s_arena_mb), MB(def_mb)))
            continue;
        if (xbox_ContiguousClaim(MB(s_arena_mb) + MB(def_mb), MB(large_mb))) {
            s_given_phys[0] = MB(s_arena_mb);
            s_given_size[0] = MB(def_mb);
            s_given_phys[1] = MB(s_arena_mb) + MB(def_mb);
            s_given_size[1] = MB(large_mb);
            fprintf(stderr, "[MEMORY] default heap %u MB -> %u MB, large data heap %u MB -> %u MB"
                    " (at 0x%08X; the most there is room for is %u MB)\n",
                    MEM32(SIZE_DEFAULT) >> 20, def_mb, MEM32(SIZE_LARGE) >> 20, large_mb,
                    CONTIG_VA + s_given_phys[0], s_heaps_most_mb);
            MEM32(SIZE_DEFAULT) = s_given_size[0];
            MEM32(SIZE_LARGE) = s_given_size[1];
            return;
        }
        xbox_ContiguousFree(CONTIG_VA + MB(s_arena_mb));
    }
    fprintf(stderr, "[MEMORY] no address space for larger heaps: as on the console\n");
}

/* void *XPhysicalAlloc(size, physical address or -1, alignment, protect) --
 * wrapped: the two heaps are where buffy_memory_patch put them. */
void XPhysicalAlloc_0012A2AC_orig(void);
void XPhysicalAlloc_0012A2AC(void)
{
    uint32_t size = MEM32(g_esp + 4);
    int i;
    for (i = 0; i < 2 && MEM32(g_esp + 8) == 0xFFFFFFFFu; i++) {
        if (s_given_size[i] && size == s_given_size[i] && !s_given_out[i]) {
            s_given_out[i] = 1;
            g_eax = CONTIG_VA + s_given_phys[i];
            g_esp += 4 + 16;                             /* ret 16 */
            return;
        }
    }
    XPhysicalAlloc_0012A2AC_orig();
}

/* ── EXMemHeap: the 0x51 fill, as the heap is used ──────────────────────────
 *
 * A heap is blocks end to end: a 0x20-byte record (EXMem: +0 / +4 list links,
 * +8 the block before, +0x14 size, +0x18 cache time, +0x1A flags -- 2 free,
 * +0x1B heap number) and then that many bytes. `fresh` is what of the heap
 * still holds nothing: no record, and no block ever handed out over it. */
#define FRESH_MAX 512
typedef struct {
    uint32_t base, size;
    int n;
    struct { uint32_t lo, hi; } fresh[FRESH_MAX];        /* sorted, apart */
} Heap;
static Heap s_heap[8];

static void fill51(uint32_t va, uint32_t bytes)
{
    if (va >= CONTIG_VA)
        xbox_ContiguousCommit(va - CONTIG_VA, bytes);    /* (else each megabyte faults its way in) */
    memset((void *)XBOX_PTR(va), 0x51, bytes);
}

/* [lo, hi) is in use from now on: `fill` gives it the bytes Init would have. */
static void fresh_take(Heap *h, uint32_t lo, uint32_t hi, int fill)
{
    int i;
    for (i = 0; i < h->n; i++) {
        uint32_t a = h->fresh[i].lo, b = h->fresh[i].hi;
        if (b <= lo)
            continue;
        if (a >= hi)
            break;
        if (fill)
            fill51(a > lo ? a : lo, (b < hi ? b : hi) - (a > lo ? a : lo));
        if (a < lo && b > hi) {                          /* out of the middle */
            if (h->n == FRESH_MAX) {                     /* no room to note the rest: use it up */
                fill51(hi, b - hi);
                h->fresh[i].hi = lo;
            } else {
                memmove(&h->fresh[i + 2], &h->fresh[i + 1], (size_t)(h->n - i - 1) * sizeof h->fresh[0]);
                h->fresh[i].hi = lo;
                h->fresh[i + 1].lo = hi;
                h->fresh[i + 1].hi = b;
                h->n++;
            }
            return;
        }
        if (a < lo) {
            h->fresh[i].hi = lo;
        } else if (b > hi) {
            h->fresh[i].lo = hi;
        } else {
            memmove(&h->fresh[i], &h->fresh[i + 1], (size_t)(h->n - i - 1) * sizeof h->fresh[0]);
            h->n--;
            i--;
        }
    }
}

static int is_fresh(const Heap *h, uint32_t va)
{
    int i;
    for (i = 0; i < h->n; i++)
        if (va >= h->fresh[i].lo && va < h->fresh[i].hi)
            return 1;
    return 0;
}

static Heap *heap_of(uint32_t self)
{
    Heap *h = &s_heap[MEM32(self + 0x40) & 7];
    return h->size ? h : NULL;
}

/* The block `b` has just been handed out (AllocBlock) or grown (Realloc).
 * `made` : its record is one the call may have made, in fresh memory. */
static void heap_touch(uint32_t self, uint32_t b, int made)
{
    Heap *h = heap_of(self);
    uint32_t size, next;

    if (!h || b < h->base || b >= h->base + h->size)
        return;
    size = MEM32(b + 0x14);
    if (made && is_fresh(h, b)) {
        /* A record the split made for this block: it wrote +8, +0x14 and
         * +0x1A; the rest is still what Init left. */
        fresh_take(h, b, b + 0x20, 0);
        MEM32(b + 0) = 0x51515151u;
        MEM32(b + 4) = 0x51515151u;
        MEM32(b + 0xC) = 0x51515151u;
        MEM32(b + 0x10) = 0x51515151u;
        MEM16(b + 0x18) = 0x5151u;
        MEM8(b + 0x1B) = 0x51u;
        MEM32(b + 0x1C) = 0x51515151u;
    }
    fresh_take(h, b + 0x20, b + 0x20 + size, 1);
    next = b + 0x20 + size;
    if (next + 0x20 <= h->base + h->size && is_fresh(h, next)) {
        /* The record of what was left over, free and on the free list: the
         * split wrote +0, +4, +8, +0x14 and +0x1A. */
        fresh_take(h, next, next + 0x20, 0);
        MEM32(next + 0xC) = 0x51515151u;
        MEM32(next + 0x10) = 0x51515151u;
        MEM16(next + 0x18) = 0x5151u;
        MEM8(next + 0x1B) = 0x51u;
        MEM32(next + 0x1C) = 0x51515151u;
    }
}

/* void EXMemHeap::Init(void *mem, uint size, int number, const char *name)
 * -- 0xBC640, replaced: the same heap, without writing 0x51 over all of it. */
void EXMemHeap_Init_000BC640(void)
{
    uint32_t self = g_ecx, mem = MEM32(g_esp + 4), size = MEM32(g_esp + 8);
    uint32_t number = MEM32(g_esp + 12), name = MEM32(g_esp + 16);
    uint32_t first = (mem + 0x1Fu) & ~0x1Fu, bytes = (size - 0x61u) & ~0x1Fu, last = first + 0x20 + bytes;
    uint32_t k;
    Heap *h = &s_heap[number & 7];

    /* the fill: under the two records, and the odd bytes around them */
    fill51(mem, first + 0x20 - mem);
    fill51(last, mem + size - last);
    h->base = mem;
    h->size = size;
    h->n = 1;
    h->fresh[0].lo = first + 0x20;
    h->fresh[0].hi = last;

    MEM32(self + 0x40) = number;
    MEM32(self + 0x44) = size;
    MEM32(self + 0x48) = name;
    MEM32(self + 0) = first;
    MEM32(self + 0x4C) = mem;
    for (k = 0x10; k < 0x40; k += 4)
        MEM32(self + k) = 0;
    MEM32(HEAP_TABLE + number * 4) = self;

    /* one free block, the whole heap... */
    MEM32(first + 4) = 0;
    MEM32(first + 0xC) = 0;
    MEM32(first + 0x10) = 0;
    MEM16(first + 0x18) = 0;
    MEM8(first + 0x1B) = 0;
    MEM32(first + 0) = self + 0x10;                      /* on the free list */
    MEM8(first + 0x1A) = 2;
    MEM32(first + 0x14) = bytes;
    MEM32(self + 0x10) = 0;
    MEM32(self + 0x14) = first;
    MEM32(self + 4) = last;
    MEM32(first + 8) = first;
    /* ...and the record that ends it */
    MEM32(last + 4) = 0;
    MEM32(last + 0xC) = 0;
    MEM32(last + 0x10) = 0;
    MEM32(last + 0x14) = 0;
    MEM16(last + 0x18) = 0;
    MEM8(last + 0x1B) = 0;
    MEM32(last + 8) = first;
    MEM8(last + 0x1A) = 5;
    MEM32(last + 0) = first;                             /* EXDListItem::Add(first, last) */
    MEM32(first + 4) = last;
    MEM32(self + 8) = first;
    MEM32(self + 0xC) = last;

    g_eax = last;
    g_ecx = last;
    g_edx = last;
    g_esp += 4 + 16;                                     /* ret 16 */
}

/* EXMem *EXMemHeap::AllocBlock(uint size, uint align, EXMalign how) -- 0xBCB70 */
void EXMemHeap_AllocBlock_000BCB70_orig(void);
void EXMemHeap_AllocBlock_000BCB70(void)
{
    uint32_t self = g_ecx;
    EXMemHeap_AllocBlock_000BCB70_orig();
    if (g_eax)
        heap_touch(self, g_eax, 1);
}

/* void *EXMemHeap::Realloc(void *p, uint size) -- 0xBCE80: may grow in place. */
void EXMemHeap_Realloc_000BCE80_orig(void);
void EXMemHeap_Realloc_000BCE80(void)
{
    uint32_t self = g_ecx;
    EXMemHeap_Realloc_000BCE80_orig();
    if (g_eax)
        heap_touch(self, g_eax - 0x20, 0);
}

/* ── what is in use (BUFFY_MEMSTATS, the bug report) ──────────────────────── */
void buffy_memory_report(FILE *out)
{
    int i, k;
    fprintf(out, "[MEMORY] contiguous: %u MB in use of the %u MB arena, %u MB committed in the window\n",
            xbox_ContiguousUsedBytes() >> 20, s_arena_mb, (unsigned)(xbox_ContiguousCommittedBytes() >> 20));
    for (i = 0; i < 8; i++) {
        const Heap *h = &s_heap[i];
        uint32_t self = MEM32(HEAP_TABLE + i * 4), b, end, used = 0, freeb = 0, blocks = 0, untouched = 0;
        if (!h->size || !self)
            continue;
        for (k = 0; k < h->n; k++)
            untouched += h->fresh[k].hi - h->fresh[k].lo;
        end = MEM32(self + 4);
        for (b = MEM32(self + 0); b && b < end && blocks < 2000000u; b += 0x20 + MEM32(b + 0x14), blocks++) {
            if (MEM8(b + 0x1A) & 2)
                freeb += MEM32(b + 0x14);
            else
                used += MEM32(b + 0x14);
        }
        fprintf(out, "[MEMORY] heap %d \"%s\": %u MB, %.1f MB in use (%u blocks), %.1f MB free, %.1f MB never touched\n",
                i, (const char *)XBOX_PTR(MEM32(self + 0x48)), h->size >> 20, used / 1048576.0, blocks,
                freeb / 1048576.0, untouched / 1048576.0);
    }
}

/* Once a frame, on the game thread: with BUFFY_MEMSTATS, the report every 10 s. */
void buffy_memory_frame(void)
{
    static int on = -1;
    static DWORD last;
    DWORD now;
    if (on < 0)
        on = getenv("BUFFY_MEMSTATS") != NULL;
    if (!on)
        return;
    now = GetTickCount();
    if (now - last < 10000)
        return;
    last = now;
    buffy_memory_report(stderr);
}
