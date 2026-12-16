/**
 * Xbox Memory Layout Implementation
 *
 * Maps the XBE data sections to their expected virtual addresses on Windows.
 * This is critical for the recompiled code which references globals by
 * absolute address (e.g., mov eax, [0x004D532C]).
 *
 * Implementation:
 * 1. VirtualAlloc a contiguous region at XBOX_BASE_ADDRESS
 * 2. Copy .rdata and initialized .data from the XBE
 * 3. Zero-fill the BSS region
 * 4. Set memory protection (read-only for .rdata)
 */

#include "xbox_memory_layout.h"
#include "kernel.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#if !defined(_WIN32)
#include <unistd.h>   /* _exit */
#else
#include <timeapi.h>  /* timeBeginPeriod */
#include <dbghelp.h>  /* watchdog: host RIP -> generated function name */
#include <tlhelp32.h> /* watchdog: sample every thread */
#if defined(_MSC_VER)
#pragma comment(lib, "dbghelp.lib")
#endif
#endif

/* XBE header field offsets (per xboxdevwiki.net/Xbe) */
#define XBE_MAGIC_OFFSET        0x0000
#define XBE_BASE_ADDR_OFFSET    0x0104
#define XBE_HEADER_SIZE_OFFSET  0x0108
#define XBE_SECTION_COUNT_OFFSET 0x011C
#define XBE_SECTION_HEADERS_OFFSET 0x0120
#define XBE_TLS_ADDR_OFFSET     0x012C

/* XBE section header layout (56 bytes each) */
#define SECTHDR_FLAGS       0x00
#define SECTHDR_VA          0x04
#define SECTHDR_VSIZE       0x08
#define SECTHDR_RAW_OFFSET  0x0C
#define SECTHDR_RAW_SIZE    0x10
#define SECTHDR_NAME_ADDR   0x14
#define SECTHDR_SIZE        56

static void *g_memory_base = NULL;
static size_t g_memory_size = 0;
static ptrdiff_t g_memory_offset = 0;  /* actual_base - XBOX_BASE_ADDRESS */

/* Actual mapped RAM for this run; see the header. Default retail 64 MB. */
size_t g_xbox_total_ram = XBOX_TOTAL_RAM;
size_t g_xbox_map_size = 0;   /* 0 = same as RAM */

void xbox_SetTotalRam(size_t bytes)
{
    g_xbox_total_ram = bytes;
}


uint32_t g_xbox_contig_size = 64u * 1024u * 1024u;

void xbox_SetContigSize(uint32_t bytes)
{
    g_xbox_contig_size = bytes;
}

void xbox_SetMapSize(size_t bytes)
{
    g_xbox_map_size = bytes;
}


/* The guest's address space is one reservation the host places: guest address
 * 0 at its start, up to the GPU registers at 0xFD000000. Reserving costs
 * nothing; memory is committed inside it as the guest is given it --
 *
 *   0x00000000  low memory: the image, the stack, the kernel's heap. The
 *               first g_xbox_total_ram bytes are there from the start, and
 *               xbox_HeapAlloc commits more as it grows, up to XBOX_LOW_LIMIT.
 *   0x80000000  the contiguous window (below): committed a megabyte at a
 *               time as MmAllocateContiguousMemory hands it out.
 *
 * There are no aliases: the console's RAM mirrors (the 64 MB bus wrap) and
 * the GPU's tiled view at 0xF0000000 were second views of the same pages,
 * which is why this used to be a file mapping. */
static void *g_reserve_base = NULL;

/* Contiguous / physical memory window (see MemoryLayoutInit).
 * XBOX_CONTIG_BASE / XBOX_CONTIG_SIZE / XBOX_CONTIG_WINDOW come from
 * kernel.h - the bridges need the same numbers. */
static void *g_contig_memory = NULL;

#define XMEM_CHUNK_SHIFT 20                                  /* commit granule: 1 MB */
#define XMEM_CHUNK       (1u << XMEM_CHUNK_SHIFT)
static uint8_t g_contig_committed[XBOX_CONTIG_WINDOW >> XMEM_CHUNK_SHIFT];
static uint64_t g_contig_committed_bytes;

/* One lock for the allocators below. They were unlocked while only the game
 * thread allocated; a free list is less forgiving than a bump pointer. */
static volatile LONG g_xmem_lock;
static void xmem_lock(void)
{
    while (InterlockedExchange(&g_xmem_lock, 1))
        Sleep(0);
}
static void xmem_unlock(void)
{
    InterlockedExchange(&g_xmem_lock, 0);
}

/* Commit physical [lo, hi) of the contiguous window. Memory committed for
 * the first time is zero already; `zero` clears the part that was there
 * before (a reused block). Returns 0 when the host has no memory to give. */
/* Give back the whole megabytes inside physical [lo, hi). */
static void contig_decommit(uint32_t lo, uint32_t hi)
{
    uint32_t c;

    for (c = (lo + XMEM_CHUNK - 1) >> XMEM_CHUNK_SHIFT; c < (hi >> XMEM_CHUNK_SHIFT); c++) {
        if (g_contig_committed[c] == 1
                && VirtualFree((char *)g_contig_memory + (c << XMEM_CHUNK_SHIFT), XMEM_CHUNK, MEM_DECOMMIT)) {
            g_contig_committed[c] = 3;               /* was in use: not known to be zero */
            g_contig_committed_bytes -= XMEM_CHUNK;
        }
    }
}

static int contig_commit(uint32_t lo, uint32_t hi, int zero)
{
    uint32_t c, first = lo >> XMEM_CHUNK_SHIFT;

    if (!g_contig_memory || hi < lo || hi > XBOX_CONTIG_WINDOW)
        return 0;
    for (c = first; c < ((hi + XMEM_CHUNK - 1) >> XMEM_CHUNK_SHIFT); c++) {
        uint32_t c_lo = c << XMEM_CHUNK_SHIFT, c_hi = c_lo + XMEM_CHUNK;
        if (g_contig_committed[c] != 1) {
            int was_used = g_contig_committed[c] == 3;
            if (!VirtualAlloc((char *)g_contig_memory + c_lo, XMEM_CHUNK, MEM_COMMIT, PAGE_READWRITE)) {
                /* None of it, then: what this call committed goes back. (A
                 * megabyte that was there before holds someone's memory.) */
                while (c-- > first)
                    if (g_contig_committed[c] == 2) {
                        VirtualFree((char *)g_contig_memory + (c << XMEM_CHUNK_SHIFT), XMEM_CHUNK, MEM_DECOMMIT);
                        g_contig_committed[c] = 0;
                        g_contig_committed_bytes -= XMEM_CHUNK;
                    }
                return 0;
            }
            g_contig_committed[c] = 2;                   /* by this call */
            if (was_used)                                /* (a host whose decommit keeps the bytes) */
                memset((char *)g_contig_memory + c_lo, 0, XMEM_CHUNK);
            g_contig_committed_bytes += XMEM_CHUNK;
        } else if (zero) {
            uint32_t a = lo > c_lo ? lo : c_lo, b = hi < c_hi ? hi : c_hi;
            memset((char *)g_contig_memory + a, 0, b - a);
        }
    }
    for (c = first; c < ((hi + XMEM_CHUNK - 1) >> XMEM_CHUNK_SHIFT); c++)
        g_contig_committed[c] = 1;
    return 1;
}

static void contig_arena_init(void);

/* Low memory beyond what is committed, for a heap that has grown past it. */
static int low_commit(uint32_t upto)
{
    size_t want = ((size_t)upto + XMEM_CHUNK - 1) & ~(size_t)(XMEM_CHUNK - 1);

    if (want <= g_memory_size)
        return 1;
    if (!g_reserve_base || want > XBOX_LOW_LIMIT)
        return 0;
    if (!VirtualAlloc((char *)g_reserve_base + g_memory_size, want - g_memory_size, MEM_COMMIT, PAGE_READWRITE))
        return 0;
    g_memory_size = want;
    return 1;
}

/* May `bytes` at guest address `va` be read? For host code following a
 * pointer it found in guest memory: reserved address space that was never
 * committed faults like any bad pointer. */
int xbox_GuestReadable(uint32_t va, uint32_t bytes)
{
    uint64_t end = (uint64_t)va + bytes;

    if (!g_memory_base || va < XBOX_TIB_MAIN)
        return 0;
    if (end <= g_memory_size)
        return 1;
    if (va >= XBOX_CONTIG_BASE && end <= (uint64_t)XBOX_CONTIG_BASE + XBOX_CONTIG_WINDOW && g_contig_memory) {
        uint32_t c, lo = va - XBOX_CONTIG_BASE, hi = (uint32_t)(end - XBOX_CONTIG_BASE);
        for (c = lo >> XMEM_CHUNK_SHIFT; c <= ((hi - 1) >> XMEM_CHUNK_SHIFT); c++)
            if (g_contig_committed[c] != 1)
                return 0;
        return 1;
    }
    return 0;
}

/* NV2A GPU register aperture (see MemoryLayoutInit). Backed as plain RAM so
 * that D3D8 code linked into the title can poke it without faulting. */
#define XBOX_NV2A_BASE 0xFD000000u
#define XBOX_NV2A_SIZE (16u * 1024u * 1024u)
static void *g_nv2a_memory = NULL;
static int s_nv2a_trace_log;

/* How much guest address space is mapped.
 *
 * For anything that dereferences an address it read out of guest memory --
 * a descriptor pointer a device model follows, say. Those are attacker-ish
 * input in the only sense that matters here: the title can leave one
 * uninitialised, and 0xCCCCCCCC dereferenced is a crash in the runtime
 * rather than a fault the title would have taken. */
size_t xbox_GetMappedSize(void)
{
    return g_memory_size;
}

static HANDLE g_nv2a_ack_thread = NULL;
/* Set when the pushbuffer puller (nv2a_pb_scan.c) runs: it owns DMA_GET and
 * executes the stream, so the service thread only answers handshakes. */
static int g_pb_fifo_owned;
/* Set by kernel_bridge.c while it delivers a PGRAPH interrupt. */
volatile LONG g_nv2a_irq_hold;
extern volatile uint32_t g_pb_idle_put;   /* nv2a_pb_scan.c */
static volatile LONG g_nv2a_ack_stop = 0;

/*
 * NV2A busy-bit acknowledgement.
 *
 * D3D8 talks to the GPU through set-a-bit / wait-for-hardware-to-clear-it
 * handshakes. Against plain RAM the bit is set and nothing ever clears it, so
 * the title spins forever. Halo hangs in the push-buffer kick at 0x001EF930:
 *
 *     mov  [eax+0x100410], edx     ; set 0x10000
 *   L: test [eax+0x100410], 0x10000
 *     jne  L                       ; wait for the GPU
 *
 * Clearing those bits from a thread is not a hack around the handshake, it is
 * the handshake: on hardware the GPU clears them asynchronously, which is
 * exactly what this does. Work that would have been submitted is being done by
 * the D3D11 layer instead, so acknowledging immediately is honest.
 *
 * Only registers listed here are touched. Blanket-zeroing the aperture would
 * also wipe registers holding real state.
 *
 * ponytail: table-driven, extend as more handshakes turn up. A spin on a bit
 * that is not listed still hangs -- run the title and the watchdog sample will
 * name the register.
 */
static const struct { uint32_t offset; uint32_t busy_mask; } NV2A_ACK[] = {
    { 0x100410, 0x00010000u },  /* PFB flush kick, Halo 0x001EF930 */

    /* Interrupt status registers. These are write-1-to-clear on hardware, so
     * an ISR "clearing" one writes the pending bit back -- against plain RAM
     * that sets it instead, the interrupt stays pending forever, and the
     * service routine re-enters until the stack is gone. Halo dies exactly
     * that way: CMiniport::ServiceGrInterrupt writes 0x1000 to PGRAPH_INTR to
     * acknowledge, reads it back still pending, and recurses into a native
     * stack overflow.
     *
     * Holding them at zero is correct rather than convenient: nothing here
     * ever raises a GPU interrupt, so "none pending" is the truth. */
    { 0x000100, 0xFFFFFFFFu },  /* PMC_INTR_0    */
    { 0x001100, 0xFFFFFFFFu },  /* PBUS_INTR_0   */
    { 0x002100, 0xFFFFFFFFu },  /* PFIFO_INTR_0  */
    /* PGRAPH_INTR (0x400100) is not held here: it is write-1-to-clear, see
     * nv2a_w1c_veh. Zeroing it behind the ISR's back hid real interrupts. */
    /* PCRTC_INTR_0 (0x600100) is write-1-to-clear too: nv2a_w1c_veh. */
    /* PGRAPH_STATUS: nothing here is ever busy. D3D's ServiceGrInterrupt
     * spins on it reading non-zero before handling a context switch. */
    { 0x400700, 0xFFFFFFFFu },  /* PGRAPH_STATUS */
};

/*
 * Bits that must always read as SET. The mirror image of the table above:
 * where an interrupt-pending bit is false because nothing raises interrupts,
 * a queue-empty bit is true because nothing is queued.
 *
 * Halo's CMiniport::TilingUpdateIdle spins until the PFIFO caches report
 * empty (0x001F5CD1). Zeroed RAM says "not empty" forever, so tile setup
 * during CDevice::InitializeFrameBuffers never completes.
 *
 * Note 0x003220 is deliberately absent -- that one exits on the bit being
 * CLEAR, which zeroed memory already gives.
 */
static const struct { uint32_t offset; uint32_t idle_mask; } NV2A_IDLE[] = {
    { 0x002400, 0x00000010u },  /* PFIFO_RUNOUT_STATUS  LOW_MARK (empty) */
    { 0x003214, 0x00000010u },  /* PFIFO_CACHE1_STATUS  LOW_MARK (empty) */
};

/*
 * PFIFO channel DMA pointers. Software writes DMA_PUT and spins until the GPU
 * advances DMA_GET to match -- "you have consumed everything I submitted".
 * Halo's wait is at 0x001F3948:
 *
 *   L: call BusyLoop
 *      ecx = [[dev+0x2304] + 0x44]   ; DMA_GET
 *      edx = [dev]                   ; DMA_PUT
 *      test (edx ^ ecx), 0xfffffff
 *      jne L
 *
 * [dev+0x2304] is 0xFD800000, so the channel's USER area sits at aperture
 * offset 0x800000 and the two pointers are at +0x40 / +0x44. Copying PUT to
 * GET is the acknowledgement; the commands are not executed from the push
 * buffer here -- the D3D11 layer draws -- so reporting them consumed is the
 * truthful answer.
 *
 * This was written once, removed, and restored. It was removed because
 * [dev+0x2304] read as 0x0080F7FF, i.e. no register to acknowledge -- but that
 * garbage was a downstream symptom of ordinal 47 having no stdcall arg size,
 * which walked esp 8 bytes off and made D3D initialise the DMA channel with
 * `this` = 1. With that fixed the pointer is correct and so is this.
 */
#define NV2A_USER_DMA_PUT 0x800040u
#define NV2A_USER_DMA_GET 0x800044u

/*
 * The same channel's pointers on the PFIFO side of the aperture.
 *
 * The USER area above is the window software writes through; PFIFO holds the
 * engine's own copy, and D3D reads it back on the path where the USER pointer
 * is not usable. The title's channel context switch saves and restores all
 * four of these as one block (DDS9 0x002FE2xx), which is what identifies them:
 *
 *   0x3240 CACHE1_DMA_PUT          0x3248 CACHE1_REF
 *   0x3244 CACHE1_DMA_GET          0x324C CACHE1_DMA_SUBROUTINE
 *
 * DMA_SUBROUTINE matters because it is not a flag: bits 31:1 are the offset
 * the engine returns to when a pushbuffer subroutine ends, and bit 0 says
 * whether one is running. DDS9's free-space calculation (sub_002F6CC0) reads
 * the USER GET first and falls back to this register's return offset when
 * that lands outside the ring -- i.e. "the GPU is off in a subroutine, so ask
 * where it will come back to". Zeroed RAM answers 0 to both, which is below
 * the ring base, and the free-space subtraction then goes negative and is
 * clamped to zero. The reserve wants 0x2000 bytes, gets 0, and spins.
 *
 * Not acknowledged here, only reported. DDS9 reads the USER pair and never
 * reaches the fallback, so every value in this block is zero for the one
 * title that was traced -- mirroring PUT to GET would be a guess dressed as
 * a handshake. The watchdog prints them so the next title to spin here is
 * diagnosed from data instead.
 */
#define NV2A_PFIFO_DMA_PUT        0x003240u
#define NV2A_PFIFO_DMA_GET        0x003244u
#define NV2A_PFIFO_REF            0x003248u
#define NV2A_PFIFO_DMA_SUBROUTINE 0x00324Cu

/*
 * GPU completion fences the title waits on in guest memory rather than in the
 * aperture. See xbox_Nv2aMirrorFence in the header for why this is the same
 * acknowledgement the NV2A_ACK table makes, and why the address has to be
 * followed through the device struct instead of being a constant.
 */
