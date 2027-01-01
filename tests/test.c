/* SPDX-License-Identifier: Apache-2.0 */
#include "bedhold.h"
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #x); exit(1); \
} } while (0)

enum { FRAMES = 32768, SAMPLES = FRAMES * BH_MAX_CHANNELS };
static float bed[SAMPLES], scene[SAMPLES], result[SAMPLES], reference[SAMPLES];
static bh *b;
static bh_status s;
static size_t channels, block, timelines;

static void start(size_t count, int lfe, size_t chunk)
{
    channels = count;
    block = chunk;
    CHECK(bh_create(&b, (int)count, lfe) == BH_OK);
    CHECK(bh_get_status(b, &s) == BH_OK);
    CHECK(s.mode == BH_OBJECTS && s.gain == 1 && !s.received && !s.released);
    CHECK(s.bed_start == BH_NONE && s.object_start == BH_NONE && s.final_bed == BH_NONE);
}

static void push(bh_event event, size_t nb, size_t from, size_t ns)
{
    size_t in = (size_t)s.received, out = (size_t)s.released, written;
    CHECK(in + nb <= FRAMES && from + ns <= FRAMES);
    CHECK(bh_process(b, event, nb ? bed + in * channels : NULL, nb,
                     ns ? scene + from * channels : NULL, ns,
                     result + out * channels, in - out + nb, &written) == BH_OK);
    CHECK(bh_get_status(b, &s) == BH_OK);
    CHECK(s.received == in + nb && s.released == out + written);
    CHECK(s.released <= s.received && s.received - s.released <= BH_WINDOW + BH_MAX_LAG);
}

/* A signal is attached to a timeline position, independent of chunking. */
static void feed(bh_event event, size_t frames)
{
    do {
        size_t n = frames < block ? frames : block;
        bool render = event != BH_FAULT && event != BH_WAIT &&
                      (s.mode != BH_CHANNELS || event == BH_FRESH);
        push(event, n, (size_t)s.received, render ? n : 0);
        frames -= n;
        if (event != BH_WAIT) event = BH_AUDIO;
    } while (frames);
}

static void finish(void)
{
    push(BH_END, 0, 0, 0);
    CHECK(s.mode == BH_FINISHED && s.received == s.released);
    bh_destroy(b);
    ++timelines;
}

static void pattern(size_t n, float scale)
{
    for (size_t i = 0; i < n; ++i) {
        bed[i] = (float)((int)(i * 7907 % 8191) - 4095) / 16384;
        scene[i] = bed[i] * scale;
    }
}

static float mix(float a, float z, size_t f, size_t count)
{
    float t = (float)(f + 1) / (float)count;
    return a * (1 - t) + z * t;
}

static void faults(void)
{
    const size_t hits[] = {0, 1, 2, 29, 239, 240, 241, 4799, 4800, 9999, 10000};
    for (size_t c = 1; c <= BH_MAX_CHANNELS; ++c) {
        pattern(10000 * c, -1.5f);
        for (size_t k = 0; k < sizeof hits / sizeof *hits; ++k) {
            size_t at = hits[k], n = at < 240 ? at : 240;
            float g = at < 4800 ? 1 : 1.5f;
            start(c, -1, 317);
            feed(BH_AUDIO, at);
            CHECK(s.released == at - n);
            feed(BH_FAULT, 10000 - at);
            CHECK(s.bed_start == at && s.mode == BH_CHANNELS && s.gain == g);
            finish();
            for (size_t i = 0; i < 10000 * c; ++i) {
                size_t frame = i / c;
                float want = scene[i];
                if (frame >= at) want = g * bed[i];
                else if (frame >= at - n) want = mix(want, g * bed[i], frame - (at - n), n);
                CHECK(result[i] == want);
            }
        }
    }
}

