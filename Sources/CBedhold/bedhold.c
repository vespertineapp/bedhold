/* SPDX-License-Identifier: Apache-2.0
 * Bedhold, by Alexander Szeremeta (Vespertine)
 */
#include "bedhold.h"

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* Keep the two products of a fade separately rounded, as in the renderer. */
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

enum { RING = BH_WINDOW + BH_MAX_LAG, TIMEOUT = 2 * BH_RATE, INTERVAL = BH_RATE / 10 };

struct profile {
    uint64_t count;
    double mean, m2;
};

struct follower {
    struct profile bins[3][2];
    float previous[BH_MAX_CHANNELS];
    int frames;
    double scene, bed, difference;
    double anchor, gain, target;
};

struct bh {
    bh_status status;
    int channels, lfe;
    double scene_power, bed_power;
    int age, warm;
    bool checking, quiet, retry, confirmed, follow;
    struct follower level;

    /* From front: 'held' pairs, then 'queued - held' bed-only frames.
     * Both rings wrap together. One extra frame fits before each release. */
    size_t front, held, queued;
    float *bed, *scene;
};

bh_error bh_create(bh **instance, int channels, int lfe)
{
    return bh_create_with_options(instance, channels, lfe, 0);
}

bh_error bh_create_with_options(bh **instance, int channels, int lfe, unsigned options)
{
    if (!instance) return BH_ARGUMENT;
    if (options & ~(unsigned)(BH_RETRY | BH_FOLLOW)) return BH_RANGE;
    if (channels < 1 || channels > BH_MAX_CHANNELS || lfe < -1 || lfe >= channels)
        return BH_RANGE;
    size_t samples = (size_t)channels * RING;
    if (samples > (SIZE_MAX - sizeof(bh)) / (2 * sizeof(float))) return BH_RANGE;
    bh *b = malloc(sizeof *b + 2 * samples * sizeof(float));
    if (!b) return BH_MEMORY;
    /* bh contains a float, so the two trailing rings are float-aligned. */
    float *data = (float *)(b + 1);
    *b = (bh){
        .status = { .mode = BH_OBJECTS, .bed_start = BH_NONE,
                    .object_start = BH_NONE, .final_bed = BH_NONE, .gain = 1 },
        .channels = channels, .lfe = lfe, .retry = (options & BH_RETRY) != 0,
        .follow = (options & BH_FOLLOW) != 0, .level = { .anchor = 1 },
        .bed = data, .scene = data + samples
    };
    *instance = b;
    return BH_OK;
}

void bh_destroy(bh *b)
{
    free(b);
}

bh_error bh_get_status(const bh *b, bh_status *status)
{
    if (!b || !status) return BH_ARGUMENT;
    *status = b->status;
    return BH_OK;
}

static size_t offset(const bh *b, size_t frame)
{
    return ((b->front + frame) % RING) * (size_t)b->channels;
}

/* Classify the bed in 100 ms intervals. Learn a log ratio only on ordinary
 * object pairs. A failed renderer must never teach the gain estimator. */
static void observe(bh *b, const float *bed, const float *scene)
{
    struct follower *p = &b->level;
    if (!p->frames) p->bed = p->scene = p->difference = 0;
    for (int c = 0; c < b->channels; ++c) {
        if (c == b->lfe) continue;
        double y = bed[c];
        p->bed += y * y;
        if (p->frames) {
            double d = y - p->previous[c];
            p->difference += d * d;
        }
        p->previous[c] = bed[c];
        if (scene) {
            double x = scene[c];
            p->scene += x * x;
        }
    }
    if (++p->frames < INTERVAL) return;
    p->frames = 0;
    double slots = (double)(INTERVAL * b->channels);
    if (p->bed <= 1e-6 * slots) {
        p->target = p->gain;
        return;
    }
    double high = 0.5 * sqrt(p->difference / p->bed);
    int band = high < 0.08 ? 0 : high < 0.4 ? 1 : 2;
    struct profile *bin = &p->bins[band][p->bed >= 1e-3 * slots];
    if (scene) {
        if (p->scene <= 1e-6 * slots) return;
        double db = 10 * log10(p->scene / p->bed);
        double delta = db - bin->mean;
        bin->mean += delta / (double)++bin->count;
        bin->m2 += delta * (db - bin->mean);
    } else {
        /* Fall back toward the frozen estimate on unseen or variable material. */
        p->target = p->anchor;
        if (bin->count >= 5 && bin->m2 <= 0.35 * 0.35 * (double)bin->count) {
            /* Halfway in dB minimizes the larger distance to the two
             * estimates. The true ratio can still be outside that interval. */
            const double radius = 1.0901844923851276; /* 0.75 dB */
            double target = sqrt(p->anchor * pow(10, bin->mean / 20));
            target = fmin(p->anchor * radius, fmax(p->anchor / radius, target));
            p->target = fmin(2, fmax(0.5, target));
        }
    }
}