#define XBOX_MAX_FENCE_MIRRORS 4

static struct {
    uint32_t device_ptr_va;
    uint32_t put_off;
    uint32_t get_ptr_off;
} g_fence_mirrors[XBOX_MAX_FENCE_MIRRORS];
static int g_fence_mirror_count = 0;

int xbox_Nv2aMirrorFence(uint32_t device_ptr_va,
                         uint32_t put_off, uint32_t get_ptr_off)
{
    if (g_fence_mirror_count >= XBOX_MAX_FENCE_MIRRORS)
        return -1;
    g_fence_mirrors[g_fence_mirror_count].device_ptr_va = device_ptr_va;
    g_fence_mirrors[g_fence_mirror_count].put_off = put_off;
    g_fence_mirrors[g_fence_mirror_count].get_ptr_off = get_ptr_off;
    g_fence_mirror_count++;
    fprintf(stderr, "  NV2A fence mirror: device at 0x%08X,"
            " PUT +0x%X -> *(GET +0x%X)\n",
            device_ptr_va, put_off, get_ptr_off);
    return 0;
}
/* A guest address is usable only once the window is mapped and it lands
 * inside it; the chain is followed fresh every poll because the title may not
 * have built it yet. */
static int fence_readable(uint32_t va, uint32_t bytes)
{
    /* Page zero is unmapped, so the bound is the first mapped page rather than
     * just "not null": the device pointer is zero until the title creates the
     * device, and this thread polls from before that. Rejecting only 0 let
     * dev + get_ptr_off through as 0x34 and faulted on the very first tick. */
    if (g_memory_base == NULL || va < XBOX_FS_BASE)
        return 0;
    return xbox_GuestReadable(va, bytes);
}

/*
 * Two counters inside the device, one of which the GPU owns.
 *
 * D3D's swap throttle is a pair: the title bumps "frames submitted" itself and
 * waits for "frames completed", which on hardware only the GPU moves. The Xbox
 * dashboard's is exactly that, at guest 0x000AF121 --
 *
 *     eax = [esi+0x2518]        ; completed
 *     ecx = [esi+0x2B60]        ; submitted
 *     ecx = ecx - eax
 *     if (ecx < 2) proceed      ; else spin on a 400-iteration delay loop
 *
 * -- and with nothing moving completed it spins there forever once two frames
 * are outstanding. That delay loop was 99.8 million of the dashboard's calls,
 * against 35 thousand for the next function down.
 *
 * This differs from xbox_Nv2aFrameCounter, which advances a counter on a 60 Hz
 * clock, in the way that matters for this pair: a free-running counter can
 * pass submitted, and then submitted - completed underflows to about four
 * billion, which is >= 2, and the spin never ends again. Mirroring cannot do
 * that, because completed is only ever whatever submitted already is.
 *
 * It is also simply true here. The pushbuffer is executed at submit, so by the
 * time the title asks whether the frame is finished, it is.
 */
#define XBOX_MAX_COUNTER_MIRRORS 4

static struct {
    uint32_t device_ptr_va;
    uint32_t src_off, dst_off;
} g_counter_mirrors[XBOX_MAX_COUNTER_MIRRORS];
static int g_counter_mirror_count = 0;

int xbox_Nv2aMirrorCounter(uint32_t device_ptr_va,
                           uint32_t src_off, uint32_t dst_off)
{
    if (g_counter_mirror_count >= XBOX_MAX_COUNTER_MIRRORS)
        return -1;
    g_counter_mirrors[g_counter_mirror_count].device_ptr_va = device_ptr_va;
    g_counter_mirrors[g_counter_mirror_count].src_off = src_off;
    g_counter_mirrors[g_counter_mirror_count].dst_off = dst_off;
    g_counter_mirror_count++;
    fprintf(stderr, "  NV2A counter mirror: device at 0x%08X,"
            " +0x%X -> +0x%X\n", device_ptr_va, src_off, dst_off);
    return 0;
}

static void counter_mirrors_tick(void)
{
    for (int i = 0; i < g_counter_mirror_count; i++) {
        uint32_t dev;

        if (!fence_readable(g_counter_mirrors[i].device_ptr_va, 4))
            continue;
        dev = *(volatile uint32_t *)((uintptr_t)g_counter_mirrors[i].device_ptr_va
                                     + g_memory_offset);
        if (!fence_readable(dev + g_counter_mirrors[i].src_off, 4)
                || !fence_readable(dev + g_counter_mirrors[i].dst_off, 4))
            continue;
        {
            volatile uint32_t *dst =
                (volatile uint32_t *)((uintptr_t)(dev + g_counter_mirrors[i].dst_off)
                                      + g_memory_offset);
            uint32_t src =
                *(volatile uint32_t *)((uintptr_t)(dev + g_counter_mirrors[i].src_off)
                                       + g_memory_offset);
            if (*dst != src)
                *dst = src;
        }
    }
}

/*
 * Frame counters the title polls to pace itself.
 *
 * D3D keeps a swap count inside the device and bumps it once per presented
 * frame; a title that wants to wait a frame reads it and spins until it moves.
 * Wreckless does exactly that at guest 0x000DC5E0 -- "loop while the counter
 * has advanced by less than 2" -- so a counter that never moves is not a
 * dropped frame, it is a hang with a full asset load behind it.
 *
 * Nothing here presents, so nothing would ever move it. Advancing it on a
 * clock is what makes the wait terminate, and 60 Hz is the rate the title
 * expects the display to run at. Followed through the device pointer for the
 * same reason the fence is: the device is allocated at runtime.
 */
#define XBOX_MAX_FRAME_COUNTERS 4
#define XBOX_FRAME_PERIOD_MS    16      /* ~60 Hz */

static struct {
    uint32_t device_ptr_va;
    uint32_t counter_off;
} g_frame_counters[XBOX_MAX_FRAME_COUNTERS];
static int   g_frame_counter_count = 0;
static DWORD g_frame_counter_last_ms = 0;

int xbox_Nv2aFrameCounter(uint32_t device_ptr_va, uint32_t counter_off)
{
    if (g_frame_counter_count >= XBOX_MAX_FRAME_COUNTERS)
        return -1;
    g_frame_counters[g_frame_counter_count].device_ptr_va = device_ptr_va;
    g_frame_counters[g_frame_counter_count].counter_off   = counter_off;
    g_frame_counter_count++;
    fprintf(stderr, "  Frame counter: device at 0x%08X, count +0x%X @ %d Hz\n",
            device_ptr_va, counter_off, 1000 / XBOX_FRAME_PERIOD_MS);
    return 0;
}

/* A real swap happened: advance every registered counter, and remember when.
 *
 * The timer below exists for a title nothing presents for. Once the
 * pushbuffer executor is actually running flips, the timer is the wrong
 * clock and an actively harmful one: Half-Life 2's loader paces its intro on
 * this count, so a 62 Hz timer against an executor managing a fraction of a
 * frame per second ran the video forward in virtual time far faster than it
 * could be drawn. Only every few hundredth frame was ever presented, each one
 * sampled part way through its own decode -- which looks exactly like a
 * stalling, blocky video rather than a clock running away.
 */
static DWORD g_frame_counter_flip_ms;

void xbox_Nv2aFrameCounterFlip(void)
{
    int i;

    g_frame_counter_flip_ms = GetTickCount();
    if (!g_frame_counter_flip_ms)
        g_frame_counter_flip_ms = 1;          /* 0 means "never" */
    for (i = 0; i < g_frame_counter_count; i++) {
        uint32_t dev;

        if (!fence_readable(g_frame_counters[i].device_ptr_va, 4))
            continue;
        dev = *(volatile uint32_t *)((uintptr_t)g_frame_counters[i].device_ptr_va
                                     + g_memory_offset);
        if (!fence_readable(dev + g_frame_counters[i].counter_off, 4))
            continue;
        *(volatile uint32_t *)((uintptr_t)(dev + g_frame_counters[i].counter_off)
                               + g_memory_offset) += 1;
    }
}

static void frame_counters_tick(void)
{
    DWORD now = GetTickCount();
    int i;

    if (!g_frame_counter_count)
        return;
    if (g_frame_counter_last_ms
            && (now - g_frame_counter_last_ms) < XBOX_FRAME_PERIOD_MS)
        return;
    /* Something is presenting: let it drive the count instead. Two seconds,
     * because the executor's flips are not evenly spaced and a title that
     * genuinely stops presenting still has to be got moving again. */
    if (g_frame_counter_flip_ms && (now - g_frame_counter_flip_ms) < 2000) {
        g_frame_counter_last_ms = now;
        return;
    }
    g_frame_counter_last_ms = now;

    for (i = 0; i < g_frame_counter_count; i++) {
        uint32_t dev;

        if (!fence_readable(g_frame_counters[i].device_ptr_va, 4))
            continue;
        dev = *(volatile uint32_t *)((uintptr_t)g_frame_counters[i].device_ptr_va
                                     + g_memory_offset);
        if (!fence_readable(dev + g_frame_counters[i].counter_off, 4))
            continue;
        *(volatile uint32_t *)((uintptr_t)(dev + g_frame_counters[i].counter_off)
                               + g_memory_offset) += 1;
    }
}

static void fence_mirrors_tick(void)
{
    for (int i = 0; i < g_fence_mirror_count; i++) {
        uint32_t dev, get_ptr;

        if (!fence_readable(g_fence_mirrors[i].device_ptr_va, 4))
            continue;
        dev = *(volatile uint32_t *)((uintptr_t)g_fence_mirrors[i].device_ptr_va
                                     + g_memory_offset);
        if (!fence_readable(dev + g_fence_mirrors[i].get_ptr_off, 4)
                || !fence_readable(dev + g_fence_mirrors[i].put_off, 4))
            continue;
        get_ptr = *(volatile uint32_t *)((uintptr_t)(dev + g_fence_mirrors[i].get_ptr_off)
                                         + g_memory_offset);
        if (!fence_readable(get_ptr, 4))
            continue;
        {
            volatile uint32_t *fence =
                (volatile uint32_t *)((uintptr_t)get_ptr + g_memory_offset);
            uint32_t put =
                *(volatile uint32_t *)((uintptr_t)(dev + g_fence_mirrors[i].put_off)
                                       + g_memory_offset);
            if (*fence != put)
                *fence = put;
        }
    }
}

static int s_nv2a_trace = 0;

/* The display framebuffer, as reported by AvSetDisplayMode. Checksummed once a
 * second so a run can answer the only question that matters before building a
 * presenter: is the guest putting pixels anywhere at all, and do they change
 * from frame to frame. */
static uint32_t s_fb_va, s_fb_pitch, s_fb_height = 480;

void xbox_SetDisplayFramebuffer(uint32_t fb_va, uint32_t pitch)
{
    s_fb_va = fb_va;
    s_fb_pitch = pitch;
}

/* Where the title last said its framebuffer is, for anything that wants to read
 * guest pixels directly. There was only a setter, so every such reader carried
 * its own hardcoded address instead -- and a title that moves its framebuffer
 * (which is most of them, once it owns one) left that constant pointing at
 * uninitialised memory. A dump taken there is not empty, it is noise, which
 * reads as "the title drew garbage" rather than "you read the wrong page".
 *
 * This is the resolved address, not the physical one AvSetDisplayMode states:
 * the caller resolves before storing, because a physical framebuffer address
 * read directly lands in the loaded image. Getting that wrong is the same bug
 * twice over -- once in the probe below, once in a caller of this. */
uint32_t xbox_GetDisplayFramebuffer(uint32_t *pitch)
{
    if (pitch)
        *pitch = s_fb_pitch;
    return s_fb_va;
}

static void framebuffer_probe_tick(void)
{
    static DWORD last_ms;
    static uint32_t last_sum;
    DWORD now = GetTickCount();
    uint32_t sum = 0, nonzero = 0, i, n;
    const uint32_t *p;

    if (!s_nv2a_trace || !s_fb_va || !s_fb_pitch)
        return;
    if (last_ms && (now - last_ms) < 1000)
        return;
    last_ms = now;
    if ((size_t)s_fb_va + s_fb_pitch * s_fb_height > g_memory_size)
        return;
    p = (const uint32_t *)((uintptr_t)s_fb_va + g_memory_offset);
    n = (s_fb_pitch * s_fb_height) / 4;
    for (i = 0; i < n; i++) {
        sum = sum * 33u + p[i];
        if (p[i]) nonzero++;
    }
    fprintf(stderr, "  [FB] 0x%08X sum=%08X nonzero=%u/%u %s\n",
            s_fb_va, sum, nonzero, n,
            sum != last_sum ? "CHANGED" : "same");
    last_sum = sum;
    fflush(stderr);
}

/* ── when the GPU threads may sleep ───────────────────────────────────────
 *
 * The pushbuffer puller (nv2a_pb_scan.c) and the register thread below
 * answer handshakes the title spins on: KickOff sets a flush bit and loops
 * until it clears, IsBusy is polled in loops. Both threads used to spin
 * forever (SwitchToThread / Sleep(0)) so the answer came at once -- two whole
 * CPU cores, all the time, for a 60 fps game.
 *
 * Now they spin only while the GPU is "hot": the title is inside one of those
 * waits (xbox_gpu_hurry, called by the title's wrappers around them), or
 * there was GPU work in the last 2 ms (xbox_gpu_poke). Otherwise each sleeps
 * on its own event with a 1 ms timeout, and a wait starting rings both.
 * RECOMP_GPU_SPIN=1 keeps the old always-spinning behaviour. */
static volatile LONG g_gpu_hurry;
static volatile LONGLONG g_gpu_hot_until;
/* The native renderer draws (xbox_gpu_set_native): the pushbuffer is only
 * read for its handshakes, and new work always arrives through a KickOff,
 * which rings the puller's bell -- so it sleeps between batches instead of
 * staying hot for 2 ms after each. */
volatile int g_gpu_native;
static HANDLE g_gpu_bell[2];
static LONGLONG g_qpc_2ms;
static int g_gpu_spin = -1;

static void gpu_idle_init(void)
{
    LARGE_INTEGER f;
    if (g_gpu_spin >= 0)
        return;
    QueryPerformanceFrequency(&f);
    g_qpc_2ms = f.QuadPart / 500;
    g_gpu_bell[0] = CreateEventA(NULL, FALSE, FALSE, NULL);
    g_gpu_bell[1] = CreateEventA(NULL, FALSE, FALSE, NULL);
    g_gpu_spin = getenv("RECOMP_GPU_SPIN") != NULL;
}

void xbox_gpu_set_native(int on)
{
    extern HANDLE g_pb_fifo_thread;
    /* RECOMP_PB_FULL=1: walk and execute everything as before (A/B tests) */
    g_gpu_native = on != 0 && !getenv("RECOMP_PB_FULL");
    /* Native: the pushbuffer threads only answer the title's handshakes and
     * sleep otherwise, but the game thread spins in KickOff until they have
     * -- on a busy PC (a video encode on every core) waiting for Windows to
     * run them cost the game thread a quarter of its time. Above normal, they
     * run as soon as they are woken. */
    if (g_gpu_native) {
        if (g_pb_fifo_thread)
            SetThreadPriority(g_pb_fifo_thread, THREAD_PRIORITY_ABOVE_NORMAL);
        if (g_nv2a_ack_thread)
            SetThreadPriority(g_nv2a_ack_thread, THREAD_PRIORITY_ABOVE_NORMAL);
    }
}

/* GPU work just happened: stay responsive for the next 2 ms. */
void xbox_gpu_poke(void)
{
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    g_gpu_hot_until = now.QuadPart + g_qpc_2ms;
}

/* The title enters (+1) or leaves (-1) a wait on the GPU. */
void xbox_gpu_hurry(int delta)
{
    gpu_idle_init();
    if (delta > 0) {
        InterlockedIncrement(&g_gpu_hurry);
        SetEvent(g_gpu_bell[0]);
        SetEvent(g_gpu_bell[1]);
    } else {
        InterlockedDecrement(&g_gpu_hurry);
        xbox_gpu_poke();
    }
}

/* Called by an idle GPU thread (`which` 0 puller, 1 register thread). */
void xbox_gpu_idle(int which)
{
    LARGE_INTEGER now;
    gpu_idle_init();
    QueryPerformanceCounter(&now);
    /* The puller also stays hot for 2 ms after work (more is usually coming);
     * the register thread only matters to a title that is waiting. */
    if (g_gpu_spin || g_gpu_hurry > 0 || (which == 0 && !g_gpu_native && now.QuadPart < g_gpu_hot_until)) {
        SwitchToThread();
        return;
    }
    WaitForSingleObject(g_gpu_bell[which], 1);
}

