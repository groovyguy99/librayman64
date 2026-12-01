// SHA-1 of the loaded ROM (in N64 byte order), so the state maker can tell the one version of the game it was
// made for from any other dump. Written from the FIPS 180-4 description.
#include "sm.h"
#include <stdio.h>
#include <string.h>

static uint32_t rol(uint32_t v, int n) { return v << n | v >> (32 - n); }

static void block(uint32_t h[5], const uint8_t* p) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6; }
        uint32_t t = rol(a, 5) + f + e + k + w[i];
        e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

int sm_rom_sha1_is(const char* hex) {
    uint32_t h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    const uint8_t* p = g_sm.rom;
    uint64_t n = g_sm.rom_size, i = 0;
    for (; i + 64 <= n; i += 64) block(h, p + i);
    uint8_t last[128] = { 0 };
    size_t rest = (size_t)(n - i);
    memcpy(last, p + i, rest);
    last[rest] = 0x80;
    size_t len = rest + 9 <= 64 ? 64 : 128;
    uint64_t bits = n * 8;
    for (int k = 0; k < 8; k++) last[len - 1 - k] = (uint8_t)(bits >> (k * 8));
    block(h, last);
    if (len == 128) block(h, last + 64);
    char got[41];
    for (int k = 0; k < 5; k++) snprintf(got + k * 8, 9, "%08x", h[k]);
    if (strcmp(got, hex) == 0) return 1;
    sm_log("this ROM's SHA-1 is %s; the state maker needs %s (the USA release, unmodified)", got, hex);
    return 0;
}
