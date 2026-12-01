// State maker OS layer: the libultra calls a recompiled N64 game makes, served on the host, so the game can be
// booted from its own entry point to make a state image.
//
// Each OSThread the game creates gets a Windows fiber with its own recomp context. The scheduler is cooperative
// but follows libultra's rules: the highest-priority thread that can run runs, a thread blocks in osRecvMesg on
// an empty queue (or osSendMesg on a full one), and sending to a queue a higher-priority thread waits on switches
// to it straight away. sm_os_run() returns once every thread is blocked; sm_os_retrace() delivers one vertical
// retrace (VI event, timers) and runs the threads again.
//
// Devices: PI DMA copies straight out of the ROM, the controller reads the host's pad, the EEPROM is a 2 KB
// buffer in memory, and RSP and RDP tasks report done at once without running (nothing is drawn or played).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "sm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int32_t* section_addresses = NULL;
static int tracing(void);

#define A0 ((uint32_t)ctx->r4)
#define A1 ((uint32_t)ctx->r5)
#define A2 ((uint32_t)ctx->r6)
#define A3 ((uint32_t)ctx->r7)
#define STACK_ARG(n) ((uint32_t)MEM_W(0x10 + 4 * (n), ctx->r29))
#define RET(v) (ctx->r2 = (gpr)(int32_t)(v))
#define W(a) MEM_W(0, (gpr)(int32_t)(a))

#define COUNT_PER_RETRACE (46875000 / 60)

// ---- threads --------------------------------------------------------------------------------------------
enum { T_FREE, T_READY, T_RECV, T_SEND, T_STOPPED, T_DEAD, T_SPIN };
typedef struct {
    uint32_t addr;            // OSThread in RDRAM
    int id, pri, state;
    uint32_t entry, arg, sp;
    uint32_t wait_mq;
    void* fiber;
    recomp_context ctx;
    uint64_t order;           // when it last became ready (FIFO among equal priorities)
    uint32_t wait_ra;         // return address of the call that blocked it (debug)
} SmThread;

#define MAX_THREADS 24
static SmThread g_threads[MAX_THREADS];
static SmThread* g_cur;
static void* g_host_fiber;
static int g_host_converted;
static uint64_t g_order;

static SmThread* thread_of(uint32_t addr) {
    for (int i = 0; i < MAX_THREADS; i++) if (g_threads[i].state != T_FREE && g_threads[i].addr == addr) return &g_threads[i];
    return NULL;
}
uint32_t sm_current_thread(void) { return g_cur ? g_cur->addr : 0; }

static int mq_valid(uint32_t mq) { uint8_t* rdram = g_sm.rdram; return W(mq + 8); }
static int mq_count(uint32_t mq) { uint8_t* rdram = g_sm.rdram; return W(mq + 0x10); }

static int can_run(SmThread* t) {
    switch (t->state) {
    case T_READY: return 1;
    case T_RECV: return mq_valid(t->wait_mq) > 0;
    case T_SEND: return mq_valid(t->wait_mq) < mq_count(t->wait_mq);
    default: return 0;
    }
}

static SmThread* pick(void) {
    SmThread* best = NULL;
    for (int i = 0; i < MAX_THREADS; i++) {
        SmThread* t = &g_threads[i];
        if (t->state == T_FREE || !can_run(t)) continue;
        if (!best || t->pri > best->pri || (t->pri == best->pri && t->order < best->order)) best = t;
    }
    return best;
}

// Give the CPU back to the scheduler (the host fiber). Returns when this thread is picked again.
static void yield_to_scheduler(void) { SwitchToFiber(g_host_fiber); }

// Called by a running thread after it made another thread runnable: switch if that one has higher priority.
static void maybe_preempt(void) {
    if (!g_cur) return;
    SmThread* b = pick();
    if (b && b != g_cur && b->pri > g_cur->pri) {
        g_cur->state = T_READY; g_cur->order = ++g_order;
        yield_to_scheduler();
    }
}

static void WINAPI thread_main(void* p) {
    SmThread* t = (SmThread*)p;
    recomp_func_t* f = get_function((int32_t)t->entry);
    t->ctx.r29 = (gpr)(int32_t)(t->sp - 16);   // libultra keeps 16 bytes free above the first frame
    t->ctx.r4 = (gpr)(int32_t)t->arg;
    t->ctx.r31 = 0;
    f(g_sm.rdram, &t->ctx);
    sm_log("thread %d (%08X) returned", t->id, t->entry);
    t->state = T_DEAD;
    for (;;) yield_to_scheduler();
}

static SmThread* thread_new(uint32_t addr, int id, uint32_t entry, uint32_t arg, uint32_t sp, int pri) {
    SmThread* t = thread_of(addr);
    if (!t) for (int i = 0; i < MAX_THREADS && !t; i++) if (g_threads[i].state == T_FREE) t = &g_threads[i];
    if (!t) { sm_log("too many threads"); return NULL; }
    if (t->fiber) { if (t == g_cur) { sm_log("thread recreated itself"); return t; } DeleteFiber(t->fiber); }
    memset(t, 0, sizeof *t);
    t->addr = addr; t->id = id; t->entry = entry; t->arg = arg; t->sp = sp; t->pri = pri;
    t->state = T_STOPPED;
    t->ctx.f_odd = &t->ctx.f0.u32h;
    t->ctx.status_reg = 0x3400FF01;
    t->fiber = CreateFiberEx(64 * 1024, 4 * 1024 * 1024, 0, thread_main, t);
    return t;
}