static DWORD WINAPI nv2a_ack_thread(LPVOID param)
{
    volatile uint32_t *regs = (volatile uint32_t *)param;
    fprintf(stderr, "  [THREAD] %lu: GPU register thread\n", GetCurrentThreadId());
    while (!InterlockedCompareExchange(&g_nv2a_ack_stop, 0, 0)) {
        for (size_t i = 0; i < sizeof(NV2A_ACK) / sizeof(NV2A_ACK[0]); i++) {
            volatile uint32_t *r =
                (volatile uint32_t *)((char *)regs + NV2A_ACK[i].offset);
            /* An interrupt being delivered must stay visible to the ISR. */
            if (g_nv2a_irq_hold && (NV2A_ACK[i].offset == 0x000100
                                    || NV2A_ACK[i].offset == 0x400100))
                continue;
            /* D3D's flush handshake (KickOff, FlushWCCache): with the puller
             * executing the stream, "flushed" means drained up to PUT. Held
             * back until then, so D3D never gets hundreds of fences ahead of
             * the GPU (it only tracks 64). A 1 s valve prevents a deadlock.
             */
            if (NV2A_ACK[i].offset == 0x100410 && g_pb_fifo_owned && (*r & NV2A_ACK[i].busy_mask)) {
                static DWORD held_since;
                uint32_t cur_put = *(volatile uint32_t *)((char *)regs + NV2A_USER_DMA_PUT) & 0x0FFFFFFFu;
                if (g_pb_idle_put != cur_put) {
                    if (!held_since) held_since = GetTickCount();
                    if (GetTickCount() - held_since < 1000)
                        continue;
                }
                held_since = 0;
            }
            if (*r & NV2A_ACK[i].busy_mask) {
                *r &= ~NV2A_ACK[i].busy_mask;
            }
        }
        for (size_t i = 0; i < sizeof(NV2A_IDLE) / sizeof(NV2A_IDLE[0]); i++) {
            volatile uint32_t *r =
                (volatile uint32_t *)((char *)regs + NV2A_IDLE[i].offset);
            if ((*r & NV2A_IDLE[i].idle_mask) != NV2A_IDLE[i].idle_mask) {
                *r |= NV2A_IDLE[i].idle_mask;
            }
        }
        {
            volatile uint32_t *put =
                (volatile uint32_t *)((char *)regs + NV2A_USER_DMA_PUT);
            volatile uint32_t *get =
                (volatile uint32_t *)((char *)regs + NV2A_USER_DMA_GET);
            if (!g_pb_fifo_owned && *get != *put) {
                *get = *put;
            }
        }
        fence_mirrors_tick();
        counter_mirrors_tick();
        frame_counters_tick();
        framebuffer_probe_tick();

        /* Which framebuffer the display would be scanning out.
         *
         * PCRTC_START holds the address the CRTC reads pixels from, so
         * whatever the title last set there is the frame it believes is on
         * screen. Nothing here scans out, so this is the one place that says
         * whether the guest is producing an image at all -- and where it is.
         * Gated, because it is a bring-up question, not a runtime one. */
        /* Not gated on the trace flag: nv2a_pb_scan is what drives the
         * executor, and it already returns unless RECOMP_PB_SCAN or
         * RECOMP_PB_EXEC asked for it. Gating the call as well meant
         * RECOMP_PB_EXEC on its own did nothing at all, and the executor
         * only ran when someone happened to also be tracing. */
        {
            /* Is the title submitting GPU work at all? PUT is where the
             * title's pushbuffer writer has got to; if it never moves, nothing
             * is being drawn and the missing piece is upstream of the GPU. */
            static DWORD  last_put_ms;
            static uint32_t last_put;
            DWORD now_ms = GetTickCount();
            uint32_t put = *(volatile uint32_t *)((char *)regs + NV2A_USER_DMA_PUT);
            if (put != last_put || (now_ms - last_put_ms) > 2000) {
                /* Survey the segment the title just submitted, once. */
                {
                    extern void nv2a_pb_scan(uint32_t, uint32_t);
                    extern void nv2a_pb_scan_report(void);
                    static DWORD last_report;

                    /* DMA_PUT holds a PHYSICAL address -- Xbox D3D writes
                     * `VA & 0x0FFFFFFF` and reads the GPU's position back as
                     * `GET | 0x80000000`. nv2a_pb_scan reads guest VAs, so
                     * handing it the raw register value pointed it at low
                     * memory: for the Xbox Dashboard, whose pushbuffer is at
                     * 0x80001000, PUT reads 0x1000 and the survey walked the
                     * fake TIB. It reported a plausible-looking inventory of
                     * nothing, which is worse than reporting none -- the
                     * conclusion drawn was "the title submits no methods"
                     * while it was submitting them the whole time.
                     *
                     * The contiguous window IS the physical-address view, so
                     * OR-ing its base is the documented round trip, not a
                     * guess. */
                    if (!g_pb_fifo_owned && last_put && put > last_put)
                        nv2a_pb_scan(XBOX_CONTIG_BASE | (last_put & 0x0FFFFFFFu),
                                     XBOX_CONTIG_BASE | (put      & 0x0FFFFFFFu));
                    /* Periodic, because what the title submits at init is not
                     * what it submits once it is drawing a menu, and the
                     * question the survey answers is about the latter. */
                    if (s_nv2a_trace && now_ms - last_report > 10000) {
                        last_report = now_ms;
                        nv2a_pb_scan_report();
                    }
                }
                last_put = put; last_put_ms = now_ms;
                /* GET as well as PUT. A title that stops submitting has either
                 * finished or is spinning on the GPU catching up, and only GET
                 * tells those apart -- D3D waits for GET to reach PUT before it
                 * reuses the buffer, so GET stuck behind PUT is the shape of a
                 * pushbuffer-full hang. Also show the same pair as the Xbox
                 * Dashboard reads them: its D3D holds a register-block pointer
                 * in its device struct rather than assuming 0xFD800000, and
                 * mirroring the wrong block leaves it spinning on a GET that
                 * never moves. */
                if (s_nv2a_trace_log) {
                    uint32_t g = *(volatile uint32_t *)
                                 ((char *)regs + NV2A_USER_DMA_GET);
                    fprintf(stderr, "  [NV2A] DMA_PUT = 0x%08X  DMA_GET = "
                            "0x%08X%s\n", put, g,
                            g == put ? "" : "  (GPU behind)");
                }
                fflush(stderr);
            }
        }
        if (s_nv2a_trace) {
            static uint32_t last_start = 0xFFFFFFFFu;
            uint32_t start = *(volatile uint32_t *)((char *)regs + 0x600800);
            if (start != last_start) {
                last_start = start;
                fprintf(stderr, "  [NV2A] PCRTC_START = 0x%08X\n", start);
                fflush(stderr);
            }
        }

        /* Advance KeTickCount. It was written once at init and left frozen,
         * which silently breaks every timeout that polls it: Halo's DHCP setup
         * waits on a tick deadline that never arrives and spins forever bringing
         * up XNet. A live clock is also just the truth -- KeTickCount ticks on
         * hardware whether or not anyone is asleep. GetTickCount() shares the
         * millisecond unit, so the rate matches. */
        *(volatile uint32_t *)((uintptr_t)(XBOX_KERNEL_DATA_BASE + KDATA_TICK_COUNT)
                               + g_memory_offset) = GetTickCount();

        xbox_gpu_idle(1);  /* spins only while the title waits on the GPU */
    }
    return 0;
}

/* PGRAPH_INTR is write-1-to-clear.
 *
 * D3D's interrupt path acknowledges by writing the pending bits back, and its
 * DPC (CMiniport::Dpc) loops for as long as ServiceGrInterrupt reports
 * PGRAPH_INTR non-zero. Against plain memory the acknowledgement stores the
 * bits again, so the first delivered software-method interrupt never ends.
 *
 * The page holding it (0xFD400000, the PGRAPH register block) is kept
 * read-only. A write faults, is single-stepped with the page writable, and if
 * it touched PGRAPH_INTR the register becomes `old & ~written` -- with the
 * PGRAPH bit dropped from PMC_INTR_0 once nothing is pending, as the hardware
 * derives it. Reads cost nothing; D3D writes this page only from its interrupt
 * path. Other offsets in the page are stored as written. */
#define NV2A_PGRAPH_PAGE   0x400000u
#define NV2A_PGRAPH_INTR   0x400100u
static RECOMP_TLS int      t_w1c_step;       /* 1 = stepping, 2 = stepping a write to INTR */
static RECOMP_TLS uint32_t t_w1c_old;

static void nv2a_pgraph_protect(DWORD prot)
{
    DWORD old;
    VirtualProtect((char *)g_nv2a_memory + NV2A_PGRAPH_PAGE, 0x1000, prot, &old);
}

/* Raw store for the runtime's own interrupt delivery (kernel_bridge.c): the
 * GPU raising a bit is not a software write and must not be W1C'd. */
void xbox_Nv2aPgraphIntrSet(uint32_t value)
{
    if (!g_nv2a_memory)
        return;
    nv2a_pgraph_protect(PAGE_READWRITE);
    *(volatile uint32_t *)((char *)g_nv2a_memory + NV2A_PGRAPH_INTR) = value;
    nv2a_pgraph_protect(PAGE_READONLY);
}

/* Both W1C interrupt-status registers D3D acknowledges: PGRAPH_INTR (the
 * software-method path) and PCRTC_INTR_0 (vblank). Each page's register sits
 * at +0x100, and each block has its own PMC_INTR_0 summary bit. */
static const struct { uint32_t page; uint32_t pmc_bit; } NV2A_W1C[] = {
    { 0x400000u, 1u << 12 },   /* PGRAPH */
    { 0x600000u, 1u << 24 },   /* PCRTC  */
};
static RECOMP_TLS int t_w1c_page;

static void nv2a_w1c_protect(int i, DWORD prot)
{
    DWORD old;
    VirtualProtect((char *)g_nv2a_memory + NV2A_W1C[i].page, 0x1000, prot, &old);
}

