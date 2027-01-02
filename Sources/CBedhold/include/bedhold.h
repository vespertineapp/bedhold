/* SPDX-License-Identifier: Apache-2.0
 * Bedhold, by Alexander Szeremeta (Vespertine)
 */
#ifndef BEDHOLD_H
#define BEDHOLD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    BH_RATE = 48000,
    BH_MAX_CHANNELS = 24,
    BH_MAX_BLOCK = 4096,
    BH_FADE = 240,
    BH_DWELL = 6144,
    BH_COOLDOWN = BH_RATE,  /* Minimum bed frames before a retry window. */
    BH_WINDOW = BH_DWELL + 2 * BH_FADE,
    BH_MAX_LAG = 4096,
    BH_MAX_OUTPUT = BH_MAX_BLOCK + BH_WINDOW + BH_MAX_LAG
};
#define BH_NONE UINT64_MAX

typedef struct bh bh;

typedef enum {
    BH_OK,
    BH_ARGUMENT,   /* Missing pointer or data incompatible with the event. */
    BH_RANGE,      /* Invalid layout, options, event, block length or timeline overflow. */
    BH_MEMORY,     /* Creation could not reserve the two rings. */
    BH_STATE,      /* Event unavailable in this mode or after BH_END. */
    BH_ALIGNMENT,  /* Scene ahead of bed or primary lag above BH_MAX_LAG. */
    BH_CAPACITY,   /* Output cannot hold all pending and incoming frames. */
    BH_SAMPLE      /* Nonfinite sample or magnitude above 64. */
} bh_error;

typedef enum {
    BH_AUDIO,   /* Continue. Bed alone is enough while on channels. */
    BH_WAIT,    /* Bed only. The renderer owes these frames later. */
    BH_FAULT,   /* Failure at the next unrendered frame. Bed only. */
    BH_FRESH,   /* Start a new renderer on this part of the bed. */
    BH_SYNC,    /* The next rendered frame is an intact restart point. */
    BH_END      /* Empty call to flush both streams and finish. */
} bh_event;

typedef enum { BH_OBJECTS, BH_CHANNELS, BH_VERIFYING, BH_FINISHED } bh_mode;

enum {
    BH_RETRY = 1 /* Use stricter checks on later attempts and allow multiple returns. */
};

typedef struct {
    bh_mode mode;
    uint64_t received, released;  /* Bed in, output out, in frames. */
    /* First fault, latest return and latest fault after a return, or BH_NONE. */
    uint64_t bed_start, object_start, final_bed;
    float gain;
    int attempts;                /* At most three, including any in progress. */
} bh_status;

/* One instance per timeline, used serially. lfe is a zero-based channel or -1.
 * Creation reserves all storage. Destroy accepts NULL. */
bh_error bh_create(bh **instance, int channels, int lfe);
/* Zero options is bh_create. Unknown bits return BH_RANGE. With BH_RETRY,
 * send BH_FRESH after each loss, then mark intact restarts throughout
 * verification. All returns share three charged attempts. A rejection,
 * interruption or nonquiet timeout spends a slot. A quiet window defers
 * judgment and a timeout after it refunds the slot. After a spent slot,
 * a new attempt requires stronger evidence and its sync must be at least
 * BH_COOLDOWN frames into the current stretch of channels. */
bh_error bh_create_with_options(bh **instance, int channels, int lfe, unsigned options);
void bh_destroy(bh *instance);
bh_error bh_get_status(const bh *instance, bh_status *status);

/* Bit i marks interleaved column i as LFE. The return checks skip every
 * marked column. Bits outside the layout return BH_RANGE. On any new
 * handle, bh_set_lfe_mask replaces the original index or previous mask.
 * After receiving audio, a fault or end of input it returns BH_STATE. */
bh_error bh_create_with_lfe_mask(bh **instance, int channels, uint32_t mask);
bh_error bh_set_lfe_mask(bh *instance, uint32_t mask);

/* Interleaved 48 kHz floats, finite, absolute value <= 64. Counts and output
 * capacity are in FRAMES, each containing 'channels' floats. Each input may
 * contain 0..BH_MAX_BLOCK frames. NULL is allowed for an empty buffer.
 * Supply at least (received - released + bed_frames) output frames, or use
 * BH_MAX_OUTPUT. Output and written must be disjoint from all other buffers.
 * On success all input is consumed and *written frames are ready. On error
 * the timeline and output are unchanged. Supply valid, suitably sized buffers.
 *
 * Scene frames pair with the oldest bed frames still awaiting a render.
 * Split at each event. During verification send BH_SYNC at an intact restart
 * after BH_DWELL rendered frames, then continue with BH_AUDIO. A quiet window
 * needs another sync. A failed candidate, including one that lags by more
 * than BH_MAX_LAG frames, releases the bed. While on channels
 * BH_AUDIO ignores any surplus renderer output until a new BH_FRESH.
 * BH_END releases the tail, treating missing scene frames as a fault. */
bh_error bh_process(bh *instance, bh_event event,
                    const float *bed, size_t bed_frames,
                    const float *scene, size_t scene_frames,
                    float *output, size_t capacity, size_t *written);

#ifdef __cplusplus
}
#endif
#endif