void sm_os_run(void) {
    if (g_cur) return;   // called from inside a game thread
    for (;;) {
        SmThread* t = pick();
        if (!t) break;
        if (t->state != T_READY) { t->state = T_READY; }
        g_cur = t;
        if (tracing()) sm_log("run thread %d pri %d entry %08X", t->id, t->pri, t->entry);
        SwitchToFiber(t->fiber);
        g_cur = NULL;
    }
}

// ---- message queues: +0 mtqueue, +4 fullqueue, +8 validCount, +0xC first, +0x10 msgCount, +0x14 msg[] ----
int sm_mq_send(uint32_t mq, uint32_t msg) {
    uint8_t* rdram = g_sm.rdram;
    if (!mq) return -1;
    int32_t valid = W(mq + 8), count = W(mq + 0x10);
    if (count <= 0 || valid >= count) return -1;
    int32_t first = W(mq + 0xC);
    uint32_t arr = (uint32_t)W(mq + 0x14);
    W(arr + 4 * ((first + valid) % count)) = (int32_t)msg;
    W(mq + 8) = valid + 1;
    return 0;
}
static int mq_jam(uint32_t mq, uint32_t msg) {
    uint8_t* rdram = g_sm.rdram;
    int32_t valid = W(mq + 8), count = W(mq + 0x10);
    if (count <= 0 || valid >= count) return -1;
    int32_t first = (W(mq + 0xC) + count - 1) % count;
    W((uint32_t)W(mq + 0x14) + 4 * first) = (int32_t)msg;
    W(mq + 0xC) = first; W(mq + 8) = valid + 1;
    return 0;
}
static int mq_recv(uint32_t mq, uint32_t out) {
    uint8_t* rdram = g_sm.rdram;
    int32_t valid = W(mq + 8);
    if (valid <= 0) return -1;
    int32_t first = W(mq + 0xC), count = W(mq + 0x10);
    uint32_t arr = (uint32_t)W(mq + 0x14);
    if (out) W(out) = W(arr + 4 * first);
    W(mq + 0xC) = (first + 1) % count;
    W(mq + 8) = valid - 1;
    return 0;
}

static int g_trace = -1;
static int tracing(void) { if (g_trace < 0) g_trace = getenv("SM_TRACE") != NULL; return g_trace; }
void osSendMesg_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint32_t mq = A0, msg = A1, block = A2;
    if (tracing()) sm_log("  t%d send %08X msg %08X blk %u ra %08X", g_cur ? g_cur->id : -1, mq, msg, block, (uint32_t)ctx->r31);
    while (sm_mq_send(mq, msg) < 0) {
        if (!block || !g_cur) { RET(-1); return; }
        g_cur->state = T_SEND; g_cur->wait_mq = mq;
        yield_to_scheduler();
    }
    RET(0);
    maybe_preempt();
}
void osJamMesg_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint32_t mq = A0, msg = A1, block = A2;
    while (mq_jam(mq, msg) < 0) {
        if (!block || !g_cur) { RET(-1); return; }
        g_cur->state = T_SEND; g_cur->wait_mq = mq;
        yield_to_scheduler();
    }
    RET(0);
    maybe_preempt();
}
void osRecvMesg_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint32_t mq = A0, out = A1, block = A2;
    if (mq < 0x80000000u || mq >= 0x80800000u) { sm_log("osRecvMesg: bad queue %08X (thread %d, ra %08X)", mq, g_cur ? g_cur->id : -1, (uint32_t)ctx->r31); RET(-1); return; }
    if (tracing()) sm_log("  t%d recv %08X blk %u valid %d ra %08X", g_cur ? g_cur->id : -1, mq, block, mq_valid(mq), (uint32_t)ctx->r31);
    while (mq_recv(mq, out) < 0) {
        if (!block || !g_cur) { RET(-1); return; }
        g_cur->state = T_RECV; g_cur->wait_mq = mq; g_cur->wait_ra = (uint32_t)ctx->r31;
        yield_to_scheduler();
        if (tracing()) sm_log("  t%d woke on %08X out %08X valid %d", g_cur ? g_cur->id : -1, mq, out, mq_valid(mq));
    }
    RET(0);
    maybe_preempt();   // a sender blocked on this full queue may outrank us
}