static LONG CALLBACK nv2a_w1c_veh(PEXCEPTION_POINTERS ep)
{
#if defined(_WIN32) /* guard */
    PEXCEPTION_RECORD er = ep->ExceptionRecord;
    int i;

    if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION
            && er->ExceptionInformation[0] == 1) {
        char *a = (char *)er->ExceptionInformation[1];
        for (i = 0; i < (int)(sizeof NV2A_W1C / sizeof NV2A_W1C[0]); i++) {
            char *page = (char *)g_nv2a_memory + NV2A_W1C[i].page;
            if (a < page || a >= page + 0x1000)
                continue;
            t_w1c_old = *(volatile uint32_t *)(page + 0x100);
            t_w1c_step = (a >= page + 0x100 && a < page + 0x104) ? 2 : 1;
            t_w1c_page = i;
            nv2a_w1c_protect(i, PAGE_READWRITE);
            ep->ContextRecord->EFlags |= 0x100;      /* trap after one instruction */
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (er->ExceptionCode == EXCEPTION_SINGLE_STEP && t_w1c_step) {
        i = t_w1c_page;
        if (t_w1c_step == 2) {
            char *page = (char *)g_nv2a_memory + NV2A_W1C[i].page;
            volatile uint32_t *intr = (volatile uint32_t *)(page + 0x100);
            volatile uint32_t *pmc  = (volatile uint32_t *)((char *)g_nv2a_memory + 0x100);
            *intr = t_w1c_old & ~*intr;
            if (!*intr)
                *pmc &= ~NV2A_W1C[i].pmc_bit;
        }
        t_w1c_step = 0;
        nv2a_w1c_protect(i, PAGE_READONLY);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
#else
    (void)ep;
    return EXCEPTION_CONTINUE_SEARCH;
#endif
}

/* Raw store to PCRTC_INTR_0 for the runtime's own vblank delivery. */
void xbox_Nv2aPcrtcIntrSet(uint32_t value)
{
    if (!g_nv2a_memory)
        return;
    nv2a_w1c_protect(1, PAGE_READWRITE);
    *(volatile uint32_t *)((char *)g_nv2a_memory + 0x600100u) = value;
    nv2a_w1c_protect(1, PAGE_READONLY);
}

static void xbox_Nv2aAckStart(void)
{
    extern int nv2a_pb_fifo_start(void *nv2a_regs);
    const char *ack = getenv("RECOMP_NV2A_ACK"), *exec = getenv("RECOMP_PB_EXEC");
    size_t i;

    /* RECOMP_NV2A_ACK=0 with RECOMP_PB_EXEC=0 (unset): no GPU is emulated.
     * For a title whose D3D runs without one (D3D__NullHardware), which
     * never waits on it: no register thread, no pushbuffer thread, no
     * write-1-to-clear trap. The registers say once what stays true with
     * no GPU work ever queued -- nothing busy, nothing pending, queues empty
     * (D3D's tile setup at init waits on exactly these). */
#ifndef XBOXRECOMP_NO_GPU_EMULATION
    if (ack && ack[0] == '0' && !(exec && exec[0] != '0'))
#else
    (void)ack; (void)exec;                /* built without GPU emulation */
#endif
    {
        if (g_nv2a_memory) {
            for (i = 0; i < sizeof(NV2A_ACK) / sizeof(NV2A_ACK[0]); i++)
                *(volatile uint32_t *)((char *)g_nv2a_memory + NV2A_ACK[i].offset) &= ~NV2A_ACK[i].busy_mask;
            for (i = 0; i < sizeof(NV2A_IDLE) / sizeof(NV2A_IDLE[0]); i++)
                *(volatile uint32_t *)((char *)g_nv2a_memory + NV2A_IDLE[i].offset) |= NV2A_IDLE[i].idle_mask;
        }
        fprintf(stderr, "  NV2A: no GPU emulated (registers idle)\n");
        return;
    }
#ifndef XBOXRECOMP_NO_GPU_EMULATION
    if (g_nv2a_memory) {
        AddVectoredExceptionHandler(1, nv2a_w1c_veh);
        nv2a_pgraph_protect(PAGE_READONLY);
        nv2a_w1c_protect(1, PAGE_READONLY);
    }
    g_nv2a_ack_stop = 0;
    g_pb_fifo_owned = nv2a_pb_fifo_start(g_nv2a_memory);
    g_nv2a_ack_thread = ack && ack[0] == '0' ? NULL
        : CreateThread(NULL, 0, nv2a_ack_thread, g_nv2a_memory, 0, NULL);
    if (g_nv2a_ack_thread) {
        fprintf(stderr, "  NV2A busy-bit ack: %zu register(s) acknowledged\n",
                sizeof(NV2A_ACK) / sizeof(NV2A_ACK[0]));
    }
#endif
}

/* Separate allocation for Xbox kernel address space (0x80010000+).
 * Some RenderWare code reads the kernel PE header to detect features. */
static void *g_kernel_memory = NULL;

/* Global offset accessible by recompiled code (via recomp_types.h) */
ptrdiff_t g_xbox_mem_offset = 0;

/* Bounds of the title's executable sections, from its own XBE section table.
 *
 * RECOMP_ICALL uses these to decide whether an indirect-call target is code
 * before dispatching it. This used to be a hardcoded "0x00400000..0xFE000000 is
 * not code" test, which is true for Burnout 3 -- its .text ends at 0x002CC200,
 * so everything above 0x400000 really is data -- and false for any title with
 * more code than that. Half-Life 2's .text runs to 0x005F4A6C, so the constant
 * silently discarded every indirect call into the top two thirds of the game,
 * including the one that enters its main. No log, no crash: eax = 0 and carry
 * on, which looks exactly like a function that returned early.
 *
 * Zero until the layout is initialised, which the macro treats as "allow" so
 * nothing breaks before the title is loaded. */
uint32_t g_xbox_image_lo = 0;
uint32_t g_xbox_image_hi = 0;
uint32_t g_xbox_code_lo = 0;
uint32_t g_xbox_code_hi = 0;

/* Global registers for recompiled code (via recomp_types.h) */
/* Each guest thread's TIB. The first thread uses the one the loader built;
 * a spawned thread gets its own from xbox_AllocThreadTib(). */
RECOMP_TLS uint32_t g_fs_base = XBOX_TIB_MAIN;

/* The shape of the TLS block the loader built, so a new thread can be
 * given one just like it: where the initialised image data starts, how
 * big the block is, and how big the per-thread structure slot 0 points
 * at is. Zero total means the image had no TLS directory. */
static uint32_t g_tls_template_va, g_tls_total, g_tls_thread_size = 64;

RECOMP_TLS uint32_t g_eax = 0, g_ecx = 0, g_edx = 0, g_esp = 0;
RECOMP_TLS uint32_t g_ebx = 0, g_esi = 0, g_edi = 0;

#ifdef RECOMP_ABI_CHECK
/* Report a lifted function that returned without restoring ebx/esi/edi.
 *
 * Those are callee-saved on x86, and the recompiler keeps them in globals, so
 * a function whose epilogue was never lifted corrupts its caller rather than
 * itself -- an error with no crash and no message, just less work silently
 * done. Ranked by hit count so the routine breaking a hot loop stands out from
 * the one-offs; -DRECOMP_ABI_CHECK only, since it costs three compares on
 * every indirect call.
 */
extern volatile uint32_t g_icall_trace[16];
extern volatile uint32_t g_icall_trace_idx;

void recomp_abi_violation_log(uint32_t va, uint32_t ebx0, uint32_t esi0,
                              uint32_t edi0, uint32_t esp0)
{
    enum { SLOTS = 32 };
    static uint32_t seen[SLOTS];
    static uint64_t hits[SLOTS];
    static int count;
    int i;

    for (i = 0; i < count; i++)
        if (seen[i] == va)
            break;
    if (i == count) {
        if (count == SLOTS)
            return;
        seen[count] = va;
        hits[count] = 0;
        count++;
        fprintf(stderr, "[ABI] sub_%08X:%s%s%s%s\n"
                        "      ebx %08X->%08X esi %08X->%08X"
                        " edi %08X->%08X esp %08X->%08X\n",
                va,
                g_ebx != ebx0 ? " ebx" : "",
                g_esi != esi0 ? " esi" : "",
                g_edi != edi0 ? " edi" : "",
                g_esp < esp0 + 4 ? " esp(epilogue never ran)" : "",
                ebx0, g_ebx, esi0, g_esi, edi0, g_edi, esp0, g_esp);
        /* esp coming back too HIGH means some callee popped arguments that
         * were never pushed -- a convention mismatch the one-sided invariant
         * above cannot see. The most recent indirect targets are the usual
         * suspects, so name them. */
        {
            int t;
            fprintf(stderr, "      esp delta %+d, recent icall targets:",
                    (int)(g_esp - esp0));
            for (t = 4; t >= 1; t--)
                fprintf(stderr, " %08X",
                        g_icall_trace[(g_icall_trace_idx - t) & 15]);
            fputc('\n', stderr);
        }
        fflush(stderr);
    }
    hits[i]++;
}
#endif

/* SEH frame pointer bridge (see recomp_types.h for explanation) */
RECOMP_TLS uint32_t g_seh_ebp = 0;
RECOMP_TLS double g_fp_stack[8];
RECOMP_TLS int g_fp_top = 0;
/* x87 control and status. The reset default masks every exception and
 * rounds to nearest, which is what the CRT expects before _control87. */
RECOMP_TLS uint16_t g_fp_control_word = 0x037Fu;
RECOMP_TLS int g_fp_cmp = 0;
RECOMP_TLS uint16_t g_fp_cc = 0x4000;

/* Defined below, with the other guest registers. */
extern RECOMP_TLS uint32_t g_ebp;
extern RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_ebx, g_esi, g_edi;

/* ---- non-local jumps ---------------------------------------------------
 *
 * The native half of the guest's setjmp/longjmp. See recomp_types.h for why a
 * guest-only longjmp is not enough; in short, the recompiled frames are C
 * frames and something has to unwind them.
 *
 * Keyed by guest buffer address, per thread. Buffers nest, so jumping to an
 * outer one discards every inner entry -- those frames are gone.
 */
#define RECOMP_JMPBUF_SLOTS 32

typedef struct {
    uint32_t buf_va;
    jmp_buf  native;
} recomp_jmp_slot;

static RECOMP_TLS recomp_jmp_slot s_jmp[RECOMP_JMPBUF_SLOTS];
static RECOMP_TLS int             s_jmp_used;

jmp_buf *recomp_setjmp_slot(uint32_t buf_va)
{
    int i;

    for (i = 0; i < s_jmp_used; i++)
        if (s_jmp[i].buf_va == buf_va)
            return &s_jmp[i].native;      /* the same buffer, re-armed */
    if (s_jmp_used >= RECOMP_JMPBUF_SLOTS)
        s_jmp_used = RECOMP_JMPBUF_SLOTS - 1;   /* keep the deepest */
    s_jmp[s_jmp_used].buf_va = buf_va;
    return &s_jmp[s_jmp_used++].native;
}

int recomp_guest_longjmp(uint32_t buf_va, uint32_t value)
{
    const uint8_t *mem = (const uint8_t *)g_memory_offset;
    int i;

    for (i = s_jmp_used - 1; i >= 0; i--) {
        if (s_jmp[i].buf_va != buf_va)
            continue;

        /* The callee-saved registers and the stack, exactly as the CRT's
         * longjmp restores them: esp is the setjmp-time esp plus the return
         * address that setjmp's own ret would have popped. */
        g_ebx = *(const uint32_t *)(mem + buf_va + 0x04);
        g_edi = *(const uint32_t *)(mem + buf_va + 0x08);
        g_esi = *(const uint32_t *)(mem + buf_va + 0x0C);
        g_esp = *(const uint32_t *)(mem + buf_va + 0x10) + 4;

        /* ebp is a C local in every translated function, and a local modified
         * after setjmp is indeterminate once longjmp lands. Hand the resumed
         * frame its saved value back through the globals it already reads. */
        g_seh_ebp = *(const uint32_t *)(mem + buf_va + 0x00);
        g_ebp     = g_seh_ebp;

        s_jmp_used = i + 1;   /* the inner buffers died with their frames */
        longjmp(s_jmp[i].native, value ? (int)value : 1);
    }
    return 0;
}

/* Watchdog: dump the guest call stack if the title stops making progress.
 *
 * A hang gives nothing to work from -- no crash, no last log line, no native
 * stack that means anything, because the guest frames live in guest memory and
 * the native one only shows whichever translated function is spinning. Sampling
 * the guest stack from a second thread is the one view that says where the
 * title actually is. Same GS format the crash handler uses, so tools/
 * stackwalk.py reads either.
 *
 * Off unless RECOMP_WATCHDOG_SECS is set, so it costs a getenv in normal runs.
 */
/* Defined below, after the watchdog. */
extern volatile uint32_t g_icall_trace[16];
extern volatile uint32_t g_icall_trace_idx;
extern volatile uint64_t g_icall_count;

static uint32_t *s_watchdog_esp;
/* The other guest registers are thread-local too, so the watchdog has to be
 * handed the guest thread's copies rather than reading its own -- which are
 * always zero, and read as "every register is null" at exactly the moment the
 * registers are the thing being asked about. */
static uint32_t *s_watchdog_regs[6];
static unsigned  s_watchdog_secs;
static HANDLE    s_watchdog_thread;

/* Can RECOMP_PEEK dereference this guest address?
 *
 * It used to accept only the first 64 MB, which reads as "RAM" but is not the
 * question -- every window this file maps is mapped at va + g_memory_offset,
 * so the register apertures are just as dereferenceable as RAM is. Rejecting
 * them silently printed nothing for an address that was perfectly readable,
 * and a hang spinning on a GPU register is exactly the case where the value
 * that matters lives at 0xFD......  Peeking one is how the busy-wait in
 * DDS9's pushbuffer reserve was pinned to a DMA pointer rather than a flag.
 *
 * Every window is checked against its own pointer, because they are mapped
 * independently and any of them can be absent for this run. The 4 is the
 * width of the read below: an address one or two bytes short of the end is
 * inside the window and still faults. */
static int peek_readable(uint32_t va)
{
    if (g_nv2a_memory && va >= XBOX_NV2A_BASE && (uint64_t)va + 4 <= (uint64_t)XBOX_NV2A_BASE + XBOX_NV2A_SIZE)
        return 1;
    return xbox_GuestReadable(va, 4);
}

/* Print the RECOMP_PEEK globals. Shared, because the two moments worth
 * sampling are a hang and an early exit, and only the first had it: a title
 * whose main() returns during init never reaches the watchdog, so the one
 * question that mattered -- which of its init calls failed -- was the one the
 * tooling could not answer. Silent unless RECOMP_PEEK is set. */
void xbox_PeekSample(const char *label)
{
    const uint8_t *mem = (const uint8_t *)g_memory_offset;
    const char *spec = getenv("RECOMP_PEEK");
    char buf[256], *q, *end;

    if (!spec || !*spec || g_memory_base == NULL)
        return;
    strncpy(buf, spec, sizeof buf - 1);
    buf[sizeof buf - 1] = 0;
    fprintf(stderr, "  %s:", label ? label : "peek");
    for (q = buf; *q; ) {
        unsigned long va = strtoul(q, &end, 0);
        if (end == q)
            break;
        if (peek_readable((uint32_t)va))
            fprintf(stderr, " [%08lX]=%08X", va,
                    *(const uint32_t *)(mem + va));
        else
            fprintf(stderr, " [%08lX]=??", va);
        q = (*end == ',') ? end + 1 : end;
    }
    fprintf(stderr, "\n");
    fflush(stderr);
}

/* Where the guest thread is, and every other thread: the watchdog's report,
 * shared by the timed watchdog (RECOMP_WATCHDOG_SECS, which then exits) and
 * the hang monitor (which does not). */
static void watchdog_report(FILE *out, const char *why)
{
    const uint8_t *mem;
    uint32_t esp, i;

    mem = (const uint8_t *)g_memory_offset;
    esp = s_watchdog_esp ? *s_watchdog_esp : 0;
    fprintf(out, "[WATCHDOG] %s; guest esp=0x%08X\n"
            "  regs: eax=%08X ecx=%08X edx=%08X ebx=%08X esi=%08X edi=%08X\n",
            why, esp,
            s_watchdog_regs[0] ? *s_watchdog_regs[0] : 0,
            s_watchdog_regs[1] ? *s_watchdog_regs[1] : 0,
            s_watchdog_regs[2] ? *s_watchdog_regs[2] : 0,
            s_watchdog_regs[3] ? *s_watchdog_regs[3] : 0,
            s_watchdog_regs[4] ? *s_watchdog_regs[4] : 0,
            s_watchdog_regs[5] ? *s_watchdog_regs[5] : 0);
    /* The recent indirect-call targets name whatever is spinning: a stuck loop
     * inside a function reached through a pointer leaves no clue on the stack
     * beyond the return address of the call that entered it. */
    {
        uint32_t k;
        /* The running indirect-call total separates a hang from mere
         * slowness. Kernel calls cannot: a pure CPU loop makes none, so
         * "same count at 20s and 60s" proves nothing about it. */
        fprintf(out, "  icalls so far: %llu\n",
                (unsigned long long)g_icall_count);
        fprintf(out, "  recent ICALL targets:");
        for (k = 0; k < 16; k++)
            fprintf(out, " %08X",
                    g_icall_trace[(g_icall_trace_idx + k) & 15]);
        fprintf(out, "\n");
    }
    /* Guest globals worth seeing at the moment of the hang.
     *
     * RECOMP_PEEK is otherwise only sampled by the pushbuffer reporter, which
     * a title that hangs before rendering never reaches -- and a spin that
     * makes no kernel calls is invisible to RECOMP_KERNEL_WATCH too. A pure
     * CPU loop polling a global is exactly the case neither of those covers.
     */
    if (out == stderr)
        xbox_PeekSample("peek");
    /* The pushbuffer pointers, unconditionally.
     *
     * "Extend the table as more handshakes turn up -- run the title and the
     * watchdog sample will name the register" is only true if the sample
     * actually shows them. It did not: a title spinning on a DMA pointer made
     * no kernel calls and no indirect calls, so every other line the watchdog
     * prints was identical between two samples taken 40 seconds apart, and the
     * register that was stuck did not appear at all.
     *
     * Both sides of the channel, because which one the title consults is a
     * property of its D3D and not of the hardware: Halo waits on the USER
     * pair, DDS9 reads USER first and falls back to PFIFO's DMA_SUBROUTINE.
     * Printing only the pair that some other title used is how this stayed
     * invisible. */
    if (g_nv2a_memory) {
        const char *r = (const char *)g_nv2a_memory;
#define WD_NV2A(off) (*(const volatile uint32_t *)(r + (off)))
        fprintf(out, "  NV2A USER  PUT=%08X GET=%08X\n"
                        "  NV2A PFIFO PUT=%08X GET=%08X REF=%08X SUBR=%08X\n",
                WD_NV2A(NV2A_USER_DMA_PUT), WD_NV2A(NV2A_USER_DMA_GET),
                WD_NV2A(NV2A_PFIFO_DMA_PUT), WD_NV2A(NV2A_PFIFO_DMA_GET),
                WD_NV2A(NV2A_PFIFO_REF), WD_NV2A(NV2A_PFIFO_DMA_SUBROUTINE));
#undef WD_NV2A
    }

    /* Where the guest thread actually is. A pure CPU spin leaves the guest
     * stack showing whatever returned last; the host RIP names the generated
     * function -- and so the guest function -- that is executing. Sampled a
     * few times so a loop spanning several functions shows all of them. */
#if defined(_WIN32) /* guard */
    if (s_watchdog_thread) {
        int k;
        for (k = 0; k < 12; k++) {
            /* The last four samples are of the NV2A service thread: every
             * register handshake and the pushbuffer executor run on it, so a
             * guest spinning on a busy bit is often really that thread stuck. */
            HANDLE th = (k < 8 || !g_nv2a_ack_thread) ? s_watchdog_thread
                                                      : g_nv2a_ack_thread;
            CONTEXT c;
            char sbuf[sizeof(SYMBOL_INFO) + 256];
            SYMBOL_INFO *sym = (SYMBOL_INFO *)sbuf;
            DWORD64 disp = 0;

            memset(&c, 0, sizeof c);
            c.ContextFlags = CONTEXT_CONTROL;
            if (SuspendThread(th) == (DWORD)-1)
                break;
            GetThreadContext(th, &c);
            ResumeThread(th);
            memset(sbuf, 0, sizeof sbuf);
            sym->SizeOfStruct = sizeof(SYMBOL_INFO);
            sym->MaxNameLen = 255;
            if (SymFromAddr(GetCurrentProcess(), c.Rip, &disp, sym))
                fprintf(out, "  host rip sample%s: %s+0x%llX\n",
                        th == s_watchdog_thread ? "" : " (nv2a thread)",
                        sym->Name, (unsigned long long)disp);
            else
                fprintf(out, "  host rip sample%s: 0x%llX\n",
                        th == s_watchdog_thread ? "" : " (nv2a thread)",
                        (unsigned long long)c.Rip);
            Sleep(37);
        }
        /* And the game thread's whole host call stack: a wait inside the
         * runtime or a driver (a Sleep, a present) names only its innermost
         * frame above. */
        {
            CONTEXT c;
            STACKFRAME64 sf;
            int depth;
            memset(&c, 0, sizeof c);
            c.ContextFlags = CONTEXT_FULL;
            if (SuspendThread(s_watchdog_thread) != (DWORD)-1) {
                if (GetThreadContext(s_watchdog_thread, &c)) {
                    memset(&sf, 0, sizeof sf);
                    sf.AddrPC.Offset = c.Rip;    sf.AddrPC.Mode = AddrModeFlat;
                    sf.AddrFrame.Offset = c.Rbp; sf.AddrFrame.Mode = AddrModeFlat;
                    sf.AddrStack.Offset = c.Rsp; sf.AddrStack.Mode = AddrModeFlat;
                    for (depth = 0; depth < 24; depth++) {
                        char sbuf[sizeof(SYMBOL_INFO) + 256];
                        SYMBOL_INFO *sym = (SYMBOL_INFO *)sbuf;
                        DWORD64 disp = 0;
                        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, GetCurrentProcess(), s_watchdog_thread, &sf, &c,
                                         NULL, SymFunctionTableAccess64, SymGetModuleBase64, NULL) || !sf.AddrPC.Offset)
                            break;
                        memset(sbuf, 0, sizeof sbuf);
                        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
                        sym->MaxNameLen = 255;
                        if (SymFromAddr(GetCurrentProcess(), sf.AddrPC.Offset, &disp, sym))
                            fprintf(out, "  host stack %2d: %s+0x%llX\n", depth, sym->Name, (unsigned long long)disp);
                        else
                            fprintf(out, "  host stack %2d: 0x%llX\n", depth, (unsigned long long)sf.AddrPC.Offset);
                    }
                }
                ResumeThread(s_watchdog_thread);
            }
        }
    }
#endif

    /* RECOMP_DUMP_RANGE=0xVA:0xLEN:path -- raw guest memory at the hang, for
     * offline decoding (pushbuffers, structures). */
    {
        const char *spec = getenv("RECOMP_DUMP_RANGE");
        if (spec) {
            char *e1, *e2 = NULL;
            unsigned long va = strtoul(spec, &e1, 0);
            unsigned long len = (*e1 == ':') ? strtoul(e1 + 1, &e2, 0) : 0;
            if (len && *e2 == ':') {
                FILE *f = fopen(e2 + 1, "wb");
                if (f) {
                    fwrite(mem + va, 1, len, f);
                    fclose(f);
                    fprintf(out, "  dumped 0x%lX bytes at 0x%08lX to %s\n", len, va, e2 + 1);
                }
            }
        }
    }

    /* Every other thread once: timer/DPC, audio, guest worker threads. A stall
     * that crosses threads (a DPC blocked, a worker waiting) shows up here. */
#if defined(_WIN32) /* guard */
    {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        THREADENTRY32 te;
        te.dwSize = sizeof te;
        if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &te)) {
            do {
                HANDLE th;
                CONTEXT c;
                char sbuf[sizeof(SYMBOL_INFO) + 256];
                SYMBOL_INFO *sym = (SYMBOL_INFO *)sbuf;
                DWORD64 disp = 0;
                if (te.th32OwnerProcessID != GetCurrentProcessId()
                        || te.th32ThreadID == GetCurrentThreadId())
                    continue;
                th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, te.th32ThreadID);
                if (!th)
                    continue;
                memset(&c, 0, sizeof c);
                c.ContextFlags = CONTEXT_CONTROL;
                SuspendThread(th);
                GetThreadContext(th, &c);
                ResumeThread(th);
                CloseHandle(th);
                memset(sbuf, 0, sizeof sbuf);
                sym->SizeOfStruct = sizeof(SYMBOL_INFO);
                sym->MaxNameLen = 255;
                if (SymFromAddr(GetCurrentProcess(), c.Rip, &disp, sym))
                    fprintf(out, "  thread %5lu: %s+0x%llX\n", te.th32ThreadID,
                            sym->Name, (unsigned long long)disp);
                else
                    fprintf(out, "  thread %5lu: 0x%llX\n", te.th32ThreadID,
                            (unsigned long long)c.Rip);
            } while (Thread32Next(snap, &te));
        }
        if (snap != INVALID_HANDLE_VALUE)
            CloseHandle(snap);
    }
