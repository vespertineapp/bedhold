/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A streaming example for little-endian 16-bit PCM WAV files. */
#include "bedhold.h"
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BLOCK = 1024, CAPACITY = BLOCK + BH_WINDOW };
typedef struct { FILE *file; unsigned channels; uint32_t frames; } wav;
static float scene[BLOCK * BH_MAX_CHANNELS], bed[BLOCK * BH_MAX_CHANNELS];
static float output[CAPACITY * BH_MAX_CHANNELS];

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
    if (bh_process(b, event, bed, frames, scene, rendered, output, CAPACITY, &n))
        return 0;
    static unsigned char bytes[2 * CAPACITY * BH_MAX_CHANNELS];
    for (size_t i = 0; i < n * channels; ++i) {
        long x = lroundf(output[i] * 32768);
        if (x < -32768) x = -32768;
        if (x > 32767) x = 32767;
        put(bytes + 2*i, (uint32_t)x, 2);
    }
    return fwrite(bytes, 2, n * channels, dest) == n * channels;
}

static int render(bh *b, wav a, wav m, uint32_t at, uint32_t fresh, FILE *dest)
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
    /* Only this synthetic restart is known. Let the library decide the return. */
    uint32_t sync = fresh < a.frames && a.frames - fresh > BH_DWELL
                    ? fresh + BH_DWELL : a.frames;
    for (uint32_t pos = 0; pos < a.frames;) {
        uint32_t stop = pos < at ? at : pos < fresh ? fresh : pos < sync ? sync : a.frames;
        uint32_t n = stop - pos;
        if (n > BLOCK) n = BLOCK;
        if (!read_pcm(a.file, scene, n * a.channels) || !read_pcm(m.file, bed, n * a.channels))
            return 0;
        bh_event event = BH_AUDIO;
        if (pos == at) event = BH_FAULT;
        if (pos == fresh) event = BH_FRESH;
        if (pos == sync) event = BH_SYNC;
        size_t rendered = pos < at || pos >= fresh ? n : 0;
        if (!process(b, event, n, rendered, a.channels, dest)) return 0;
        pos += n;
    }
    return process(b, BH_END, 0, 0, a.channels, dest);
}

static int frame(const char *arg, uint32_t *value)
{
    if (!*arg || strspn(arg, "0123456789") != strlen(arg)) return 0;
    errno = 0;
    unsigned long long n = strtoull(arg, NULL, 10);
    if (errno || n > UINT32_MAX) return 0;
    *value = (uint32_t)n;
    return 1;
}

int main(int argc, char **argv)
{
    uint32_t at, fresh = 0;
    if ((argc != 5 && argc != 6) || !frame(argv[3], &at) ||
        (argc == 6 && (!frame(argv[5], &fresh) || fresh <= at))) {
        fprintf(stderr, "Usage: bedhold-wav scene.wav bed.wav fault-frame output.wav [fresh-frame]\n");
        return 2;
    }
    wav a = { .file = fopen(argv[1], "rb") }, m = { .file = fopen(argv[2], "rb") };
    int ok = 0;
    bh *b = NULL;
    if (!a.file || !m.file || !header(&a) || !header(&m) ||
        a.channels != m.channels || a.frames != m.frames || at >= a.frames || fresh >= a.frames) {
        fprintf(stderr, "Use matching 48 kHz PCM16 WAVs and zero-based frames within them.\n");
    } else if (bh_create(&b, (int)a.channels, -1) != BH_OK) {
        fprintf(stderr, "Cannot create Bedhold.\n");
    } else {
        FILE *dest = fopen(argv[4], "wbx");
        if (!dest) perror(argv[4]);
        else {
            ok = render(b, a, m, at, fresh ? fresh : a.frames, dest);
            if (fclose(dest)) ok = 0;
            if (!ok) {
                fprintf(stderr, "Truncated input or output error.\n");
                remove(argv[4]);
            }
        }
    }
    if (ok) {
        bh_status s;
        bh_get_status(b, &s);
        printf("bed_start=%" PRIu64 " gain=%.6f ", s.bed_start, s.gain);
        if (s.object_start == BH_NONE) puts("object_start=none");
        else printf("object_start=%" PRIu64 "\n", s.object_start);
    }
    bh_destroy(b);
    if (a.file) fclose(a.file);
    if (m.file) fclose(m.file);
    return ok ? 0 : 1;
}