/* The output cursor belongs to this call only. */
static void emit(bh *b, float **out, bool objects)
{
    size_t i = offset(b, 0);
    if (!objects && b->follow) {
        struct follower *p = &b->level;
        const double step = 1.00000119926; /* just under 0.5 dB/s at 48 kHz */
        p->gain = fmin(p->gain * step, fmax(p->gain / step, p->target));
        b->status.gain = (float)p->gain;
        observe(b, b->bed + i, NULL);
    }
    for (int c = 0; c < b->channels; ++c, ++i)
        *(*out)++ = objects ? b->scene[i] : b->bed[i] * b->status.gain;
    b->front = (b->front + 1) % RING;
    --b->queued;
    if (b->held) --b->held;
    ++b->status.released;
}

static void abandon(bh *b, float **out)
{
    b->status.mode = BH_CHANNELS;
    while (b->queued) emit(b, out, false);
}

static float blend(float from, float to, float t)
{
    /* Also prevent contraction on compilers without FP_CONTRACT support. */
    volatile float a = from * (1.0f - t), z = to * t;
    return a + z;
}

static void fault(bh *b, float **out)
{
    if (b->status.mode == BH_OBJECTS) {
        uint64_t at = b->status.released + b->held;
        if (b->status.object_start == BH_NONE) b->status.bed_start = at;
        else b->status.final_bed = at;
        if (b->follow) b->status.gain = (float)b->level.anchor;
        if (at >= INTERVAL && b->scene_power > 1e-7 && b->bed_power > 1e-7) {
            double ratio = sqrt(b->scene_power / b->bed_power);
            b->status.gain = (float)fmin(2, fmax(0.5, ratio));
        }
        if (b->follow) {
            b->level.frames = 0;
            b->level.anchor = b->level.gain = b->level.target = b->status.gain;
        }
        size_t n = b->held;
        for (size_t f = 0; f < n; ++f) {
            float t = (float)(f + 1) / (float)n;
            size_t i = offset(b, 0);
            for (int c = 0; c < b->channels; ++c, ++i)
                b->scene[i] = blend(b->scene[i], b->bed[i] * b->status.gain, t);
            emit(b, out, true);
        }
    }
    abandon(b, out);
}

/* Discard this whole window. A later restart must supply all 6,624 pairs
 * again. Only a passing window counts as evidence for a weak match. */
static void defer(bh *b, float **out, bool quiet, bool passed)
{
    b->checking = false;
    b->quiet = quiet;
    b->confirmed = passed;
    while (b->held) emit(b, out, false);
}

/* BH_FRESH charges the current renderer up front. A quiet deferral
 * stays in that attempt and a quiet timeout gives its slot back. */
static bool retrying(const bh *b)
{
    return b->retry && b->status.attempts > 1;
}

static bool cooled(const bh *b)
{
    if (!retrying(b)) return true;
    uint64_t loss = b->status.final_bed == BH_NONE ? b->status.bed_start : b->status.final_bed;
    return b->status.released - loss >= BH_COOLDOWN;
}

static void judge(bh *b, float **out)
{
    double candidate = 0, reference = 0;
    bool strict = retrying(b);
    double cross = 0, dx = 0, dy = 0;
    for (int c = 0; c < b->channels; ++c) {
        if (c == b->lfe) continue;
        double last_x = 0, last_y = 0;
        for (size_t f = 0; f < BH_WINDOW; ++f) {
            size_t i = offset(b, f) + (size_t)c;
            double x = b->scene[i], y = b->bed[i] * b->status.gain;
            candidate += x * x;
            reference += y * y;
            if (strict) {
                cross += x * y;
                if (f) {
                    dx += (x - last_x) * (x - last_x);
                    dy += (y - last_y) * (y - last_y);
                }
                last_x = x;
                last_y = y;
            }
        }
    }
    /* The reference omits LFE, but the threshold counts every channel. */
    double threshold = 1e-7 * (double)(BH_WINDOW * b->channels);
    if (reference <= threshold && candidate <= 10 * threshold) {
        defer(b, out, true, false);
        return;
    }
    if (reference <= threshold || candidate == 0) {
        abandon(b, out);
        return;
    }
    double gap = fabs(10 * log10(candidate / reference));
    if (strict) {
        double correlation = cross / sqrt(candidate * reference);
        /* Normalized first difference weights high frequencies. It does
         * not require the same channel gains in the two renders. */
        double distance = 0.5 * fabs(sqrt(dx / candidate) - sqrt(dy / reference));
        if (gap > 3 || correlation < -0.5 || distance > 0.25) {
            abandon(b, out);
            return;
        }
        if (gap > 1.5 || candidate <= threshold) {
            defer(b, out, false, false);
            return;
        }
        bool weak = fmin(reference, candidate) <= 10 * threshold ||
                    gap > 1 || correlation < 0.5 || distance > 0.1;
        if (weak && !b->confirmed) {
            defer(b, out, false, true);
            return;
        }
    } else if (gap > 1.5) {
        abandon(b, out);
        return;
    }

    b->status.object_start = b->status.released;
    b->status.mode = BH_OBJECTS;
    b->level.frames = 0;
    for (size_t f = 0; f < BH_FADE; ++f) {
        float t = (float)(f + 1) / (float)BH_FADE;
        size_t i = offset(b, 0);
        for (int c = 0; c < b->channels; ++c, ++i)
            b->scene[i] = blend(b->bed[i] * b->status.gain, b->scene[i], t);
        emit(b, out, true);
    }
    while (b->held > BH_FADE) emit(b, out, true);
}

