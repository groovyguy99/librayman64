// libray64 - minimal single-threaded N64 OS layer for the recompiled Earthworm Jim 3D code.
//
// libray64 does not boot the game. It resumes from a game-state image (ray64-state.bin) taken
// between two frames of the real game, and calls the game's own per-frame functions directly.
// The libultra calls those functions make are served here: message queues complete immediately,
// PI DMA copies straight out of the ROM image, the controller reads the host's input, and
// video / RSP / interrupt calls are no-ops.

#include "ray64_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int32_t* section_addresses = NULL;

#define A0 ((uint32_t)ctx->r4)
#define A1 ((uint32_t)ctx->r5)
#define A2 ((uint32_t)ctx->r6)
#define A3 ((uint32_t)ctx->r7)
#define STACK_ARG(n) ((uint32_t)MEM_W(0x10 + 4 * (n), ctx->r29))
#define RET(v) (ctx->r2 = (gpr)(int32_t)(v))

static uint64_t g_count;

// ---- libultra message queues (OSMesgQueue in RDRAM) -------------------------------------------
// +0 mtqueue, +4 fullqueue, +8 validCount, +0xC first, +0x10 msgCount, +0x14 msg array
int ray64_mq_send(uint8_t* rdram, uint32_t mq, uint32_t msg) {
    if (!mq) return -1;
    int32_t valid = MEM_W(0x8, (gpr)(int32_t)mq), count = MEM_W(0x10, (gpr)(int32_t)mq);
    if (count <= 0 || valid >= count) return -1;
    int32_t first = MEM_W(0xC, (gpr)(int32_t)mq);
    uint32_t arr = (uint32_t)MEM_W(0x14, (gpr)(int32_t)mq);
    MEM_W(4 * ((first + valid) % count), (gpr)(int32_t)arr) = (int32_t)msg;
    MEM_W(0x8, (gpr)(int32_t)mq) = valid + 1;
    return 0;
}

static int mq_recv(uint8_t* rdram, uint32_t mq, uint32_t out) {
    int32_t valid = MEM_W(0x8, (gpr)(int32_t)mq);
    if (valid <= 0) return -1;
    int32_t first = MEM_W(0xC, (gpr)(int32_t)mq), count = MEM_W(0x10, (gpr)(int32_t)mq);
    uint32_t arr = (uint32_t)MEM_W(0x14, (gpr)(int32_t)mq);
    if (out) MEM_W(0, (gpr)(int32_t)out) = MEM_W(4 * first, (gpr)(int32_t)arr);
    MEM_W(0xC, (gpr)(int32_t)mq) = (first + 1) % count;
    MEM_W(0x8, (gpr)(int32_t)mq) = valid - 1;
    return 0;
}

void osCreateMesgQueue_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint32_t mq = A0;
    MEM_W(0x0, (gpr)(int32_t)mq) = 0;
    MEM_W(0x4, (gpr)(int32_t)mq) = 0;
    MEM_W(0x8, (gpr)(int32_t)mq) = 0;
    MEM_W(0xC, (gpr)(int32_t)mq) = 0;
    MEM_W(0x10, (gpr)(int32_t)mq) = (int32_t)A2;
    MEM_W(0x14, (gpr)(int32_t)mq) = (int32_t)A1;
}
void osSendMesg_recomp(uint8_t* rdram, recomp_context* ctx) { RET(ray64_mq_send(rdram, A0, A1)); }
void osRecvMesg_recomp(uint8_t* rdram, recomp_context* ctx) {
    int r = mq_recv(rdram, A0, A1);
    if (r != 0 && A2 /* OS_MESG_BLOCK */) {
        // Nothing can arrive in a single-threaded runtime; report once per queue address.
        static uint32_t last;
        { static int n; if (n++ < 4) ray64_log("blocking osRecvMesg on empty queue %08X (continuing)", A0); }
        if (A1) MEM_W(0, (gpr)(int32_t)A1) = 0;
        r = 0;
    }
    RET(r);
}
void osSetEventMesg_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osViSetEvent_recomp(uint8_t* rdram, recomp_context* ctx) {}

// ---- threads: libray64 never runs other game threads ------------------------------------------
void osCreateThread_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osStartThread_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osSetThreadPri_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osDequeueThread_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osDispatchThread_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osEnqueueAndYield_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osDisableInt_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void __osRestoreInt_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osSetIntMask_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0x3FFF01); }
void __osGetCause_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osInitialize_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osCreatePiManager_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osCreateViManager_recomp(uint8_t* rdram, recomp_context* ctx) {}

// ---- time ---------------------------------------------------------------------------------------
void ray64_runtime_advance_frame(void) { g_count += 46875000ull / 30; }
void osGetCount_recomp(uint8_t* rdram, recomp_context* ctx) { g_count += 10; RET((uint32_t)g_count); }
void osGetTime_recomp(uint8_t* rdram, recomp_context* ctx) {
    g_count += 10;
    ctx->r2 = (gpr)(int32_t)(uint32_t)(g_count >> 32);
    ctx->r3 = (gpr)(int32_t)(uint32_t)g_count;
}