static void levels(void)
{
    const struct { float x, y, gain; } cases[] = {
        {0, 0, 1}, {0, 1, 1}, {1, 0, 1}, {0.000001f, 1, 1},
        {1, 0.000001f, 1}, {0.1f, 1, 0.5f}, {4, 1, 2}, {0.75f, 1, 0.75f}
    };
    for (size_t k = 0; k < sizeof cases / sizeof *cases; ++k) {
        for (size_t i = 0; i < 6000; ++i) {
            scene[i] = cases[k].x;
            bed[i] = cases[k].y;
        }
        start(1, -1, 2048);
        feed(BH_AUDIO, 4800);
        feed(BH_FAULT, 1200);
        finish();
        CHECK(s.gain == cases[k].gain && result[5999] == cases[k].gain * cases[k].y);
    }
    /* Quiet opening and loud bed, just before the 0.1 s boundary. */
    start(1, -1, 23);
    for (int i = 0; i < 4800; ++i) scene[i] = (float)i / 480000;
    feed(BH_AUDIO, 4799);
    feed(BH_FAULT, 1);
    finish();
    CHECK(s.gain == 1 && result[4799] == 1);
    /* The fault estimator includes LFE. */
    start(2, 1, 101);
    for (int i = 0; i < 9600; ++i) {
        scene[i] = i % 2 ? 2 : 1;
        bed[i] = 1;
    }
    feed(BH_AUDIO, 4800);
    feed(BH_FAULT, 0);
    finish();
    CHECK(s.gain == (float)sqrt(2.5));
}

/* Warm-up and the accepted check never enter the cumulative gain estimator. */
static void later_gain(void)
{
    const int resume = 4800 + 1 + BH_DWELL + BH_WINDOW;
    for (int i = 0; i < FRAMES; ++i) {
        bed[i] = 0.25f;
        scene[i] = i >= resume ? 0.125f : 0.375f;
    }
    start(1, -1, 1024);
    feed(BH_AUDIO, 4800);
    feed(BH_FAULT, 1);
    CHECK(s.gain == 1.5f);
    feed(BH_FRESH, BH_DWELL);
    feed(BH_SYNC, BH_WINDOW);
    CHECK(s.mode == BH_OBJECTS && s.gain == 1.5f);
    feed(BH_AUDIO, 4800);
    feed(BH_FAULT, 1);
    CHECK(s.gain == (float)sqrt((1.5 * 1.5 + 0.5 * 0.5) / 2));
    finish();
    CHECK(result[resume + 4800] == 0.25f * s.gain);
}

static void latency(void)
{
    pattern(15000, -1);
    /* The two outcomes of the delay example in the player guide. */
    for (int lost = 0; lost <= 1; ++lost) {
        start(1, -1, 960);
        feed(BH_AUDIO, 960);
        CHECK(s.released == 720);
        feed(BH_WAIT, 480);
        CHECK(s.released == 720);
        if (lost) {
            feed(BH_FAULT, 0);
            CHECK(s.released == 1440 && s.bed_start == 960);
        } else {
            push(BH_AUDIO, 0, 960, 480);
            CHECK(s.released == 1200 && s.bed_start == BH_NONE);
        }
        finish();
    }
    for (size_t n = 0; n <= 241; ++n) {
        start(1, -1, 83);
        feed(BH_AUDIO, n);
        finish();
        CHECK(s.bed_start == BH_NONE && !memcmp(scene, result, n * sizeof(float)));
    }
    start(1, -1, 313);
    feed(BH_AUDIO, 6304);
    feed(BH_WAIT, 4096);
    CHECK(s.mode == BH_OBJECTS && s.released == 6064);
    push(BH_AUDIO, 0, 6304, 4096);
    feed(BH_AUDIO, 4600);
    finish();
    CHECK(s.bed_start == BH_NONE && !memcmp(scene, result, 15000 * sizeof(float)));

    for (int fault = 0; fault <= 1; ++fault) {
        start(1, -1, 41);
        feed(BH_AUDIO, 1200);
        feed(BH_WAIT, 879);
        push(BH_AUDIO, 101, 1200, 640);
        if (fault) feed(BH_FAULT, 0);
        finish();
        CHECK(s.bed_start == 1840 && s.received == 2180);
        for (int i = 0; i < 2180; ++i) {
            float want = i < 1600 ? scene[i] : bed[i];
            if (i >= 1600 && i < 1840) want = mix(scene[i], bed[i], (size_t)i - 1600, 240);
            CHECK(result[i] == want);
        }
    }
    start(1, -1, 32);
    feed(BH_WAIT, 79);
    finish();
    CHECK(s.bed_start == 0 && !memcmp(bed, result, 79 * sizeof(float)));
}