// ---- thread calls ---------------------------------------------------------------------------------------
// osCreateThread(t, id, entry, arg, sp, pri)
void osCreateThread_recomp(uint8_t* rdram, recomp_context* ctx) {
    thread_new(A0, (int)A1, A2, A3, STACK_ARG(0), (int)STACK_ARG(1));
}
void osStartThread_recomp(uint8_t* rdram, recomp_context* ctx) {
    SmThread* t = thread_of(A0);
    if (!t) { sm_log("osStartThread: unknown thread %08X", A0); return; }
    if (t->state == T_STOPPED) { t->state = T_READY; t->order = ++g_order; }
    // Some games start their main thread from the idle thread, which then spins in a loop with no calls in it.
    // That thread is parked for good once it has started the main thread (sm_idle_park_entry).
    if (g_cur && sm_idle_park_entry && t->entry == sm_idle_park_entry && g_cur->pri == 0) {
        g_cur->state = T_STOPPED;
        for (;;) yield_to_scheduler();
    }
    maybe_preempt();
}
void osStopThread_recomp(uint8_t* rdram, recomp_context* ctx) {
    SmThread* t = A0 ? thread_of(A0) : g_cur;
    if (!t) return;
    t->state = T_STOPPED;
    if (t == g_cur) yield_to_scheduler();
}
void osDestroyThread_recomp(uint8_t* rdram, recomp_context* ctx) {
    SmThread* t = A0 ? thread_of(A0) : g_cur;
    if (!t) return;
    t->state = T_DEAD;
    if (t == g_cur) for (;;) yield_to_scheduler();
}
// osSetThreadPri(t, pri). The idle thread drops itself to priority 0 and then spins forever; it is parked here
// for good instead, since nothing at priority 0 ever needs to run.
void osSetThreadPri_recomp(uint8_t* rdram, recomp_context* ctx) {
    SmThread* t = A0 ? thread_of(A0) : g_cur;
    if (!t) return;
    t->pri = (int)A1;
    if (t == g_cur && t->pri == 0) { t->state = T_STOPPED; for (;;) yield_to_scheduler(); }
    maybe_preempt();
}

// ---- time -----------------------------------------------------------------------------------------------
typedef struct { int used; uint32_t timer; uint64_t at, interval; uint32_t mq, msg; } SmTimer;
static SmTimer g_timers[8];

static uint64_t now_count(void) { return g_sm.count; }
void osGetCount_recomp(uint8_t* rdram, recomp_context* ctx) { static unsigned n; if (++n % 4096 == 0) g_sm.count += 64; RET((uint32_t)now_count()); }
void osGetTime_recomp(uint8_t* rdram, recomp_context* ctx) {
    // Time moves with retraces, and a little each time it is read, so a loop that waits on the clock ends.
    // A thread that keeps reading it is waiting for something, so after many reads it gives way to the others
    // until the next retrace.
    static unsigned n; if (++n % 4096 == 0) { g_sm.count += 64; if (n % 65536 == 0) sm_spin_yield(); }
    uint64_t t = now_count();
    ctx->r2 = (gpr)(int32_t)(uint32_t)(t >> 32); ctx->r3 = (gpr)(int32_t)(uint32_t)t;
}
// osSetTimer(timer, OSTime countdown (a2:a3), OSTime interval (stack 0x10), mq (0x18), msg (0x1C))
void osSetTimer_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint64_t countdown = (uint64_t)A2 << 32 | A3;
    uint64_t interval = (uint64_t)STACK_ARG(0) << 32 | STACK_ARG(1);
    uint32_t mq = STACK_ARG(2), msg = STACK_ARG(3);
    SmTimer* t = NULL;
    for (int i = 0; i < 8; i++) if (g_timers[i].used && g_timers[i].timer == A0) t = &g_timers[i];
    for (int i = 0; i < 8 && !t; i++) if (!g_timers[i].used) t = &g_timers[i];
    if (!t) { RET(-1); return; }
    t->used = 1; t->timer = A0; t->interval = interval; t->mq = mq; t->msg = msg;
    t->at = now_count() + (countdown ? countdown : interval);
    RET(0);
}
static void fire_timers(void) {
    for (int i = 0; i < 8; i++) {
        SmTimer* t = &g_timers[i];
        if (!t->used || now_count() < t->at) continue;
        sm_mq_send(t->mq, t->msg);
        if (t->interval) { while (t->at <= now_count()) t->at += t->interval; } else t->used = 0;
    }
}

// ---- events (osSetEventMesg) and VI ---------------------------------------------------------------------
#define OS_EVENT_SI 5
#define OS_EVENT_SP 4
#define OS_EVENT_DP 9
static uint32_t g_event_mq[16], g_event_msg[16];
static uint32_t g_vi_mq, g_vi_msg, g_vi_count = 1;
static uint32_t g_fb_cur, g_fb_next;

void osSetEventMesg_recomp(uint8_t* rdram, recomp_context* ctx) {
    if (tracing()) sm_log("  osSetEventMesg %u %08X %08X", A0, A1, A2);
    if (A0 < 16) { g_event_mq[A0] = A1; g_event_msg[A0] = A2; }
}
static void post_event(int e) { if (g_event_mq[e]) sm_mq_send(g_event_mq[e], g_event_msg[e]); }