// ---- caches / addresses --------------------------------------------------------------------------
void osWritebackDCache_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osWritebackDCacheAll_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osInvalDCache_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osInvalICache_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osVirtualToPhysical_recomp(uint8_t* rdram, recomp_context* ctx) { RET(A0 & 0x1FFFFFFF); }

// ---- PI: ROM DMA straight from the ROM image -------------------------------------------------------
static void rom_copy(uint8_t* rdram, uint32_t dram, uint32_t dev, uint32_t size) {
    dev &= 0x0FFFFFFF;
    dram &= 0x007FFFFF;
    for (uint32_t i = 0; i < size; i++) {
        uint32_t d = dram + i;
        if (d >= RAY64_RDRAM_SIZE) break;
        rdram[d ^ 3] = (dev + i < g_ray64.rom_size) ? g_ray64.rom[dev + i] : 0;
    }
}
void osCartRomInit_recomp(uint8_t* rdram, recomp_context* ctx) {
    // OSPiHandle in libray64's private RAM: +0xC baseAddress (KSEG1 cart).
    uint32_t h = RAY64_PIHANDLE_ADDR;
    for (int i = 0; i < 0x74; i += 4) MEM_W(i, (gpr)(int32_t)h) = 0;
    MEM_W(0xC, (gpr)(int32_t)h) = (int32_t)0xB0000000u;
    RET(h);
}
void osPiStartDma_recomp(uint8_t* rdram, recomp_context* ctx) {
    // (mb, pri, direction, devAddr, vAddr, nbytes, mq)
    uint32_t mb = A0, dir = A2, dev = A3, vaddr = STACK_ARG(0), n = STACK_ARG(1), mq = STACK_ARG(2);
    if (dir == 0) rom_copy(rdram, vaddr, dev, n);
    ray64_mq_send(rdram, mq, mb);
    RET(0);
}
void osEPiStartDma_recomp(uint8_t* rdram, recomp_context* ctx) {
    // (handle, OSIoMesg* mb, direction): mb +4 retQueue, +8 dramAddr, +0xC devAddr, +0x10 size
    uint32_t mb = A1, dir = A2;
    uint32_t mq = (uint32_t)MEM_W(0x4, (gpr)(int32_t)mb);
    uint32_t dram = (uint32_t)MEM_W(0x8, (gpr)(int32_t)mb);
    uint32_t dev = (uint32_t)MEM_W(0xC, (gpr)(int32_t)mb);
    uint32_t size = (uint32_t)MEM_W(0x10, (gpr)(int32_t)mb);
    if (dir == 0) rom_copy(rdram, dram, dev, size);
    ray64_mq_send(rdram, mq, mb);
    RET(0);
}
void __osPiGetAccess_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osPiRelAccess_recomp(uint8_t* rdram, recomp_context* ctx) {}

// ---- SI: controller = host input -------------------------------------------------------------------
static uint32_t g_si_mq;
void osContInit_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osContSetCh_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osContStartReadData_recomp(uint8_t* rdram, recomp_context* ctx) {
    g_si_mq = A0;
    ray64_mq_send(rdram, A0, 0);
    RET(0);
}
void osContGetReadData_recomp(uint8_t* rdram, recomp_context* ctx) {
    // OSContPad[4]: u16 button, s8 stick_x, s8 stick_y, u8 errno (stride 6)
    uint32_t p = A0;
    for (int c = 0; c < 4; c++) {
        uint32_t a = p + 6 * c;
        const Ray64Pad* pad = (c == 0) ? &g_ray64.pad : NULL;
        MEM_HU(0, (gpr)(int32_t)a) = pad ? pad->buttons : 0;
        MEM_B(2, (gpr)(int32_t)a) = pad ? pad->stick_x : 0;
        MEM_B(3, (gpr)(int32_t)a) = pad ? pad->stick_y : 0;
        MEM_BU(4, (gpr)(int32_t)a) = (c == 0) ? 0 : 8; // CONT_NO_RESPONSE_ERROR for 2-4
    }
}
void __osSiGetAccess_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osSiRelAccess_recomp(uint8_t* rdram, recomp_context* ctx) {}
void __osSiRawStartDma_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osEepromRead_recomp(uint8_t* rdram, recomp_context* ctx) { RET(-1); }
void osEepromWrite_recomp(uint8_t* rdram, recomp_context* ctx) { RET(-1); }
void __osContRamRead_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void __osContRamWrite_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void __osPfsSelectBank_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void __osMotorAccess_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void osMotorInit_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }

// ---- VI / SP / DP / audio interface: the host renders and mixes -----------------------------------------------
void osViBlack_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osViSetMode_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osViSetSpecialFeatures_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osViSwapBuffer_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osViGetCurrentFramebuffer_recomp(uint8_t* rdram, recomp_context* ctx) { RET(RAY64_FRAMEBUFFER); }
void osViGetNextFramebuffer_recomp(uint8_t* rdram, recomp_context* ctx) { RET(RAY64_FRAMEBUFFER); }
void ray64_audio_sp_task(uint32_t task_addr);
void ray64_audio_ai_buffer(uint32_t addr, uint32_t len);
uint32_t ray64_audio_ai_length(void);
extern uint32_t g_ray64_ai_freq;
void osSpTaskLoad_recomp(uint8_t* rdram, recomp_context* ctx) { ray64_audio_sp_task((uint32_t)A0); }
void osSpTaskStartGo_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osSpTaskYield_recomp(uint8_t* rdram, recomp_context* ctx) {}
void osSpTaskYielded_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void __osSpRawReadIo_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void __osSpRawWriteIo_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osDpSetNextBuffer_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osAiGetLength_recomp(uint8_t* rdram, recomp_context* ctx) { RET(ray64_audio_ai_length()); }
void osAiGetStatus_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osAiSetFrequency_recomp(uint8_t* rdram, recomp_context* ctx) { g_ray64_ai_freq = (uint32_t)A0; RET(A0); }
void osAiSetNextBuffer_recomp(uint8_t* rdram, recomp_context* ctx) { ray64_audio_ai_buffer((uint32_t)A0, (uint32_t)A1); RET(0); }

// ---- recompiler support --------------------------------------------------------------------------------
recomp_func_t* get_function(int32_t vram) {
    uint32_t v = (uint32_t)vram;
    unsigned lo = 0, hi = ray64_func_count;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (ray64_func_table[mid].vram < v) lo = mid + 1; else hi = mid;
    }
    if (lo < ray64_func_count && ray64_func_table[lo].vram == v) return ray64_func_table[lo].func;
    ray64_log("get_function: no function at %08X", v);
    return ray64_missing_function;
}
void ray64_missing_function(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void do_break(uint32_t vram) { ray64_log("break at %08X", vram); }
void switch_error(const char* func, uint32_t vram, uint32_t jtbl) {
    ray64_log("switch error in %s at %08X (table %08X)", func, vram, jtbl);
}
void pause_self(uint8_t* rdram) { ray64_log("pause_self"); }
void recomp_syscall_handler(uint8_t* rdram, recomp_context* ctx, int32_t instruction_vram) {
    ray64_log("syscall at %08X", (uint32_t)instruction_vram);
}
void cop0_status_write(recomp_context* ctx, gpr value) { ctx->status_reg = (uint32_t)value; }
gpr cop0_status_read(recomp_context* ctx) { return (gpr)(int32_t)ctx->status_reg; }

// ---- referenced only through the indirect-call table --------------------------------------------------
void osJamMesg_recomp(uint8_t* rdram, recomp_context* ctx) { RET(ray64_mq_send(rdram, A0, A1)); }
void osGetThreadPri_recomp(uint8_t* rdram, recomp_context* ctx) { RET(10); }
void osSetTimer_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osEPiRawStartDma_recomp(uint8_t* rdram, recomp_context* ctx) {
    // (handle, direction, devAddr, dramAddr, size)
    if (A1 == 0) rom_copy(rdram, A3, A2, STACK_ARG(0));
    RET(0);
}
void __osSetFpcCsr_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0x01000800); }
void __osSpSetPc_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }

// ---- Rayman 2 extras -----------------------------------------------------------------------------------
void __osEnqueueThread_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void __osPopThread_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osDestroyThread_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osGetThreadId_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void osContStartQuery_recomp(uint8_t* rdram, recomp_context* ctx) { ray64_mq_send(rdram, A0, 0); RET(0); }
void osContGetQuery_recomp(uint8_t* rdram, recomp_context* ctx) {
    for (int p = 0; p < 4; p++) {
        uint32_t a = A0 + p * 4;
        MEM_H(0, (gpr)(int32_t)a) = p ? 0 : 0x0005;
        MEM_B(2, (gpr)(int32_t)a) = 0;
        MEM_B(3, (gpr)(int32_t)a) = p ? 8 : 0;
    }
    RET(0);
}
void osContReset_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osMotorStart_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
void osMotorStop_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
#define PFS_STUB(n) void n##_recomp(uint8_t* rdram, recomp_context* ctx) { RET(1); }
PFS_STUB(osPfsAllocateFile) PFS_STUB(osPfsDeleteFile) PFS_STUB(osPfsFileState) PFS_STUB(osPfsFindFile)
PFS_STUB(osPfsFreeBlocks) PFS_STUB(osPfsInitPak) PFS_STUB(osPfsNumFiles) PFS_STUB(osPfsReadWriteFile)
PFS_STUB(osPfsRepairId)
void osSetTime_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osUnmapTLBAll_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
void osViSetYScale_recomp(uint8_t* rdram, recomp_context* ctx) { RET(0); }