static void pair(bh *b, const float *scene, float **out)
{
    size_t i = offset(b, b->held);
    if (b->status.mode == BH_VERIFYING) {
        if (!b->checking) {
            if (b->warm < BH_DWELL) ++b->warm;
            emit(b, out, false);
            return;
        }
        memcpy(b->scene + i, scene, (size_t)b->channels * sizeof(float));
        if (++b->held == BH_WINDOW) judge(b, out);
        return;
    }
    if (b->follow) observe(b, b->bed + i, scene);
    for (int c = 0; c < b->channels; ++c, ++i) {
        double x = scene[c], y = b->bed[i];
        b->scene[i] = scene[c];
        b->scene_power += x * x;
        b->bed_power += y * y;
    }
    if (++b->held > BH_FADE) emit(b, out, true);
}

static bool invalid(const float *buffer, size_t samples)
{
    for (size_t i = 0; i < samples; ++i)
        if (!(fabsf(buffer[i]) <= 64)) return true;
    return false;
}

bh_error bh_process(bh *b, bh_event event,
                    const float *bed, size_t nb, const float *scene, size_t ns,
                    float *output, size_t capacity, size_t *written)
{
    if (!b || !written || (!bed && nb) || (!scene && ns) || (!output && capacity))
        return BH_ARGUMENT;
    if ((unsigned)event > BH_END || nb > BH_MAX_BLOCK || ns > BH_MAX_BLOCK ||
        nb >= BH_NONE - b->status.received) return BH_RANGE;
    if (b->status.mode == BH_FINISHED) return BH_STATE;
    if (((event == BH_FAULT || event == BH_WAIT) && ns) ||
        (event == BH_END && (nb || ns))) return BH_ARGUMENT;
    if (event == BH_FRESH && (b->status.mode != BH_CHANNELS ||
        b->status.attempts >= 3 || (!b->retry && b->status.object_start != BH_NONE)))
        return BH_STATE;
    if (event == BH_SYNC && b->status.mode != BH_VERIFYING) return BH_STATE;
    size_t available = b->queued - b->held + nb;
    if (ns > available) return BH_ALIGNMENT;
    bool late = available - ns > BH_MAX_LAG;
    if (late && b->status.mode == BH_OBJECTS && event != BH_FAULT) return BH_ALIGNMENT;
    if (capacity < b->queued + nb) return BH_CAPACITY;
    size_t channels = (size_t)b->channels;
    if (invalid(bed, nb * channels) || invalid(scene, ns * channels)) return BH_SAMPLE;

    float *out = output;
    uint64_t start = b->status.released;
    if (event == BH_END) {
        if (b->status.mode == BH_OBJECTS && b->held == b->queued) {
            while (b->held) emit(b, &out, true);
        } else {
            fault(b, &out);
        }
        b->status.mode = BH_FINISHED;
    } else if (event == BH_FAULT || late) {
        /* Reject a stalled candidate before any pair can confirm a return. */
        fault(b, &out);
    } else if (event == BH_FRESH) {
        b->status.mode = BH_VERIFYING;
        ++b->status.attempts;
        b->age = b->warm = 0;
        b->checking = b->quiet = b->confirmed = false;
    } else if (event == BH_SYNC && b->warm == BH_DWELL && cooled(b)) {
        b->checking = true;
    }

    /* Drain any catch-up render before advancing the bed clock. Then pair
     * frame by frame so a verification decision never rounds to a block. */
    size_t extra = ns > nb ? ns - nb : 0;
    size_t j = 0;
    while (j < extra && b->status.mode != BH_CHANNELS)
        pair(b, scene + j++ * channels, &out);
    for (size_t f = 0; f < nb; ++f) {
        if (b->status.mode == BH_VERIFYING && ++b->age > TIMEOUT) {
            if (b->quiet) --b->status.attempts;
            abandon(b, &out);
        }
        memcpy(b->bed + offset(b, b->queued), bed + f * channels, channels * sizeof(float));
        ++b->queued;
        ++b->status.received;
        if (b->status.mode == BH_CHANNELS) {
            emit(b, &out, false);
        } else if (j < ns) {
            pair(b, scene + j++ * channels, &out);
        }
    }
    *written = (size_t)(b->status.released - start);
    return BH_OK;
}
