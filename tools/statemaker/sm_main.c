// State maker helpers shared by every game: loading the ROM, what IPL3 leaves, memory access, saving.
#include "sm.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

SmGlobal g_sm;
const SmFuncEntry* sm_func_table;
size_t sm_func_count;

void sm_log(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    fprintf(stderr, "[statemaker] "); vfprintf(stderr, fmt, ap); fputc('\n', stderr);
    va_end(ap);
}

int sm_load(const char* path, const char* name, const char* code4) {
    FILE* f = fopen(path, "rb");
    if (!f) { sm_log("cannot open %s", path); return 0; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = (uint8_t*)malloc(n);
    fread(b, 1, n, f); fclose(f);
    if (b[0] == 0x37) for (long i = 0; i + 1 < n; i += 2) { uint8_t t = b[i]; b[i] = b[i + 1]; b[i + 1] = t; }
    else if (b[0] == 0x40) for (long i = 0; i + 3 < n; i += 4) { uint8_t t0 = b[i], t1 = b[i + 1]; b[i] = b[i + 3]; b[i + 1] = b[i + 2]; b[i + 2] = t1; b[i + 3] = t0; }
    if (b[0] != 0x80 || memcmp(b + 0x3B, code4, 4) != 0) { sm_log("this is not %s", name); return 0; }
    g_sm.rom = b; g_sm.rom_size = (uint32_t)n;
    g_sm.rdram = (uint8_t*)calloc(1, SM_RDRAM_SIZE);
    return 1;
}

uint32_t sm_r32(uint32_t a) { return *(uint32_t*)(g_sm.rdram + (a & (SM_RDRAM_SIZE - 1))); }
void sm_w32(uint32_t a, uint32_t v) { *(uint32_t*)(g_sm.rdram + (a & (SM_RDRAM_SIZE - 1))) = v; }
uint16_t sm_r16(uint32_t a) { return *(uint16_t*)(g_sm.rdram + ((a ^ 2) & (SM_RDRAM_SIZE - 1))); }
uint8_t sm_r8(uint32_t a) { return g_sm.rdram[(a ^ 3) & (SM_RDRAM_SIZE - 1)]; }
void sm_w8(uint32_t a, uint8_t v) { g_sm.rdram[(a ^ 3) & (SM_RDRAM_SIZE - 1)] = v; }
void sm_w16(uint32_t a, uint16_t v) { *(uint16_t*)(g_sm.rdram + ((a ^ 2) & (SM_RDRAM_SIZE - 1))) = v; }

void sm_ipl3(uint32_t entry, uint32_t mem_size) {
    for (uint32_t i = 0; i < 0x100000 && 0x1000 + i + 4 <= g_sm.rom_size; i += 4) {
        const uint8_t* s = g_sm.rom + 0x1000 + i;
        sm_w32(entry + i, (uint32_t)s[0] << 24 | s[1] << 16 | s[2] << 8 | s[3]);
    }
    sm_w32(0x80000300, 1);            // osTvType: NTSC
    sm_w32(0x80000304, 0);            // osRomType
    sm_w32(0x80000308, 0xB0000000);   // osRomBase
    sm_w32(0x8000030C, 0);            // osResetType: cold
    sm_w32(0x80000318, mem_size);     // osMemSize
}

int sm_save(const char* path, uint32_t keep_below) {
    uint8_t* out = (uint8_t*)calloc(1, SM_RDRAM_SIZE);
    for (uint32_t i = 0; i < keep_below; i++) out[i] = g_sm.rdram[i ^ 3];
    FILE* f = fopen(path, "wb");
    if (!f) { sm_log("cannot write %s", path); free(out); return 0; }
    fwrite(out, 1, SM_RDRAM_SIZE, f); fclose(f); free(out);
    sm_log("wrote %s", path);
    return 1;
}

int sm_save_native(const char* path, uint32_t size) {
    FILE* f = fopen(path, "wb");
    if (!f) { sm_log("cannot write %s", path); return 0; }
    fwrite(g_sm.rdram, 1, size, f); fclose(f);
    sm_log("wrote %s", path);
    return 1;
}
