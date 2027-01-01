/* SPDX-License-Identifier: Apache-2.0 */
/* Sample and event boundaries for the opt-in policies. */
#include "bedhold.h"
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #x); exit(1); \
} } while (0)

enum { FRAMES = 6 * BH_RATE };
enum { SAMPLES = 4 * BH_RATE * BH_MAX_CHANNELS };
static float bed[SAMPLES], scene[SAMPLES], out[SAMPLES];
static bh *track;
static bh_status s;
static size_t block, width;

static void start(unsigned options, size_t channels, int lfe, size_t size)
{
    block = size;
    width = channels;
    CHECK(bh_create_with_options(&track, (int)width, lfe, options) == BH_OK);
    CHECK(bh_get_status(track, &s) == BH_OK);
}

static void push(bh_event e, size_t nb, size_t pos, size_t ns)
{
    size_t i = (size_t)s.received, j = (size_t)s.released, n;
    CHECK(i + nb <= FRAMES && pos + ns <= FRAMES);
    CHECK(bh_process(track, e, bed + width * i, nb, scene + width * pos, ns,
                     out + width * j, i - j + nb, &n) == BH_OK);
    CHECK(bh_get_status(track, &s) == BH_OK);
    CHECK(s.received == i + nb && s.released == j + n && j + n <= i + nb);
    CHECK(s.gain >= 0.5f && s.gain <= 2);
}

static void feed(bh_event e, size_t count)
{
    do {
        size_t n = count < block ? count : block;
        bool render = e != BH_FAULT && e != BH_WAIT &&
                      (s.mode != BH_CHANNELS || e == BH_FRESH);
        push(e, n, (size_t)s.received, render ? n : 0);
        count -= n;
        if (e != BH_WAIT) e = BH_AUDIO;
    } while (count);
}

static void finish(void)
{
    feed(BH_END, 0);
    CHECK(s.mode == BH_FINISHED && s.received == s.released);
    bh_destroy(track);
}

static float fade(float a, float b, size_t frame)
{
    float t = (float)(frame + 1) / (float)BH_FADE;
    return a * (1 - t) + b * t;
}

/* No ordinary pairs between returns and faults. Each decision must still
 * reserve a full, nonoverlapping fade out. Use exact 3:4:5 stereo gains. */
static void repeats(size_t chunk)
{
    for (size_t f = 0; f < FRAMES; ++f) {
        float v = (float)((int)(f * 53 % 997) - 498) / 8192;
        bed[2*f] = 5 * v;
        bed[2*f+1] = 0;
        scene[2*f] = 4 * v;
        scene[2*f+1] = 3 * v;
    }
    start(BH_RETRY, 2, -1, chunk);
    feed(BH_FAULT, 0);
    size_t back[3];
    for (int i = 0; i < 3; ++i) {
        size_t delay = i ? BH_COOLDOWN : BH_DWELL;
        feed(BH_FRESH, delay - 1);
        feed(BH_SYNC, 1);
        CHECK(s.received == s.released);
        back[i] = (size_t)s.received;
        feed(BH_SYNC, BH_WINDOW - 1);
        CHECK(s.mode == BH_VERIFYING && s.released == back[i]);
        feed(BH_AUDIO, 1);
        CHECK(s.mode == BH_OBJECTS && s.object_start == back[i]);
        feed(BH_FAULT, 0);
        CHECK(s.final_bed == back[i] + BH_WINDOW && s.bed_start == 0);
        CHECK(s.mode == BH_CHANNELS && s.attempts == i + 1);
    }
    size_t n = 19;
    CHECK(bh_process(track, BH_FRESH, NULL, 0, NULL, 0, NULL, 0, &n) == BH_STATE);
    CHECK(n == 19);
    feed(BH_AUDIO, 311);
    finish();
    for (size_t k = 0; k < 2 * s.received; ++k) {
        float y = bed[k], x = scene[k], want = y;
        for (int i = 0; i < 3; ++i) {
            if (k / 2 < back[i]) break;
            size_t d = k / 2 - back[i];
            if (d < BH_FADE) want = fade(y, x, d);
            else if (d < BH_WINDOW - BH_FADE) want = x;
            else if (d < BH_WINDOW) want = fade(x, y, d - (BH_WINDOW - BH_FADE));
        }
        CHECK(out[k] == want);
    }
}

