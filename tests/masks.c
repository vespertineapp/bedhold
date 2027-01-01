/* SPDX-License-Identifier: Apache-2.0 */
/* Compare the LFE mask constructor with replacing a single LFE index. */
#include "bedhold.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t seed;
static int step;
#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "seed %u step %d: %s\n", (unsigned)seed, step, #x); exit(1); \
} } while (0)

static uint32_t random_word(void)
{
    static uint32_t x;
    if (step == -1) x = seed;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x;
}

static float bed[BH_MAX_BLOCK * BH_MAX_CHANNELS];
static float scene[BH_MAX_BLOCK * BH_MAX_CHANNELS];
static float out[BH_MAX_OUTPUT * BH_MAX_CHANNELS];
static float replay[BH_MAX_OUTPUT * BH_MAX_CHANNELS];

static void same_status(bh_status a, bh_status z)
{
    CHECK(a.mode == z.mode && a.attempts == z.attempts && a.gain == z.gain);
    CHECK(a.received == z.received && a.released == z.released);
    CHECK(a.bed_start == z.bed_start && a.object_start == z.object_start &&
          a.final_bed == z.final_bed);
}

int main(void)
{
    enum { FIRST = 513, MASKS = 256 };
    unsigned errors = 0, returns = 0, calls = 0, multi_returns = 0;
    for (seed = FIRST; seed < FIRST + MASKS; ++seed) {
        memset(scene, 0, sizeof scene);
        step = -1;
        size_t channels = 1 + random_word() % BH_MAX_CHANNELS;
        bh *b, *configured;
        bh_status s;
        step = 0;
        uint32_t mask = random_word() & ((UINT32_C(1) << channels) - 1);
        CHECK(bh_create_with_lfe_mask(&b, (int)channels, mask) == BH_OK);
        CHECK(bh_create(&configured, (int)channels, 0) == BH_OK);
        CHECK(bh_set_lfe_mask(configured, mask) == BH_OK);
        CHECK(bh_get_status(b, &s) == BH_OK);
        for (; step <= 80; ++step) {
            uint32_t word = random_word();
            size_t nb = word % 1200;
            if (word % 19 == 0) nb = BH_MAX_BLOCK;
            size_t ns = nb;
            bh_event event = BH_AUDIO;
            if (s.mode == BH_CHANNELS) {
                if (s.attempts < 3 && s.object_start == BH_NONE && word % 3) event = BH_FRESH;
                else ns = 0;
            } else if (word % (s.mode == BH_OBJECTS ? 8 : 41) == 0) {
                event = BH_FAULT;
                ns = 0;
            } else if (word % 27 == 0) {
                event = BH_WAIT;
                ns = 0;
            } else if (s.mode == BH_VERIFYING && word % 2) {
                event = BH_SYNC;
            }
            float gain = word % 23 ? -1.0f : 0.0f;
            for (size_t i = 0; i < nb * channels; ++i) {
                bed[i] = (float)((int)(random_word() % 65536) - 32768) / 65536;
                scene[i] = bed[i] * gain;
            }
            size_t capacity = BH_MAX_OUTPUT;
            switch (word % 17) {
            case 0: scene[0] = NAN; break;
            case 1: bed[0] = -INFINITY; break;
            case 2: nb = SIZE_MAX; break;
            case 3: capacity = random_word() % 500; break;
            case 4: event = (bh_event)(random_word() % 12); break;
            case 5: ns = random_word() % (BH_MAX_BLOCK + 2); break;
            }
            if (step == 80) {
                event = BH_END;
                nb = ns = 0;
                capacity = BH_MAX_OUTPUT;
            }
            bh_status before = s;
            size_t n = SIZE_MAX;
            ++calls;
            bh_error e = bh_process(b, event, bed, nb, scene, ns, out, capacity, &n);
            CHECK(bh_get_status(b, &s) == BH_OK);
            if (e != BH_OK) {
                ++errors;
                CHECK(step != 80 && n == SIZE_MAX);
                same_status(before, s);
                CHECK(!memcmp(out, replay, sizeof out));
                continue;
            }
            CHECK(n <= capacity && s.released == before.released + n);
            /* Only replay accepted calls. Failed inputs must leave the next
             * output and the timeline equivalent to the configured handle. */
            size_t m;
            bh_status other;
            CHECK(bh_process(configured, event, bed, nb, scene, ns, replay, capacity, &m) == BH_OK);
            CHECK(bh_get_status(configured, &other) == BH_OK);
            same_status(s, other);
            CHECK(n == m && !memcmp(out, replay, n * channels * sizeof(float)));
            CHECK(s.received == before.received + nb && s.received >= s.released);
            CHECK(s.received - s.released <= BH_WINDOW + BH_MAX_LAG);
            CHECK(s.gain >= 0.5f && s.gain <= 2 && s.attempts >= 0 && s.attempts <= 3);
            CHECK(s.bed_start <= s.object_start && s.object_start <= s.final_bed);
            if (s.mode == BH_CHANNELS && s.object_start != BH_NONE)
                CHECK(s.final_bed != BH_NONE);
            for (size_t i = 0; i < n * channels; ++i) CHECK(isfinite(out[i]));
            if (s.mode == BH_FINISHED) break;
        }
        CHECK(s.mode == BH_FINISHED && s.received == s.released);
        returns += s.object_start != BH_NONE;
        if (mask && (mask & (mask - 1))) multi_returns += s.object_start != BH_NONE;
        bh_destroy(b);
        bh_destroy(configured);
    }
    CHECK(errors && returns && multi_returns);
    printf("PASS: %d mask seeds, %u calls, %u rejected calls, %u returns (%u with multiple LFE feeds)\n",
           MASKS, calls, errors, returns, multi_returns);
    return 0;
}
