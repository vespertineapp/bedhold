/* SPDX-License-Identifier: Apache-2.0 */
/* Deterministic stereo PCM. The clean track is available to the scorer only
 * during a loss. Compile with -DORIGINAL to use just the 0.1.0 API. */
#include "bedhold.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #x); exit(1); \
} } while (0)

enum { SECOND = BH_RATE, TRAIN = 10 * SECOND, TOTAL = TRAIN + 30 * SECOND,
       PERIOD = 3 * SECOND, FRESH = 2400, RESTART = FRESH + BH_DWELL, STRIDE = 7680 };
static const double tau = 6.283185307179586;
static float bed[2 * TOTAL], scene[2 * TOTAL], output[2 * TOTAL];
static bh *track;
static bh_status s;
static uint32_t seed;

static double noise(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return (double)seed / 2147483648.0 - 1;
}

static void start(unsigned policy)
{
#ifdef ORIGINAL
    CHECK(!policy && bh_create(&track, 2, -1) == BH_OK);
#else
    if (policy) CHECK(bh_create_with_options(&track, 2, -1, policy) == BH_OK);
    else CHECK(bh_create(&track, 2, -1) == BH_OK);
#endif
    CHECK(bh_get_status(track, &s) == BH_OK);
}

static void feed(bh_event e, size_t frames)
{
    do {
        size_t n = frames > 997 ? 997 : frames;
        size_t i = (size_t)s.received, j = (size_t)s.released, written;
        CHECK(i + n <= TOTAL);
        size_t ns = (s.mode == BH_CHANNELS || e == BH_FAULT) ? 0 : n;
        CHECK(bh_process(track, e, bed + 2*i, n, scene + 2*i, ns,
                         output + 2*j, i - j + n, &written) == BH_OK);
        CHECK(bh_get_status(track, &s) == BH_OK && s.released == j + written);
        frames -= n;
        e = BH_AUDIO;
    } while (frames);
}

static void finish(void)
{
    feed(BH_END, 0);
    CHECK(s.mode == BH_FINISHED && s.received == s.released);
    bh_destroy(track);
    /* A repeatable cross-build check on the same host, including fades. */
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t k = 0; k < 2 * s.released; ++k) {
        uint32_t bits;
        memcpy(&bits, output + k, sizeof bits);
        hash = (hash ^ bits) * UINT64_C(1099511628211);
    }
    printf(",%016llx\n", (unsigned long long)hash);
}

static double voice(double t)
{
    double v = tau * (160 * t + 0.8 * sin(tau * 2 * t));
    double envelope = 0.52 + 0.28 * sin(tau * 4 * t) + 0.19 * sin(tau * 7 * t);
    return envelope * (sin(v) + 0.35 * sin(3*v) + 0.15 * sin(5*v));
}

enum sound { TONE, NOISE, SPEECH, MOVING, INDEPENDENT };
enum event { NORMAL, TRANSIENT, LAST_MARKER, QUIET, PERMANENT, MUTE, INVERT,
             WRONG_BAND, WRONG_TONE, OVER_SILENCE };

static void make_track(enum sound source, enum event event, int faults)
{
    seed = 1978;
    for (int f = 0; f < SECOND + faults * PERIOD; ++f) {
        double t = (double)f / (double)SECOND;
        int pos = (f - SECOND) % PERIOD;
        double y = sin(tau * 500 * t);
        if (source == SPEECH) y = voice(t);
        if (source == NOISE || source == INDEPENDENT) y = noise();
        double x = source == INDEPENDENT ? noise() : y;
        double angle = tau / 8;
        if (source == MOVING) angle += 0.76 * sin(tau * 0.7 * t);
        if (f >= SECOND) {
            switch (event) {
            case TRANSIENT:
                /* Local difference in the clean mix, including the first restart. */
                if (pos < RESTART + BH_WINDOW) x *= pow(10, 2.1 / 20);
                break;
            case QUIET: x = y = 0; break;
            case PERMANENT: x *= pow(10, 2.1 / 20); break;
            case MUTE: x = 0; break;
            case INVERT: x = -y; break;
            case WRONG_BAND: x = sin(tau * 9000 * t); break;
            case WRONG_TONE: x = sin(tau * 750 * t); break;
            case OVER_SILENCE: y = 0; break;
            default: break;
            }
        }
        bed[2*f] = bed[2*f+1] = (float)(0.2 * y * sqrt(0.5));
        scene[2*f] = (float)(0.2 * x * cos(angle));
        scene[2*f+1] = (float)(0.2 * x * sin(angle));
    }
}

