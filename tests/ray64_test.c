// Headless smoke test: load ROM + state, tick frames with stick input, print Rayman's position.
// On Windows a crash prints the faulting function (build_dbg.bat gives symbols).
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
static LONG WINAPI on_crash(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    HANDLE h = GetCurrentProcess();
    SymInitialize(h, NULL, TRUE);
    printf("CRASH at %p (address %p)\n", e->ExceptionRecord->ExceptionAddress, (void*)e->ExceptionRecord->ExceptionInformation[1]);
    char buf[sizeof(SYMBOL_INFO) + 256];
    SYMBOL_INFO* si = (SYMBOL_INFO*)buf;
    si->SizeOfStruct = sizeof(SYMBOL_INFO); si->MaxNameLen = 255;
    DWORD64 d = 0;
    if (SymFromAddr(h, (DWORD64)e->ExceptionRecord->ExceptionAddress, &d, si)) printf("  in %s+0x%llx\n", si->Name, (unsigned long long)d);
    void* st[24]; USHORT n = CaptureStackBackTrace(0, 24, st, NULL);
    for (USHORT i = 0; i < n; i++) if (SymFromAddr(h, (DWORD64)st[i], &d, si)) printf("  #%d %s+0x%llx\n", i, si->Name, (unsigned long long)d);
    fflush(stdout);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif
static uint8_t* slurp(const char* p, size_t* n) {
    FILE* f = fopen(p, "rb"); if (!f) { printf("cannot open %s\n", p); exit(1); }
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b;
}
static void lg(const char* m) { printf("%s\n", m); fflush(stdout); }
int main(int argc, char** argv) {
    size_t rn, sn;
    setvbuf(stdout, NULL, _IONBF, 0);
#ifdef _WIN32
    AddVectoredExceptionHandler(1, on_crash);
#endif
    uint8_t* rom = slurp(argc > 1 ? argv[1] : "recomp/roms/rayman2.us.z64", &rn);
    uint8_t* st = slurp(argc > 2 ? argv[2] : "tests/learn10_a.bin", &sn);
    int frames = argc > 3 ? atoi(argv[3]) : 120;
    ray64_register_debug_print_function(lg);
    if (!ray64_global_init(rom, rn, st, sn, NULL)) return 1;
    int id = ray64_rayman_create(0, 0, 0);
    Ray64Inputs in = {0}; Ray64State s;
    for (int i = 0; i < frames; i++) {
        in.stick_y = (i > 10 && i < 70) ? 1.0f : 0.0f;
        in.button_a = (i >= 80 && i < 95);
        ray64_rayman_tick(id, &in, &s, NULL);
        if (i % 10 == 0 || i == frames - 1) printf("f%3d pos %.2f %.2f %.2f\n", i, s.position[0], s.position[1], s.position[2]);
    }
    printf("done\n");
    return 0;
}
