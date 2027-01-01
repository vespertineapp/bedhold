/* SPDX-License-Identifier: Apache-2.0 */
/* CPU time in steady playback. No decoder, I/O, device or setup in the loop. */
#include "bedhold.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __APPLE__
#include <malloc/malloc.h>
#endif

enum { BLOCK = 480, SECONDS = 30, RUNS = 7 };
static float mix[BLOCK * BH_MAX_CHANNELS], scene[BLOCK * BH_MAX_CHANNELS];
static float out[(BLOCK + BH_FADE) * BH_MAX_CHANNELS];

static void blocks(bh *b, size_t rendered, int count)
{
    while (count--) {
        size_t n;
        if (bh_process(b, BH_AUDIO, mix, BLOCK, scene, rendered,
                       out, BLOCK + BH_FADE, &n) != BH_OK || n != BLOCK) exit(1);
    }
}

static double measure(bh *b, size_t rendered)
{
    double ms[RUNS];
    blocks(b, rendered, BH_RATE / BLOCK);
    for (int run = 0; run < RUNS; ++run) {
        clock_t start = clock();
        blocks(b, rendered, SECONDS * BH_RATE / BLOCK);
        clock_t stop = clock();
        if (start == (clock_t)-1 || stop <= start) exit(1);
        double elapsed = 1000.0 * (double)(stop - start) / CLOCKS_PER_SEC / (double)SECONDS;
        int i = run;
        while (i && ms[i - 1] > elapsed) {
            ms[i] = ms[i - 1];
            --i;
        }
        ms[i] = elapsed;
    }
    return ms[RUNS / 2];
}

int main(int argc, char **argv)
{
    if (argc > 2 || (argc == 2 && strcmp(argv[1], "--both"))) return 1;
    const int layouts[] = {2, 8, 12, 16};
    for (size_t i = 0; i < BLOCK * BH_MAX_CHANNELS; ++i) {
        mix[i] = (float)((int)(i * 397 % 1024) - 512) / 2048;
        scene[i] = mix[i] * 1.25f;
    }
    printf("channels  objects_ms/s  bed_ms/s  ring_bytes");
#ifdef __APPLE__
    printf("  malloc_size");
#endif
    puts("");
    for (size_t i = 0; i < sizeof layouts / sizeof *layouts; ++i) {
        int channels = layouts[i];
        bh *b;
        size_t n;
        unsigned options = argc == 2 ? BH_RETRY | BH_FOLLOW : 0;
        if (bh_create_with_options(&b, channels, -1, options) != BH_OK) return 1;
        if (bh_process(b, BH_AUDIO, mix, BLOCK, scene, BLOCK, out, BLOCK, &n) != BH_OK
            || n != BLOCK - BH_FADE) return 1;
        double objects = measure(b, BLOCK);
        if (bh_process(b, BH_FAULT, NULL, 0, NULL, 0, out, BH_FADE, &n) != BH_OK
            || n != BH_FADE) return 1;
        double bed = measure(b, 0);
        if (out[0] != mix[0] * 1.25f) return 1;
        printf("%8d  %12.3f  %8.3f  %10zu", channels, objects, bed,
               2 * sizeof(float) * (BH_WINDOW + BH_MAX_LAG) * (size_t)channels);
#ifdef __APPLE__
        printf("  %11zu", malloc_size(b));
#endif
        puts("");
        bh_destroy(b);
    }
}