enum { HIT = 5201, NEW = 5909, BACK = NEW + BH_DWELL, AGAIN = BACK + 9513, END = AGAIN + 901 };

static void twice(size_t c, size_t chunk)
{
    start(c, -1, chunk);
    feed(BH_AUDIO, HIT);
    feed(BH_FAULT, NEW - HIT);
    feed(BH_FRESH, BH_DWELL);
    feed(BH_SYNC, AGAIN - BACK);
    CHECK(s.mode == BH_OBJECTS && s.object_start == BACK);
    feed(BH_FAULT, END - AGAIN);
    CHECK(s.mode == BH_CHANNELS && s.final_bed == AGAIN && s.attempts == 1);
    size_t n;
    CHECK(bh_process(b, BH_FRESH, NULL, 0, NULL, 0, NULL, 0, &n) == BH_STATE);
    finish();
    CHECK(!memcmp(result, reference, END * c * sizeof(float)));
}

static void partitions(void)
{
    for (size_t c = 1; c <= BH_MAX_CHANNELS; ++c) {
        pattern(END * c, -1.25f);
        for (size_t i = 0; i < END * c; ++i) {
            size_t f = i / c;
            float y = 1.25f * bed[i], x = scene[i];
            if (f < HIT - 240) reference[i] = x;
            else if (f < HIT) reference[i] = mix(x, y, f - (HIT - 240), 240);
            else if (f < BACK) reference[i] = y;
            else if (f < BACK + 240) reference[i] = mix(y, x, f - BACK, 240);
            else if (f < AGAIN - 240) reference[i] = x;
            else if (f < AGAIN) reference[i] = mix(x, y, f - (AGAIN - 240), 240);
            else reference[i] = y;
        }
        if (c == 1) {
            for (size_t n = 1; n <= BH_MAX_BLOCK; ++n) twice(c, n);
        } else {
            const size_t sizes[] = {1, 40, 239, 240, 241, 997, 1536, 4096};
            for (size_t k = 0; k < sizeof sizes / sizeof *sizes; ++k) twice(c, sizes[k]);
        }
    }
}

/* A 22.2 carrier with two LFE columns. Both must play through the fades,
 * but a different bass level alone must not veto a return to the scene. */
static void two_lfe(void)
{
    bh *invalid = NULL;
    CHECK(bh_set_lfe_mask(NULL, 1) == BH_ARGUMENT);
    CHECK(bh_create_with_lfe_mask(NULL, 24, 3) == BH_ARGUMENT);
    CHECK(bh_create_with_lfe_mask(&invalid, 32, 0) == BH_RANGE);
    CHECK(bh_create_with_lfe_mask(&invalid, 0, 0) == BH_RANGE);
    CHECK(bh_create_with_lfe_mask(&invalid, 24, UINT32_C(1) << 24) == BH_RANGE);
    CHECK(!invalid);
    const size_t chunks[] = {1, 239, 240, 241, 1536, 4096};
    for (size_t k = 0; k < sizeof chunks / sizeof *chunks; ++k) {
        channels = 24;
        block = chunks[k];
        size_t second = k % 2 ? 23 : 1; /* also test a remapped last slot */
        pattern(FRAMES * channels, 1.5f);
        for (size_t f = BACK; f < BACK + BH_WINDOW; ++f) {
            scene[f * channels] = 4;
            scene[f * channels + second] = -3;
        }
        for (int both = 0; both < 2; ++both) {
            uint32_t mask = 1 | (both ? UINT32_C(1) << second : 0);
            CHECK(bh_create_with_lfe_mask(&b, (int)channels, mask) == BH_OK);
            CHECK(bh_get_status(b, &s) == BH_OK);
            feed(BH_AUDIO, HIT);
            feed(BH_FAULT, NEW - HIT);
            CHECK(s.gain == 1.5f && s.bed_start == HIT);
            feed(BH_FRESH, BH_DWELL);
            feed(BH_SYNC, BH_WINDOW - 1);
            CHECK(s.mode == BH_VERIFYING && s.released == BACK);
            feed(BH_AUDIO, 1);
            CHECK(s.mode == (both ? BH_OBJECTS : BH_CHANNELS));
            finish();
            CHECK(s.object_start == (both ? BACK : BH_NONE));
            for (size_t f = BACK; f < BACK + BH_WINDOW; ++f) {
                for (size_t c = 0; c < channels; ++c) {
                    size_t i = f * channels + c;
                    float y = bed[i] * 1.5f;
                    if (both) y = f < BACK + BH_FADE ? mix(y, scene[i], f - BACK, BH_FADE) : scene[i];
                    CHECK(result[i] == y);
                }
            }
        }
    }
}