#endif

    for (i = 0; i < 400 && esp; i++) {
        uint32_t a = esp + i * 4;
        if (a < XBOX_STACK_BASE || a >= XBOX_STACK_TOP) break;
        fprintf(out, "    GS %08X %08X\n", a,
                *(const uint32_t *)(mem + a));
    }
    fflush(out);
}

static DWORD WINAPI xbox_watchdog_thread(LPVOID unused)
{
    char why[64];
    (void)unused;
    Sleep(s_watchdog_secs * 1000u);
    sprintf_s(why, sizeof why, "no exit after %us", s_watchdog_secs);
    watchdog_report(stderr, why);
    _exit(3);
    return 0;
}

/* The hang monitor. The game calls xbox_HangMonitorBeat once a frame; if the
 * beats stop for RECOMP_HANG_SECS (15 by default) the report above goes to the
 * log, once per stall, and the game is left alone -- a player's frozen screen
 * then says where the game thread is. RECOMP_HANG_SECS=0 turns it off. */
static volatile LONG s_hang_beats;
static volatile DWORD s_hang_last_tick;

void xbox_HangMonitorBeat(void)
{
    InterlockedIncrement(&s_hang_beats);
    s_hang_last_tick = GetTickCount();
}

/* Frames so far, and milliseconds since the last one (for bug reports). */
long xbox_HangMonitorFrames(void) { return (long)s_hang_beats; }
unsigned long xbox_HangMonitorIdleMs(void)
{
    return s_hang_last_tick ? GetTickCount() - s_hang_last_tick : 0;
}

/* The watchdog's report (where the game thread is, every thread, the guest
 * stack) into `out`, without stopping anything. */
void xbox_WatchdogReportTo(void *out, const char *why)
{
    watchdog_report((FILE *)out, why);
}

static DWORD WINAPI xbox_hang_monitor_thread(LPVOID arg)
{
    unsigned secs = (unsigned)(uintptr_t)arg, still = 0;
    LONG last = -1;
    int reported = 0;
    for (;;) {
        LONG now;
        Sleep(1000);
        now = s_hang_beats;
        if (now != last || now == 0) {             /* moving, or not yet in the frame loop */
            last = now;
            still = 0;
            reported = 0;
            continue;
        }
        if (++still >= secs && !reported) {
            char why[80];
            sprintf_s(why, sizeof why, "game thread stalled for %us (frame %ld)", still, (long)now);
            watchdog_report(stderr, why);
            reported = 1;
        }
    }
}

/* RECOMP_PROFILE=<start secs>:<secs>: sample the guest thread's host RIP
 * every millisecond for that long, then print the busiest functions (by
 * symbol). A cheap stand-in for a profiler when chasing frame time. */
static DWORD WINAPI xbox_profile_thread(LPVOID arg)
{
#if defined(_WIN32) /* guard */
    const char *spec = (const char *)arg;
    unsigned start = (unsigned)atoi(spec), secs = strchr(spec, ':') ? (unsigned)atoi(strchr(spec, ':') + 1) : 10;
    enum { NSYM = 4096 };
    static char names[NSYM][96];
    static unsigned counts[NSYM];
    unsigned n = 0, total = 0, i, j;
    DWORD t_end;
    Sleep(start * 1000u);
    t_end = GetTickCount() + secs * 1000u;
    timeBeginPeriod(1);
    while ((int)(t_end - GetTickCount()) > 0 && s_watchdog_thread) {
        CONTEXT c;
        char sbuf[sizeof(SYMBOL_INFO) + 256];
        SYMBOL_INFO *sym = (SYMBOL_INFO *)sbuf;
        DWORD64 disp = 0;
        const char *name = "?";
        memset(&c, 0, sizeof c);
        c.ContextFlags = CONTEXT_CONTROL;
        if (SuspendThread(s_watchdog_thread) == (DWORD)-1)
            break;
        GetThreadContext(s_watchdog_thread, &c);
        ResumeThread(s_watchdog_thread);
        memset(sbuf, 0, sizeof sbuf);
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 255;
        if (SymFromAddr(GetCurrentProcess(), c.Rip, &disp, sym))
            name = sym->Name;
        for (i = 0; i < n && strcmp(names[i], name); i++) ;
        if (i == n && n < NSYM) {
            strncpy(names[n], name, 95);
            n++;
        }
        if (i < n) counts[i]++;
        total++;
        Sleep(1);
    }
    fprintf(stderr, "[PROFILE] %u samples over %us:\n", total, secs);
    for (j = 0; j < 30; j++) {
        unsigned best = 0, bi = 0;
        for (i = 0; i < n; i++)
            if (counts[i] > best) { best = counts[i]; bi = i; }
        if (!best) break;
        fprintf(stderr, "  %5.1f%%  %s\n", 100.0 * best / (total ? total : 1), names[bi]);
        counts[bi] = 0;
    }
    fflush(stderr);
    return 0;
#else
    (void)arg;
    return 0;
#endif
}

void xbox_WatchdogStart(void)
{
    const char *secs = getenv("RECOMP_WATCHDOG_SECS"), *hang = getenv("RECOMP_HANG_SECS");
    unsigned hang_secs = hang && *hang ? (unsigned)atoi(hang) : 15u;
    HANDLE h;

    /* Taken on the guest thread: g_esp is thread-local, so the watchdog has to
     * be handed the address of the one that matters rather than reading its
     * own, which is always zero. */
    s_watchdog_esp = &g_esp;
    s_watchdog_regs[0] = &g_eax; s_watchdog_regs[1] = &g_ecx;
    s_watchdog_regs[2] = &g_edx; s_watchdog_regs[3] = &g_ebx;
    s_watchdog_regs[4] = &g_esi; s_watchdog_regs[5] = &g_edi;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(),
                    &s_watchdog_thread, THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT,
                    FALSE, 0);
    if (hang_secs) {
        h = CreateThread(NULL, 0, xbox_hang_monitor_thread, (LPVOID)(uintptr_t)hang_secs, 0, NULL);
        if (h)
            CloseHandle(h);
    }
    if (getenv("RECOMP_PROFILE")) {
        h = CreateThread(NULL, 0, xbox_profile_thread, (LPVOID)getenv("RECOMP_PROFILE"), 0, NULL);
        if (h)
            CloseHandle(h);
    }
    if (!secs || !*secs || !(s_watchdog_secs = (unsigned)atoi(secs)))
        return;
    h = CreateThread(NULL, 0, xbox_watchdog_thread, NULL, 0, NULL);
    if (h)
        CloseHandle(h);
}

/* SSE. 128 bits of architectural state, per-thread like the rest. */
RECOMP_TLS RecompMmx g_mm0, g_mm1, g_mm2, g_mm3;
RECOMP_TLS RecompMmx g_mm4, g_mm5, g_mm6, g_mm7;
RECOMP_TLS RecompXmm g_xmm0, g_xmm1, g_xmm2, g_xmm3;
RECOMP_TLS RecompXmm g_xmm4, g_xmm5, g_xmm6, g_xmm7;
/* Last frame established by `mov ebp, esp`. Read by frameless functions
 * that address their caller's frame through ebp. */
RECOMP_TLS uint32_t g_ebp = 0;

/* EFLAGS.DF. Zero means the string instructions walk forwards, which is the
 * ABI's resting state and what almost every one of them does -- so this is
 * almost always 0 and costs a predictable branch. The exceptions are the ones
 * that matter: MSVC's strrchr/wcsrchr scan backwards from the terminator with
 * `std; repne scasb`, and memmove goes backwards when its regions overlap the
 * wrong way. Thread-local, because `std` and the `cld` that undoes it can land
 * in different lifted bodies of the same guest routine. */
RECOMP_TLS int g_df = 0;

/* ICALL trace ring buffer */
volatile uint32_t g_icall_trace[16] = {0};
volatile uint32_t g_icall_trace_idx = 0;
volatile uint64_t g_icall_count = 0;