static void recovery(const char *name, enum sound source, enum event event,
                     int faults, unsigned policy)
{
    make_track(source, event, faults);
    start(policy);
    feed(BH_AUDIO, SECOND);
    int count = 0, first = -1, restored = 0;
    for (int i = 0; i < faults; ++i) {
        uint64_t fault = s.received;
        feed(BH_FAULT, FRESH);
        /* One clean renderer offered per loss, including on the old code. */
        size_t n;
        bh_error e = bh_process(track, BH_FRESH, NULL, 0, NULL, 0, NULL, 0, &n);
        CHECK(e == BH_OK || e == BH_STATE);
        CHECK(bh_get_status(track, &s) == BH_OK);
        feed(BH_AUDIO, BH_DWELL);
        for (int p = RESTART; p < PERIOD; p += STRIDE) {
            int marker = s.mode == BH_VERIFYING && (event != LAST_MARKER || p == RESTART);
            size_t length = p + STRIDE > PERIOD ? (size_t)(PERIOD - p) : STRIDE;
            feed(marker ? BH_SYNC : BH_AUDIO, length);
        }
        CHECK(s.received == fault + PERIOD);
        if (s.mode == BH_OBJECTS) {
            CHECK(s.object_start >= fault && s.object_start + BH_WINDOW <= s.received);
            ++count;
            int wait = (int)(s.object_start - fault);
            if (first < 0) first = wait;
            restored += PERIOD - wait - BH_FADE - (i + 1 < faults ? BH_FADE : 0);
        }
    }
    printf("%u,return,%s,%d,%d,%d,%d", policy, name, faults, count, first, restored);
    finish();
}

/* ITU-R BS.1770-5 Annex 1, Tables 1 and 2 at 48 kHz. Continuous filters.
 * No gate. Compute the level difference over exactly ten seconds. */
struct filter { double u, v, p, q; };

static double weighted(struct filter *f, double x)
{
    double a = x + 1.69065929318241 * f->u - 0.73248077421585 * f->v;
    double y = 1.53512485958697 * a - 2.69169618940638 * f->u + 1.19839281085285 * f->v;
    f->v = f->u;
    f->u = a;
    double b = y + 1.99004745483398 * f->p - 0.99007225036621 * f->q;
    double z = b - 2 * f->p + f->q;
    f->q = f->p;
    f->p = b;
    return z * z;
}

static void calibrate(void)
{
    struct filter test = {0};
    double power = 0;
    for (int f = 0; f < SECOND; ++f)
        power += weighted(&test, sin(tau * 997 * f / (double)SECOND));
    CHECK(fabs(-0.691 + 10 * log10(power / (double)SECOND) + 3.01) < 0.01);
}

enum pattern { TONES, BURSTS, VOICE, PAN, UNRELATED, CONSTANT, AMBIGUOUS, FAST, REVERSED };

/* Two five-second sections, then six more copies. Keep absolute level and
 * spectrum separate in PAN. UNRELATED uses a separate noise source. */