/* Compare the empty and full masks. A bass-only layout can still establish
 * gain and play the bed, but offers no evidence for a return to objects. */
static void mask_boundaries(void)
{
    start(2, 1, 1536);
    CHECK(bh_set_lfe_mask(b, 3) == BH_OK);
    CHECK(bh_set_lfe_mask(b, 0) == BH_OK);
    push(BH_END, 0, 0, 0);
    CHECK(s.mode == BH_FINISHED && !s.received && !s.released);
    CHECK(bh_set_lfe_mask(b, 1) == BH_STATE);
    bh_destroy(b);
    ++timelines;

    channels = 2;
    block = 1536;
    for (size_t i = 0; i < FRAMES * channels; ++i) {
        bed[i] = 0.25f;
        scene[i] = -0.375f;
    }
    for (uint32_t mask = 0; mask <= 3; ++mask) {
        CHECK(bh_create_with_lfe_mask(&b, 2, mask) == BH_OK);
        CHECK(bh_set_lfe_mask(b, 4) == BH_RANGE);
        bh *original = b;
        CHECK(bh_create_with_lfe_mask(&b, INT_MIN, 0) == BH_RANGE && b == original);
        CHECK(bh_create_with_lfe_mask(&b, INT_MAX, 0) == BH_RANGE && b == original);
        CHECK(bh_create_with_lfe_mask(&b, 24, UINT32_MAX) == BH_RANGE && b == original);
        CHECK(bh_create_with_lfe_mask(&b, 2, mask | 4) == BH_RANGE && b == original);
        CHECK(bh_get_status(b, &s) == BH_OK);
        feed(BH_AUDIO, HIT);
        CHECK(bh_set_lfe_mask(b, mask ^ 3) == BH_STATE);
        feed(BH_FAULT, NEW - HIT);
        CHECK(s.gain == 1.5f && s.bed_start == HIT);
        feed(BH_FRESH, BH_DWELL);
        feed(BH_SYNC, BH_WINDOW);
        CHECK(s.mode == (mask == 3 ? BH_VERIFYING : BH_OBJECTS));
        CHECK(s.object_start == (mask == 3 ? BH_NONE : BACK));
        finish();
        for (size_t i = (BACK + BH_FADE) * channels; i < s.released * channels; ++i)
            CHECK(result[i] == (mask == 3 ? 0.375f : -0.375f));
    }
}