void osViSetEvent_recomp(uint8_t* rdram, recomp_context* ctx) { if (tracing()) sm_log("  osViSetEvent %08X %08X %u", A0, A1, A2); g_vi_mq = A0; g_vi_msg = A1; g_vi_count = A2 ? A2 : 1; }
void osCreateViManager_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osViSetMode_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osViBlack_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osViSetSpecialFeatures_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osViSetYScale_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osViSwapBuffer_recomp(uint8_t* rdram, recomp_context* ctx) { g_fb_next = A0; }
void osViGetCurrentFramebuffer_recomp(uint8_t* rdram, recomp_context* ctx) { RET(g_fb_cur); }
void osViGetNextFramebuffer_recomp(uint8_t* rdram, recomp_context* ctx) { RET(g_fb_next); }

// A thread that busy-waits on a flag another thread sets would never let that thread run here, so the game's
// busy-waits are patched to call this: the thread sleeps until the next retrace.
void sm_spin_yield(void) {
    if (!g_cur) return;
    g_cur->state = T_SPIN; g_cur->wait_ra = 0;
    yield_to_scheduler();
}
void sm_spin_at(uint32_t where) {
    if (!g_cur) return;
    g_cur->state = T_SPIN; g_cur->wait_ra = where;
    yield_to_scheduler();
}

void sm_os_retrace(void) {
    for (int i = 0; i < MAX_THREADS; i++) if (g_threads[i].state == T_SPIN) { g_threads[i].state = T_READY; g_threads[i].order = ++g_order; }
    g_sm.count += COUNT_PER_RETRACE;
    g_sm.frame++;
    g_fb_cur = g_fb_next;
    if (g_vi_mq && g_sm.frame % g_vi_count == 0) sm_mq_send(g_vi_mq, g_vi_msg);
    fire_timers();
    sm_os_run();
}

// ---- RSP / RDP / AI -------------------------------------------------------------------------------------
void osSpTaskLoad_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osSpTaskStartGo_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint32_t task = A0;
    uint32_t type = (uint32_t)W(task);
    if (type == 1) { g_sm.gfx_tasks++; post_event(OS_EVENT_SP); post_event(OS_EVENT_DP); }
    else post_event(OS_EVENT_SP);
    maybe_preempt();
}
void osSpTaskYield_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osSpTaskYielded_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osAiSetFrequency_recomp(uint8_t* rdram, recomp_context* ctx) { RET(A0); }
void osAiSetNextBuffer_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osAiGetLength_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }

// ---- PI (cartridge) -------------------------------------------------------------------------------------
static void rom_copy(uint32_t dram, uint32_t dev, uint32_t n) {
    uint8_t* rdram = g_sm.rdram;
    dev &= 0x0FFFFFFF;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t s = dev + i;
        uint8_t b = s < g_sm.rom_size ? g_sm.rom[s] : 0;
        uint32_t d = (dram + i) & (SM_RDRAM_SIZE - 1);
        rdram[d ^ 3] = b;
    }
}
void osInitialize_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osCreatePiManager_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osPiRawReadIo_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint32_t a = A0 & 0x0FFFFFFF, v = 0;
    if (a + 4 <= g_sm.rom_size) v = (uint32_t)g_sm.rom[a] << 24 | g_sm.rom[a + 1] << 16 | g_sm.rom[a + 2] << 8 | g_sm.rom[a + 3];
    W(A1) = (int32_t)v;
    RET(0);
}
// osPiStartDma(mb, pri, direction, devAddr, vAddr, nbytes, mq)
void osPiStartDma_recomp(uint8_t* rdram, recomp_context* ctx) {
    if (A2 == 0) rom_copy(STACK_ARG(0), A3, STACK_ARG(1));
    sm_mq_send(STACK_ARG(2), A0);
    RET(0);
    maybe_preempt();
}
void osCartRomInit_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint32_t h = SM_PIHANDLE_ADDR;
    for (int i = 0; i < 0x74; i += 4) W(h + i) = 0;
    W(h + 0xC) = (int32_t)0xB0000000;
    RET(h);
}
// osEPiStartDma(handle, mb, direction): mb +4 retQueue, +8 dramAddr, +0xC devAddr, +0x10 size
void osEPiStartDma_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint32_t mb = A1;
    if (A2 == 0) rom_copy((uint32_t)W(mb + 8), (uint32_t)W(mb + 0xC), (uint32_t)W(mb + 0x10));
    sm_mq_send((uint32_t)W(mb + 4), mb);
    RET(0);
    maybe_preempt();
}

