/* SPDX-License-Identifier: Apache-2.0 */
/* Deterministic stateful fuzzing. A seed and step reproduce any failure. */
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

static void exercise(unsigned options, unsigned seeds, int steps)
{
    unsigned errors = 0, returns = 0, repeats = 0, calls = 0;
    for (seed = 1; seed <= seeds; ++seed) {
        memset(scene, 0, sizeof scene);
        step = -1;
        size_t channels = 1 + random_word() % BH_MAX_CHANNELS;
        bh *b, *shadow;
        bh_status s;
        step = 0;
        int lfe = (int)(random_word() % (channels + 1)) - 1;
        CHECK(bh_create_with_options(&b, (int)channels, lfe, options) == BH_OK);
        CHECK(bh_create_with_options(&shadow, (int)channels, lfe, options) == BH_OK);
        CHECK(bh_get_status(b, &s) == BH_OK);
        for (; step <= steps; ++step) {
            uint32_t word = random_word();
            size_t nb = word % (options ? BH_MAX_BLOCK : 1200);
            if (word % 19 == 0) nb = BH_MAX_BLOCK;
            size_t ns = nb;
            bh_event event = BH_AUDIO;
            if (s.mode == BH_CHANNELS) {
                if (s.attempts < 3 && (options || s.object_start == BH_NONE) && word % 3)
                    event = BH_FRESH;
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
            float gain = word % 23 ? (options ? 1.0f : -1.0f) : 0.0f;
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
            if (step == steps) {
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
                CHECK(step != steps && n == SIZE_MAX);
                same_status(before, s);
                CHECK(!memcmp(out, replay, sizeof out));
                continue;
            }
            /* The twin never sees a rejected call. Compare future samples as
             * well as status to catch corruption of hidden queues or history. */
            size_t m;
            bh_status other;
            CHECK(bh_process(shadow, event, bed, nb, scene, ns, replay, capacity, &m) == BH_OK);
            CHECK(bh_get_status(shadow, &other) == BH_OK);
            same_status(s, other);
            CHECK(n == m && n <= BH_MAX_OUTPUT && !memcmp(out, replay, n * channels * sizeof(float)));
            CHECK(n <= capacity && s.released == before.released + n);
            CHECK(s.received == before.received + nb && s.received >= s.released);
            CHECK(s.received - s.released <= BH_WINDOW + BH_MAX_LAG);
            CHECK(s.gain >= 0.5f && s.gain <= 2 && s.attempts >= 0 && s.attempts <= 3);
            CHECK(s.bed_start <= s.object_start);
            if (!options) CHECK(s.object_start <= s.final_bed);
            if (s.object_start != before.object_start) {
                ++returns;
                CHECK(s.mode == BH_OBJECTS && s.received - s.object_start >= BH_WINDOW);
                if (before.object_start != BH_NONE) {
                    ++repeats;
                    CHECK(options && before.final_bed != BH_NONE);
                    CHECK(s.object_start >= before.final_bed + BH_COOLDOWN);
                }
            }
            if (s.mode == BH_CHANNELS && s.object_start != BH_NONE)
                CHECK(s.final_bed != BH_NONE);
            for (size_t i = 0; i < n * channels; ++i) CHECK(isfinite(out[i]));
            if (s.mode == BH_FINISHED) break;
        }
        CHECK(s.mode == BH_FINISHED && s.received == s.released);
        bh_destroy(b);
        bh_destroy(shadow);
    }
    CHECK(errors && returns && (!options || repeats));
    printf("PASS: options %u, %u seeds, %u calls, %u rejected calls, %u returns (%u later)\n",
           options, seeds, calls, errors, returns, repeats);
}

int main(void)
{
    exercise(0, 512, 80);
    exercise(BH_RETRY | BH_FOLLOW, 128, 160);
    return 0;
}