/* Orthogonal stereo vectors vary correlation without changing either energy.
 * Sign flips on alternate samples change the spectrum without changing RMS. */
static void window(float level, double db, double rho, bool alternate)
{
    size_t pos = (size_t)s.received;
    for (size_t f = 0; f < BH_WINDOW; ++f) {
        size_t i = 2 * (pos + f);
        bed[i] = level;
        bed[i+1] = 0;
        double scale = level * pow(10, db / 20) * (alternate && f % 2 ? -1 : 1);
        scene[i] = (float)(scale * rho);
        scene[i+1] = (float)(scale * sqrt(1 - rho * rho));
    }
    feed(BH_SYNC, BH_WINDOW);
}

/* A marginal pass needs no confirmation before a charged outcome, even
 * when quiet evidence was discarded or a quiet timeout refunded the slot. */
static void initial(void)
{
    static float reference[2 * (2 * BH_RATE + BH_DWELL + 2 * BH_WINDOW + 1)];
    for (int quiet = 0; quiet <= 2; ++quiet) {
        for (unsigned flag = 0; flag <= BH_RETRY; ++flag) {
            start(flag, 2, -1, 773);
            feed(BH_FAULT, 0);
            feed(BH_FRESH, BH_DWELL);
            if (quiet) window(0, 0, 0, false);
            if (quiet == 2) {
                feed(BH_AUDIO, 2 * BH_RATE + 1 - (size_t)s.received);
                CHECK(s.mode == BH_CHANNELS && s.attempts == 0);
                feed(BH_FRESH, BH_DWELL);
            }
            size_t at = (size_t)s.received;
            window(0.1f, 1.2, 0, false);
            CHECK(s.mode == BH_OBJECTS && s.object_start == at && s.attempts == 1);
            finish();
            size_t bytes = 2 * s.received * sizeof(float);
            if (!flag) memcpy(reference, out, bytes);
            else CHECK(!memcmp(reference, out, bytes));
        }
    }
    /* No quiet decision to refund. Even without a return the next
     * renderer owes the stricter evidence. */
    start(BH_RETRY, 2, -1, 1536);
    feed(BH_FAULT, 0);
    feed(BH_FRESH, 2 * BH_RATE + 1);
    CHECK(s.mode == BH_CHANNELS && s.attempts == 1);
    feed(BH_FRESH, BH_DWELL);
    window(0.1f, 1.2, 0, false);
    CHECK(s.mode == BH_VERIFYING && s.attempts == 2);
    window(0.1f, 1.2, 0, false);
    CHECK(s.mode == BH_OBJECTS);
    finish();
}

static void retry_after_rejection(size_t chunk)
{
    start(BH_RETRY, 2, -1, chunk);
    feed(BH_FAULT, 0);
    feed(BH_FRESH, BH_DWELL);
    window(0.1f, 1.501, 1, false);
    CHECK(s.mode == BH_CHANNELS && s.attempts == 1);
    feed(BH_FRESH, BH_COOLDOWN - (size_t)s.received - 1);
    feed(BH_SYNC, 1);
    CHECK(s.released == BH_COOLDOWN && s.attempts == 2);
}