static void verification(void)
{
    const struct { float db; int accept; } levels[] = {
        {-INFINITY, 0}, {-100, 0}, {-1.501f, 0}, {-1.499f, 1}, {0, 1}, {1.499f, 1}, {1.501f, 0}, {6, 0}
    };
    for (size_t k = 0; k < sizeof levels / sizeof *levels; ++k) {
        pattern(2 * FRAMES, 1.25f);
        float scale = powf(10, levels[k].db / 20);
        for (int i = 2 * BACK; i < 2 * FRAMES; i += 2) {
            scene[i] *= -scale;
            scene[i + 1] = 40; /* LFE must be ignored for the return. */
        }
        start(2, 1, 113);
        feed(BH_AUDIO, HIT);
        feed(BH_FAULT, NEW - HIT);
        feed(BH_FRESH, BH_DWELL);
        feed(BH_SYNC, BH_WINDOW - 1);
        CHECK(s.released == BACK && s.mode == BH_VERIFYING);
        feed(BH_AUDIO, 1);
        CHECK(s.mode == (levels[k].accept ? BH_OBJECTS : BH_CHANNELS));
        finish();
        CHECK(s.object_start == (levels[k].accept ? BACK : BH_NONE));
        if (!levels[k].accept)
            for (int i = 2 * HIT; i < 2 * (BACK + BH_WINDOW); ++i)
                CHECK(result[i] == 1.25f * bed[i]);
    }
    for (int end = 0; end <= 1; ++end) {
        pattern(FRAMES, -1);
        start(1, -1, 311);
        feed(BH_FAULT, 0);
        feed(BH_FRESH, BH_DWELL - 1);
        feed(BH_SYNC, 1500); /* Too early. Demand a new restart point. */
        CHECK(s.released == s.received);
        feed(BH_SYNC, BH_WINDOW - 1);
        if (!end) feed(BH_FAULT, 1);
        finish();
        CHECK(s.object_start == BH_NONE && !memcmp(result, bed, s.received * sizeof(float)));
    }
    start(1, -1, 97);
    feed(BH_FAULT, 0);
    feed(BH_FRESH, BH_DWELL);
    feed(BH_SYNC, BH_WINDOW - 1);
    feed(BH_FAULT, 78);
    feed(BH_FRESH, BH_DWELL);
    feed(BH_SYNC, BH_WINDOW);
    CHECK(s.attempts == 2 && s.object_start == 2 * BH_DWELL + BH_WINDOW - 1 + 78);
    finish();
}

static void quiet(void)
{
    for (int loud = 0; loud <= 1; ++loud) {
        pattern(FRAMES, -1);
        for (int i = 0; i < BH_DWELL + BH_WINDOW; ++i) {
            bed[i] = 0.0001f;
            scene[i] = loud ? 0.1f : 0.0001f;
        }
        start(1, -1, 4096);
        feed(BH_FAULT, 0);
        feed(BH_FRESH, BH_DWELL);
        feed(BH_SYNC, BH_WINDOW);
        CHECK(s.released == s.received && s.object_start == BH_NONE);
        CHECK(!memcmp(bed, result, s.released * sizeof(float)));
        CHECK(s.mode == (loud ? BH_CHANNELS : BH_VERIFYING));
        if (!loud) {
            feed(BH_SYNC, BH_WINDOW);
            CHECK(s.object_start == BH_DWELL + BH_WINDOW);
        }
        finish();
    }
}

/* Stream long waits without keeping the whole timeline in the test fixture. */
static void budgets(void)
{
    static float zeros[BH_MAX_BLOCK], out[BH_MAX_OUTPUT];
    size_t written;
    for (int silent = 0; silent <= 1; ++silent) {
        start(1, -1, 1024);
        feed(BH_FAULT, 0);
        for (int i = 0; i < 3; ++i) {
            for (int pos = 0; pos < 96000; pos += 1024) {
                size_t n = pos + 1024 > 96000 ? (size_t)(96000 - pos) : 1024;
                bh_event e = !pos ? BH_FRESH : (silent && pos == BH_DWELL ? BH_SYNC : BH_AUDIO);
                CHECK(bh_process(b, e, zeros, n, zeros, n, out, BH_MAX_OUTPUT, &written) == BH_OK);
            }
            CHECK(bh_get_status(b, &s) == BH_OK && s.mode == BH_VERIFYING);
            CHECK(bh_process(b, BH_AUDIO, zeros, 1, zeros, 1, out, BH_MAX_OUTPUT, &written) == BH_OK);
            CHECK(bh_get_status(b, &s) == BH_OK && s.mode == BH_CHANNELS);
            CHECK(s.attempts == (silent ? 0 : i + 1));
        }
        CHECK(bh_process(b, BH_FRESH, NULL, 0, NULL, 0, NULL, 0, &written)
              == (silent ? BH_OK : BH_STATE));
        CHECK(s.received == 3 * 96001 && s.released == s.received);
        bh_destroy(b);
        ++timelines;
    }
    start(1, -1, 1536);
    feed(BH_FAULT, 0);
    feed(BH_FRESH, BH_DWELL);
    feed(BH_SYNC, BH_WINDOW - 1);
    feed(BH_WAIT, BH_MAX_LAG);
    CHECK(s.mode == BH_VERIFYING && s.released == BH_DWELL);
    feed(BH_WAIT, 1);
    CHECK(s.mode == BH_CHANNELS && s.released == s.received);
    finish();
}

