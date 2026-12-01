// Debug tracing (RAY64_TRACE builds only): function entry counts, a shadow call stack rebuilt from
// stack pointers, and a memory watch that prints the call stack when a word changes.
#include "ray64_internal.h"
#include <stdio.h>
#include <string.h>
#ifdef RAY64_TRACE_ON
extern uint32_t g_ray64_cur_so; extern int g_ray64_trace_only_main; uint32_t ray64_main_actor(void);
static uint32_t counts[0x110000 / 4];
static struct { uint32_t fn, sp; } stk[256]; static int depth;
static uint32_t under_fn, bp_fn; static int bp_n;
RAY64_API void ray64_trace_bp(uint32_t fn) { bp_fn = fn; bp_n = 0; }
static void print_stack(char* buf, size_t n);
RAY64_API void ray64_trace_under(uint32_t fn) { under_fn = fn; }
static uint32_t watch_addr, watch_last; static int watch_n;
RAY64_API void ray64_trace_only_main(int on) { g_ray64_trace_only_main = on; }
RAY64_API void ray64_trace_watch(uint32_t addr) { watch_addr = addr; watch_last = addr ? ray64_r32(addr) : 0; watch_n = 0; }
static void print_stack(char* buf, size_t n) {
    size_t o = 0;
    for (int i = 0; i < depth && o + 12 < n; i++) o += snprintf(buf + o, n - o, "%s%08X", i ? ">" : "", stk[i].fn);
}
void ray64_trace_hit(unsigned v, unsigned sp) {
    if (watch_addr) {
        uint32_t cur = ray64_r32(watch_addr);
        if (cur != watch_last && watch_n < 64) {
            char b[3000]; print_stack(b, sizeof b); watch_n++;
            ray64_log("watch %08X: %08X -> %08X before %08X; stack %s", watch_addr, watch_last, cur, v, b);
        }
        watch_last = cur;
    }
    while (depth && stk[depth - 1].sp <= sp) depth--;
    if (depth < 256) { stk[depth].fn = v; stk[depth].sp = sp; depth++; }
    if (v == bp_fn && bp_n < 400) { char b[3000]; print_stack(b, sizeof b); bp_n++; ray64_log("bp %08X n(%.2f %.2f %.2f) so %08X a0 %08X a1 %08X a2 %08X a3 %08X stk %08X %08X %08X %08X %08X stack %s", v, ray64_rf((uint32_t)g_ray64.ctx.r5), ray64_rf((uint32_t)g_ray64.ctx.r5+4), ray64_rf((uint32_t)g_ray64.ctx.r5+8), g_ray64_cur_so, (uint32_t)g_ray64.ctx.r4, (uint32_t)g_ray64.ctx.r5, (uint32_t)g_ray64.ctx.r6, (uint32_t)g_ray64.ctx.r7, ray64_r32(sp+0x10), ray64_r32(sp+0x14), ray64_r32(sp+0x18), ray64_r32(sp+0x1C), ray64_r32(sp+0x20), b); }
    if (g_ray64_trace_only_main && g_ray64_cur_so != ray64_main_actor()) return;
    if (under_fn) { int k = 0; for (int j = 0; j < depth - 1; j++) if (stk[j].fn == under_fn) { k = 1; break; } if (!k) return; }
    uint32_t i = (v - 0x80000000u) >> 2; if (i < sizeof counts / 4) counts[i]++;
}
RAY64_API void ray64_trace_reset(void) { memset(counts, 0, sizeof counts); }
RAY64_API void ray64_trace_dump(const char* path) {
    FILE* f = fopen(path, "w"); if (!f) return;
    for (uint32_t i = 0; i < sizeof counts / 4; i++) if (counts[i]) fprintf(f, "%08X %u\n", 0x80000000u + i * 4, counts[i]);
    fclose(f);
}
#else
RAY64_API void ray64_trace_bp(uint32_t fn) { (void)fn; }
RAY64_API void ray64_trace_under(uint32_t fn) { (void)fn; }
RAY64_API void ray64_trace_only_main(int on) { (void)on; }
RAY64_API void ray64_trace_watch(uint32_t addr) { (void)addr; }
RAY64_API void ray64_trace_reset(void) {}
RAY64_API void ray64_trace_dump(const char* path) { (void)path; }
#endif
RAY64_API void ray64_debug_dump(const char* path) {
    FILE* f = fopen(path, "wb"); if (!f) return; fwrite(g_ray64.rdram, 1, RAY64_GAME_RAM_SIZE, f); fclose(f);
}
RAY64_API uint8_t* ray64_debug_rdram(void) { return g_ray64.rdram; }