static void decisions(void)
{
    const struct { float level; double db, rho; bool alternate; bh_mode mode; } cases[] = {
        {0.1f, 0.999, 1, false, BH_OBJECTS},
        {0.1f, 1.001, 1, false, BH_VERIFYING},
        {0.1f, -1.499, 1, false, BH_VERIFYING},
        {0.1f, 1.501, 1, false, BH_VERIFYING},
        {0.1f, -2.999, 1, false, BH_VERIFYING},
        {0.1f, 3.001, 1, false, BH_CHANNELS},
        {0.1f, -100, 1, false, BH_CHANNELS},
        {0.1f, 0, 0.501, false, BH_OBJECTS},
        {0.1f, 0, 0.499, false, BH_VERIFYING},
        {0.1f, 0, -0.499, false, BH_VERIFYING},
        {0.1f, 0, -0.501, false, BH_CHANNELS},
        {0.1f, 0, 1, true, BH_CHANNELS},
        {0.00142f, 0, 1, false, BH_OBJECTS},
        {0.00141f, 0, 1, false, BH_VERIFYING},
        {0.00046f, -0.5, 1, false, BH_VERIFYING},
        {0.0001f, 0, 1, false, BH_VERIFYING},
        {0.0001f, 30, 1, false, BH_CHANNELS},
        {0, 0, 1, false, BH_VERIFYING}
    };
    for (size_t k = 0; k < sizeof cases / sizeof *cases; ++k) {
        retry_after_rejection(773);
        window(cases[k].level, cases[k].db, cases[k].rho, cases[k].alternate);
        CHECK(s.mode == cases[k].mode);
        if (s.mode != BH_OBJECTS) {
            CHECK(s.object_start == BH_NONE && s.released == s.received);
            CHECK(!memcmp(out, bed, 2 * s.released * sizeof(float)));
        }
        if (s.mode == BH_VERIFYING) {
            window(0.1f, 0, 1, false);
            CHECK(s.mode == BH_OBJECTS && s.object_start == BH_COOLDOWN + BH_WINDOW);
        }
        finish();
    }

    for (int reset = 0; reset < 3; ++reset) {
        retry_after_rejection(41);
        window(0.1f, 0, 0, false);
        CHECK(s.mode == BH_VERIFYING);
        if (reset == 0) window(0, 0, 0, false);
        if (reset == 1) window(0.1f, 1.501, 1, false);
        if (reset == 2) {
            feed(BH_FAULT, 0);
            feed(BH_FRESH, BH_DWELL);
        }
        window(0.1f, 0, 0, false);
        CHECK(s.mode == BH_VERIFYING && s.object_start == BH_NONE);
        size_t at = (size_t)s.received;
        window(0.1f, 0, 0, false);
        CHECK(s.mode == BH_OBJECTS && s.object_start == at);
        finish();
        CHECK(!memcmp(out, bed, 2 * at * sizeof(float)));
    }
}

static void bands(void)
{
    /* Keep the level equal and the dot product high. Move one component
     * from DC to Nyquist to straddle both first-difference thresholds. */
    const double high[] = {0.099, 0.101, 0.249, 0.251};
    const bh_mode want[] = {BH_OBJECTS, BH_VERIFYING, BH_VERIFYING, BH_CHANNELS};
    for (int i = 0; i < 4; ++i) {
        retry_after_rejection(601);
        for (int f = BH_COOLDOWN; f < BH_COOLDOWN + BH_WINDOW; ++f) {
            bed[2*f] = 1;
            bed[2*f+1] = 0;
            scene[2*f] = (float)sqrt(1 - high[i] * high[i]);
            scene[2*f+1] = (float)(f % 2 ? high[i] : -high[i]);
        }
        feed(BH_SYNC, BH_WINDOW);
        CHECK(s.mode == want[i]);
        finish();
    }
}

static void delayed(void)
{
    for (size_t i = 0; i < 2 * FRAMES; ++i) bed[i] = scene[i] = 0.1f;
    for (int late = 0; late <= 1; ++late) {
        start(BH_RETRY, 2, -1, 4096);
        feed(BH_FAULT, 0);
        feed(BH_FRESH, BH_DWELL);
        window(0.1f, 0, 1, false);
        CHECK(s.mode == BH_OBJECTS);
        feed(BH_FAULT, 0);
        feed(BH_FRESH, BH_COOLDOWN - 1);
        size_t pos = (size_t)s.received;
        feed(BH_WAIT, BH_MAX_LAG);
        push(BH_SYNC, 0, pos, 1); /* Cooldown uses paired frames, not receipt. */
        CHECK(s.released == pos + 1);
        push(BH_AUDIO, 0, pos + 1, BH_MAX_LAG - 1);
        feed(BH_SYNC, BH_WINDOW - 1);
        pos = (size_t)s.received;
        feed(BH_WAIT, BH_MAX_LAG);
        push(BH_AUDIO, 2, pos, late ? 1 : 2);
        CHECK(s.mode == (late ? BH_CHANNELS : BH_OBJECTS));
        CHECK(s.object_start == (late ? BH_DWELL : pos + 1 - BH_WINDOW));
        finish();
    }
}