BOOL xbox_MemoryLayoutInit(const void *xbe_data, size_t xbe_size)
{
    DWORD old_protect;
    const uint8_t *xbe = (const uint8_t *)xbe_data;

    if (g_memory_base) {
        fprintf(stderr, "xbox_MemoryLayoutInit: already initialized\n");
        return FALSE;
    }

    /* The guest's address space in one place the system has free: ask for
     * 4 GB of address space wherever there is room, hand it back, and reserve
     * guest 0 .. 0xFD000000 at its start. The windows placed later at a fixed
     * guest address (the GPU registers at 0xFD000000) then land in address
     * space known to be empty, instead of wherever base + an Xbox address
     * happens to fall -- placing the base first and the rest after collided
     * under Wine / Proton, whose own mappings sat where the contiguous
     * window had to go.
     *
     * Reserved, not committed: low memory is committed below (what the
     * console had; xbox_HeapAlloc commits more as it grows), the contiguous
     * window as it is allocated. */
    {
        const size_t reserve = (size_t)XBOX_CONTIG_BASE + XBOX_CONTIG_WINDOW;
        int tries;

        g_memory_size = g_xbox_map_size ? g_xbox_map_size : g_xbox_total_ram;
        if (g_memory_size > XBOX_LOW_LIMIT)
            g_memory_size = XBOX_LOW_LIMIT;
        for (tries = 0; tries < 8 && !g_reserve_base; tries++) {
            void *block = VirtualAlloc(NULL, (size_t)1 << 32, MEM_RESERVE, PAGE_NOACCESS);
            if (!block)
                break;
            VirtualFree(block, 0, MEM_RELEASE);
            g_reserve_base = VirtualAlloc(block, reserve, MEM_RESERVE, PAGE_NOACCESS);
        }
        if (g_reserve_base
                && VirtualAlloc(g_reserve_base, g_memory_size, MEM_COMMIT, PAGE_READWRITE))
            g_memory_base = g_reserve_base;
        if (g_memory_base)
            fprintf(stderr, "xbox_MemoryLayoutInit: the guest's 4 GB at %p (one block, placed by the system)\n",
                    g_memory_base);
    }

    if (!g_memory_base) {
        fprintf(stderr, "xbox_MemoryLayoutInit: no room for the guest's address space"
                " (%zu KB of low memory, error %lu)\n", g_memory_size / 1024, GetLastError());
        if (g_reserve_base)
            VirtualFree(g_reserve_base, 0, MEM_RELEASE);
        g_reserve_base = NULL;
        g_memory_size = 0;
        return FALSE;
    }

    g_memory_offset = (uintptr_t)g_memory_base - XBOX_MAP_START;

    /* Guest page zero: no access.
     *
     * Nothing legitimate lives there -- every XBE's image base is 0x00010000
     * and the TIB now sits at XBOX_FS_BASE -- so any access is a null pointer
     * the title dereferenced. Left readable it did quiet damage: a null check
     * of the form `cmp byte [ecx], 0` read whatever happened to be at 0 and
     * decided the pointer was fine, and a store through a null pointer landed
     * on real memory and surfaced as corruption somewhere unrelated. Faulting
     * here turns both into one access violation at the instruction that made
     * the mistake, which the crash handler can name.
     *
     * Opt-in through RECOMP_TRAP_NULL, because it converts a class of bug the
     * title currently survives into a hard stop: a guest that dereferences null
     * and ignores the result keeps running while page zero reads as zero, and
     * stops dead once it faults. That is the right default for hunting one of
     * these and the wrong one for making progress past the rest, so it is a
     * switch rather than a policy.
     *
     * Note this is separate from moving the TIB off page zero, which is not
     * optional: with the TIB gone, address 0 reads as plain zero, so a null
     * check written as a load through the pointer now gets the answer it
     * expects whether or not the page is trapped.
     *
     * Best-effort: failing to protect it costs only the diagnostic. */
    if (XBOX_MAP_START == 0 && getenv("RECOMP_TRAP_NULL")) {
        DWORD old_protect;
        /* Protection is applied at host page granularity, and the host page
         * is not always the guest's 4 KB -- Apple Silicon uses 16 KB, so this
         * 0x1000 request actually covers guest 0..0x3FFF. That is why
         * XBOX_TIB_MAIN sits at 0x4000: the widest page any supported host
         * uses fits below the TIB, so the rounding costs nothing and the
         * guard installs everywhere.
         *
         * The check below is what remains of an earlier bug rather than dead
         * code. With the TIB at 0x1000 the rounding reached it, init wrote the
         * TIB moments later, and every run that asked for the guard died at
         * startup -- so the guard disabled itself on all of Apple Silicon and
         * the diagnostic silently did nothing. It stays as a floor for a host
         * with pages wider than the TIB offset, where skipping really is
         * better than breaking the run. */
#if defined(_WIN32)
        SYSTEM_INFO si;
        long host_page;
        GetSystemInfo(&si);
        host_page = (long)si.dwPageSize;
#else
        long host_page = sysconf(_SC_PAGESIZE);
#endif
        if (host_page > 0 && (uint32_t)host_page > XBOX_TIB_MAIN) {
            fprintf(stderr, "  RECOMP_TRAP_NULL: not available -- the host page "
                    "is %ld bytes, so trapping guest page zero would also trap "
                    "the TIB at 0x%08X\n", host_page, XBOX_TIB_MAIN);
        } else {
            if (VirtualProtect(g_memory_base, 0x1000, PAGE_NOACCESS, &old_protect)) {
                fprintf(stderr, "  guest page 0 is PAGE_NOACCESS"
                                " (null dereferences fault)\n");
            }
        }
    }

    if (g_memory_offset == 0) {
        fprintf(stderr, "xbox_MemoryLayoutInit: mapped %zu KB at 0x%08X (original Xbox address)\n",
                g_memory_size / 1024, XBOX_MAP_START);
    } else {
        fprintf(stderr, "xbox_MemoryLayoutInit: mapped %zu KB at 0x%p (offset %+td from Xbox base)\n",
                g_memory_size / 1024, g_memory_base, g_memory_offset);
    }

    /*
     * Helper macro: convert Xbox VA to actual mapped address.
     * When g_memory_offset == 0 (ideal case), this is identity.
     */
    #define XBOX_VA(va) ((void *)((uintptr_t)(va) + g_memory_offset))

    /*
     * Copy XBE header to base address.
     * The Xbox kernel maps the XBE image header at 0x00010000.
     * Game code reads kernel thunk table, certificate data, and
     * section info from this region.
     */
    {
        /* XBE header size is at file offset 0x0108 (SizeOfImageHeader) */
        DWORD header_size = 0;
        if (xbe_size >= 0x10C) {
            header_size = *(const DWORD *)(xbe + 0x0108);
        }
        if (header_size == 0 || header_size > 0x10000)
            header_size = 0x1000;  /* fallback: 4KB */
        if (header_size > xbe_size)
            header_size = (DWORD)xbe_size;
        memcpy(XBOX_VA(XBOX_BASE_ADDRESS), xbe, header_size);
        fprintf(stderr, "  XBE header: %u bytes at %p (Xbox VA 0x%08X)\n",
                header_size, XBOX_VA(XBOX_BASE_ADDRESS), XBOX_BASE_ADDRESS);
    }

    /*
     * Dynamically load ALL XBE sections by parsing the section headers.
     *
     * This replaces the old approach of hardcoding section addresses for
     * a specific game (Burnout 3). By reading the section table from the
     * XBE header, any game's sections are loaded automatically.
     *
     * Every section is copied to its original Xbox VA:
     * - .text: needed because memory walkers may scan code pages
     * - .rdata: constants, vtables, kernel thunk table
     * - .data: global variables (initialized portion from XBE, BSS zeroed)
     * - XDK library sections (D3D, DSOUND, WMADEC, XPP, etc.)
     * - DOLBY, BINK, XTIMAGE, etc.
     */
    {
        DWORD base_addr = *(const DWORD *)(xbe + XBE_BASE_ADDR_OFFSET);
        DWORD num_sections = *(const DWORD *)(xbe + XBE_SECTION_COUNT_OFFSET);
        DWORD sect_headers_va = *(const DWORD *)(xbe + XBE_SECTION_HEADERS_OFFSET);
        DWORD sect_headers_off = sect_headers_va - base_addr;
        int sections_loaded = 0;
        int sections_short = 0;
        size_t total_bytes = 0;

        if (num_sections > 64) num_sections = 64;  /* sanity cap */

        fprintf(stderr, "  XBE sections: %u (headers at file offset 0x%08X)\n",
                num_sections, sect_headers_off);

        for (DWORD si = 0; si < num_sections; si++) {
            if (sect_headers_off + (si + 1) * SECTHDR_SIZE > xbe_size) break;

            const uint8_t *sh = xbe + sect_headers_off + si * SECTHDR_SIZE;
            DWORD sec_va       = *(const DWORD *)(sh + SECTHDR_VA);
            DWORD sec_vsize    = *(const DWORD *)(sh + SECTHDR_VSIZE);
            DWORD sec_raw_off  = *(const DWORD *)(sh + SECTHDR_RAW_OFFSET);
            DWORD sec_raw_size = *(const DWORD *)(sh + SECTHDR_RAW_SIZE);
            DWORD sec_name_va  = *(const DWORD *)(sh + SECTHDR_NAME_ADDR);

            /* Read section name from XBE header */
            const char *sec_name = "?";
            DWORD name_off = sec_name_va - base_addr;
            if (name_off < xbe_size && name_off + 8 <= xbe_size)
                sec_name = (const char *)(xbe + name_off);

            /* Validate: section must fit within our 64MB mapped region */
            if (sec_va < XBOX_BASE_ADDRESS || sec_va + sec_vsize > XBOX_TOTAL_RAM)
                continue;

            /* Determine copy size (raw_size may exceed vsize due to alignment) */
            DWORD copy_size = (sec_raw_size < sec_vsize) ? sec_raw_size : sec_vsize;

            /* Zero the full virtual size first (handles BSS) */
            memset(XBOX_VA(sec_va), 0, sec_vsize);

            /*
             * Copy initialized data from XBE.
             *
             * A section whose raw data runs past the end of the buffer is a
             * truncated or corrupt image, not a BSS section, and it must not
             * be counted among the sections loaded. Reporting it as loaded is
             * how a 4MB title read through a 1MB buffer produced "Loaded
             * 17/17 sections" with every byte of every section still zero --
             * including the kernel thunk table, which then resolved 0 imports
             * and looked like a title that calls no kernel functions.
             */
            int have_data = (copy_size == 0) ||
                            (sec_raw_off + copy_size <= xbe_size);
            if (copy_size > 0 && have_data) {
                memcpy(XBOX_VA(sec_va), xbe + sec_raw_off, copy_size);
            } else if (!have_data) {
                fprintf(stderr,
                        "  WARNING: section %u (%s) raw data 0x%08X+%u runs past "
                        "the %zu-byte image -- left zeroed\n",
                        si, sec_name, sec_raw_off, copy_size, xbe_size);
                sections_short++;
            }

            /* Every loaded section, executable or not. Anything that writes
             * guest memory from outside the title -- the pushbuffer executor
             * clearing a surface, say -- needs to know where the title itself
             * lives, because scribbling on it is not a rendering artefact, it
             * is the title's code and globals gone. */
            if (!g_xbox_image_lo || sec_va < g_xbox_image_lo)
                g_xbox_image_lo = sec_va;
            if (sec_va + sec_vsize > g_xbox_image_hi)
                g_xbox_image_hi = sec_va + sec_vsize;

            /* Executable sections define the range indirect calls may target.
             * XBE section flag 0x04 is EXECUTABLE. */
            if (*(const DWORD *)(sh + SECTHDR_FLAGS) & 0x00000004u) {
                if (!g_xbox_code_lo || sec_va < g_xbox_code_lo)
                    g_xbox_code_lo = sec_va;
                if (sec_va + sec_vsize > g_xbox_code_hi)
                    g_xbox_code_hi = sec_va + sec_vsize;
            }

            if (have_data) {
                sections_loaded++;
                total_bytes += copy_size;
            }

            fprintf(stderr, "  [%2u] %-12s VA=0x%08X vsize=%-8u raw=0x%08X rsize=%-8u%s\n",
                    si, sec_name, sec_va, sec_vsize, sec_raw_off, sec_raw_size,
                    (sec_raw_size < sec_vsize) ? " (BSS)" : "");
        }

        fprintf(stderr, "  Loaded %d/%u sections (%zu bytes total)\n",
                sections_loaded, num_sections, total_bytes);
        if (sections_short) {
            fprintf(stderr,
                    "  ERROR: %d section(s) had no data in the image -- the XBE "
                    "is truncated or was read short; the title will not run\n",
                    sections_short);
        }
    }

    /*
     * Parse the kernel thunk table address from the XBE header.
     * The XBE stores KernelImageThunkAddress at offset 0x0158, XOR-encrypted.
     * The key differs between retail and debug XBEs, and there is no flag
     * saying which was used -- decode with both and keep whichever lands in
     * the mapped address range (this is what tools/xbe_parser does).
     *
     * Debug XBEs are not an edge case here: they are the builds most worth
     * recompiling, since they still carry assert strings and symbols. Halo's
     * cachebeta.xbe is one, and assuming the retail key decoded its thunk
     * table to 0xB4F98174 instead of 0x00253090, which silently fell back to
     * the compile-time default and resolved 0 of 378 kernel imports.
     */
    if (xbe_size >= 0x015C) {
        uint32_t thunk_raw = *(const uint32_t *)(xbe + 0x0158);
        uint32_t thunk_retail = thunk_raw ^ 0x5B6D40B6;  /* retail XOR key */
        uint32_t thunk_debug  = thunk_raw ^ 0xEFB1F152;  /* debug XOR key  */
        uint32_t thunk_va;

        if (thunk_retail >= XBOX_BASE_ADDRESS && thunk_retail < XBOX_TOTAL_RAM) {
            thunk_va = thunk_retail;
        } else {
            thunk_va = thunk_debug;
        }

        /* Validate: thunk VA should be within our mapped region */
        if (thunk_va >= XBOX_BASE_ADDRESS && thunk_va < XBOX_TOTAL_RAM) {
            /* Count thunk entries by scanning until we hit 0 */
            uint32_t thunk_count = 0;
            /* XBOX_KERNEL_THUNK_TABLE_SIZE, not 366: the kernel exports 378
             * slots, and kernel.h notes 366 is short by 12. A title importing
             * a high ordinal would have had its table truncated here. */
            for (uint32_t t = 0; t < XBOX_KERNEL_THUNK_TABLE_SIZE; t++) {
                uint32_t entry = *(volatile uint32_t *)((uintptr_t)(thunk_va + t * 4) + g_memory_offset);
                if (entry == 0) break;
                thunk_count++;
            }
            xbox_kernel_set_thunk_address(thunk_va, thunk_count);
            fprintf(stderr, "  Kernel thunks: %u entries at Xbox VA 0x%08X\n",
                    thunk_count, thunk_va);
        } else {
            fprintf(stderr, "  WARNING: kernel thunk VA 0x%08X out of range (raw=0x%08X)\n",
                    thunk_va, thunk_raw);
        }
    }

    /*
     * NOTE: .rdata is NOT set read-only.
     * VirtualProtect rounds to page boundaries, and the .rdata end (0x003B2454)
     * and .data start (0x003B2360) share the same 4KB page (0x003B2000-0x003B2FFF).
     * Making .rdata read-only also makes the first ~0xCA0 bytes of .data read-only,
     * which causes game initialization code to fault when writing to .data globals
     * in that overlap range.
     */
    (void)old_protect;

    #undef XBOX_VA

    /* Set the global offset for recompiled code MEM macros */
    g_xbox_mem_offset = g_memory_offset;

    /*
     * Initialize the Xbox stack for recompiled code.
     * The stack area lives at XBOX_STACK_BASE in Xbox address space.
     * g_esp is the global stack pointer shared by all translated functions.
     */
    g_esp = XBOX_STACK_TOP;
    fprintf(stderr, "  Stack: %u KB at Xbox VA 0x%08X (ESP = 0x%08X)\n",
            XBOX_STACK_SIZE / 1024, XBOX_STACK_BASE, g_esp);

    /*
     * Populate the fake Thread Information Block (TIB) at Xbox VA 0x0.
     *
     * The original Xbox code uses fs:[offset] to read per-thread data,
     * but the recompiler drops the fs: segment prefix and generates
     * MEM32(offset) instead. Since we mapped low memory (0x0-0xFFFF),
     * we populate the TIB fields that game code accesses:
     *
     *   fs:[0x00] = SEH exception list (-1 = end of chain)
     *   fs:[0x04] = stack base (top of stack)
     *   fs:[0x08] = stack limit (bottom of stack)
     *   fs:[0x18] = self pointer (TIB address)
     *   fs:[0x20] = KPCR Prcb pointer (→ fake structure)
     *   fs:[0x28] = TLS / RW engine context pointer
     *
     * We use free space in the BSS area for the fake structures.
     */
    {
        #define XBOX_VA(va) ((void *)((uintptr_t)(va) + g_memory_offset))
        #define MEM32_INIT(va, val) (*(uint32_t *)XBOX_VA(va) = (uint32_t)(val))

        /* Fake TIB at address 0x0 */
        MEM32_INIT(XBOX_FS_BASE + 0x00, 0xFFFFFFFF);       /* SEH: end of chain */
        MEM32_INIT(XBOX_FS_BASE + 0x04, XBOX_STACK_TOP);   /* Stack base (high address) */
        MEM32_INIT(XBOX_FS_BASE + 0x08, XBOX_STACK_BASE);  /* Stack limit (low address) */
        MEM32_INIT(XBOX_FS_BASE + 0x18, XBOX_FS_BASE);     /* Self pointer */

        /*
         * fs:[0x20] - On Xbox KPCR, this is the Prcb pointer.
         * Game code reads [fs:[0x20] + 0x250] which on the real Xbox
         * accesses a D3D cache structure. We set it to 0 so the read
         * at offset 0x250 returns 0, causing the cache init to be skipped.
         */
        /* A zeroed block rather than a null pointer. The read is
         * [fs:[0x20] + 0x250], and this used to be left at 0 so that read
         * landed on guest address 0x250 and returned zero by accident -- which
         * only worked while page zero was mapped. Pointing at real zeroed
         * memory says the same thing to the title and survives that page being
         * unmapped, which is what makes a genuine null dereference visible. */
        #define FAKE_PRCB_VA 0x00761000  /* zeroed KPCR Prcb stand-in */
        memset(XBOX_VA(FAKE_PRCB_VA), 0, 0x400);
        MEM32_INIT(XBOX_FS_BASE + 0x20, FAKE_PRCB_VA);
        #undef FAKE_PRCB_VA

        /*
         * fs:[0x28] - Thread local storage / RW engine context.
         * The RW engine reads [fs:[0x28] + 0x28] to get a pointer
         * to its data area. We allocate a fake structure at 0x00760000
         * (in the BSS area) and a data buffer at 0x00700000.
         */
        #define FAKE_TLS_VA     0x00760000  /* Fake TLS structure (in BSS) */
        #define FAKE_RWDATA_VA  0x00700000  /* RW engine data area (in BSS) */

        MEM32_INIT(XBOX_FS_BASE + 0x28, FAKE_TLS_VA);
        /* TLS[0x28] = pointer to RW data area */
        MEM32_INIT(FAKE_TLS_VA + 0x28, FAKE_RWDATA_VA);

        /*
         * XBE TLS directory.
         *
         * An image with __declspec(thread) data carries one, and on hardware
         * the loader acts on it. Nothing here did, so thread-local access read
         * whatever memory happened to be under fs:[4].
         *
         * Xbox reaches thread-local data through NtTib.StackBase -- fs:[4] --
         * not Win32's fs:[0x2C], and the block sits BELOW that pointer: the
         * image's entry point computes its own index, negative, as
         * -(blocksize/4). Wreckless does this at guest 0x000EB57E and arrives
         * at -5 for its 20-byte block, so [fs:[4] + index*4] is the block's
         * first dword. The rounding below mirrors that arithmetic exactly,
         * because fs:[4] has to land where the title's own index says it is.
         *
         * The index itself is deliberately NOT written here: the title
         * computes and stores it. What the loader owes it is a block in the
         * right place.
         *
         * Slot 0 holds a pointer to per-thread data -- XAPI's SetLastError is
         * [[fs:[4] + index*4] + 4] = err -- so it gets a zeroed block rather
         * than being left NULL, which had SetLastError writing the error code
         * over fs:[4] itself and the next call faulting at guest 0xFFFFFFEF.
         *
         * ponytail: one block for the whole process, not one per thread.
         * Every guest thread therefore shares LastError. Give this a per-thread
         * allocation when a title is observed to care.
         */
        #define FAKE_TLS_BLOCK_VA  0x00770000  /* image TLS data          */
        #define FAKE_TLS_THREAD_VA 0x00770200  /* what slot 0 points at   */
        {
            DWORD tls_dir_va = *(const DWORD *)(xbe + XBE_TLS_ADDR_OFFSET);

            if (tls_dir_va) {
                const uint32_t *tls = (const uint32_t *)XBOX_VA(tls_dir_va);
                uint32_t data_start = tls[0];
                uint32_t data_end   = tls[1];
                uint32_t zero_fill  = tls[4];
                uint32_t init_size  = (data_end > data_start)
                                    ? data_end - data_start : 0;
                uint32_t total      = ((init_size + zero_fill + 0xF) & ~0xFu) + 4;

                memset(XBOX_VA(FAKE_TLS_BLOCK_VA), 0, total);
                memset(XBOX_VA(FAKE_TLS_THREAD_VA), 0, 64);
                if (init_size)
                    memcpy(XBOX_VA(FAKE_TLS_BLOCK_VA),
                           XBOX_VA(data_start), init_size);

                MEM32_INIT(FAKE_TLS_BLOCK_VA, FAKE_TLS_THREAD_VA);
                MEM32_INIT(XBOX_FS_BASE + 0x04, FAKE_TLS_BLOCK_VA + total);

                g_tls_template_va = FAKE_TLS_BLOCK_VA;
                g_tls_total       = total;

                fprintf(stderr, "  TLS: %u-byte block at 0x%08X,"
                        " fs:[4] = 0x%08X (index will be %d)\n",
                        total, FAKE_TLS_BLOCK_VA, FAKE_TLS_BLOCK_VA + total,
                        -(int)(total / 4));
            }
        }
        #undef FAKE_TLS_BLOCK_VA
        #undef FAKE_TLS_THREAD_VA

        fprintf(stderr, "  TIB: fake TIB at VA 0x%X, TLS at 0x%08X, RW data at 0x%08X\n",
                XBOX_FS_BASE, FAKE_TLS_VA, FAKE_RWDATA_VA);

        #undef FAKE_TLS_VA
        #undef FAKE_RWDATA_VA
        #undef MEM32_INIT
        #undef XBOX_VA
    }

    /*
     * Contiguous / physical memory window at 0x80000000.
     *
     * MmAllocateContiguousMemory hands back addresses in this window: physical
     * page P is visible at 0x80000000 + P. Titles that pin buffers at fixed
     * physical addresses use the range they chose, wherever in it that is.
     *
     * Its own memory, not a second view of low memory. On hardware this window
     * aliases physical RAM, but the XBE image is loaded into the low addresses
     * of that same region, so aliasing would put a title's pinned pools on top
     * of its own code.
     *
     * The address space is already there (the reservation above); memory is
     * committed as it is handed out (xbox_ContiguousAlloc, xbox_ContiguousPin).
     * Up front only the first megabyte -- the fake kernel header below lives
     * in it -- and the arena's last, where GPU instance memory is claimed.
     */
    {
        if (XBOX_CONTIG_SIZE > XBOX_CONTIG_WINDOW)
            g_xbox_contig_size = XBOX_CONTIG_WINDOW;
        g_xbox_contig_size &= ~(XMEM_CHUNK - 1);
        g_contig_memory = (char *)g_reserve_base + XBOX_CONTIG_BASE;
        if (contig_commit(0, XMEM_CHUNK, 0)
                && contig_commit(XBOX_CONTIG_SIZE - XMEM_CHUNK, XBOX_CONTIG_SIZE, 0)) {
            contig_arena_init();
            fprintf(stderr, "  Contiguous window: %u MB arena in %u MB of address space at Xbox VA 0x%08X\n",
                    XBOX_CONTIG_SIZE / (1024 * 1024), XBOX_CONTIG_WINDOW / (1024 * 1024), XBOX_CONTIG_BASE);
        } else {
            g_contig_memory = NULL;
            fprintf(stderr, "  WARNING: contiguous window at 0x%08X failed "
                    "(error %lu); pinned physical allocations will fault\n",
                    XBOX_CONTIG_BASE, GetLastError());
        }
    }

    /*
     * NV2A hardware register aperture at 0xFD000000 (16 MB).
     *
     * The GPU's registers are memory-mapped here on real hardware. A title
     * that only calls D3D never notices, but the D3D8 library is linked into
     * the XBE rather than provided by the kernel, so once execution is inside
     * it the register pokes are just loads and stores in recompiled code.
     * Halo faults reading 0xFD001804 during rasterizer_preinitialize, a few
     * instructions after Direct3DCreate8 returns.
     *
     * Backed as ordinary zeroed RAM. That is enough to get through
     * initialisation, and reads returning zero are the benign answer for the
     * status and capability registers touched here.
     *
     * ponytail: plain memory, no register semantics. A spin loop waiting for
     * a bit to *set* would hang rather than fault -- if that shows up, the fix
     * is to bridge the D3D8 entry point that owns the loop, not to start
     * emulating NV2A. Nothing has needed that yet.
     */
    {
        uintptr_t nv2a_native = XBOX_NV2A_BASE + g_memory_offset;
        g_nv2a_memory = VirtualAlloc(
            (LPVOID)nv2a_native,
            XBOX_NV2A_SIZE,
            MEM_RESERVE | MEM_COMMIT,
            PAGE_READWRITE
        );
        /* The pushbuffer survey rides on the same poll, so either
         * variable arms it. */
        /* The PUT/GET line itself only with RECOMP_NV2A_TRACE: printed
         * per poll, it grew the player's log by megabytes a session. */
        s_nv2a_trace_log = getenv("RECOMP_NV2A_TRACE") != NULL;
        s_nv2a_trace = getenv("RECOMP_NV2A_TRACE") != NULL
                    || getenv("RECOMP_PB_SCAN") != NULL
                    || getenv("RECOMP_PB_EXEC") != NULL;
        if (g_nv2a_memory) {
            fprintf(stderr, "  NV2A register aperture: %u MB at Xbox VA "
                    "0x%08X (zeroed, no register semantics)\n",
                    XBOX_NV2A_SIZE / (1024 * 1024), XBOX_NV2A_BASE);
        } else {
            fprintf(stderr, "  WARNING: NV2A aperture at 0x%08X failed "
                    "(error %lu); D3D register access will fault\n",
                    XBOX_NV2A_BASE, GetLastError());
        }
    }

    if (g_nv2a_memory) {
        xbox_Nv2aAckStart();
    }

    /*
     * Allocate a page at Xbox kernel address space (0x80010000).
     *
     * RenderWare's Xbox driver code (xbcache.c) reads MEM32(0x8001003C)
     * to parse the Xbox kernel's PE header and find the INIT section for
     * CPU cache line sizing. On PC, we provide a minimal fake PE header
     * with 0 sections so the function gracefully skips the cache init.
     *
     * The actual native address is 0x80010000 + g_memory_offset.
     */
    {
        #define XBOX_KERNEL_BASE 0x80010000u
        #define KERNEL_PAGE_SIZE 4096
        uintptr_t kernel_native = XBOX_KERNEL_BASE + g_memory_offset;
        /* Already committed if the contiguous window above succeeded -
         * 0x80010000 sits inside it - so just use that storage. */
        g_kernel_memory = g_contig_memory ? (void *)kernel_native : NULL;
        if (g_kernel_memory) {
            /* Zero-fill then set e_lfanew = 0x80 (offset to PE header).
             * With the rest zeroed, NumberOfSections = 0 and the INIT
             * section search finds nothing, which is the safe path. */
            memset(g_kernel_memory, 0, KERNEL_PAGE_SIZE);
            *(uint32_t *)((uint8_t *)g_kernel_memory + 0x3C) = 0x80;  /* e_lfanew */
            fprintf(stderr, "  Kernel: fake PE header at Xbox VA 0x%08X (native %p)\n",
                    XBOX_KERNEL_BASE, g_kernel_memory);
        } else {
            fprintf(stderr, "  WARNING: could not map Xbox kernel VA 0x%08X\n",
                    XBOX_KERNEL_BASE);
        }
        #undef XBOX_KERNEL_BASE
        #undef KERNEL_PAGE_SIZE
    }

    /* Initialize the dynamic heap. */
    fprintf(stderr, "  Heap: %u MB at Xbox VA 0x%08X-0x%08X\n",
            (unsigned)((XBOX_HEAP_TOP - XBOX_HEAP_BASE) / (1024 * 1024)),
            XBOX_HEAP_BASE, XBOX_HEAP_TOP);

    fprintf(stderr, "xbox_MemoryLayoutInit: complete\n");
    return TRUE;
}