// ---- controller -----------------------------------------------------------------------------------------
// osContInit(mq, u8* bitpattern, OSContStatus* status[4])
void osContInit_recomp(uint8_t* rdram, recomp_context* ctx) {
    MEM_B(0, (gpr)(int32_t)A1) = 1;
    for (int p = 0; p < 4; p++) {
        uint32_t a = A2 + p * 4;
        MEM_H(0, (gpr)(int32_t)a) = p ? 0 : 0x0005;
        MEM_B(2, (gpr)(int32_t)a) = p ? 0 : sm_pak_present;
        MEM_B(3, (gpr)(int32_t)a) = p ? 8 : 0;
    }
    RET(0);
}
// A real controller read takes time. A game that reads the controllers again and again in one frame is
// waiting for something, so after a few reads the thread gives way until the next retrace.
static unsigned g_reads_frame, g_reads;
void osContStartReadData_recomp(uint8_t* rdram, recomp_context* ctx) {
    if (g_reads_frame != g_sm.frame) { g_reads_frame = g_sm.frame; g_reads = 0; }
    if (++g_reads > 4) sm_spin_yield();
    sm_mq_send(A0, 0);
    RET(0);
}
void osContGetReadData_recomp(uint8_t* rdram, recomp_context* ctx) {
    for (int p = 0; p < 4; p++) {
        uint32_t a = A0 + p * 6;
        MEM_H(0, (gpr)(int32_t)a) = p ? 0 : g_sm.pad.buttons;
        MEM_B(2, (gpr)(int32_t)a) = p ? 0 : (uint8_t)g_sm.pad.stick_x;
        MEM_B(3, (gpr)(int32_t)a) = p ? 0 : (uint8_t)g_sm.pad.stick_y;
        MEM_B(4, (gpr)(int32_t)a) = p ? 8 : 0;
    }
}

// ---- EEPROM (4 Kbit, kept in memory) --------------------------------------------------------------------
static uint8_t g_eeprom[2048];
void osEepromProbe_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
// osEepromLongRead/Write(mq, u8 address (8-byte blocks), u8* buffer, int nbytes)
void osEepromLongRead_recomp(uint8_t* rdram, recomp_context* ctx) {
    for (uint32_t i = 0; i < A3; i++) { uint32_t o = (A1 & 0xFF) * 8 + i; MEM_B(i, (gpr)(int32_t)A2) = o < 2048 ? g_eeprom[o] : 0; }
    RET(0);
}
void osEepromLongWrite_recomp(uint8_t* rdram, recomp_context* ctx) {
    for (uint32_t i = 0; i < A3; i++) { uint32_t o = (A1 & 0xFF) * 8 + i; if (o < 2048) g_eeprom[o] = MEM_B(i, (gpr)(int32_t)A2); }
    RET(0);
}

// ---- CPU / cache ----------------------------------------------------------------------------------------
void osInvalDCache_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osWritebackDCache_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osWritebackDCacheAll_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osSetIntMask_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0x3FFF01); }
void __osGetSR_recomp(uint8_t* rdram, recomp_context* ctx) { RET(ctx->status_reg); }
void __osSetSR_recomp(uint8_t* rdram, recomp_context* ctx) { ctx->status_reg = A0; }
void osVirtualToPhysical_recomp(uint8_t* rdram, recomp_context* ctx) { RET(A0 & 0x1FFFFFFF); }

// ---- recompiler runtime hooks ---------------------------------------------------------------------------
static void missing_function(uint8_t* rdram, recomp_context* ctx) { RET(0); }
recomp_func_t* (*sm_lookup)(uint32_t vram);
uint32_t sm_idle_park_entry;
int sm_pak_present;
recomp_func_t* get_function(int32_t vram) {
    uint32_t v = (uint32_t)vram;
    if (sm_lookup) return sm_lookup(v);
    size_t lo = 0, hi = sm_func_count;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (sm_func_table[mid].vram < v) lo = mid + 1; else hi = mid;
    }
    if (lo < sm_func_count && sm_func_table[lo].vram == v) return sm_func_table[lo].func;
    sm_log("get_function: no function at %08X", v);
    return missing_function;
}
void do_break(uint32_t vram) { sm_log("break at %08X", vram); }
void switch_error(const char* func, uint32_t vram, uint32_t jtbl) {
    sm_log("switch error in %s at %08X (table %08X)", func, vram, jtbl);
}
void pause_self(uint8_t* rdram) { sm_log("pause_self"); }
void recomp_syscall_handler(uint8_t* rdram, recomp_context* ctx, int32_t instruction_vram) {
    sm_log("syscall at %08X", (uint32_t)instruction_vram);
}
void cop0_status_write(recomp_context* ctx, gpr value) { ctx->status_reg = (uint32_t)value; }
gpr cop0_status_read(recomp_context* ctx) { return (gpr)(int32_t)ctx->status_reg; }

// ---- boot -----------------------------------------------------------------------------------------------
// A crash in the recompiled code says where it was, so it can be looked up with llvm-symbolizer.
static LONG WINAPI on_crash(EXCEPTION_POINTERS* e) {
    HMODULE m = GetModuleHandleA(NULL);
    sm_log("crash %08lX at exe+%llX (thread %d, entry %08X)", e->ExceptionRecord->ExceptionCode,
           (unsigned long long)((uint8_t*)e->ExceptionRecord->ExceptionAddress - (uint8_t*)m), g_cur ? g_cur->id : -1,
           g_cur ? g_cur->entry : 0);
    fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;
}