static void repeat(enum pattern kind)
{
    seed = 991;
    for (int f = 0; f < TRAIN; ++f) {
        int b = f >= TRAIN / 2;
        double t = (double)(f % (TRAIN / 2)) / (double)SECOND;
        double y = sin(tau * (b ? 4000 : 400) * t);
        double angle = tau / 8;
        if (kind == BURSTS || kind == VOICE) {
            double env = 0.6 + 0.38 * sin(tau * 3 * t);
            if (b) y = env * noise();
            else y = kind == VOICE ? voice(t) : env * sin(tau * 240 * t);
        }
        if (kind == PAN) {
            y = sin(tau * 440 * t) * (b ? 0.25 : 1);
            angle += 0.78 * sin(tau * 0.8 * t);
        }
        if (kind == UNRELATED) y = noise() * (b ? 0.2 : 1);
        if (kind == AMBIGUOUS) y = sin(tau * 400 * t);
        double x = kind == UNRELATED ? noise() * (b ? 0.2 : 1) : y;
        double db = kind == CONSTANT ? 1 : (b ? 0.65 : -0.65);
        x *= pow(10, db / 20);
        bed[2*f] = bed[2*f+1] = (float)(0.2 * y * sqrt(0.5));
        scene[2*f] = (float)(0.2 * x * cos(angle));
        scene[2*f+1] = (float)(0.2 * x * sin(angle));
    }
    for (int f = TRAIN; f < TOTAL; ++f) {
        int b = kind == FAST ? (f / (SECOND / 4)) % 2 : (f / TRAIN) % 2;
        int from = b * TRAIN / 2 + f % (TRAIN / 2);
        for (int c = 0; c < 2; ++c) {
            bed[2*f+c] = bed[2*from+c];
            scene[2*f+c] = scene[2*from+c];
            if (kind == REVERSED)
                scene[2*f+c] = (float)(bed[2*f+c] * pow(10, (b ? -0.65 : 0.65) / 20));
        }
    }
}

static void level(const char *name, enum pattern kind, unsigned policy)
{
    repeat(kind);
    start(policy);
    feed(BH_AUDIO, TRAIN);
    feed(BH_FAULT, TOTAL - TRAIN);
    CHECK(s.released == TOTAL && s.object_start == BH_NONE);
    struct filter clean[2] = {{0}}, actual[2] = {{0}};
    double a[41] = {0}, b[41] = {0};
    for (int sec = 0; sec < 40; ++sec) {
        a[sec+1] = a[sec];
        b[sec+1] = b[sec];
        for (int i = 2 * sec * SECOND; i < 2 * (sec + 1) * SECOND; ++i) {
            a[sec+1] += weighted(&clean[i % 2], scene[i]);
            b[sec+1] += weighted(&actual[i % 2], output[i]);
        }
    }
    double total = 0, peak = 0;
    for (int i = 10; i <= 30; ++i) {
        double error = fabs(10 * log10((b[i+10] - b[i]) / (a[i+10] - a[i])));
        CHECK(isfinite(error));
        total += error;
        peak = fmax(peak, error);
    }
    printf("%u,level,%s,%.8f,%.8f", policy, name, total / 21, peak);
    finish();
}

int main(void)
{
    calibrate();
    unsigned last = 0;
#ifndef ORIGINAL
    last = BH_RETRY | BH_FOLLOW;
#endif
    for (unsigned p = 0; p <= last; ++p) {
        recovery("Tone", TONE, NORMAL, 5, p);
        recovery("Noise", NOISE, NORMAL, 5, p);
        recovery("Speech envelope", SPEECH, NORMAL, 5, p);
        recovery("Moving object", MOVING, NORMAL, 5, p);
        recovery("Independent noise", INDEPENDENT, NORMAL, 5, p);
        recovery("Local difference - tone", TONE, TRANSIENT, 1, p);
        recovery("Local difference - speech envelope", SPEECH, TRANSIENT, 1, p);
        recovery("Local difference - moving object", MOVING, TRANSIENT, 1, p);
        recovery("One marker - independent noise", INDEPENDENT, LAST_MARKER, 1, p);
        recovery("Silence", TONE, QUIET, 1, p);
        recovery("Persistent level difference", TONE, PERMANENT, 1, p);
        recovery("Silent scene", TONE, MUTE, 1, p);
        recovery("Active scene over silence", TONE, OVER_SILENCE, 1, p);
        recovery("Inverted samples", TONE, INVERT, 1, p);
        recovery("Wrong tone - 9 kHz", TONE, WRONG_BAND, 1, p);
        recovery("Wrong tone - 750 Hz", TONE, WRONG_TONE, 1, p);
        level("Two tones", TONES, p);
        level("Tone and noise bursts", BURSTS, p);
        level("Speech envelope and noise", VOICE, p);
        level("Moving object", PAN, p);
        level("Independent noise", UNRELATED, p);
        level("Fixed ratio", CONSTANT, p);
        level("Indistinguishable sections", AMBIGUOUS, p);
        level("Fast changes", FAST, p);
        level("Reversed relationship", REVERSED, p);
    }
}