/* Fill both rings to the last slot as a decision becomes possible. */
static void full_window(void)
{
    const size_t c = BH_MAX_CHANNELS;
    const size_t checked = BH_DWELL + BH_WINDOW - 1;
    for (int late = 0; late <= 1; ++late) {
        pattern(FRAMES * c, -1);
        start(c, 3, BH_MAX_BLOCK);
        feed(BH_FAULT, 0);
        feed(BH_FRESH, BH_DWELL);
        feed(BH_SYNC, BH_WINDOW - 1);
        feed(BH_WAIT, BH_MAX_LAG);
        CHECK(s.mode == BH_VERIFYING && s.released == BH_DWELL);
        size_t n;
        CHECK(bh_process(b, BH_AUDIO, bed, BH_MAX_BLOCK, scene, BH_MAX_BLOCK,
                         result, BH_MAX_OUTPUT - 2, &n) == BH_CAPACITY);
        push(BH_AUDIO, BH_MAX_BLOCK, checked, late ? 1 : BH_MAX_BLOCK);
        if (late) {
            /* A late block must not confirm a return with its leading pair. */
            CHECK(s.object_start == BH_NONE && s.mode == BH_CHANNELS);
            CHECK(s.received == s.released);
            CHECK(!memcmp(bed, result, s.received * c * sizeof(float)));
        } else {
            CHECK(s.object_start == BH_DWELL && s.mode == BH_OBJECTS);
            push(BH_AUDIO, 0, checked + BH_MAX_BLOCK, BH_MAX_LAG);
        }
        finish();
        if (!late) {
            for (size_t i = 0; i < s.received * c; ++i) {
                size_t frame = i / c;
                float want = frame < BH_DWELL ? bed[i] : scene[i];
                if (frame >= BH_DWELL && frame < BH_DWELL + BH_FADE)
                    want = mix(bed[i], scene[i], frame - BH_DWELL, BH_FADE);
                CHECK(result[i] == want);
            }
        }
    }
}

/* A delayed render can fail the level check partway through catching up. */
static void catch_up(void)
{
    pattern(FRAMES, 2);
    start(1, -1, 1024);
    feed(BH_FAULT, 0);
    feed(BH_FRESH, BH_DWELL);
    feed(BH_SYNC, BH_WINDOW - 1);
    size_t from = (size_t)s.received;
    feed(BH_WAIT, 2);
    push(BH_AUDIO, 0, from, 2);
    CHECK(s.mode == BH_CHANNELS && s.released == s.received);
    finish();
    CHECK(!memcmp(bed, result, s.received * sizeof(float)));
}