static void timeouts(void)
{
    for (int quiet = 0; quiet <= 1; ++quiet) {
        retry_after_rejection(1024);
        window(0, 0, 0, false);
        if (!quiet) window(0.1f, 2, 1, false);
        feed(BH_AUDIO, 2 * BH_RATE + BH_DWELL + BH_WINDOW - (size_t)s.received);
        CHECK(s.mode == BH_VERIFYING && s.attempts == 2);
        feed(BH_AUDIO, 1);
        CHECK(s.mode == BH_CHANNELS && s.attempts == 2 - quiet);
        finish();
    }
}

enum { TICK = BH_RATE / 10, TRAIN = BH_RATE };

/* Equal bed energy in two distinct bands. For either direction of change,
 * catch every gain step, the 100 ms delay, and the 0.75 dB stop. */
static void levels(bool up)
{
    static float baseline[FRAMES];
    for (int f = 0; f < FRAMES; ++f) {
        bool high = f < TRAIN ? f >= TRAIN / 2 : up;
        bed[f] = high && f % 2 ? -0.25f : 0.25f;
        scene[f] = f < TRAIN ? bed[f] * (high ? 2 : 0.5f) : 0;
    }
    const size_t chunks[] = {4096, 1, 27, 479, 480, 481, 1024};
    for (size_t k = 0; k < sizeof chunks / sizeof *chunks; ++k) {
        start(BH_FOLLOW | BH_RETRY, 1, -1, chunks[k]);
        feed(BH_AUDIO, TRAIN);
        feed(BH_FAULT, 0);
        double anchor = s.gain;
        CHECK(anchor == (float)sqrt(2.125));
        if (k) {
            /* A failed renderer during a ramp must make no difference. */
            feed(BH_AUDIO, 11111);
            feed(BH_FRESH, BH_DWELL);
            feed(BH_SYNC, BH_WINDOW - 1);
            feed(BH_WAIT, BH_MAX_LAG);
            size_t from = (size_t)s.received - BH_MAX_LAG;
            push(BH_AUDIO, 0, from, BH_MAX_LAG);
            CHECK(s.mode == BH_CHANNELS && s.object_start == BH_NONE);
        }
        feed(BH_AUDIO, FRAMES - (size_t)s.received);
        finish();
        if (k) {
            CHECK(!memcmp(out, baseline, sizeof baseline));
            continue;
        }
        memcpy(baseline, out, sizeof baseline);
        CHECK(!memcmp(out, scene, (TRAIN - BH_FADE) * sizeof(float)));
        double prev = anchor;
        for (int f = TRAIN; f < FRAMES; ++f) {
            double g = out[f] / bed[f];
            if (f < TRAIN + TICK) CHECK(g == anchor);
            CHECK(g >= 0.5 && g <= 2 && (up ? g >= prev : g <= prev));
            CHECK(fabs(20 * log10(g / prev)) <= 0.5 / (double)BH_RATE + 0.0000011);
            CHECK(fabs(20 * log10(g / anchor)) < 0.750001);
            prev = g;
        }
        CHECK(fabs(20 * log10(prev / anchor) - (up ? 0.75 : -0.75)) < 0.000001);
        CHECK(s.gain == prev);
    }
}

