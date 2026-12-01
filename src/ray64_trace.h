#pragma once
#ifdef RAY64_TRACE_ON
void ray64_trace_hit(unsigned vram, unsigned sp);
#define RAY64_TRACE(v, sp) ray64_trace_hit(v, sp)
#else
#define RAY64_TRACE(v, sp) ((void)0)
#endif