static void errors(void)
{
    size_t n = 71;
    CHECK(bh_create(NULL, 2, -1) == BH_ARGUMENT);
    CHECK(bh_create(&b, 0, -1) == BH_RANGE);
    CHECK(bh_create(&b, 25, -1) == BH_RANGE);
    CHECK(bh_create(&b, 24, 24) == BH_RANGE);
    CHECK(bh_create(&b, 1, -2) == BH_RANGE);
    bh_destroy(NULL);
    start(1, -1, 1);
    CHECK(bh_get_status(NULL, &s) == BH_ARGUMENT && bh_get_status(b, NULL) == BH_ARGUMENT);
    CHECK(bh_process(NULL, BH_AUDIO, NULL, 0, NULL, 0, NULL, 0, &n) == BH_ARGUMENT);
    CHECK(bh_process(b, BH_AUDIO, NULL, 1, NULL, 0, NULL, 0, &n) == BH_ARGUMENT);
    CHECK(bh_process(b, BH_WAIT, bed, 1, scene, 1, result, 1, &n) == BH_ARGUMENT);
    CHECK(bh_process(b, BH_END, bed, 1, NULL, 0, result, 1, &n) == BH_ARGUMENT);
    CHECK(bh_process(b, BH_AUDIO, bed, 1, NULL, 1, result, 1, &n) == BH_ARGUMENT);
    CHECK(bh_process(b, BH_AUDIO, bed, 1, scene, 1, NULL, 1, &n) == BH_ARGUMENT);
    CHECK(bh_process(b, BH_FAULT, bed, 1, NULL, 0, result, 1, NULL) == BH_ARGUMENT);
    CHECK(bh_process(b, BH_AUDIO, bed, SIZE_MAX, NULL, 0, result, 1, &n) == BH_RANGE);
    CHECK(bh_process(b, BH_AUDIO, bed, 1, scene, SIZE_MAX, result, 1, &n) == BH_RANGE);
    CHECK(bh_process(b, (bh_event)999, NULL, 0, NULL, 0, NULL, 0, &n) == BH_RANGE);
    CHECK(bh_process(b, BH_FRESH, NULL, 0, NULL, 0, NULL, 0, &n) == BH_STATE);
    CHECK(bh_process(b, BH_SYNC, NULL, 0, NULL, 0, NULL, 0, &n) == BH_STATE);
    CHECK(bh_process(b, BH_AUDIO, bed, 1, scene, 2, result, 1, &n) == BH_ALIGNMENT);
    CHECK(bh_process(b, BH_AUDIO, bed, 1, scene, 1, result, 0, &n) == BH_CAPACITY);
    float bad[] = {NAN, INFINITY, -INFINITY, 64.1f, -65};
    for (size_t k = 0; k < sizeof bad / sizeof *bad; ++k) {
        CHECK(bh_process(b, BH_AUDIO, bad+k, 1, scene, 1, result, 1, &n) == BH_SAMPLE);
        CHECK(bh_process(b, BH_AUDIO, bed, 1, bad+k, 1, result, 1, &n) == BH_SAMPLE);
    }
    CHECK(n == 71 && bh_get_status(b, &s) == BH_OK && !s.received && !s.released);
    feed(BH_WAIT, 4096);
    CHECK(bh_process(b, BH_WAIT, bed, 1, NULL, 0, result, 4097, &n) == BH_ALIGNMENT);
    CHECK(bh_process(b, BH_END, NULL, 0, NULL, 0, result, 4095, &n) == BH_CAPACITY);
    finish();
    CHECK(s.received == 4096);
    start(1, -1, 4096);
    CHECK(bh_process(b, BH_END, NULL, 0, scene, 1, NULL, 0, &n) == BH_ARGUMENT);
    feed(BH_WAIT, BH_MAX_LAG);
    feed(BH_FAULT, 1); /* Even at full lag a fault can release the whole bed. */
    CHECK(s.bed_start == 0 && s.released == BH_MAX_LAG + 1);
    finish();
    start(2, -1, 29);
    feed(BH_AUDIO, 12);
    push(BH_END, 0, 0, 0);
    CHECK(bh_process(b, BH_END, NULL, 0, NULL, 0, NULL, 0, &n) == BH_STATE);
    bh_destroy(b);
    ++timelines;
}

int main(void)
{
    faults();
    levels();
    later_gain();
    latency();
    partitions();
    verification();
    two_lfe();
    mask_boundaries();
    quiet();
    budgets();
    full_window();
    catch_up();
    errors();
    printf("PASS: 13 groups, %zu timelines, 1..24 channels, every block size 1..4096\n", timelines);
    return 0;
}