static void confidence(void)
{
    for (int kind = 0; kind < 6; ++kind) {
        /* Four observations, conflicting ratios, a quiet bed, an unseen
         * level, LFE-only input and a silent scene in the matching band
         * must all leave the anchor alone. */
        for (int f = 0; f < 2 * TRAIN; ++f) {
            bool high = f >= (kind ? 5 : 6) * TICK;
            bed[f] = high && f % 2 ? -0.25f : 0.25f;
            if (f >= TRAIN && kind == 2) bed[f] *= 0.001f;
            if (f >= TRAIN && kind == 3) bed[f] *= 0.1f;
            if (kind == 5 && high) bed[f] = (float)(0.25 * sin(0.5 * f));
            float ratio = high ? 1.1f : 0.9f;
            if (kind == 1 && high && f / TICK % 2) ratio = 1.5f;
            scene[f] = kind == 5 && high ? 0 : bed[f] * ratio;
        }
        start(BH_FOLLOW, 1, kind == 4 ? 0 : -1, 89);
        feed(BH_AUDIO, TRAIN);
        feed(BH_FAULT, 0);
        float gain = s.gain;
        feed(BH_AUDIO, TRAIN);
        finish();
        for (int f = TRAIN; f < 2 * TRAIN; ++f) CHECK(out[f] == bed[f] * gain);
    }
}

static uint32_t state = 123;
static uint32_t draw(void)
{
    state = state * 1664525u + 1013904223u;
    return state;
}

/* Compare one aligned timeline to arbitrary partitions and catch-up calls
 * with identical event positions and lag always in budget. */
static void span(bh_event event, size_t count, bool split)
{
    if (!split) {
        feed(event, count);
        return;
    }
    feed(event, 0);
    while (count) {
        size_t n = 1 + draw() % BH_MAX_BLOCK;
        if (n > count) n = count;
        size_t from = (size_t)s.received;
        if (draw() & 256) {
            push(BH_WAIT, n, 0, 0);
            push(BH_AUDIO, 0, from, n);
        } else {
            push(BH_AUDIO, n, from, n);
        }
        count -= n;
    }
}

static void properties(void)
{
    static float reference[SAMPLES];
    for (size_t c = 1; c <= BH_MAX_CHANNELS; ++c) {
        for (size_t k = 0; k < 4 * BH_RATE * c; ++k) {
            bool soft = k / c < TRAIN / 2 || k / c >= TRAIN;
            bed[k] = (float)((int)(draw() >> 16) - 32768) / (soft ? 1048576 : 131072);
            scene[k] = bed[k] * (soft ? 1.05f : 0.95f);
        }
        scene[0] = -0.0f;
        int lfe = c == 1 ? -1 : (int)(draw() % c);
        start(BH_FOLLOW | BH_RETRY, c, lfe, BH_MAX_BLOCK);
        span(BH_AUDIO, TRAIN, true);
        finish();
        CHECK(!memcmp(scene, out, TRAIN * c * sizeof(float)));
        for (int split = 0; split <= 1; ++split) {
            start(BH_FOLLOW | BH_RETRY, c, lfe, BH_MAX_BLOCK);
            span(BH_AUDIO, TRAIN, split);
            feed(BH_FAULT, 12345);
            float g = s.gain;
            span(BH_FRESH, BH_DWELL, split);
            CHECK(s.gain > g);
            span(BH_SYNC, BH_WINDOW + 5001, split);
            CHECK(s.mode == BH_OBJECTS && s.object_start == TRAIN + 12345 + BH_DWELL);
            feed(BH_FAULT, 0);
            size_t again = (size_t)s.received;
            span(BH_FRESH, BH_COOLDOWN, split);
            span(BH_SYNC, BH_WINDOW + 123, split);
            CHECK(s.mode == BH_OBJECTS && s.object_start == again + BH_COOLDOWN);
            finish();
            size_t bytes = (size_t)s.released * c * sizeof(float);
            if (split) CHECK(!memcmp(out, reference, bytes));
            else memcpy(reference, out, bytes);
        }
    }
}

int main(void)
{
    bh *unchanged = NULL;
    CHECK(bh_create_with_options(NULL, 1, -1, BH_RETRY) == BH_ARGUMENT);
    CHECK(bh_create_with_options(&unchanged, 1, -1, ~0u) == BH_RANGE && !unchanged);
    const size_t chunks[] = {1, 17, 239, 240, 241, 997, 1536, 4096};
    for (size_t i = 0; i < sizeof chunks / sizeof *chunks; ++i) repeats(chunks[i]);
    delayed();
    initial();
    decisions();
    bands();
    timeouts();
    levels(false);
    levels(true);
    confidence();
    properties();
    puts("PASS: opt-in policies, sample boundaries and delayed returns");
    return 0;
}