// SM_WATCH=1: every 3 seconds, print where the game thread is (for finding busy-waits).
static HANDLE g_main_thread;
static DWORD WINAPI watchdog(void* arg) {
    HMODULE m = GetModuleHandleA(NULL);
    for (;;) {
        Sleep(getenv("SM_WATCH_MS") ? atoi(getenv("SM_WATCH_MS")) : 3000);
        SuspendThread(g_main_thread);
        CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_CONTROL;
        GetThreadContext(g_main_thread, &c);
        char line[1024]; int n = snprintf(line, sizeof line, "watch (thread %d):", g_cur ? g_cur->id : -1);
        CONTEXT u = c; u.ContextFlags = CONTEXT_FULL; GetThreadContext(g_main_thread, &u);
        for (int d = 0; d < 16 && u.Rip && n < 1000; d++) {
            n += snprintf(line + n, sizeof line - n, " %llX", (unsigned long long)(u.Rip - (DWORD64)m));
            DWORD64 base; PRUNTIME_FUNCTION fe = RtlLookupFunctionEntry(u.Rip, &base, NULL);
            if (!fe) { u.Rip = *(DWORD64*)u.Rsp; u.Rsp += 8; continue; }
            void* hd; DWORD64 ef; RtlVirtualUnwind(0, base, u.Rip, fe, &u, &hd, &ef, NULL);
        }
        sm_log("%s", line);
        fflush(stderr);
        ResumeThread(g_main_thread);
    }
    return 0;
}

void sm_os_init(void) {
    SetUnhandledExceptionFilter(on_crash);
    if (getenv("SM_WATCH")) {
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_main_thread, 0, FALSE,
                        DUPLICATE_SAME_ACCESS);
        CreateThread(NULL, 0, watchdog, NULL, 0, NULL);
    }
    memset(g_threads, 0, sizeof g_threads);
    memset(g_timers, 0, sizeof g_timers);
    memset(g_event_mq, 0, sizeof g_event_mq);
    g_vi_mq = 0; g_vi_count = 1; g_fb_cur = g_fb_next = 0; g_cur = NULL; g_order = 0;
    if (!IsThreadAFiber()) { g_host_fiber = ConvertThreadToFiber(NULL); g_host_converted = 1; }
    else g_host_fiber = GetCurrentFiber();
}

// The boot "thread" runs the ROM entry point (zero BSS, then main). main starts the idle thread, which
// outranks it, and on hardware never gets the CPU back; here it simply ends.
void sm_os_boot(uint32_t entry, uint32_t sp) {
    SmThread* t = thread_new(SM_BOOT_THREAD, 0, entry, 0, sp, -1);
    t->state = T_READY; t->order = ++g_order;
    sm_os_run();
}

// ---- smaller calls ----------------------------------------------------------------------------------------
void osInvalICache_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osSetFpcCsr_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0x01000800); }
void __osSpSetPc_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osGetThreadPri_recomp(uint8_t* rdram, recomp_context* ctx) {
    SmThread* t = A0 ? thread_of(A0) : g_cur;
    RET(t ? t->pri : 0);
}
// osEepromRead/Write(mq, u8 address, u8* buffer): one 8-byte block
void osEepromRead_recomp(uint8_t* rdram, recomp_context* ctx) {
    for (uint32_t i = 0; i < 8; i++) MEM_B(i, (gpr)(int32_t)A2) = g_eeprom[((A1 & 0xFF) * 8 + i) & 2047];
    RET(0);
}
void osEepromWrite_recomp(uint8_t* rdram, recomp_context* ctx) {
    for (uint32_t i = 0; i < 8; i++) g_eeprom[((A1 & 0xFF) * 8 + i) & 2047] = MEM_B(i, (gpr)(int32_t)A2);
    RET(0);
}
// osEPiRawStartDma(handle, direction, devAddr, dramAddr, size): synchronous
void osEPiRawStartDma_recomp(uint8_t* rdram, recomp_context* ctx) {
    if (A1 == 0) rom_copy(A3, A2, STACK_ARG(0));
    RET(0);
}

// Debug: prints every thread's state, priority, the queue it waits on and who called the wait.
void sm_debug_threads(void) {
    static const char* names[] = { "free", "ready", "recv", "send", "stopped", "dead", "spin" };
    for (int i = 0; i < MAX_THREADS; i++) {
        SmThread* t = &g_threads[i];
        if (t->state == T_FREE) continue;
        sm_log("thread %d entry %08X pri %d %s mq %08X (valid %d) ra %08X", t->id, t->entry, t->pri, names[t->state],
                t->wait_mq, t->wait_mq ? mq_valid(t->wait_mq) : 0, t->wait_ra);
    }
}