void xbox_MemoryLayoutShutdown(void)
{
    g_kernel_memory = NULL;                 /* (inside the contiguous window) */
    if (g_nv2a_ack_thread) {
        InterlockedExchange(&g_nv2a_ack_stop, 1);
        WaitForSingleObject(g_nv2a_ack_thread, 1000);
        CloseHandle(g_nv2a_ack_thread);
        g_nv2a_ack_thread = NULL;
    }
    if (g_nv2a_memory) {
        VirtualFree(g_nv2a_memory, 0, MEM_RELEASE);
        g_nv2a_memory = NULL;
    }
    /* Low memory and the contiguous window: one reservation, and everything
     * committed inside it goes with it. Left in place, a second init could
     * not put the guest's address space anywhere. */
    if (g_reserve_base) {
        VirtualFree(g_reserve_base, 0, MEM_RELEASE);
        g_reserve_base = NULL;
    }
    g_memory_base = NULL;
    g_memory_size = 0;
    g_contig_memory = NULL;
    memset(g_contig_committed, 0, sizeof(g_contig_committed));
    g_contig_committed_bytes = 0;
    fprintf(stderr, "xbox_MemoryLayoutShutdown: released\n");
}

BOOL xbox_IsXboxAddress(uintptr_t address)
{
    return (address >= XBOX_BASE_ADDRESS &&
            address < XBOX_BASE_ADDRESS + g_memory_size);
}

void *xbox_GetMemoryBase(void)
{
    return g_memory_base;
}

ptrdiff_t xbox_GetMemoryOffset(void)
{
    return g_memory_offset;
}

/* ── Dynamic heap allocator ────────────────────────────────
 *
 * Simple bump allocator for MmAllocateContiguousMemory and similar.
 * Returns Xbox VAs within the mapped region so MEM32() works correctly.
 * No free support (bump-only for now).
 */
static uint32_t g_heap_next = XBOX_HEAP_BASE;

static int g_heap_alloc_count = 0;

/* Block table backing xbox_HeapFree. A bump pointer alone never reclaims,
 * which is fine for a title that allocates once and fatal for a debug build
 * that churns. Flat array rather than an intrusive list: allocations come back
 * in bump order, so index order is address order and coalescing is a
 * neighbour check. */
#define XBOX_HEAP_MAX_BLOCKS 65536
static struct { uint32_t addr; uint32_t size; uint8_t free; }
    g_heap_blocks[XBOX_HEAP_MAX_BLOCKS];
static int g_heap_block_count = 0;

/*
 * Simulated stacks for spawned threads.
 *
 * The main thread owns the top of the XBOX_STACK region and grows down; worker
 * stacks are carved from the bottom upward so the two cannot meet until the
 * whole 8 MB is gone. Xbox VAs, not host memory: recompiled code addresses its
 * stack through MEM32() like any other Xbox pointer.
 */
uint32_t xbox_HeapAlloc(uint32_t size, uint32_t alignment);

#define XBOX_THREAD_STACK_SIZE  (512 * 1024)
#define XBOX_MAX_THREAD_STACKS  8

static int g_thread_stacks_used = 0;

/* A TIB and TLS block for a newly spawned guest thread.
 *
 * A TIB is per-thread on the console and was per-process here: one address,
 * 0x1000, for everyone. Two things live in it that must not be shared. fs:[0]
 * is the SEH chain head, so two threads unwinding at once walk each other's
 * frames. fs:[4] points at the image's TLS block, whose slot 0 is the CRT's
 * per-thread data -- errno, the locale, and the bookkeeping _lock() uses to
 * decide who owns which lock.
 *
 * Half-Life 2 deadlocked on the last of those: two threads inside _lock(),
 * each holding the CRT lock the other was waiting for, because "which thread
 * am I" was a single shared answer.
 *
 * The new block is a copy of the template the loader built, so a thread starts
 * with the image's initialised thread-local data rather than zeros, and its
 * own per-thread structure behind slot 0.
 */
uint32_t xbox_AllocThreadTib(void)
{
    /* XBOX_VA is scoped to the loader; the same arithmetic, spelled here. */
    #define TIB_VA(va) ((void *)((uintptr_t)(va) + g_memory_offset))
    const uint32_t tib_size = 0x40;
    uint32_t tib, block, thread_data, total;

    if (!g_tls_total)
        return 0;                    /* image has no TLS; nothing to copy */

    total = g_tls_total;
    tib = xbox_HeapAlloc(tib_size + total + g_tls_thread_size, 16);
    if (!tib)
        return 0;
    block       = tib + tib_size;
    thread_data = block + total;

    /* The TIB itself, copied so stack bounds and the fields the title filled
     * in are inherited, then the two that must not be. */
    memcpy(TIB_VA(tib), TIB_VA(XBOX_TIB_MAIN), tib_size);
    memcpy(TIB_VA(block), TIB_VA(g_tls_template_va), total);
    memset(TIB_VA(thread_data), 0, g_tls_thread_size);

    *(uint32_t *)TIB_VA(tib + 0x00) = 0xFFFFFFFFu;   /* own SEH chain    */
    *(uint32_t *)TIB_VA(block)      = thread_data;   /* slot 0           */
    *(uint32_t *)TIB_VA(tib + 0x04) = block + total; /* fs:[4], see above*/

    return tib;
    #undef TIB_VA
}

uint32_t xbox_AllocThreadStack(void)
{
    uint32_t base;

    if (g_thread_stacks_used >= XBOX_MAX_THREAD_STACKS) {
        return 0;
    }

    /* From the heap, not from XBOX_STACK_BASE.
     *
     * The stack region begins at 0x00780000, which is fine only while the
     * title's image ends below that. Half-Life 2's image runs to 0x009B68C0,
     * so the first thread stack (0x00780000..0x00800000) landed inside its
     * .rdata and .data: the worker spawned during engine init wrote its
     * frames over the game's own static data. Nothing faults -- the pages are
     * mapped and writable -- so it shows up later as globals that were
     * correct when written and wrong when read.
     *
     * The heap already starts above the image and knows how big it is, so
     * taking slices from it is correct for any image size instead of only
     * for small ones.
     */
    base = xbox_HeapAlloc(XBOX_THREAD_STACK_SIZE, 4096);
    if (!base)
        return 0;
    g_thread_stacks_used++;

    /* Top of the slice, 16-byte aligned, growing down. */
    return base + XBOX_THREAD_STACK_SIZE - 16;
}

/* Give a worker's stack back when the worker ends.
 *
 * The counter used to only ever go up, so a title that creates and destroys
 * threads ran the pool dry no matter how few were alive at once. The Xbox
 * Dashboard spawns one worker per ambient WAV and terminates it before loading
 * the next; after XBOX_MAX_THREAD_STACKS files the pool was empty and
 * PsCreateSystemThreadEx fell back to running the worker inline. That fallback
 * is a deadlock here rather than a slowdown: the worker ran to completion
 * before the caller reached its wait, so the main thread then waited forever on
 * events whose only signaller had already finished. It looked like an audio
 * hang, three layers away from the cause.
 *
 * Takes the value AllocThreadStack returned, so callers never do the arithmetic.
 */
void xbox_FreeThreadStack(uint32_t stack_top)
{
    if (!stack_top)
        return;
    xbox_HeapFree(stack_top + 16 - XBOX_THREAD_STACK_SIZE);
    if (g_thread_stacks_used > 0)
        g_thread_stacks_used--;
}

/* The contiguous arena: physical XBOX_CONTIG_RESERVED_LOW up to the megabyte
 * below XBOX_CONTIG_SIZE that GPU instance memory is claimed from.
 *
 * MmAllocateContiguousMemory hands back physical memory, and on Xbox physical
 * page P is visible at 0x80000000 + P. Drivers rely on that being an exact
 * round trip: Xbox D3D writes its pushbuffer position to the NV2A as
 * `VA & 0x0FFFFFFF` and reads the GPU's position back as `GET | 0x80000000`,
 * then compares the two. That holds for an address in the first 256 MB of
 * this window and for nothing in the general heap.
 *
 * Lowest address first, and blocks are given back (MmFreeContiguousMemory):
 * it was a bump pointer that never freed, so a title that creates and
 * releases textures walked up the window until it ran out.
 *
 * Starts above the low 64 KB of physical memory, which the retail kernel
 * never hands out. XAPI's USB driver (USBD_AllocateMemory) carves its device
 * descriptors straight out of physical page 0 at 0x80000000..0x80000FFF
 * without asking the allocator, so returning that page to the title put
 * Buffy: Chaos Bleeds' 6 MB engine heap underneath the USB device table and
 * the first USB device constructed overwrote the heap's free list.
 *
 * The books are kept on the host side (two sorted arrays), not in the blocks:
 * the memory is the title's, and uncommitted until it is handed out. */
#define XBOX_CONTIG_RESERVED_LOW 0x10000u

typedef struct { uint32_t lo, hi; } ContigRange;     /* physical [lo, hi) */
static ContigRange *g_cfree, *g_cused;               /* each sorted by lo */
static int g_cfree_n, g_cfree_cap, g_cused_n, g_cused_cap;
static uint32_t g_contig_high = XBOX_CONTIG_RESERVED_LOW;   /* highest end ever handed out */
static uint32_t g_contig_used;

/* Ranges a title pinned at a physical address it chose
 * (MmAllocateContiguousMemoryEx with lowest..highest one allocation wide). */
static ContigRange g_contig_pinned[16];
static int g_contig_pinned_n;

static int crange_insert(ContigRange **arr, int *n, int *cap, int at, uint32_t lo, uint32_t hi)
{
    if (*n == *cap) {
        int ncap = *cap ? *cap * 2 : 256;
        ContigRange *p = (ContigRange *)realloc(*arr, (size_t)ncap * sizeof(ContigRange));
        if (!p)
            return 0;
        *arr = p;
        *cap = ncap;
    }
    memmove(*arr + at + 1, *arr + at, (size_t)(*n - at) * sizeof(ContigRange));
    (*arr)[at].lo = lo;
    (*arr)[at].hi = hi;
    (*n)++;
    return 1;
}

static void crange_remove(ContigRange *arr, int *n, int at)
{
    memmove(arr + at, arr + at + 1, (size_t)(*n - at - 1) * sizeof(ContigRange));
    (*n)--;
}

/* The first entry with lo > x. */
static int crange_upper(const ContigRange *arr, int n, uint32_t x)
{
    int a = 0, b = n;
    while (a < b) {
        int m = (a + b) / 2;
        if (arr[m].lo <= x)
            a = m + 1;
        else
            b = m;
    }
    return a;
}

/* [lo, hi) is free again: into the free list, joined to its neighbours. */
static void cfree_add(uint32_t lo, uint32_t hi)
{
    int i = crange_upper(g_cfree, g_cfree_n, lo);

    if (i > 0 && g_cfree[i - 1].hi >= lo) {
        if (g_cfree[i - 1].hi < hi)
            g_cfree[i - 1].hi = hi;
        i--;
    } else if (!crange_insert(&g_cfree, &g_cfree_n, &g_cfree_cap, i, lo, hi)) {
        return;                              /* (lost to the arena; no memory for the books) */
    }
    while (i + 1 < g_cfree_n && g_cfree[i + 1].lo <= g_cfree[i].hi) {
        if (g_cfree[i + 1].hi > g_cfree[i].hi)
            g_cfree[i].hi = g_cfree[i + 1].hi;
        crange_remove(g_cfree, &g_cfree_n, i + 1);
    }
}

