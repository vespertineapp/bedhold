/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A streaming example for little-endian 16-bit PCM WAV files. */
#include "bedhold.h"
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BLOCK = 1024 };
typedef struct { FILE *file; unsigned channels; uint32_t frames; } wav;
static float scene[BLOCK * BH_MAX_CHANNELS], bed[BLOCK * BH_MAX_CHANNELS];
static float output[(BLOCK + BH_FADE) * BH_MAX_CHANNELS];

static uint32_t le(const unsigned char *p, int n)
{
    uint32_t x = 0;
    while (n) x = (x << 8) | p[--n];
    return x;
}

static void put(unsigned char *p, uint32_t x, int n)
{
    while (n--) {
        *p++ = (unsigned char)(x & 255);
        x >>= 8;
    }
}

static int header(wav *w)
{
    unsigned char h[16];
    FILE *f = w->file;
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h+8, "WAVE", 4))
        return 0;
    uint32_t left = le(h+4, 4);
    if (left < 4) return 0;
    left -= 4;
    while (left >= 8 && fread(h, 1, 8, f) == 8) {
        uint32_t bytes = le(h+4, 4), pad = bytes & 1;
        left -= 8;
        if (bytes > left || pad > left - bytes) return 0;
        left -= bytes + pad;
        if (!memcmp(h, "data", 4)) {
            if (!w->channels || !bytes || bytes % (2 * w->channels)) return 0;
            w->frames = bytes / (2 * w->channels);
            return 1;
        }
        if (!memcmp(h, "fmt ", 4)) {
            if (w->channels || bytes < 16 || fread(h, 1, 16, f) != 16) return 0;
            w->channels = le(h+2, 2);
            if (!w->channels || w->channels > BH_MAX_CHANNELS || le(h, 2) != 1 ||
                le(h+4, 4) != BH_RATE || le(h+8, 4) != BH_RATE * 2 * w->channels ||
                le(h+12, 2) != 2 * w->channels || le(h+14, 2) != 16) return 0;
            bytes -= 16;
        }
#if LONG_MAX < UINT32_MAX
        if (bytes + pad > LONG_MAX) return 0;
#endif
        if (fseek(f, (long)(bytes + pad), SEEK_CUR)) return 0;
    }
    return 0;
}

static int read_pcm(FILE *f, float *pcm, size_t count)
{
    unsigned char bytes[2 * BLOCK * BH_MAX_CHANNELS];
    if (fread(bytes, 2, count, f) != count) return 0;
    for (size_t i = 0; i < count; ++i) {
        int x = (int)le(bytes + 2*i, 2);
        pcm[i] = (float)(x >= 32768 ? x - 65536 : x) / 32768;
    }
    return 1;
}

static int process(bh *b, bh_event event, size_t frames, size_t rendered, unsigned channels, FILE *dest)
{
    size_t n;
    if (bh_process(b, event, bed, frames, scene, rendered, output, BLOCK + BH_FADE, &n))
        return 0;
    unsigned char bytes[2 * (BLOCK + BH_FADE) * BH_MAX_CHANNELS];
    for (size_t i = 0; i < n * channels; ++i) {
        long x = lroundf(output[i] * 32768);
        if (x < -32768) x = -32768;
        if (x > 32767) x = 32767;
        put(bytes + 2*i, (uint32_t)x, 2);
    }
    return fwrite(bytes, 2, n * channels, dest) == n * channels;
}

static int render(bh *b, wav a, wav m, uint32_t at, FILE *dest)
{
    unsigned char h[44] = {0};
    memcpy(h, "RIFF", 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    memcpy(h + 36, "data", 4);
    unsigned width = 2 * a.channels;
    uint32_t length = width * a.frames;
    put(h+4, length + 36, 4);
    put(h+16, 16, 4);
    put(h+20, 1, 2);
    put(h+22, a.channels, 2);
    put(h+24, BH_RATE, 4);
    put(h+28, BH_RATE * width, 4);
    put(h+32, width, 2);
    put(h+34, 16, 2);
    put(h+40, length, 4);
    if (fwrite(h, 1, sizeof h, dest) != sizeof h) return 0;
    for (uint32_t pos = 0; pos < a.frames;) {
        uint32_t n = (pos < at ? at : a.frames) - pos;
        if (n > BLOCK) n = BLOCK;
        if (!read_pcm(a.file, scene, n * a.channels) || !read_pcm(m.file, bed, n * a.channels))
            return 0;
        bh_event event = pos == at ? BH_FAULT : BH_AUDIO;
        if (!process(b, event, n, pos < at ? n : 0, a.channels, dest)) return 0;
        pos += n;
    }
    return process(b, BH_END, 0, 0, a.channels, dest);
}

int main(int argc, char **argv)
{
    if (argc != 5 || !argv[3][0] || strspn(argv[3], "0123456789") != strlen(argv[3])) {
        fprintf(stderr, "Usage: bedhold-wav scene.wav bed.wav fault-frame output.wav\n");
        return 2;
    }
    errno = 0;
    unsigned long long at = strtoull(argv[3], NULL, 10);
    if (errno || at > UINT32_MAX) return 2;
    wav a = { .file = fopen(argv[1], "rb") }, m = { .file = fopen(argv[2], "rb") };
    int ok = 0;
    bh *b = NULL;
    if (!a.file || !m.file || !header(&a) || !header(&m) ||
        a.channels != m.channels || a.frames != m.frames || at >= a.frames) {
        fprintf(stderr, "Use matching 48 kHz PCM16 WAVs and a zero-based frame within them.\n");
    } else if (bh_create(&b, (int)a.channels, -1) != BH_OK) {
        fprintf(stderr, "Cannot create Bedhold.\n");
    } else {
        FILE *dest = fopen(argv[4], "wbx");
        if (!dest) perror(argv[4]);
        else {
            ok = render(b, a, m, (uint32_t)at, dest);
            if (fclose(dest)) ok = 0;
            if (!ok) {
                fprintf(stderr, "Truncated input or output error.\n");
                remove(argv[4]);
            }
        }
    }
    bh_destroy(b);
    if (a.file) fclose(a.file);
    if (m.file) fclose(m.file);
    return ok ? 0 : 1;
}
