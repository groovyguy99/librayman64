// Run Rayman walking + jumping with audio ticks; write tests/rayman_audio.wav.
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t* slurp(const char* p, size_t* n) {
    FILE* f = fopen(p, "rb"); if (!f) { printf("cannot open %s\n", p); exit(1); }
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b;
}
static void lg(const char* m) { if (!strstr(m, "osRecv")) printf("%s\n", m); }
int main(int argc, char** argv) {
    size_t rn, sn;
    uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn);
    uint8_t* st = slurp(argc > 1 ? argv[1] : "tests/learn10_a.bin", &sn);
    ray64_register_debug_print_function(lg);
    if (!ray64_global_init(rom, rn, st, sn, NULL)) return 1;
    int id = ray64_rayman_create(0, 0, 0);
    static int16_t pcm[44100 * 2 * 30]; uint32_t total = 0, queued = 0;
    Ray64Inputs in = {0}; Ray64State s; static int16_t buf[4096 * 2];
    int frames = 600; float peak = 0;
    for (int i = 0; i < frames; i++) {
        memset(&in, 0, sizeof in);
        if (getenv("IDLE")) { } else if (i > 60) in.stick_y = 1;
        if (!getenv("IDLE") && i % 90 == 80) in.button_a = 1;
        ray64_rayman_tick(id, &in, &s, NULL);
        uint32_t n = ray64_audio_tick(queued, 1100, buf);
        if (total + n < sizeof pcm / 4) { memcpy(pcm + total * 2, buf, n * 4); total += n; }
        for (uint32_t k = 0; k < n * 2; k++) if (abs(buf[k]) > peak) peak = abs(buf[k]);
        if (i % 60 == 0) printf("f%d n %u total %u peak %.0f rate %u\n", i, n, total, peak, ray64_audio_sample_rate());
    }
    FILE* f = fopen("tests/rayman_audio.wav", "wb");
    uint32_t rate = ray64_audio_sample_rate(), bytes = total * 4, v;
    fwrite("RIFF", 1, 4, f); v = 36 + bytes; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); uint16_t h = 1; fwrite(&h, 2, 1, f); h = 2; fwrite(&h, 2, 1, f);
    fwrite(&rate, 4, 1, f); v = rate * 4; fwrite(&v, 4, 1, f); h = 4; fwrite(&h, 2, 1, f); h = 16; fwrite(&h, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f); fwrite(pcm, 1, bytes, f); fclose(f);
    printf("wrote %u frames\n", total);
    return 0;
}