// ---- more libultra calls some games make --------------------------------------------------------------------
void osAiGetStatus_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osDpSetNextBuffer_recomp(uint8_t* rdram, recomp_context* ctx) { post_event(OS_EVENT_DP); RET(0); }
void osContSetCh_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osContStartQuery_recomp(uint8_t* rdram, recomp_context* ctx) { sm_mq_send(A0, 0); RET(0); }
void osContGetQuery_recomp(uint8_t* rdram, recomp_context* ctx) {
    for (int p = 0; p < 4; p++) {
        uint32_t a = A0 + p * 4;
        MEM_H(0, (gpr)(int32_t)a) = p ? 0 : 0x0005; MEM_B(2, (gpr)(int32_t)a) = p ? 0 : sm_pak_present; MEM_B(3, (gpr)(int32_t)a) = p ? 8 : 0;
    }
}
void osContReset_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osMotorInit_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void __osMotorAccess_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void __osContRamRead_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void __osContRamWrite_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void __osPfsSelectBank_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void __osPiGetAccess_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osPiRelAccess_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osSiGetAccess_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osSiRelAccess_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osSiRawStartDma_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void __osSpRawReadIo_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void __osSpRawWriteIo_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void __osDisableInt_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void __osRestoreInt_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osGetCause_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
// libultra's own thread internals, reached from thread calls the game has compiled in. A yield with no queue
// means the running thread stopped itself.
void __osEnqueueAndYield_recomp(uint8_t* rdram, recomp_context* ctx) {
    sm_log("__osEnqueueAndYield(%08X) from thread %08X", A0, sm_current_thread());
    if (!g_cur) return;
    if (A0 == 0) g_cur->state = T_STOPPED; else g_cur->order = ++g_order;
    yield_to_scheduler();
}
void __osDequeueThread_recomp(uint8_t* rdram, recomp_context* ctx) { sm_log("__osDequeueThread(%08X, %08X)", A0, A1); }
void __osDispatchThread_recomp(uint8_t* rdram, recomp_context* ctx) { sm_log("__osDispatchThread"); if (g_cur) { g_cur->order = ++g_order; yield_to_scheduler(); } }

// EWJ3D calls osCreateMesgQueue through the OS layer (some games have it compiled in).
void osCreateMesgQueue_recomp(uint8_t* rdram, recomp_context* ctx) {
    W(A0) = 0; W(A0 + 4) = 0; W(A0 + 8) = 0; W(A0 + 0xC) = 0; W(A0 + 0x10) = (int32_t)A2; W(A0 + 0x14) = (int32_t)A1;
}

// ---- 64-bit helpers and the other calls some games leave to the runtime -----------------------------------
#define U64_ARG(hi, lo) (((uint64_t)(uint32_t)(hi) << 32) | (uint32_t)(lo))
#define RET64(v) do { uint64_t r_ = (uint64_t)(v); ctx->r2 = (gpr)(int32_t)(r_ >> 32); ctx->r3 = (gpr)(int32_t)r_; } while (0)
void __ull_div_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint64_t a = U64_ARG(ctx->r4, ctx->r5), b = U64_ARG(ctx->r6, ctx->r7); RET64(b ? a / b : 0);
}
void __ll_div_recomp(uint8_t* rdram, recomp_context* ctx) {
    int64_t a = (int64_t)U64_ARG(ctx->r4, ctx->r5), b = (int64_t)U64_ARG(ctx->r6, ctx->r7); RET64(b ? a / b : 0);
}
void __ll_mul_recomp(uint8_t* rdram, recomp_context* ctx) { RET64(U64_ARG(ctx->r4, ctx->r5) * U64_ARG(ctx->r6, ctx->r7)); }
void __ull_rem_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint64_t a = U64_ARG(ctx->r4, ctx->r5), b = U64_ARG(ctx->r6, ctx->r7); RET64(b ? a % b : 0);
}
void __ull_to_d_recomp(uint8_t* rdram, recomp_context* ctx) { ctx->f0.d = (double)U64_ARG(ctx->r4, ctx->r5); }
void __ull_to_f_recomp(uint8_t* rdram, recomp_context* ctx) { ctx->f0.fl = (float)U64_ARG(ctx->r4, ctx->r5); }
// osEPiReadIo(handle, devAddr, u32* data): one word of the ROM
void osEPiReadIo_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint32_t dev = A1 & 0x0FFFFFFF, v = 0;
    for (int i = 0; i < 4; i++) v = (v << 8) | (dev + i < g_sm.rom_size ? g_sm.rom[dev + i] : 0);
    W(A2) = (int32_t)v;
    RET(0);
}
void osEPiWriteIo_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osGetMemSize_recomp(uint8_t* rdram, recomp_context* ctx) { RET(sm_r32(0x80000318)); }
void osLeoDiskInit_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osSetTime_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osStopTimer_recomp(uint8_t* rdram, recomp_context* ctx) {
    for (int i = 0; i < 8; i++) if (g_timers[i].used && g_timers[i].timer == A0) g_timers[i].used = 0;
    RET(0);
}
void osGetThreadId_recomp(uint8_t* rdram, recomp_context* ctx) {
    SmThread* t = A0 ? thread_of(A0) : g_cur;
    RET(t ? t->id : 0);
}