/* Take [lo, hi) out of the free list, whatever part of it is there. */
static void cfree_carve(uint32_t lo, uint32_t hi)
{
    int i;

    for (i = 0; i < g_cfree_n; i++) {
        ContigRange r = g_cfree[i];
        if (r.hi <= lo || r.lo >= hi)
            continue;
        if (r.lo < lo && r.hi > hi) {                            /* a hole in the middle */
            g_cfree[i].hi = lo;
            crange_insert(&g_cfree, &g_cfree_n, &g_cfree_cap, i + 1, hi, r.hi);
            return;
        }
        if (r.lo < lo) {
            g_cfree[i].hi = lo;
        } else if (r.hi > hi) {
            g_cfree[i].lo = hi;
        } else {
            crange_remove(g_cfree, &g_cfree_n, i);
            i--;
        }
    }
}

static void contig_arena_init(void)
{
    g_cfree_n = g_cused_n = g_contig_pinned_n = 0;
    g_contig_used = 0;
    g_contig_high = XBOX_CONTIG_RESERVED_LOW;
    if (XBOX_CONTIG_SIZE > XMEM_CHUNK + XBOX_CONTIG_RESERVED_LOW)
        cfree_add(XBOX_CONTIG_RESERVED_LOW, XBOX_CONTIG_SIZE - XMEM_CHUNK);
}

uint32_t xbox_ContiguousAlloc(uint32_t size, uint32_t alignment)
{
    uint32_t result = 0;
    int i;

    if (alignment < 4096) alignment = 4096;
    size = (size + 4095u) & ~4095u;          /* whole pages, as the console's are */
    if (!size)
        size = 4096;

    xmem_lock();
    for (i = 0; i < g_cfree_n; i++) {
        uint64_t lo = ((uint64_t)g_cfree[i].lo + alignment - 1) & ~(uint64_t)(alignment - 1);
        if (lo + size > g_cfree[i].hi)
            continue;
        if (!contig_commit((uint32_t)lo, (uint32_t)lo + size, 1))
            break;                           /* the host is out of memory */
        cfree_carve((uint32_t)lo, (uint32_t)lo + size);
        crange_insert(&g_cused, &g_cused_n, &g_cused_cap,
                      crange_upper(g_cused, g_cused_n, (uint32_t)lo), (uint32_t)lo, (uint32_t)lo + size);
        g_contig_used += size;
        if ((uint32_t)lo + size > g_contig_high)
            g_contig_high = (uint32_t)lo + size;
        result = XBOX_CONTIG_BASE + (uint32_t)lo;
        break;
    }
    xmem_unlock();

    if (!result) {
        fprintf(stderr, "  [CONTIG] no room for %u bytes (%u of %u in use)\n",
                size, g_contig_used, (unsigned)XBOX_CONTIG_SIZE);
        fflush(stderr);
    }
    return result;
}

int xbox_ContiguousPin(uint32_t phys, uint32_t size)
{
    int ok = 0;

    if (!size || (uint64_t)phys + size > XBOX_CONTIG_WINDOW)
        return 0;
    xmem_lock();
    if (contig_commit(phys, phys + size, 1)) {
        cfree_carve(phys, phys + size);      /* the arena keeps out of it */
        if (g_contig_pinned_n < 16) {
            g_contig_pinned[g_contig_pinned_n].lo = phys;
            g_contig_pinned[g_contig_pinned_n].hi = phys + size;
            g_contig_pinned_n++;
        }
        ok = 1;
    }
    xmem_unlock();
    return ok;
}

/* The same, without the memory: the range is the caller's, and is committed
 * a megabyte at a time as it is first touched (xbox_ContiguousFault) or
 * asked for (xbox_ContiguousCommit). For a block far larger than what will
 * be used of it -- a title's heap, given more than the console had. */
int xbox_ContiguousClaim(uint32_t phys, uint32_t size)
{
    int ok = 0;

    if (!size || !g_contig_memory || (uint64_t)phys + size > XBOX_CONTIG_WINDOW)
        return 0;
    xmem_lock();
    if (g_contig_pinned_n < 16) {
        cfree_carve(phys, phys + size);
        g_contig_pinned[g_contig_pinned_n].lo = phys;
        g_contig_pinned[g_contig_pinned_n].hi = phys + size;
        g_contig_pinned_n++;
        ok = 1;
    }
    xmem_unlock();
    return ok;
}

int xbox_ContiguousCommit(uint32_t phys, uint32_t size)
{
    int ok;

    if ((uint64_t)phys + size > XBOX_CONTIG_WINDOW)
        return 0;
    xmem_lock();
    ok = contig_commit(phys, phys + size, 0);
    xmem_unlock();
    return ok;
}

/* An access violation at host address `addr`: was it the first touch of
 * claimed memory? Then the megabyte is committed (zero, as new memory is)
 * and 1 says to run the instruction again. From the fault handler. */
int xbox_ContiguousFault(const void *addr)
{
    uintptr_t off = (uintptr_t)addr - (uintptr_t)g_contig_memory;
    uint32_t phys;
    int i, ok = 0;

    if (!g_contig_memory || (uintptr_t)addr < (uintptr_t)g_contig_memory || off >= XBOX_CONTIG_WINDOW)
        return 0;
    phys = (uint32_t)off;
    /* (no lock taken to look: the handler may have interrupted its holder,
     * and the pinned list only changes at start-up) */
    for (i = 0; i < g_contig_pinned_n; i++)
        if (phys >= g_contig_pinned[i].lo && phys < g_contig_pinned[i].hi)
            break;
    if (i == g_contig_pinned_n || g_contig_committed[phys >> XMEM_CHUNK_SHIFT] == 1)
        return 0;
    if (InterlockedExchange(&g_xmem_lock, 1) == 0) {
        ok = contig_commit(phys & ~(XMEM_CHUNK - 1), (phys & ~(XMEM_CHUNK - 1)) + XMEM_CHUNK, 0);
        InterlockedExchange(&g_xmem_lock, 0);
    } else {
        Sleep(0);                            /* someone is committing: try the instruction again */
        ok = 1;
    }
    return ok;
}

int xbox_ContiguousFree(uint32_t va)
{
    uint32_t phys = va - XBOX_CONTIG_BASE;
    int i, found = 0;

    if (va < XBOX_CONTIG_BASE || phys >= XBOX_CONTIG_WINDOW)
        return 0;
    xmem_lock();
    i = crange_upper(g_cused, g_cused_n, phys) - 1;
    if (i >= 0 && g_cused[i].lo == phys) {
        ContigRange r = g_cused[i];
        crange_remove(g_cused, &g_cused_n, i);
        g_contig_used -= r.hi - r.lo;
        cfree_add(r.lo, r.hi);
        found = 1;
    } else {
        for (i = 0; i < g_contig_pinned_n; i++) {
            if (g_contig_pinned[i].lo != phys)
                continue;
            /* Back to the arena, the part of it that is the arena's. */
            {
                uint32_t lo = g_contig_pinned[i].lo, hi = g_contig_pinned[i].hi;
                uint32_t top = XBOX_CONTIG_SIZE - XMEM_CHUNK;
                if (lo < XBOX_CONTIG_RESERVED_LOW) lo = XBOX_CONTIG_RESERVED_LOW;
                if (hi > top) hi = top;
                if (lo < hi)
                    cfree_add(lo, hi);
                /* What was above the arena is nobody's now. */
                if (g_contig_pinned[i].hi > XBOX_CONTIG_SIZE)
                    contig_decommit(g_contig_pinned[i].lo > XBOX_CONTIG_SIZE ? g_contig_pinned[i].lo : XBOX_CONTIG_SIZE,
                                    g_contig_pinned[i].hi);
            }
            g_contig_pinned[i] = g_contig_pinned[--g_contig_pinned_n];
            found = 1;
            break;
        }
    }
    xmem_unlock();
    return found;
}

uint32_t xbox_ContiguousBlockSize(uint32_t va)
{
    uint32_t phys = va - XBOX_CONTIG_BASE, size = 0;
    int i;

    if (va < XBOX_CONTIG_BASE || phys >= XBOX_CONTIG_WINDOW)
        return 0;
    xmem_lock();
    i = crange_upper(g_cused, g_cused_n, phys) - 1;
    if (i >= 0 && phys < g_cused[i].hi)
        size = g_cused[i].hi - phys;
    else
        for (i = 0; i < g_contig_pinned_n; i++)
            if (phys >= g_contig_pinned[i].lo && phys < g_contig_pinned[i].hi)
                size = g_contig_pinned[i].hi - phys;
    xmem_unlock();
    return size;
}

/* The highest physical address the arena has handed out so far.
 *
 * Lets a caller holding a physical address decide whether it names contiguous
 * memory this runtime allocated. The pushbuffer executor needs exactly that:
 * a surface offset is physical, and only the window makes it addressable. */
uint32_t xbox_ContiguousAllocatedBytes(void)
{
    return g_contig_high;
}

uint32_t xbox_ContiguousUsedBytes(void)
{
    return g_contig_used;
}

uint64_t xbox_ContiguousCommittedBytes(void)
{
    return g_contig_committed_bytes;
}

/* Kept for callers that pin by writing the block themselves. */
void xbox_ContiguousNotePinned(uint32_t phys, uint32_t size)
{
    (void)xbox_ContiguousPin(phys, size);
}

int xbox_ContiguousIsPinned(uint32_t phys)
{
    int i;
    for (i = 0; i < g_contig_pinned_n; i++)
        if (phys >= g_contig_pinned[i].lo && phys < g_contig_pinned[i].hi)
            return 1;
    return 0;
}

static uint32_t heap_alloc_locked(uint32_t size, uint32_t alignment)
{
    uint32_t result;

    if (alignment < 4) alignment = 4;

    /* Enforce minimum allocation size.
     * The Xbox D3D8 code sometimes computes resource sizes from GPU
     * capabilities that return 0 (since we don't have real NV2A hardware),
     * resulting in zero-size allocations. With a bump allocator, these all
     * return the same address, causing overlapping structures. Enforce a
     * minimum of 4096 bytes so each allocation gets its own memory. */
    if (size < 16) size = 16;

    /* Reuse a freed block first. Without this the heap only ever grows: Halo's
     * debug build allocates and releases heavily through init, exhausted all
     * 48 MB in 4,726 allocations, and its second D3D CreateDevice then failed
     * with E_OUTOFMEMORY -- which the title reports by clearing
     * global_d3d_device, so the rasterizer asserts and startup stops. */
    for (int i = 0; i < g_heap_block_count; i++) {
        if (!g_heap_blocks[i].free || g_heap_blocks[i].size < size) {
            continue;
        }
        if (g_heap_blocks[i].addr & (alignment - 1)) {
            continue;   /* wrong alignment for this request */
        }
        g_heap_blocks[i].free = 0;
        result = g_heap_blocks[i].addr;
        memset((void *)((uintptr_t)result + g_memory_offset), 0, size);
        return result;
    }

    /* Align the next pointer */
    result = (g_heap_next + alignment - 1) & ~(alignment - 1);

    if ((uint64_t)result + size > XBOX_HEAP_TOP || !low_commit(result + size)) {
        fprintf(stderr, "xbox_HeapAlloc: out of memory (requested %u, used %u/%u)\n",
                size, g_heap_next - XBOX_HEAP_BASE,
                (unsigned)(XBOX_HEAP_TOP - XBOX_HEAP_BASE));
        /* Who ate the heap? Group live blocks by size -- an exhausted heap is
         * nearly always one request size repeated, and the count names it. */
        {
            static int dumped = 0;
            static struct { uint32_t size; int n; } hist[256];
            if (!dumped) {
                int used = 0;
                dumped = 1;
                for (int i = 0; i < g_heap_block_count; i++) {
                    int j = 0;
                    if (g_heap_blocks[i].free || !g_heap_blocks[i].size) continue;
                    while (j < used && hist[j].size != g_heap_blocks[i].size) j++;
                    if (j == used) {
                        if (used == 256) continue;   /* ponytail: 256 distinct sizes is plenty */
                        hist[used].size = g_heap_blocks[i].size;
                        hist[used++].n = 0;
                    }
                    hist[j].n++;
                }
                for (int j = 0; j < used; j++) {
                    if ((uint64_t)hist[j].n * hist[j].size < 1024 * 1024) continue;
                    fprintf(stderr, "  [HEAP] %d live blocks of %u bytes (%u KB)\n",
                            hist[j].n, hist[j].size,
                            (unsigned)((uint64_t)hist[j].n * hist[j].size / 1024));
                }
                fflush(stderr);
            }
        }
        return 0;
    }

    g_heap_next = result + size;

    /* Zero-fill the allocated block (Xbox memory is always zeroed) */
    memset((void *)((uintptr_t)result + g_memory_offset), 0, size);

    if (g_heap_block_count < XBOX_HEAP_MAX_BLOCKS) {
        g_heap_blocks[g_heap_block_count].addr = result;
        g_heap_blocks[g_heap_block_count].size = size;
        g_heap_blocks[g_heap_block_count].free = 0;
        g_heap_block_count++;
    }

    g_heap_alloc_count++;
    /* Rate-limited: a debug title makes thousands of these and the log is a
     * diagnostic, not a transaction record. */
    if (g_heap_alloc_count <= 32 || (g_heap_alloc_count % 512) == 0) {
        fprintf(stderr, "  [HEAP] #%d: size=%u align=%u → 0x%08X..0x%08X (used %u/%u)\n",
                g_heap_alloc_count, size, alignment, result, result + size,
                g_heap_next - XBOX_HEAP_BASE,
                (unsigned)(XBOX_HEAP_TOP - XBOX_HEAP_BASE));
        fflush(stderr);
    }

    return result;
}

uint32_t xbox_HeapAlloc(uint32_t size, uint32_t alignment)
{
    uint32_t va;

    xmem_lock();
    va = heap_alloc_locked(size, alignment);
    xmem_unlock();
    return va;
}

/* How big is the block at this guest address?
 *
 * MmQueryAllocationSize and ExQueryPoolBlockSize both ask this, and both used
 * to answer 0 -- ExQueryPoolBlockSize by returning a literal, and
 * MmQueryAllocationSize by having no bridge at all. The host cannot answer it:
 * VirtualQuery on the translated address reports the size of the whole 64 MB
 * guest mapping, which is a worse answer than none. The block table already
 * has the real one, and it is the same table xbox_HeapFree matches against.
 *
 * Interior addresses count: a title that asks about a pointer it has walked
 * forward is asking about the block that contains it. Returns 0 for an address
 * this heap never handed out, which is what "not one of mine" has to look like.
 */
uint32_t xbox_HeapBlockSize(uint32_t xbox_va)
{
    int i;

    uint32_t size = 0;

    if (!xbox_va)
        return 0;
    xmem_lock();
    for (i = 0; i < g_heap_block_count; i++) {
        if (g_heap_blocks[i].free)
            continue;
        if (xbox_va >= g_heap_blocks[i].addr &&
            xbox_va <  g_heap_blocks[i].addr + g_heap_blocks[i].size) {
            size = g_heap_blocks[i].size - (xbox_va - g_heap_blocks[i].addr);
            break;
        }
    }
    xmem_unlock();
    return size;
}

static void heap_free_locked(uint32_t xbox_va)
{
    static int frees = 0, matched = 0;

    if (!xbox_va) {
        return;
    }
    frees++;
    if (frees <= 8) {
        fprintf(stderr, "  [HEAP] free #%d va=0x%08X blocks=%d\n",
                frees, xbox_va, g_heap_block_count);
        fflush(stderr);
    }
    for (int i = 0; i < g_heap_block_count; i++) {
        if (g_heap_blocks[i].addr != xbox_va || g_heap_blocks[i].free) {
            continue;
        }
        g_heap_blocks[i].free = 1;
        if (++matched % 512 == 0) {
            fprintf(stderr, "  [HEAP] frees=%d matched=%d blocks=%d\n",
                    frees, matched, g_heap_block_count);
            fflush(stderr);
        }

        /* Coalesce with neighbours. Blocks are recorded in bump order, so
         * index order is address order and adjacency is a simple end==start
         * test. Keeps large contiguous requests satisfiable after a lot of
         * small churn. */
        if (i + 1 < g_heap_block_count && g_heap_blocks[i + 1].free &&
            g_heap_blocks[i].addr + g_heap_blocks[i].size == g_heap_blocks[i + 1].addr) {
            g_heap_blocks[i].size += g_heap_blocks[i + 1].size;
            g_heap_blocks[i + 1].size = 0;
            g_heap_blocks[i + 1].addr = 0;
        }
        if (i > 0 && g_heap_blocks[i - 1].free &&
            g_heap_blocks[i - 1].addr + g_heap_blocks[i - 1].size == g_heap_blocks[i].addr) {
            g_heap_blocks[i - 1].size += g_heap_blocks[i].size;
            g_heap_blocks[i].size = 0;
            g_heap_blocks[i].addr = 0;
        }
        return;
    }
}

void xbox_HeapFree(uint32_t xbox_va)
{
    xmem_lock();
    heap_free_locked(xbox_va);
    xmem_unlock();
}
