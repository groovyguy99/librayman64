#pragma once
#include <stdio.h>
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
static void install_crash_handler(void) {
#ifdef _WIN32
    AddVectoredExceptionHandler(1, on_crash);
#endif
}