// ---- Controller Pak: an empty one in memory, plugged into port 1 ----------------------------------------------
// Some games (Rayman 2) save only to a Controller Pak and stop at a menu when there is none.
#define PAK_PAGES 123
#define PAK_FILES 16
typedef struct { int used; uint16_t company; uint32_t game; uint8_t name[16], ext[4]; int size; uint8_t* data; } PakFile;
static PakFile g_pak[PAK_FILES];
static int pak_find(uint16_t company, uint32_t game, uint32_t name, uint32_t ext) {
    for (int i = 0; i < PAK_FILES; i++) {
        PakFile* f = &g_pak[i];
        if (!f->used || f->company != company || f->game != game) continue;
        int same = 1;
        for (int k = 0; k < 16 && same; k++) same = f->name[k] == sm_r8(name + k);
        for (int k = 0; k < 4 && same; k++) same = f->ext[k] == sm_r8(ext + k);
        if (same) return i;
    }
    return -1;
}
static int pak_used_pages(void) {
    int n = 0;
    for (int i = 0; i < PAK_FILES; i++) if (g_pak[i].used) n += (g_pak[i].size + 255) / 256;
    return n;
}
void osPfsInitPak_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osPfsRepairId_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
// osPfsFreeBlocks(pfs, s32* bytes_free)
void osPfsFreeBlocks_recomp(uint8_t* rdram, recomp_context* ctx) { W(A1) = (PAK_PAGES - pak_used_pages()) * 256; RET(0); }
// osPfsNumFiles(pfs, s32* max_files, s32* files_used)
void osPfsNumFiles_recomp(uint8_t* rdram, recomp_context* ctx) {
    int n = 0; for (int i = 0; i < PAK_FILES; i++) n += g_pak[i].used;
    W(A1) = PAK_FILES; W(A2) = n; RET(0);
}
// osPfsFindFile(pfs, company, game, name, ext, s32* file_no)
void osPfsFindFile_recomp(uint8_t* rdram, recomp_context* ctx) {
    int i = pak_find((uint16_t)A1, A2, A3, STACK_ARG(0));
    if (i < 0) { RET(5); return; }   // PFS_ERR_INVALID: no such file
    W(STACK_ARG(1)) = i; RET(0);
}
// osPfsAllocateFile(pfs, company, game, name, ext, s32 length, s32* file_no)
void osPfsAllocateFile_recomp(uint8_t* rdram, recomp_context* ctx) {
    int len = (int)STACK_ARG(1), i = pak_find((uint16_t)A1, A2, A3, STACK_ARG(0));
    if (i < 0) for (int k = 0; k < PAK_FILES; k++) if (!g_pak[k].used) { i = k; break; }
    if (i < 0) { RET(8); return; }   // PFS_DIR_FULL
    PakFile* f = &g_pak[i];
    if (!f->used) {
        if (pak_used_pages() + (len + 255) / 256 > PAK_PAGES) { RET(7); return; }   // PFS_DATA_FULL
        f->used = 1; f->company = (uint16_t)A1; f->game = A2;
        for (int k = 0; k < 16; k++) f->name[k] = sm_r8(A3 + k);
        for (int k = 0; k < 4; k++) f->ext[k] = sm_r8(STACK_ARG(0) + k);
        f->size = (len + 255) / 256 * 256; f->data = (uint8_t*)calloc(1, f->size);
    }
    W(STACK_ARG(2)) = i; RET(0);
}
// osPfsDeleteFile(pfs, company, game, name, ext)
void osPfsDeleteFile_recomp(uint8_t* rdram, recomp_context* ctx) {
    int i = pak_find((uint16_t)A1, A2, A3, STACK_ARG(0));
    if (i < 0) { RET(5); return; }
    free(g_pak[i].data); memset(&g_pak[i], 0, sizeof g_pak[i]); RET(0);
}
// osPfsFileState(pfs, file_no, OSPfsState*): u32 size, u32 game, u16 company, u16 pad, u8 ext[4], u8 name[16]
void osPfsFileState_recomp(uint8_t* rdram, recomp_context* ctx) {
    int i = (int)A1;
    if (i < 0 || i >= PAK_FILES || !g_pak[i].used) { RET(5); return; }
    PakFile* f = &g_pak[i]; uint32_t st = A2;
    W(st) = f->size; W(st + 4) = (int32_t)f->game; sm_w16(st + 8, f->company); sm_w16(st + 10, 0);
    for (int k = 0; k < 4; k++) sm_w8(st + 12 + k, f->ext[k]);
    for (int k = 0; k < 16; k++) sm_w8(st + 16 + k, f->name[k]);
    RET(0);
}
// osPfsReadWriteFile(pfs, file_no, u8 flag (0 read, 1 write), s32 offset, s32 size, u8* data)
void osPfsReadWriteFile_recomp(uint8_t* rdram, recomp_context* ctx) {
    int i = (int)A1, off = (int)A3, size = (int)STACK_ARG(0); uint32_t data = STACK_ARG(1);
    if (i < 0 || i >= PAK_FILES || !g_pak[i].used) { RET(5); return; }
    PakFile* f = &g_pak[i];
    if (off < 0 || size < 0 || off + size > f->size) { RET(5); return; }
    for (int k = 0; k < size; k++) {
        if (A2 & 0xFF) f->data[off + k] = sm_r8(data + k); else sm_w8(data + k, f->data[off + k]);
    }
    RET(0);
}
// No Rumble Pak.
void osMotorStart_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void osMotorStop_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void osUnmapTLBAll_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
// The game's own thread queue helpers: the OS layer keeps its own queues, so these do nothing.
void __osEnqueueThread_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void __osPopThread_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
