/* audio.c — OpenUG2 Audio module implementation. */
#include "audio.h"
#include "music.h"
#include "reverb.h"
#include "carsfx.h"
#include "addcar.h"
#include <assert.h>
#include <math.h>
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* band center RPMs (idle / powerband / scream) */
static const float ENG_CENTER[3] = { 1500.0f, 4000.0f, 7000.0f };
/* 4-cyl 4-stroke: 2 firing events per rev -> fundamental = rpm/60*2 */
#define ENG_FIRE_HZ(rpm) ((rpm) / 60.0f * 2.0f)

EngineSynthState g_engine = {
    .current_rpm = ENG_IDLE_RPM, .target_rpm = ENG_IDLE_RPM,
    .load = 0.0f, .current_load = 0.0f, .master_volume = 0.0f,
    .bands = { { ENG_FIRE_HZ(1500.0f), 0, 0 },
               { ENG_FIRE_HZ(4000.0f), 0, 0 },
               { ENG_FIRE_HZ(7000.0f), 0, 0 } },
};
volatile float g_road_vol = 0.0f;
volatile float g_hit = 0.0f;
volatile float g_skid = 0.0f;
volatile float g_skid3[3];
volatile int g_skid3_on;
volatile int g_pskid_patch;
volatile float g_skid3s[2][3];
volatile int g_turbo_fitted = 1;
volatile float g_turbo_boost = 0.0f;
volatile float g_speed_frac = 0.0f;
volatile int g_nitro = 0;
volatile int g_purge = 0;
volatile int g_sput_out = 0;
static volatile int g_shift_event;   /* gearbox: +1 upshift, -1 downshift */
static volatile int g_audio_hold, g_audio_held, g_audio_live;
/* (Codex review CR1, 11-20) the mixer is inside audio_mix: audio_hold waits for
   this to drop instead of a fixed 250 ms for a fresh callback's ack, so a slow or
   stalled callback can no longer still be in the old data when the caller frees it */
static volatile int g_mix_busy;

/* piecewise-linear crossfade: full L at/below C_L, full H at/above C_H */
void eng_band_weights(float rpm, float w[3]) {
    w[0] = w[1] = w[2] = 0.0f;
    if (rpm <= ENG_CENTER[0])      w[0] = 1.0f;
    else if (rpm < ENG_CENTER[1]) {
        float t = (rpm - ENG_CENTER[0]) / (ENG_CENTER[1] - ENG_CENTER[0]);
        w[0] = 1.0f - t; w[1] = t;
    } else if (rpm < ENG_CENTER[2]) {
        float t = (rpm - ENG_CENTER[1]) / (ENG_CENTER[2] - ENG_CENTER[1]);
        w[1] = 1.0f - t; w[2] = t;
    } else                         w[2] = 1.0f;
}

/* 6-speed gearbox: rpm-per-speed ratios (index 1..6; [0] unused). Scaled so
 * 6th at full speed_frac sits just under redline (1000 + 25*272 = 7800). */
static const float ENG_GEAR_RATIO[7] = { 0, 130, 82, 56, 41, 32, 25 };
#define ENG_RATIO_SCALE (6800.0f / 25.0f)

void eng_gearbox_step(float speed_frac, float throttle, float dt,
                      int *gear, float *shift_t) {
    if (*shift_t > 0.0f) {           /* clutch window: cut load, revs sag */
        *shift_t -= dt;
        g_engine.load = 0.0f;
        g_engine.target_rpm += (ENG_IDLE_RPM - g_engine.target_rpm) * 0.18f;
        return;
    }
    float rpm = ENG_IDLE_RPM + speed_frac * ENG_GEAR_RATIO[*gear] * ENG_RATIO_SCALE;
    if (rpm > ENG_UPSHIFT_RPM && *gear < ENG_GEARS) {
        (*gear)++; *shift_t = ENG_SHIFT_S; g_shift_event = 1; return;
    }
    if (rpm < ENG_DOWNSHIFT_RPM && *gear > 1) {
        (*gear)--; *shift_t = ENG_SHIFT_S; g_shift_event = -1; return;
    }
    if (rpm > ENG_REDLINE_RPM) rpm = ENG_REDLINE_RPM;
    g_engine.target_rpm = rpm;
    g_engine.load = throttle > 0.0f ? 1.0f : 0.0f;
}

void eng_shift_event(int dir) { g_shift_event = dir; }

float eng_eax_to_rpm(float eax)   /* 0x46f7d0: (limiter - idle) x (eax - 1000) / 9000 + idle */
{
    float lo = g_engine.rpm_lo, hi = g_engine.rpm_hi;
    if (!(hi > lo + 1.0f)) { lo = ENG_IDLE_RPM; hi = ENG_REDLINE_RPM; }
    return (hi - lo) * (eax - 1000.0f) * (1.0f / 9000.0f) + lo;
}

float eng_gear_rpm(float speed_frac, int gear) {
    if (gear < 1) gear = 1;
    if (gear > ENG_GEARS) gear = ENG_GEARS;
    return ENG_IDLE_RPM + speed_frac * ENG_GEAR_RATIO[gear] * ENG_RATIO_SCALE;
}

float eng_manual_thrust(float speed_frac, int gear, float shift_t) {
    if (shift_t > 0.0f) return 0.0f;                 /* clutch in */
    float rpm = eng_gear_rpm(speed_frac, gear);
    if (gear < ENG_GEARS && rpm >= ENG_REDLINE_RPM) return 0.0f;   /* limiter */
    if (gear == 1 && rpm < 4000.0f) rpm = 4000.0f;   /* clutch slip launch */
    if (rpm < 2000.0f) return 0.45f;
    if (rpm < 4000.0f) return 0.45f + 0.55f * (rpm - 2000.0f) / 2000.0f;
    if (rpm < 7500.0f) return 1.0f;
    float t = 1.0f - 0.4f * (rpm - 7500.0f) / 500.0f;  /* top end fades */
    return t < 0.6f ? 0.6f : t;                        /* 6th: no cut */
}

void eng_gearbox_manual(float speed_frac, float throttle, float dt,
                        int *gear, float *shift_t, int shift_req) {
    static int limiter_t;
    if (*gear < -1) *gear = -1;
    if (shift_req > 0 && *gear < ENG_GEARS) {
        (*gear)++; *shift_t = ENG_SHIFT_S; g_shift_event = 1;
    } else if (shift_req < 0 && *gear > -1 &&
               (*gear > 1 ? eng_gear_rpm(speed_frac, *gear - 1) < ENG_REDLINE_RPM + 300.0f
                : *gear == 1 ? 1                            /* 1 -> N: always */
                : speed_frac < 0.03f)) {                    /* N -> R: ~7 km/h */
        (*gear)--; *shift_t = ENG_SHIFT_S; g_shift_event = -1;
    }
    if (*shift_t > 0.0f) {           /* clutch window: cut load, revs sag */
        *shift_t -= dt;
        g_engine.load = 0.0f;
        g_engine.target_rpm += (ENG_IDLE_RPM - g_engine.target_rpm) * 0.18f;
        return;
    }
    float rpm;
    if (*gear == 0)            /* neutral: free-revving on the throttle */
        rpm = throttle > 0.0f ? ENG_REDLINE_RPM : ENG_IDLE_RPM;
    else {                     /* R runs on 1st's ratio */
        rpm = eng_gear_rpm(speed_frac, *gear < 0 ? 1 : *gear);
        /* 1st / R off the line: the clutch slips, revs rise with the throttle */
        if (*gear <= 1 && throttle > 0.0f && rpm < 4000.0f) rpm = 4000.0f;
    }
    if (rpm >= ENG_REDLINE_RPM - 50.0f && throttle > 0.0f)
        rpm = ENG_REDLINE_RPM - ((limiter_t++ / 4) & 1) * 400.0f;   /* bounce */
    if (rpm > ENG_REDLINE_RPM) rpm = ENG_REDLINE_RPM;
    g_engine.target_rpm = rpm;
    g_engine.load = throttle > 0.0f ? 1.0f : 0.0f;
}

/* per-band harmonic recipe: {multiple of the fundamental, amplitude} pairs.
 * low = lumpy idle (sub + fundamental), mid = growl, high = scream. */
typedef struct { float mult, amp; } Harm;
static const Harm ENG_HARM[3][4] = {
    { {0.5f,0.35f}, {1,0.80f}, {2,0.25f}, {3,0.10f} },
    { {1,0.45f},    {2,0.65f}, {3,0.40f}, {4,0.20f} },
    { {2,0.35f},    {3,0.55f}, {4,0.45f}, {6,0.30f} },
};

static unsigned g_rng = 22222;
static float frand(void) { g_rng = g_rng*1664525u + 1013904223u; return (int)(g_rng>>9)/4194304.0f - 1.0f; }

/* auxiliary acoustics (audio-thread state): turbo whine, blow-off valve,
 * (no overrun pops: the original has none) */
typedef struct {
    float turbo_phase;
    float hiload;            /* recent-max load, ~150ms decay */
    float bov_env, bov_hp;   /* blow-off hiss envelope + highpass state */
    float boost, hiboost, whine_pos;   /* bank whine: smoothed pressure, recent peak */
    float road_pos, wind_pos[3];
    float nos_vol, nos_pos; int nos_was;
    float purge_vol, purge_pos; int purge_was;
} AuxAudio;
static AuxAudio g_aux;

/* ---- Ginsu sample bank (.abk) loading ----
 * ABKC header: bank offset u32 @+0x18, bank size u32 @+0x24. The bank ("BNKl")
 * holds PT ("platform") headers: TLV of (tag u8, len u8, value big-endian) —
 * 0x84 sample rate, 0x85 sample count, 0x88 data offset (bank-relative).
 * Stream data = EA-XA mono ADPCM: 15-byte frames (header: coef index high
 * nibble, shift low nibble; 28 nibbles) mixed with 0xEE-marked frames =
 * predictor reseed (2x s16be @+1) + 28 uncompressed s16be samples @+5.
 * All of this was derived from the data and cross-validated: decode is
 * exact at every resync frame and loops come out ~perfectly periodic. */

static const int EAXA_C1[4] = { 0, 240, 460, 392 };
static const int EAXA_C2[4] = { 0, 0, -208, -220 };
static int s16be(const unsigned char *p) { int v = (p[0] << 8) | p[1]; return v > 32767 ? v - 65536 : v; }

static void eaxa_decode(const unsigned char *d, int16_t *out, uint32_t nsamp) {
    int prev = 0, prev2 = 0; uint32_t n = 0;
    while (n < nsamp) {
        if (d[0] == 0xEE) {                       /* uncompressed + reseed */
            uint32_t take = nsamp - n < 28 ? nsamp - n : 28;
            for (uint32_t k = 0; k < take; k++) out[n+k] = (int16_t)s16be(d + 5 + 2*k);
            n += take;
            prev = s16be(d + 1); prev2 = s16be(d + 3);
            d += 61;
        } else {
            int ci = d[0] >> 4, shift = 20 - (d[0] & 15);
            for (int b = 1; b < 15 && n < nsamp; b++) {
                for (int hi = 1; hi >= 0 && n < nsamp; hi--) {
                    int nib = hi ? d[b] >> 4 : d[b] & 15;
                    if (nib > 7) nib -= 16;
                    /* same signed-nibble shift UB as xas_decode: multiply by
                       2^shift instead. shift is 5..20 here, so 1<<shift and
                       the product (|nib| <= 8) both stay well inside int. */
                    int s = ((nib * (1 << shift)) + prev*EAXA_C1[ci] + prev2*EAXA_C2[ci] + 0x80) >> 8;
                    if (s > 32767) s = 32767; if (s < -32768) s = -32768;
                    prev2 = prev; prev = s;
                    out[n++] = (int16_t)s;
                }
            }
            d += 15;
        }
    }
}

/* fundamental of a loop by normalized autocorrelation (halving refinement
 * avoids locking onto a multiple of the true period) */
static float loop_base_freq(const int16_t *s, uint32_t n, float rate) {
    double mean = 0; for (uint32_t i = 0; i < n; i++) mean += s[i]; mean /= n;
    int best_lag = 0; double best_r = 0;
    for (int lag = 40; lag < 1500 && (uint32_t)lag < n/2; lag += 2) {
        double num = 0, den = 0;
        for (uint32_t k = 0; k + lag < n; k += 8) {
            double a = s[k] - mean, b = s[k+lag] - mean;
            num += a * b; den += a * a;
        }
        double r = den > 0 ? num / den : 0;
        if (r > best_r) { best_r = r; best_lag = lag; }
    }
    if (!best_lag) return 0;
    for (;;) {   /* prefer the fundamental over its multiples */
        int half = best_lag / 2;
        if (half < 40) break;
        double num = 0, den = 0;
        for (uint32_t k = 0; k + half < n; k += 8) {
            double a = s[k] - mean, b = s[k+half] - mean;
            num += a * b; den += a * a;
        }
        if (den <= 0 || num/den < 0.9 * best_r) break;
        best_lag = half;
    }
    return rate / (float)best_lag;
}

static uint32_t rd32(const unsigned char *p) { return (uint32_t)p[0] | p[1]<<8 | p[2]<<16 | (uint32_t)p[3]<<24; }

/* ---- Gnsu20 native sweep loading (SOUND/ENGINE/GIN_*.gin) ----
 * Header: "Gnsu20", f32 rpm_min/rpm_max @+0x08, u32 n1/n2/total/rate @+0x10.
 * Then (n1+1) u32 sample positions at evenly spaced RPMs (the rpm->position
 * curve; descending for decel recordings), (n2+1) u32 cycle-aligned grain
 * points, then EA-XAS v0 audio: 0x13-byte frames of 32 samples. Frame
 * header u32 LE packs coef index (bits 0-3), hist2 (bits 4-15, as
 * s16 & 0xFFF0), shift (16-19), hist1 (20-31, as s16 & 0xFFF0); both
 * history samples are OUTPUT, so every frame decodes independently.
 * Validated: local fundamental at each rpm marker == rpm/60 Hz.
 * (Frame layout confirmed against vgmstream's ea_xas_decoder.c, used as a
 * format reference like Nikki/OpenNFSTools — no code copied.) */

static void xas_decode(const unsigned char *d, int16_t *out, uint32_t nsamp) {
    uint32_t n = 0;
    while (n < nsamp) {
        uint32_t h = rd32(d);
        int ci = h & 15, shift = (h >> 16) & 15;
        float p2 = (int16_t)(h & 0xFFF0), p1 = (int16_t)((h >> 16) & 0xFFF0);
        out[n++] = (int16_t)p2;
        if (n < nsamp) out[n++] = (int16_t)p1;
        static const float XC1[4] = { 0.0f, 0.9375f, 1.796875f, 1.53125f };
        static const float XC2[4] = { 0.0f, 0.0f, -0.8125f, -0.859375f };
        for (int b = 4; b < 19 && n < nsamp; b++) {
            for (int hi = 1; hi >= 0 && n < nsamp; hi--) {
                int nib = hi ? d[b] >> 4 : d[b] & 15;
                if (nib > 7) nib -= 16;
                /* nib is signed (-8..7): left-shifting it is UB in C even
                   though every real target just sign-extends. Multiplying
                   by 2^12 first gives the identical bit pattern without the
                   UB; the right shift that follows stays on an already-
                   nonnegative-shifted value's implementation-defined (not
                   undefined) arithmetic shift, same as before. */
                float s = (float)((nib * 4096) >> shift) + p1*XC1[ci] + p2*XC2[ci];
                if (s > 32767.0f) s = 32767.0f; if (s < -32768.0f) s = -32768.0f;
                p2 = p1; p1 = s;
                out[n++] = (int16_t)s;
            }
        }
        d += 0x13;
    }
}

static void free_sweep(GinsuSweep *s) {
    free(s->samples); free(s->rpm_pos); free(s->grain);
    memset(s, 0, sizeof *s);
}

static int gin_load(const char *path, GinsuSweep *s) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *d = (unsigned char *)malloc((size_t)len);
    if (!d || fread(d, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(d); return 0; }
    fclose(f);
    if (len < 0x20 || memcmp(d, "Gnsu20", 6) != 0) { free(d); return 0; }
    memcpy(&s->rpm_min, d + 8, 4); memcpy(&s->rpm_max, d + 12, 4);
    s->n_rpm = (int)rd32(d + 0x10); s->n_grain = (int)rd32(d + 0x14);
    s->total_samples = rd32(d + 0x18); s->sample_rate = rd32(d + 0x1c);
    long data0 = 0x20 + 4L*(s->n_rpm + 1) + 4L*(s->n_grain + 1);
    long nfr = (long)((s->total_samples + 31) / 32);
    if (s->n_rpm < 2 || s->n_grain < 2 || s->total_samples < 4096 ||
        data0 + nfr*0x13 > len) { free(d); return 0; }
    s->rpm_pos = (uint32_t *)malloc(4u*(s->n_rpm + 1));
    s->grain   = (uint32_t *)malloc(4u*(s->n_grain + 1));
    s->samples = (int16_t *)malloc((size_t)s->total_samples * 2);
    if (!s->rpm_pos || !s->grain || !s->samples) { free_sweep(s); free(d); return 0; }
    for (int i = 0; i <= s->n_rpm; i++)   s->rpm_pos[i] = rd32(d + 0x20 + 4*i);
    for (int i = 0; i <= s->n_grain; i++) s->grain[i]   = rd32(d + 0x20 + 4*(s->n_rpm+1) + 4*i);
    xas_decode(d + data0, s->samples, s->total_samples);
    free(d);
    return 1;
}

/* rpm at a sample position, from the sweep's marker curve (works for the
 * descending decel curves too) */
static float gin_rpm_at(const GinsuSweep *s, float pos) {
    float step = (s->rpm_max - s->rpm_min) / (float)s->n_rpm;
    for (int i = 0; i < s->n_rpm; i++) {
        float a = (float)s->rpm_pos[i], b = (float)s->rpm_pos[i+1];
        if ((pos >= a && pos <= b) || (pos >= b && pos <= a)) {
            float t = (b != a) ? (pos - a) / (b - a) : 0.0f;
            return s->rpm_min + ((float)i + t) * step;
        }
    }
    return pos <= (float)s->rpm_pos[0] ? s->rpm_min : s->rpm_max;
}

/* sample position for an rpm (clamped to the sweep's range) */
static float gin_pos_at(const GinsuSweep *s, float rpm) {
    float t = (rpm - s->rpm_min) / (s->rpm_max - s->rpm_min);
    if (t < 0) t = 0; if (t > 1) t = 1;
    float fi = t * (float)s->n_rpm;
    int i = (int)fi; if (i >= s->n_rpm) i = s->n_rpm - 1;
    return (float)s->rpm_pos[i] + (fi - (float)i) *
           ((float)s->rpm_pos[i+1] - (float)s->rpm_pos[i]);
}

/* GinsuSynthData over the grain (engine cycle) table: SampleToCycle 0x466af0,
   CycleToSample, CyclePeriod 0x4669d0 (central differences, interpolated) */
static float gin_cyc(const GinsuSweep *s, double pos) {
    int n = s->n_grain;
    if (pos <= (double)s->grain[0]) return 0.0f;
    if (pos >= (double)s->grain[n]) return (float)n;
    int lo = 0, hi = n - 1;
    while (lo < hi) { int m = (lo + hi + 1) / 2; if ((double)s->grain[m] <= pos) lo = m; else hi = m - 1; }
    return (float)lo + (float)((pos - (double)s->grain[lo]) / (double)(s->grain[lo + 1] - s->grain[lo]));
}
static double gin_c2s(const GinsuSweep *s, float c) {
    int n = s->n_grain;
    if (c <= 0.0f) return (double)s->grain[0];
    if (c >= (float)n) return (double)s->grain[n];
    int j = (int)c;
    return (double)s->grain[j] + (double)(c - (float)j) * (double)(s->grain[j + 1] - s->grain[j]);
}
static float gin_period(const GinsuSweep *s, float c) {
    int n = s->n_grain; const uint32_t *g = s->grain;
    if (n < 2) return n == 1 ? (float)(g[1] - g[0]) : 1.0f;
    int j = (int)floorf(c);
    float a, b;
    if (j < 1) {
        if (j < 0) { c = 0.0f; j = 0; }
        a = (float)(g[1] - g[0]); b = (float)(g[2] - g[0]) * 0.5f;
    } else if (j < n - 1) {
        a = (float)(g[j + 1] - g[j - 1]) * 0.5f; b = (float)(g[j + 2] - g[j]) * 0.5f;
    } else {
        if (n <= j) c = (float)n;
        j = n - 1;
        a = (float)(g[n] - g[n - 2]) * 0.5f; b = (float)(g[n] - g[n - 1]);
    }
    float p = (b - a) * (c - (float)j) + a;
    return p > 1.0f ? p : 1.0f;
}
static float gin_smp(const GinsuSweep *s, long i) {
    if (i < 0) i = 0;
    if (i >= (long)s->total_samples) i = (long)s->total_samples - 1;
    return (float)s->samples[i] * (1.0f / 32768.0f);
}
static void gin_voice_init(const GinsuSweep *s, GinVoice *v) {   /* SetSynthData 0x467160 + StartSynthesis 0x4778c0 */
    memset(v, 0, sizeof *v);
    v->P = (int)lrintf((float)s->sample_rate * 0.011f);
    v->H = v->P;
    v->X = (int)lrintf((float)s->sample_rate * 0.0005f);
    if (v->P + v->X > 1000) v->P = 1000 - v->X;
    if (v->P < 8) v->P = 8;
    v->play = (long)s->grain[0];
    v->nominal = v->target = (float)s->grain[0];
    v->glide = 1;
}
/* HandlePacketRelease 0x466d30: the next packet */
static void gin_packet(const GinsuSweep *s, GinVoice *v) {
    int P = v->P, X = v->X;
    if (v->play < (long)s->grain[0] || v->play + P + X + 2 >= (long)s->total_samples)   /* (port: never off the data) */
        v->play = (long)llrint(gin_c2s(s, gin_cyc(s, v->nominal)));
    if (v->play + P + X + 2 >= (long)s->total_samples) v->play = (long)s->total_samples - P - X - 3;
    if (v->play < 0) v->play = 0;
    float cn = gin_cyc(s, v->nominal);
    float step = (v->target - v->nominal) / (float)(v->glide > 0 ? v->glide : 1);
    int jump = 0; float fr = 1.0f;
    if (v->hold < P) {
        float cp = gin_cyc(s, (double)v->play);
        float d = step / gin_period(s, cn) - (float)P / gin_period(s, cp);   /* nominal's drift from the playback, cycles a packet */
        float off = cn - cp, f4 = (float)v->hold / (float)P;
        float o5 = f4 * d + off, o6 = d + off;
        if (floorf(o5) == floorf(o6)) {          /* no whole cycle crossed: jump once far enough off */
            if (ceilf(fabsf(d)) < fabsf(o5)) { jump = o5 >= 0.0f ? (int)floorf(o5) : (int)ceilf(o5); fr = f4; }
        } else {                                  /* a whole cycle crossed in this packet: jump there */
            jump = o5 >= o6 ? (int)floorf(o5) : (int)ceilf(o5);
            fr = ((float)jump - off) / d;
        }
        if (!jump) fr = 1.0f;
    }
    int n1 = (int)lrintf((float)P * fr);
    if (n1 < 0) n1 = 0; if (n1 > P) n1 = P;
    int k = 0;
    for (; k < n1; k++) v->buf[k] = gin_smp(s, v->play + k);
    v->play += n1; v->hold -= n1; if (v->hold < 0) v->hold = 0;
    if (jump) {
        long np = (long)llrint(gin_c2s(s, gin_cyc(s, (double)v->play) + (float)jump));
        for (int x = 0; x < X; x++) {             /* the 0.5 ms linear crossfade */
            float t = (float)x / (float)X;
            v->buf[k++] = gin_smp(s, v->play + x) * (1.0f - t) + gin_smp(s, np + x) * t;
        }
        v->play = np + X; v->hold = v->H - X;
        int rest = P - k;
        for (int x = 0; x < rest; x++) v->buf[k++] = gin_smp(s, v->play + x);
        if (rest > 0) { v->play += rest; v->hold -= rest; }
    }
    v->n = k;
    v->nominal = (float)lrintf(v->nominal + step);
    if (v->glide > 1) v->glide--;
}
/* the voice's output: its packets read at `speed` recording samples per output sample */
static float gin_voice_read(const GinsuSweep *s, GinVoice *v, double speed) {
    for (int guard = 0; guard < 4; guard++) {
        long i = (long)floor(v->rd);
        if (i + 1 < v->n) {
            float a = i < 0 ? v->last : v->buf[i], b = v->buf[i + 1];
            float f = (float)(v->rd - (double)i);
            v->rd += speed;
            return a + (b - a) * f;
        }
        if (v->n > 0) { v->last = v->buf[v->n - 1]; v->rd -= (double)v->n; }
        gin_packet(s, v);
        if (v->n <= 1) break;
    }
    return 0.0f;
}

/* one Gnsu20 layer (an accel + a decel sweep) for one output sample. rr: the 60 Hz update's rpm
   on 0..1 (-1 between updates), placed on the slot's recorded range; hw: the voices' volumes
   (accel, decel), NULL = UG2's load crossfade. Each sweep's recording plays on at its own rate,
   in 11 ms packets; the rpm's place in it glides there in 6 packets (UpdateFrequency, 60 ms). */
static float g_gin_pmul = 1.0f;   /* xmix: the DMix pitch on the voices gin_layer is about to play (1 = none) */
static float gin_layer(Ginsu20State *g, float rr, float load, const float *hw) {
    float s_lo = g->slot_lo, s_hi = g->slot_hi;
    if (!(s_hi > s_lo)) { s_lo = g->accel_sweep.rpm_min; s_hi = g->accel_sweep.rpm_max; }
    int retarget = 0; float et = g->erpm_t;
    if (rr >= 0.0f) {
        et = s_lo + rr * (s_hi - s_lo);
        retarget = et != g->erpm_t;      /* a new rpm: UpdateFrequency(f, 60 ms) */
        if (retarget) { g->erpm_t = et; g->eglide = 6; if (g->erpm_g <= 0.0f) g->erpm_g = et; }
    }
    if (++g->epk >= 485) {               /* the same glide on the rpm itself, 11 ms packets */
        g->epk = 0;
        g->erpm_g += (g->erpm_t - g->erpm_g) / (float)g->eglide;
        if (g->eglide > 1) g->eglide--;
    }
    float erpm = g->erpm_g, wa, wd;
    if (hw) { wa = hw[0]; wd = hw[1]; }
    else {
        /* several decel recordings only cover high revs (Bronco_DCL 4629-5748): below its range
           the coast sound hands over to the accel sweep */
        float dmin = g->decel_sweep.rpm_min;
        float wdec = (erpm - 0.85f * dmin) / (0.15f * dmin);
        if (wdec < 0.0f) wdec = 0.0f; if (wdec > 1.0f) wdec = 1.0f;
        wa = load + (1.0f - load) * (1.0f - wdec);
        wd = (1.0f - load) * wdec;
    }
    float out = 0.0f;
    for (int a = 0; a < 2; a++) {
        GinsuSweep *sw = a ? &g->accel_sweep : &g->decel_sweep;
        GinVoice *v = &g->v[a];
        if (retarget) {
            float st = et < sw->rpm_min ? sw->rpm_min : et > sw->rpm_max ? sw->rpm_max : et;
            v->target = gin_pos_at(sw, st); v->glide = 6;
        }
        if (!a && wd < 1e-4f) continue;   /* decel silent: skip its work */
        float rate = (float)sw->sample_rate / 44100.0f;
        /* below the sweep the lowest cycles play lower (0x473e60:
           frequency = the data's minimum, pitch x rpm / minimum) */
        double speed = (double)rate * (erpm < sw->rpm_min && sw->rpm_min > 1.0f ? erpm / sw->rpm_min : 1.0f) * g_gin_pmul;
        out += gin_voice_read(sw, v, speed) * (a ? wa : wd);
    }
    return out;
}

/* F0: a Carbon car's 4-voice mix (NFSC). SFXCTL_HybridNGEngine (Dual +0x44, the engine collection
   EAXCar +0xe0: the en_ sweeps; 0x511eb0, slews 0.08 a tick) and SFXCTL_HybridMotor (Dual +0x40, the
   exhaust collection +0xd0, 0.2) turn the sound rpm rs (1000..10000),
   the throttle (0..100, SFXCTL_Engine's Average(4) +0x124) and the rpm's change per tick
   (Average(4) +0x8c) into each layer's accel / decel volumes (+0x38 / +0x3c, 0..32767, slewed
   7000 a tick) and its EE patch volume (+0x34). The Ginsu voices play them linearly (0x549480,
   x 127 / 32767 in the chase views). The engineaudio fields: addcar_hyb.h. */
static float hyb_clamp01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
static float hyb_step(float v, float t, float st) { float d = t - v; return v + (d > st ? st : d < -st ? -st : d); }
/* ns: 0x511eb0's smoothing off (the targets taken at once, mixes and volumes): with SFXCTL_Shifting idle
   (+0x34 == 0) while SFXCTL_AccelTrans +0x80 == 1 (the accel attack), else while Shifting is in state 2
   (up-shift engaging); car state +0x1c8 (not modelled, 0) would also force the second test */
static void hyb_tick(EngineSynthState *e, float rs, float thr, int ns) {
    const AcHyb *h = (const AcHyb *)e->hyb;
    if (!e->hn) { for (int k = 0; k < 4; k++) { e->hthr[k] = thr; e->hdr[k] = 0.0f; } e->hrs = rs; e->hn = 1; }
    for (int k = 0; k < 3; k++) { e->hthr[k] = e->hthr[k + 1]; e->hdr[k] = e->hdr[k + 1]; }
    e->hthr[3] = thr; e->hdr[3] = rs - e->hrs; e->hrs = rs;
    float T = 0.25f * (e->hthr[0] + e->hthr[1] + e->hthr[2] + e->hthr[3]);
    float X = hyb_clamp01(T / 35.0f);
    e->hT = T;
    float r = fabsf(0.25f * (e->hdr[0] + e->hdr[1] + e->hdr[2] + e->hdr[3]) + 10.0f);
    float pr = (rs < 1000.0f ? 0.0f : rs > 10000.0f ? 9000.0f : rs - 1000.0f) / 9000.0f;
    float emax = h->l[0].v.e8 > h->l[1].v.e8 ? h->l[0].v.e8 : h->l[1].v.e8;
    for (int L = 0; L < 2; L++) {
        const AcHybL *a = &h->l[L].v;
        /* +0xb4 (0x519680): both controllers start from EAXCar +0xd4's (the exhaust collection's) +0x120 */
        float p0 = h->l[1].v.f120, p = p0 + (emax - p0) * pr;
        e->hl[L].p = p;
        /* the rpm window (+0x40, 0x6a1ce0): 0 .. d8, up to 1 over d0 of it, down over c8 to c4 */
        float x0 = (float)a->d8, x3 = (float)a->c4, d = x3 - x0, x1 = x0 + d * a->d0, x2 = x3 - d * a->c8, c;
        if (p <= x0 || p >= x3) c = 0.0f;
        else if (p < x1) c = (p - x0) / (x1 - x0);
        else if (p <= x2) c = 1.0f;
        else c = (x3 - p) / (x3 - x2);
        float w33 = a->f100 > 0.0f ? hyb_clamp01(1.0f - (a->f100 - r) / a->f100) : 0.0f;
        float w34 = a->e0 > 0.0f ? hyb_clamp01(1.0f - (a->e0 - r) / a->e0) : 0.0f;
        float A0 = (a->f8 - a->e4) * w33 + a->e4, A2 = (a->f11c - a->f104) * w33 + a->f104;
        float B = (a->b4 - a->f118) * w34 + a->f118, C = (a->f10c - a->c0) * w34 + a->c0;
        float D = (a->f0 - a->f114) * w34 + a->f114;
        float g0 = c * B + (1.0f - c), g2 = c * C, g1 = c * D;
        g0 += (A0 - g0) * X; g1 += (A2 - g1) * X; g2 *= 1.0f - X;
        float st = L ? 0.2f : 0.08f;
        if (ns) { e->hl[L].bc = g0; e->hl[L].c0 = g1; e->hl[L].c4 = g2; }
        else {
            e->hl[L].bc = hyb_step(e->hl[L].bc, g0, st);
            e->hl[L].c0 = hyb_step(e->hl[L].c0, g1, st);
            e->hl[L].c4 = hyb_step(e->hl[L].c4, g2, st);
        }
        float t34 = (float)(int)((float)(int)((a->f110 - a->bc) * X + a->bc) * e->hl[L].bc);
        float sv = ns ? 1e9f : 7000.0f;
        e->hl[L].o34 = hyb_step(e->hl[L].o34, t34, sv);
        e->hl[L].o38 = hyb_step(e->hl[L].o38, (float)(int)(a->fc * e->hl[L].c0), sv);
        e->hl[L].o3c = hyb_step(e->hl[L].o3c, (float)(int)(a->d4 * e->hl[L].c4), sv);
        e->hl[L].o70 = hyb_step(e->hl[L].o70, (float)a->f110, 7000.0f);
    }
}

/* H5: an MW car's mix (MW speed.exe 1.3, SFXCTL_HybridMotor): UpdateParams 0x4C5900 puts the
   engine rpm (1000..10000) onto the engineaudio MinRPM..MaxRPM (m_GinsuScaledRPM, the rpm the
   Ginsu voices play: slot_lo / slot_hi); UpdateDualMixEng 0x4BD650 mixes by the torque (SFXCTL_Engine
   UpdateTorque 0x4B4080: Average(3) of the throttle x 100, Slope 0..35) and the physics rpm's
   change per tick (UpdateDeltaRPM 0x4B4CA0, Average(4), +10): accel = THRESHOLDMIX by the accel
   threshold; decel = THRESHOLDMIX_DECEL by the decel one, through DecelCrossfadeMix (SetupSFX
   0x4B4B60: (dmin,0) (dmin+dif x FADE_OUT,1) (dmax-dif x FADE_IN,1) (dmax,0) on the scaled rpm),
   its accel Ginsu Ginsu_ACL_Neg_S (the source's L - L); the mixes slew 0.2 a tick, the volumes
   (x GINSUAccelVol / GinsuDecelVol, AEMS x lerp(DECEL_AEMSVol, AEMSVol)) 7000. CARSFX_DualGinsuEng
   (SetGinsuParams) plays them >> 8 on 0..127 = /32767 here. hl[0]: bc AEMS, c0 accel, c4 decel
   mix; o34 / o38 / o3c the volumes; p the scaled rpm. */
static void mwhyb_tick(EngineSynthState *e, float rs, float thr) {
    const AcMwHybV *h = &((const AcMwHyb *)e->mwhyb)->v;
    if (!e->hn) { for (int k = 0; k < 4; k++) { e->hthr[k] = thr; e->hdr[k] = 0.0f; } e->hrs = rs; e->hn = 1; }
    e->hthr[0] = e->hthr[1]; e->hthr[1] = e->hthr[2]; e->hthr[2] = thr;
    for (int k = 0; k < 3; k++) e->hdr[k] = e->hdr[k + 1];
    e->hdr[3] = rs - e->hrs; e->hrs = rs;
    float T = (e->hthr[0] + e->hthr[1] + e->hthr[2]) / 3.0f;
    float X = hyb_clamp01(T / 35.0f);
    e->hT = T;
    float r = fabsf(0.25f * (e->hdr[0] + e->hdr[1] + e->hdr[2] + e->hdr[3]) + 10.0f);
    float pa = h->adt > 0.0f ? hyb_clamp01(1.0f - (h->adt - r) / h->adt) : 0.0f;
    float pd = h->ddt > 0.0f ? hyb_clamp01(1.0f - (h->ddt - r) / h->ddt) : 0.0f;
    float er = rs < 1000.0f ? 1000.0f : rs > 10000.0f ? 10000.0f : rs;
    float sr = (er - 1000.0f) / 9000.0f * (h->maxr - h->minr) + h->minr;
    e->hl[0].p = sr;
    int dif = (int)h->dmax - (int)h->dmin;
    float x1 = (float)h->dmin, x2 = (float)h->dmin + (float)dif * h->fout, x3 = (float)h->dmax - (float)dif * h->fin, x4 = (float)h->dmax, c;
    if (sr <= x1 || sr >= x4) c = 0.0f;
    else if (sr < x2) c = (sr - x1) / (x2 - x1);
    else if (sr <= x3) c = 1.0f;
    else c = (x4 - sr) / (x4 - x3);
    float aA = pa * (h->al - h->as) + h->as, aG = pa * (h->gl - h->gs) + h->gs;
    float dA = pd * (h->dal - h->das) + h->das, dG = pd * (h->dgl - h->dgs) + h->dgs;
    dA = (1.0f - c) + c * dA; dG = c * dG;
    float nA = (aA - dA) * X + dA, nD = (0.0f - dG) * X + dG, nG = (aG - h->negs) * X + h->negs;
    e->hl[0].bc = hyb_step(e->hl[0].bc, nA, 0.2f);
    e->hl[0].c0 = hyb_step(e->hl[0].c0, nG, 0.2f);
    e->hl[0].c4 = hyb_step(e->hl[0].c4, nD, 0.2f);
    int av = (int)(((float)h->aemsv - (float)h->daemsv) * X + (float)h->daemsv);
    e->hl[0].o34 = hyb_step(e->hl[0].o34, (float)(int)(e->hl[0].bc * (float)av), 7000.0f);
    e->hl[0].o38 = hyb_step(e->hl[0].o38, (float)(int)(e->hl[0].c0 * (float)h->gav), 7000.0f);
    e->hl[0].o3c = hyb_step(e->hl[0].o3c, (float)(int)(e->hl[0].c4 * (float)h->gdv), 7000.0f);
}

/* ---- an MW add-on car's sound controllers (MW speed.exe 1.3, the player's EAXCar) ----
   Run once per 60 Hz sound update in this order, as the game's SFXCTLs: SFXCTL_Physics (the rpm pct
   through the car's PhysicsRPM_Map spline, x 9000 + 1000; torque = throttle x 100 smoothed 100),
   SFXCTL_Shifting (the shiftpattern state machine: up disengage stages / engage / post-shift LFO,
   down disengage / rise / fall / reattach), SFXCTL_AccelTrans (attack and idle rev), SFXCTL_Engine
   (UpdateRPM / UpdateTorque Average(3) / UpdateVolume / distance filter / UpdateRedlining 0x4BC6A0),
   then SFXCTL_HybridMotor (UpdateDeltaRPM, the scaled rpm, UpdateDualMixEng 0x4BD650 with its
   USE_SMOOTHING off on SHFT_UP_ENGAGING / accel attack, the Ginsu cutoff, UpdateVolumeRedlining).
   The timers are cInterpLine (EAXSndUtil: Length ms / 1000, LINEAR or EQ_PWR_SQ). Data: addcar_mwctl.h. */
#include "addcar_mwctl.h"
typedef struct { float cur, st, fin, len, el; int eq, done; } MwLine;
typedef struct { float v[4]; int n; } MwAvg;
enum { SH_NONE, SH_UP_DIS, SH_UP_ENG, SH_UP_LFO, SH_DN_DIS, SH_DN_RISE, SH_DN_FALL, SH_DN_REATTACH };
enum { AT_NONE, AT_ATTACK, AT_IDLE_REV, AT_IDLE_ENG, AT_INT };
typedef struct {
    const AcMwCtl *d; const AcMwShift *sp; int lvl, on;
    float time;                                   /* SndBase::m_fRunningTime */
    int gear, lgear, acc, aacc, aoacc; float thr, othr, ptrq, prpm;              /* SFXCTL_Physics */
    int sst, schg, stage, lfo; float tcur, rpmoff, pts[7][2];             /* SFXCTL_Shifting */
    MwLine srpm, strq, svol, lrpm, lvol; int lra, lrf, lva, lvf;
    int ast; float tlast; MwLine arpm, avol, atrq;                         /* SFXCTL_AccelTrans */
    float erpm, eprev, etrq; MwAvg trq; int clutch;                        /* SFXCTL_Engine */
    unsigned short agr, agv, agt; float rlfo, vlfo, tlfo;
    MwLine comp[2]; int cst, pcomp; float evol, dfl;
    int red, bnc; MwLine rfe, rfs;
    float hprev; MwAvg dlt; float tsteady; int steady;                     /* SFXCTL_HybridMotor */
    float lpf, redv;
} MwCtl;
static MwCtl g_mwc;
static const AcMwCtl *mw_ctl_of(const char *name) {
    for (size_t k = 0; k < sizeof k_mwctl / sizeof *k_mwctl; k++) if (!strcmp(k_mwctl[k].name, name)) return &k_mwctl[k];
    for (size_t k = 0; k < sizeof k_cbctl / sizeof *k_cbctl; k++) if (!strcmp(k_cbctl[k].name, name)) return &k_cbctl[k];
    return NULL;
}
static int mw_is_mw(const AcMwCtl *d) { return d && d >= k_mwctl && d < k_mwctl + sizeof k_mwctl / sizeof *k_mwctl; }
int audio_mw_tranny(const char *carname) { const AcMwCtl *c = carname ? mw_ctl_of(carname) : NULL; return c && c->tranny; }
int audio_mw_shifting(void) { return mw_is_mw(g_mwc.d) && g_mwc.sst != SH_NONE; }
/* g_nArrayCosTable[513]: filled once (mw_ctl_init, before any controller runs) with the same expression, so the
   controllers' curves read a table instead of two cosf calls per lookup */
static int g_mw_cos[513], g_mw_cos_ok;
static void mw_cos_init(void) {
    if (g_mw_cos_ok) return;
    for (int i = 0; i <= 512; i++) g_mw_cos[i] = (int)(32767.0f * cosf((float)i * 3.14159265f / 1024.0f) + 0.5f);
    g_mw_cos_ok = 1;
}
#ifdef OPENUG2_SIM_PRE_H
static int g_mwab = -1; static volatile long g_mwab_n, g_mwab_bad;   /* sim A/B: each lookup checked against cosf */
static long g_mwab_ln, g_mwab_lbad;                                 /* and audio_mw_ai's name cache against the scan */
const char *audio_ab_report(void) {
    static char b[192];
    snprintf(b, sizeof b, "cos table: %ld lookups checked, %ld differ; controller name cache: %ld hits checked, %ld differ",
             (long)g_mwab_n, (long)g_mwab_bad, g_mwab_ln, g_mwab_lbad);
    return b;
}
#endif
static int mw_cos(int i) {
    if (!g_mw_cos_ok) mw_cos_init();
#ifdef OPENUG2_SIM_PRE_H
    if (g_mwab < 0) g_mwab = getenv("OPENUG2_SND_AB") != NULL;
    if (g_mwab) { g_mwab_n++; if ((int)(32767.0f * cosf((float)i * 3.14159265f / 1024.0f) + 0.5f) != g_mw_cos[i]) g_mwab_bad++; }
#endif
    return g_mw_cos[i];
}
/* NFSMixShape::GetCurveOutput SHAPE_UP_EQPWR_SQ (Q15 out): DWN_EQPWR_SQ(0x7fff - x) */
static int mw_up_eqpwr_sq(int x) {
    x = 0x7fff - (x < 0 ? 0 : x > 0x7fff ? 0x7fff : x);
    int ix = x >> 6, rem = ((x & 0x1f) << 9) | 0x3ff, m = mw_cos(ix), df = ((mw_cos(ix + 1) - m) * rem) >> 15;
    if (m) m += df;
    return (m * m) >> 15;
}
/* SHAPE_DWN_ONE_MIN_EQPWR_SQ in dB then back to Q15 (SFXCTL_Engine::UpdateFilterFX): the square of the
   1 - cos curve; done on Q15 here (the dB round trip only rounds) */
static int mw_dwn_omeq_sq(int x) {
    x = x < 0 ? 0 : x > 0x7fff ? 0x7fff : x;
    int ix = 0x1ff - (x >> 6), o = 0x7fff - mw_cos(ix), df = mw_cos(ix) - mw_cos(ix + 1), rem = ((x & 0x1f) << 9) | 0x3ff;
    o += (df * rem) >> 15;
    return (o * o) >> 15;
}
static void ml_init(MwLine *l, float s, float f, int ms, int eq) {
    l->len = (float)ms / 1000.0f; if (l->len <= 0.0f) l->len = 0.01f;
    l->fin = f; l->st = s; l->eq = eq; l->done = 0; l->cur = s; l->el = 0.0f;
}
static void ml_upd(MwLine *l, float dt) {
    if (l->done) return;
    l->el += dt;
    if (l->el > l->len) { l->done = 1; l->cur = l->fin; return; }
    if (l->eq) {
        int dl = (int)(l->el * 32767.0f / l->len); dl = dl < 0 ? 0 : dl > 0x7fff ? 0x7fff : dl;
        l->cur = (l->fin - l->st) * ((float)mw_up_eqpwr_sq(dl) / 32767.0f) + l->st;
    } else l->cur = (l->fin - l->st) * (l->el / l->len) + l->st;
}
static void ml_updf(MwLine *l, float dt, float f) { l->fin = f; ml_upd(l, dt); if (l->done) l->cur = f; }
static void ma_flush(MwAvg *a, float v, int n) { a->n = n; for (int i = 0; i < n; i++) a->v[i] = v; }
static void ma_rec(MwAvg *a, float v) { for (int i = 0; i + 1 < a->n; i++) a->v[i] = a->v[i + 1]; a->v[a->n - 1] = v; }
static float ma_val(const MwAvg *a) { float s = 0.0f; for (int i = 0; i < a->n; i++) s += a->v[i]; return a->n ? s / (float)a->n : 0.0f; }
static float mw_cl(float v) { return v < 1000.0f ? 1000.0f : v > 10000.0f ? 10000.0f : v; }
/* Table.cpp Graph::GetValue on the 7 points */
static float mw_graph(const MwCtl *c, float x) {
    if (x <= c->pts[0][0]) return c->pts[0][1];
    if (x >= c->pts[6][0]) return c->pts[6][1];
    for (int i = 0; i < 6; i++)
        if (x >= c->pts[i][0] && x < c->pts[i + 1][0]) {
            float dy = c->pts[i + 1][1] - c->pts[i][1], dx = c->pts[i + 1][0] - c->pts[i][0];
            return fabsf(dx) > 1e-6f ? (x - c->pts[i][0]) / dx * dy + c->pts[i][1] : dy * 0.5f + c->pts[i][1];
        }
    return c->pts[0][1];
}
/* FillGraphFromSpline: UBezierLite::Evaluate (the Bezier of the Matrix4's rows) at n / 6, x Time, y RPM */
static void mw_fill(MwCtl *c, const float cp[4][2], float xs, float ys) {
    for (int n = 0; n < 7; n++) {
        float t = (float)n / 6.0f, u = 1.0f - t, b0 = u * u * u, b1 = 3.0f * t * u * u, b2 = 3.0f * t * t * u, b3 = t * t * t;
        c->pts[n][0] = (b0 * cp[0][0] + b1 * cp[1][0] + b2 * cp[2][0] + b3 * cp[3][0]) * xs;
        c->pts[n][1] = (b0 * cp[0][1] + b1 * cp[1][1] + b2 * cp[2][1] + b3 * cp[3][1]) * ys;
    }
}
static void mw_eng_set(MwCtl *c, float r) { c->eprev = c->erpm; c->erpm = r; }   /* SFXCTL_Engine::SetEngRPM */
static void mw_cleanup(MwCtl *c) {   /* CleanUpShiftFX + PostShiftFX_End */
    c->lfo = 0; c->lra = c->lrf = c->lva = c->lvf = 0;
    c->sst = SH_NONE; c->schg = SH_NONE;
}
static void mw_ctl_init(MwCtl *c, const AcMwCtl *d, int lvl) {
    mw_cos_init();
    memset(c, 0, sizeof *c);
    c->d = d;
    if (!c->d) return;
    c->lvl = lvl < 0 ? 0 : lvl > 3 ? 3 : lvl; c->sp = &c->d->sh[c->lvl];
    c->gear = c->lgear = 1;
    c->srpm.done = c->strq.done = c->svol.done = c->lrpm.done = c->lvol.done = 1;
    c->arpm.done = c->avol.done = c->atrq.done = 1;
    ma_flush(&c->trq, 0.0f, 3); ma_flush(&c->dlt, 0.0f, 4);
    c->agr = c->agv = c->agt = 0;
    c->pcomp = 1; c->cst = 2;            /* bPlayCompression starts true (the constructor) */
    ml_init(&c->rfe, 1.0f, 1.0f, 0, 0); c->rfe.done = 1;
    ml_init(&c->rfs, 0.0f, 0.0f, 0, 0); c->rfs.done = 1;
    c->dfl = 24000.0f; c->lpf = 24000.0f; c->evol = 32767.0f;
}
static void mw_ctl_reset(const char *carname, int lvl) { mw_ctl_init(&g_mwc, carname ? mw_ctl_of(carname) : NULL, lvl); }
static void mw_post_init(MwCtl *c) {   /* PostShiftFX_Init */
    const AcMwShift *s = c->sp;
    if (c->gear >= 7) return;
    float sc = c->gear == 3 ? 0.85f : c->gear == 4 ? 0.7f : c->gear == 5 ? 0.55f : c->gear == 6 ? 0.3f : 1.0f;
    c->lfo = 1;
    ml_init(&c->lrpm, (float)s->lfo_rpm_amp * sc, 0.0f, s->lfo_rpm_decay, 0);
    ml_init(&c->lvol, (float)s->lfo_vol_amp, 0.0f, s->lfo_vol_decay, 0);
}
static void mw_post_upd(MwCtl *c, float t) {   /* PostShiftFX_Update */
    if (!c->lfo) return;
    ml_upd(&c->lrpm, t); ml_upd(&c->lvol, t);
    if (c->lrpm.done) { mw_cleanup(c); return; }
    c->lra = (int)c->lrpm.cur; c->lrf = c->sp->lfo_rpm_freq;
    c->lva = (int)c->lvol.cur; c->lvf = c->sp->lfo_vol_freq;
}
static void mw_shifting(MwCtl *c, float t) {
    const AcMwShift *s = c->sp;
    if (c->gear > c->lgear) {          /* BeginUpShift */
        mw_cleanup(c);
        if (!(3000.0f > c->prpm)) {
            c->sst = c->schg = SH_UP_DIS;
            float at = c->eprev; mw_eng_set(c, at);
            mw_fill(c, s->dcurve[0], (float)s->dis[0].time, (float)s->dis[0].rpm);
            c->stage = 0; c->tcur = 0.0f; c->rpmoff = (float)(unsigned short)(int)at;
            ml_init(&c->srpm, at, at, 0, 0); ml_init(&c->svol, 0.0f, 0.0f, 1, 0); ml_init(&c->strq, c->ptrq, 0.0f, 100, 0);
        }
    } else if (c->gear < c->lgear && c->gear != 1) {   /* BeginDownShift */
        mw_cleanup(c);
        c->sst = c->schg = SH_DN_DIS;
        float at = c->eprev; mw_eng_set(c, at);
        ml_init(&c->strq, c->ptrq, 0.0f, 50, 0);
        ml_init(&c->srpm, at, mw_cl(at - (float)s->dn_dis_rpm), s->dn_dis_t, 0);
        ml_init(&c->svol, 0.0f, 0.0f, 1, 0);
    }
    /* UpdateGearShiftState */
    c->schg = SH_NONE;
    if (c->sst == SH_NONE) return;
    switch (c->sst) {   /* UpdateRPM / UpdateTorque */
    case SH_UP_DIS: case SH_UP_ENG: case SH_DN_DIS: case SH_DN_RISE: case SH_DN_FALL: ml_upd(&c->srpm, t); break;
    default: ml_updf(&c->srpm, t, c->prpm); break;
    }
    switch (c->sst) {
    case SH_UP_DIS: case SH_DN_DIS: case SH_DN_RISE: case SH_DN_FALL: ml_upd(&c->strq, t); break;
    default: ml_updf(&c->strq, t, c->ptrq); break;
    }
    ml_upd(&c->svol, t);
    mw_post_upd(c, t);
    c->tcur += t * 1000.0f;
    float low;
    switch (c->sst) {
    case SH_UP_DIS:
        if (c->tcur > c->pts[6][0]) {
            if (++c->stage < s->ndis) {
                mw_fill(c, s->dcurve[c->stage], (float)s->dis[c->stage].time, (float)s->dis[c->stage].rpm);
                c->tcur = t * 1000.0f;
                c->rpmoff = (float)(unsigned short)(int)c->srpm.cur;
                float r = mw_cl(c->rpmoff + mw_graph(c, c->tcur)); ml_init(&c->srpm, r, r, 0, 0);
                break;
            }
            c->sst = c->schg = SH_UP_ENG;
            mw_fill(c, s->ecurve, (float)s->eng.time, (float)s->eng.rpm);
            c->tcur = 0.0f; c->rpmoff = (float)(unsigned short)(int)c->prpm;
            float r = mw_cl(c->rpmoff + mw_graph(c, c->tcur)); ml_init(&c->srpm, r, r, 0, 0);
            ml_init(&c->strq, c->ptrq, c->ptrq, 0, 0);   /* UP_SHIFTING_TRQ_ATTACH_INITIAL_PERCENT 1.0, 0 ms */
            ml_init(&c->svol, s->atk_vol, 0.0f, s->atk_t, 0);
            mw_post_init(c); mw_post_upd(c, t);
            return;
        } else { float r = mw_cl(c->rpmoff + mw_graph(c, c->tcur)); ml_init(&c->srpm, r, r, 0, 0); }
        break;
    case SH_UP_ENG:
        if (c->tcur > c->pts[6][0]) { c->sst = c->schg = SH_UP_LFO; return; }
        c->rpmoff = (float)(unsigned short)(int)c->prpm;
        { float r = mw_cl(c->rpmoff + mw_graph(c, c->tcur)); ml_init(&c->srpm, r, r, 0, 0); }
        break;
    case SH_UP_LFO:
        if ((!c->lrpm.done || !c->lvol.done) && c->lfo) return;
        mw_cleanup(c);
        break;
    case SH_DN_DIS:
        if (c->srpm.done) {
            c->sst = c->schg = SH_DN_RISE;
            int len = s->dn_rise_t; if (c->gear < 3) len = (int)((float)len * 0.7f);
            low = c->erpm < 1500.0f ? 0.0f : 1.0f;
            ml_init(&c->srpm, c->erpm, mw_cl(c->prpm + (float)s->dn_rise_rpm * low), len, 1);
            ml_init(&c->strq, c->etrq, 100.0f * low, 215, 0);   /* DOWN_SHIFTING_REV_PERCENT / _RAMP_TIME */
        }
        break;
    case SH_DN_RISE:
        if (c->srpm.done) {
            c->sst = c->schg = SH_DN_FALL;
            int len = s->dn_fall_t; if (c->gear < 3 && c->lvl <= 1) len = (int)((float)len * 0.7f);
            low = c->erpm < 1500.0f ? 0.0f : 1.0f;
            ml_init(&c->srpm, c->erpm, c->erpm - (float)s->dn_fall_rpm * low, len, 0);
            ml_init(&c->strq, 100.0f * low, 0.0f, 215, 0);
        }
        break;
    case SH_DN_FALL:
        if (c->srpm.done) {
            c->sst = c->schg = SH_DN_REATTACH;
            float a = fabsf((c->erpm - c->prpm) * s->dn_reattach); a = a < 0.0f ? 0.0f : a > 800.0f ? 800.0f : a;
            ml_init(&c->srpm, c->erpm, c->prpm, (int)a, 1);
            ml_init(&c->strq, 0.0f, c->ptrq, 60, 0);
        }
        break;
    case SH_DN_REATTACH:
        if (c->srpm.done) mw_cleanup(c);
        break;
    }
}
static void mw_accel(MwCtl *c, float t, float mph) {   /* SFXCTL_AccelTrans::UpdateParams, the player's */
    const AcMwAccel *a = &c->d->acc;
    c->aoacc = c->aacc; c->aacc = c->acc;
    if (c->aacc && !c->aoacc) {
        int dthr = !(30.0f > c->thr - c->othr);   /* AccelAttackThrottleSensitivity */
        if (!(mph > 15.0f) && dthr && c->ast == AT_NONE && c->sst == SH_NONE && c->gear == 2 && !(c->prpm > 1500.0f)) {
            c->ast = AT_IDLE_REV; c->tlast = c->time;   /* BeginAccelTrans_Idle */
            ml_init(&c->arpm, c->prpm, c->prpm + (float)a->peak_rpm, a->peak_t, 0);
            ml_init(&c->avol, 0.0f, a->peak_vol, a->peak_t, 0);
            ml_init(&c->atrq, c->ptrq, c->ptrq, 10, 0);
        } else if (dthr && c->ast == AT_NONE && c->sst == SH_NONE && !(c->prpm < 3000.0f) &&
                   !(c->time - c->tlast < 2.0f) && !(c->gear < 3)) {
            ml_init(&c->arpm, c->prpm + 1000.0f, c->prpm, 500, 1);   /* BeginAccelTrans: AccelAttack_PEAK_RPM / _T */
            c->ast = AT_ATTACK;
            ml_init(&c->avol, 0.8f, 0.0f, 200, 0);                   /* AccelAttack_PEAK_VOL / _T */
            ml_init(&c->atrq, 100.0f, 100.0f, 10, 0);
            c->tlast = c->time;
        }
    }
    /* UpdateState */
    ml_upd(&c->avol, t);
    if (c->ast == AT_IDLE_REV) ml_upd(&c->arpm, t);
    else if (c->ast != AT_NONE) ml_updf(&c->arpm, t, c->prpm);
    if (c->ast != AT_NONE) {
        ml_updf(&c->atrq, t, c->ptrq);
        if (c->atrq.done) ml_init(&c->atrq, c->ptrq, c->ptrq, 0, 0);
        if (!c->acc && c->ast != AT_INT) {
            ml_init(&c->arpm, c->erpm, c->prpm, a->int_t, 1);
            c->ast = AT_INT;
            ml_init(&c->avol, c->avol.cur, 0.0f, a->int_t, 0);
        }
        if (c->ast == AT_IDLE_REV) {
            if (c->arpm.done) {
                c->ast = AT_IDLE_ENG;
                ml_init(&c->arpm, c->arpm.cur, c->prpm, a->resume_t, 0);
                ml_init(&c->avol, c->avol.cur, 0.0f, a->resume_t, 0);
            }
        } else if (c->arpm.done) c->ast = AT_NONE;
    }
}
static float mw_lfo(unsigned short *ag, int amp, int frq, float t) {   /* UpdateEngineLFO_FX, bSin of a 16-bit angle */
    frq = frq < 1 ? 1 : frq > 10000 ? 10000 : frq;
    *ag = (unsigned short)((unsigned short)(*ag + (int)(t / ((float)frq / 1000.0f) * 65535.0f)) % 0xffff);
    return (float)amp * sinf((float)*ag * 6.2831853f / 65536.0f);
}
static void mw_engine(MwCtl *c, float t, int top, float dist) {   /* SFXCTL_Engine::UpdateParams */
    c->clutch = c->ast == AT_NONE && !(c->erpm > 2500.0f);   /* ShouldTurnOnClutch: CLUTCH_MODEL_RPM_THRESHOLD */
    if (c->sst != SH_NONE) {
        if (c->lra) c->rlfo = mw_lfo(&c->agr, c->lra, c->lrf, t);
        if (c->lva) c->vlfo = mw_lfo(&c->agv, c->lva, c->lvf, t);
    } else { c->vlfo = c->rlfo = c->tlfo = 0.0f; c->agr = c->agv = c->agt = 16535; }
    /* UpdateCompression: two EQ_PWR_SQ stages 0 -> d -> 0, d 25..125 rpm, 25..125 ms each */
    if (c->cst < 2) {
        ml_upd(&c->comp[c->cst], t);
        if (c->comp[c->cst].done && c->cst == 0) c->cst = 1;
        else if (c->comp[c->cst].done) c->cst = 2;
    }
    if (c->pcomp) {
        int dur = rand() % 100 + 25; float dr = (float)(rand() % 100) + 25.0f;
        ml_init(&c->comp[0], 0.0f, dr, dur, 1); ml_init(&c->comp[1], dr, 0.0f, dur, 1);
        c->cst = 0; c->pcomp = 0;
    }
    float cmp = c->cst < 2 ? c->comp[c->cst].cur : 0.0f;
    /* UpdateRPM */
    float cur = c->sst != SH_NONE ? c->srpm.cur : c->ast != AT_NONE ? c->arpm.cur : c->prpm;
    if (c->clutch && c->sst == SH_NONE)   /* smooth(EngRPM, PhysRPM, 999, CLUTCH_MODEL_RPM_DELTA 60) */
        cur = c->prpm > c->erpm + 999.0f ? c->erpm + 999.0f : c->prpm < c->erpm - 60.0f ? c->erpm - 60.0f : c->prpm;
    mw_eng_set(c, cur + c->rlfo + cmp + c->rlfo);   /* RPM_LFO goes in twice, as the game's */
    /* UpdateTorque */
    if (c->sst != SH_NONE) ma_flush(&c->trq, c->strq.cur, 3);
    else if (c->ast != AT_NONE) ma_flush(&c->trq, c->atrq.cur, 3);
    else ma_rec(&c->trq, c->ptrq);
    c->etrq = ma_val(&c->trq) + c->tlfo;
    /* UpdateVolume */
    int ev = 0x7fff;
    if (c->sst != SH_NONE) ev += (int)((float)ev * c->svol.cur);
    c->evol = (float)(ev + (int)c->vlfo);
    /* UpdateFilterFX: CamMaxFilterDist 88 / 2, LP_CUTOFF_FREQ_AT_MAX_DIST 725 */
    float f = (dist - 6.5f) / 44.0f; f = f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
    int q = mw_dwn_omeq_sq((int)(f * 32766.0f));
    int df = (int)((float)q * 0.7103183f + 725.0f); c->dfl = (float)(df < 0 ? 0 : df > 0x7fff ? 0x7fff : df);
    /* UpdateRedlining (PC 0x4BC6A0: on only out of top gear) */
    if (!c->red) {
        if (c->sst == SH_NONE && c->gear != top && c->erpm > 9800.0f) {
            c->red = 1;
            float g = ((float)c->gear - 1.0f) / 4.0f; g = (g < 0.0f ? 0.0f : g > 1.0f ? 1.0f : g) * 4.0f + 1.0f;   /* RedLineDelayPerGear */
            ml_init(&c->rfe, c->rfe.cur, 0.15f, (int)(450.0f * c->rfe.cur * g), 0);
            ml_init(&c->rfs, c->rfs.cur, 0.85f, (int)(120.0f * (1.0f - c->rfs.cur) * g), 0);
        }
    } else if (c->erpm < 9800.0f || c->sst != SH_NONE) {
        c->red = 0;
        ml_init(&c->rfe, c->rfe.cur, 1.0f, (int)(50.0f * (1.0f - c->rfe.cur)), 0);
        ml_init(&c->rfs, c->rfs.cur, 0.0f, (int)(50.0f * c->rfs.cur), 0);
    }
    ml_upd(&c->rfe, t); ml_upd(&c->rfs, t);
}
static void mw_hybrid(EngineSynthState *e, MwCtl *c, float mph) {   /* SFXCTL_HybridMotor::UpdateParams */
    const AcMwHybV *h = &((const AcMwHyb *)e->mwhyb)->v;
    float phd = c->prpm - c->hprev, aud = c->erpm - c->eprev;   /* UpdateDeltaRPM */
    c->hprev = c->prpm;
    if (c->ast != AT_NONE) ma_flush(&c->dlt, c->ast == AT_ATTACK ? phd : aud, 4);
    else if (c->sst != SH_NONE) {
        if (c->sst == SH_DN_RISE) ma_flush(&c->dlt, aud, 4);
        else if (c->schg == SH_UP_ENG) ma_flush(&c->dlt, fabsf(phd), 4);
        else if (c->sst == SH_UP_ENG || c->sst == SH_UP_LFO) ma_rec(&c->dlt, fabsf(aud));
        else ma_rec(&c->dlt, aud);
    } else ma_rec(&c->dlt, phd);
    float dr = ma_val(&c->dlt);
    float er = mw_cl(c->erpm);
    float sr = (er - 1000.0f) / 9000.0f * (h->maxr - h->minr) + h->minr;   /* m_GinsuScaledRPM */
    e->hl[0].p = sr;
    /* UpdateDualMixEng */
    float X = hyb_clamp01(c->etrq / 35.0f);
    e->hT = c->etrq;
    int sm = !(c->sst == SH_UP_ENG) && !(c->sst == SH_NONE && c->ast == AT_ATTACK);
    float r = fabsf(dr + 10.0f);
    float pa = h->adt > 0.0f ? hyb_clamp01(1.0f - (h->adt - r) / h->adt) : 0.0f;
    float pd = h->ddt > 0.0f ? hyb_clamp01(1.0f - (h->ddt - r) / h->ddt) : 0.0f;
    int dif = (int)h->dmax - (int)h->dmin;
    float x1 = (float)h->dmin, x2 = (float)h->dmin + (float)dif * h->fout, x3 = (float)h->dmax - (float)dif * h->fin, x4 = (float)h->dmax, cf;
    if (sr <= x1 || sr >= x4) cf = 0.0f;
    else if (sr < x2) cf = (sr - x1) / (x2 - x1);
    else if (sr <= x3) cf = 1.0f;
    else cf = (x4 - sr) / (x4 - x3);
    float aA = pa * (h->al - h->as) + h->as, aG = pa * (h->gl - h->gs) + h->gs;
    float dA = pd * (h->dal - h->das) + h->das, dG = pd * (h->dgl - h->dgs) + h->dgs;
    dA = (1.0f - cf) + cf * dA; dG = cf * dG;
    float nA = (aA - dA) * X + dA, nD = (0.0f - dG) * X + dG, nG = (aG - h->negs) * X + h->negs;
    float dcut = (float)h->lpf < c->dfl ? (float)h->lpf : c->dfl;
    float ncut = (float)(int)((25000.0f - dcut) * X + dcut);
    if (sm) {
        e->hl[0].bc = hyb_step(e->hl[0].bc, nA, 0.2f);
        e->hl[0].c0 = hyb_step(e->hl[0].c0, nG, 0.2f);
        e->hl[0].c4 = hyb_step(e->hl[0].c4, nD, 0.2f);
        e->hl[0].o70 = hyb_step(e->hl[0].o70, ncut, 6000.0f);   /* m_EngineMix.Cutoff, LPFSmoothing */
    } else { e->hl[0].bc = nA; e->hl[0].c0 = nG; e->hl[0].c4 = nD; e->hl[0].o70 = ncut; }
    c->lpf = e->hl[0].o70 < c->dfl ? e->hl[0].o70 : c->dfl;   /* m_GinsuLPFVal */
    float vf = c->evol / 32767.0f;   /* EngineCtlVolFactor */
    int av = (int)(((float)h->aemsv - (float)h->daemsv) * X + (float)h->daemsv);
    float vA = (float)(int)(e->hl[0].bc * (float)av * vf);
    float vG = (float)(int)(e->hl[0].c0 * (float)h->gav * vf);
    float vD = (float)(int)(e->hl[0].c4 * (float)h->gdv * vf);
    if (sm) {
        e->hl[0].o34 = hyb_step(e->hl[0].o34, vA, 7000.0f);
        e->hl[0].o38 = hyb_step(e->hl[0].o38, vG, 7000.0f);
        e->hl[0].o3c = hyb_step(e->hl[0].o3c, vD, 7000.0f);
    } else { e->hl[0].o34 = vA; e->hl[0].o38 = vG; e->hl[0].o3c = vD; }
    c->redv = (float)(int)((float)h->aemsv * vf);
    /* UpdateVolumeRedlining: on the stored volumes */
    c->redv = (float)(int)(c->redv * c->rfs.cur);
    e->hl[0].o34 = (float)(int)(e->hl[0].o34 * c->rfe.cur);
    e->hl[0].o38 = (float)(int)(e->hl[0].o38 * c->rfe.cur);
    e->hl[0].o3c = (float)(int)(e->hl[0].o3c * c->rfe.cur);
    /* UpdateMixerOutputs: steady cruising replays the compression every 60..209 updates after 3 s */
    int on = 0;
    if (mph > 30.0f && fabsf(dr) < 30.0f) on = c->time > c->tsteady + 3.0f; else c->tsteady = c->time;
    if (on) { if (c->steady == 0) { c->steady = rand() % 150 + 60; c->pcomp = 1; } c->steady--; }
    else c->tsteady = c->time;
}
/* one 60 Hz sound update of the chain; pct = the engine rpm on IDLE..RED_LINE (0..1), thr 0..100 */
static void mw_ctl_tick(EngineSynthState *e, float pct, float thr, int gear, int top, float mph, float dist) {
    MwCtl *c = &g_mwc;
    const float t = 735.0f / 44100.0f;
    c->time += t;
    if (!c->on) {   /* InitSFX: the engine starts at the physics rpm */
        c->on = 1; c->gear = c->lgear = gear;
        memset(e->hl, 0, sizeof e->hl);
    }
    /* SFXCTL_Physics::UpdateParams */
    c->lgear = c->gear; c->gear = gear;
    c->othr = c->thr; c->thr = thr;
    if (c->thr > 30.0f) c->acc = 1; else c->acc = 0;
    c->ptrq = c->thr > c->ptrq + 100.0f ? c->ptrq + 100.0f : c->thr < c->ptrq - 100.0f ? c->ptrq - 100.0f : c->thr;
    pct = hyb_clamp01(pct);
    {   const float *m = c->d->map; float u = 1.0f - pct;   /* GetValueFromSpline: the rows' y */
        float rm = u * u * u * m[0] + 3.0f * pct * u * u * m[1] + 3.0f * pct * pct * u * m[2] + pct * pct * pct * m[3];
        c->prpm = rm * 9000.0f + 1000.0f;
    }
    if (c->on == 1) { c->on = 2; c->erpm = c->eprev = c->hprev = c->prpm; }
    mw_shifting(c, t);
    mw_accel(c, t, mph);
    mw_engine(c, t, top, dist);
    mw_hybrid(e, c, mph);
#ifdef OPENUG2_SIM_PRE_H
    {   static int n, lsst = -1, last = -1;   /* test aid: the chain's values, 4 a second and on each state change */
        if (++n >= 15 || c->sst != lsst || c->ast != last) {
            n = 0; lsst = c->sst; last = c->ast;
            printf("[mwctl] t %.2f pct %.3f phys %.0f eng %.0f trq %.1f gear %d/%d sh %d st %d at %d vol %.0f red %d fe %.3f fs %.3f "
                   "mix %.2f/%.2f/%.2f v %.0f/%.0f/%.0f lpf %.0f dfl %.0f dist %.1f redv %.0f lfo %.0f\n",
                   (double)c->time, (double)pct, (double)c->prpm, (double)c->erpm, (double)c->etrq, c->gear, top, c->sst, c->stage,
                   c->ast, (double)c->evol, c->red, (double)c->rfe.cur, (double)c->rfs.cur, (double)e->hl[0].bc, (double)e->hl[0].c0,
                   (double)e->hl[0].c4, (double)e->hl[0].o34, (double)e->hl[0].o38, (double)e->hl[0].o3c, (double)c->lpf,
                   (double)c->dfl, (double)dist, (double)c->redv, (double)c->rlfo);
        }
    }
#endif
}

/* a Carbon car's chain for its states (NFSC SFXCTL_Shifting 0x518940 / AccelTrans 0x519470: MW's machines,
   the car's own Carbon shiftpattern / exhaust-engineaudio acceltrans, k_cbctl); its mix stays hyb_tick's */
static void cb_ctl_tick(float pct, float thr, int gear, int top, float mph) {
    MwCtl *c = &g_mwc;
    const float t = 735.0f / 44100.0f;
    c->time += t;
    if (!c->on) { c->on = 1; c->gear = c->lgear = gear; }
    c->lgear = c->gear; c->gear = gear;
    c->othr = c->thr; c->thr = thr;
    c->acc = c->thr > 30.0f;
    c->ptrq = c->thr > c->ptrq + 100.0f ? c->ptrq + 100.0f : c->thr < c->ptrq - 100.0f ? c->ptrq - 100.0f : c->thr;
    float p = hyb_clamp01(pct), u = 1.0f - p; const float *m = c->d->map;
    c->prpm = (u * u * u * m[0] + 3.0f * p * u * u * m[1] + 3.0f * p * p * u * m[2] + p * p * p * m[3]) * 9000.0f + 1000.0f;
    if (c->on == 1) { c->on = 2; c->erpm = c->eprev = c->hprev = c->prpm; }
    mw_shifting(c, t);
    mw_accel(c, t, mph);
    mw_engine(c, t, top, 0.0f);
#ifdef OPENUG2_SIM_PRE_H
    {   static int lsst = -1, last = -1;
        if (c->sst != lsst || c->ast != last) {
            lsst = c->sst; last = c->ast;
            printf("[cbctl] t %.2f pct %.3f phys %.0f gear %d sh %d at %d\n", (double)c->time, (double)pct, (double)c->prpm, c->gear, c->sst, c->ast);
        }
    }
#endif
}

/* H5: an MW add-on AI car's SFXCTL chain (CSTATEMGR_AICar: CARSFX_AEMSEngine on SFXCTL_Engine, which reads the
   shifting / accel-transition controllers without a null check, so the AI car runs them too) fed from its own
   msim state: SFXCTL_Physics (PhysicsRPM_Map, torque = throttle x 100), Shifting, AccelTrans, Engine; no
   HybridMotor (AEMS only). Stepped at the 60 Hz sound rate. out: EngRPM, EngTorque, m_iEngineVol. */
static MwCtl g_mwai[8];
static float g_mwai_t[8];
int audio_mw_ai(int k, const char *car, float pct, float thr, int gear, int top, float mph, float dt, float out[3]) {
    if (k < 0 || k >= 8) return 0;
    MwCtl *c = &g_mwai[k];
    const AcMwCtl *d = NULL;
    if (car) {   /* the slot's car, looked up once per name (main thread) */
        static char nm[8][32]; static const AcMwCtl *dd[8]; static int have[8];
        if (!have[k] || strcmp(nm[k], car)) {
            dd[k] = mw_ctl_of(car);
            have[k] = strlen(car) < sizeof nm[k];
            if (have[k]) snprintf(nm[k], sizeof nm[k], "%s", car);
        }
#ifdef OPENUG2_SIM_PRE_H
        else if (g_mwab > 0) { g_mwab_ln++; g_mwab_lbad += dd[k] != mw_ctl_of(car); }
#endif
        d = dd[k];
    }
    if (!d) { c->d = NULL; return 0; }
    if (c->d != d || dt < 0.0f) { mw_ctl_init(c, d, 0); g_mwai_t[k] = 0.0f; }   /* the stock ShiftSND(0) */
    const float t = 735.0f / 44100.0f;
    g_mwai_t[k] += dt > 0.0f ? dt : 0.0f;
    for (int n = 0; g_mwai_t[k] >= t && n < 8; n++) {
        g_mwai_t[k] -= t;
        c->time += t;
        if (!c->on) { c->on = 1; c->gear = c->lgear = gear; }
        c->lgear = c->gear; c->gear = gear;
        c->othr = c->thr; c->thr = thr;
        c->acc = c->thr > 30.0f;
        c->ptrq = c->thr > c->ptrq + 100.0f ? c->ptrq + 100.0f : c->thr < c->ptrq - 100.0f ? c->ptrq - 100.0f : c->thr;
        float p = hyb_clamp01(pct), u = 1.0f - p; const float *m = d->map;
        c->prpm = (u * u * u * m[0] + 3.0f * p * u * u * m[1] + 3.0f * p * p * u * m[2] + p * p * p * m[3]) * 9000.0f + 1000.0f;
        if (c->on == 1) { c->on = 2; c->erpm = c->eprev = c->hprev = c->prpm; }
        mw_shifting(c, t);
        mw_accel(c, t, mph);
        mw_engine(c, t, top, 0.0f);
    }
    if (g_mwai_t[k] > t) g_mwai_t[k] = 0.0f;
    if (c->on < 2) return 0;
    out[0] = c->erpm; out[1] = c->etrq; out[2] = c->evol;
    return 1;
}
int audio_mw_ai_state(int k, float *prpm, int *acc, int *ns) {
    if (k < 0 || k >= 8 || !g_mwai[k].d || g_mwai[k].on < 2) return 0;
    const MwCtl *c = &g_mwai[k];
    *prpm = c->prpm; *acc = c->acc;
    *ns = c->sst == SH_NONE ? c->ast == AT_ATTACK : c->sst == SH_UP_ENG;
    return 1;
}

/* Per-car audio rows, from SPEED2.EXE: fn 0x459240 maps the car type (GLOBALB
 * car-table order) to a row; the table at 0x7f2230 holds 12-byte records
 * {engine slot, ?, turbo bank} at row*4 + upgrade level. Cars outside the
 * switch (LANCEREVO8, and the folders UG2 has no car type for) take its
 * default row 18. Per row at stock (level 0): engine slot, shift bank
 * (record +4, indexes the gear-bank table at 0x7f2860) and turbo bank
 * (k_row_turbo, further down). */
static const struct { const char *car; unsigned char row; } k_audio_row[] = {
    { "PEUGOT", 22 }, { "FOCUS", 10 }, { "COROLLA", 6 }, { "240SX", 0 },
    { "MIATA", 19 }, { "CIVIC", 5 }, { "PEUGOT106", 23 }, { "CORSA", 7 },
    { "HUMMER", 14 }, { "NAVIGATOR", 21 }, { "ESCALADE", 9 }, { "TIBURON", 31 },
    { "SENTRA", 28 }, { "CELICA", 4 }, { "IS300", 17 }, { "SUPRA", 30 },
    { "GOLF", 12 }, { "A3", 3 }, { "RSX", 24 }, { "ECLIPSE", 8 }, { "TT", 32 },
    { "RX8", 26 }, { "350Z", 2 }, { "G35", 11 }, { "3000GT", 1 }, { "GTO", 13 },
    { "MUSTANGGT", 20 }, { "SKYLINE", 29 }, { "RX7", 25 }, { "IMPREZAWRX", 15 },
};
static int car_audio_row(const char *carname) {
    for (int i = 0; i < (int)(sizeof k_audio_row / sizeof *k_audio_row); i++)
        if (!strcmp(carname, k_audio_row[i].car)) return k_audio_row[i].row;
    return 18;
}
/* the 0x7f2230 records' +0 (engine slot) and +4 (shift bank) at row x 4 +
   level (CarPreSetup 0x4593b0: the engine slot by the engine sound level
   EAXCar +0x94; 0x45c376: the player's shift bank by the transmission
   level EAXCar +0xa4) */
static const unsigned char k_row_slot[33][4] = {
    { 18, 2, 20, 20 }, { 6, 7, 8, 8 }, { 25, 26, 27, 27 }, { 29, 21, 24, 24 }, { 22, 2, 19, 19 }, { 22, 4, 5, 0 },
    { 18, 2, 19, 19 }, { 31, 32, 36, 37 }, { 6, 7, 8, 8 }, { 39, 13, 41, 41 }, { 31, 32, 36, 37 }, { 25, 26, 27, 27 },
    { 29, 21, 24, 24 }, { 14, 12, 12, 35 }, { 38, 13, 41, 42 }, { 15, 16, 17, 17 }, { 4, 5, 40, 40 }, { 26, 9, 27, 1 },
    { 22, 40, 5, 0 }, { 23, 36, 37, 37 }, { 14, 12, 12, 35 }, { 39, 13, 41, 41 }, { 23, 36, 37, 37 }, { 23, 36, 37, 37 },
    { 4, 40, 20, 20 }, { 10, 11, 11, 1 }, { 10, 11, 11, 1 }, { 4, 5, 0, 0 }, { 33, 34, 37, 37 }, { 9, 27, 1, 1 },
    { 26, 9, 27, 1 }, { 28, 30, 7, 0 }, { 28, 30, 7, 0 } };
static const unsigned char k_row_gear[33][4] = {
    { 0, 1, 2, 3 }, { 4, 5, 6, 7 }, { 5, 5, 6, 7 }, { 0, 1, 2, 3 }, { 0, 1, 2, 3 }, { 0, 1, 2, 3 },
    { 0, 1, 2, 3 }, { 0, 1, 2, 3 }, { 4, 5, 6, 7 }, { 12, 13, 14, 15 }, { 0, 1, 2, 3 }, { 4, 5, 6, 7 },
    { 0, 1, 2, 3 }, { 8, 9, 10, 11 }, { 12, 13, 14, 15 }, { 1, 2, 3, 3 }, { 0, 1, 2, 3 }, { 4, 5, 6, 7 },
    { 0, 1, 2, 3 }, { 0, 1, 2, 3 }, { 8, 9, 10, 11 }, { 12, 13, 14, 15 }, { 0, 1, 2, 3 }, { 0, 1, 2, 3 },
    { 0, 1, 2, 3 }, { 1, 1, 2, 3 }, { 1, 1, 2, 3 }, { 1, 1, 2, 3 }, { 0, 1, 2, 3 }, { 5, 6, 6, 7 },
    { 5, 6, 7, 11 }, { 4, 5, 6, 7 }, { 5, 5, 6, 7 } };
/* the player's levels the engine / shift sounds follow (audio_set_player_engine_level)
   and the ones the loaded sounds were built for */
static int g_peng_want, g_ptrans_want, g_peng_lvl = -1, g_ptrans_lvl = -1;
static int lvl03(int l) { return l < 0 ? 0 : l > 3 ? 3 : l; }
int audio_set_player_engine_level(int engine_level, int trans_level) {
    g_peng_want = lvl03(engine_level); g_ptrans_want = lvl03(trans_level);
    return (g_peng_lvl >= 0 && g_peng_lvl != g_peng_want) || (g_ptrans_lvl >= 0 && g_ptrans_lvl != g_ptrans_want);
}
int audio_player_engine_level(void) { return g_peng_want; }
int audio_row_engine_slot(int row, int level) { return k_row_slot[row >= 0 && row < 33 ? row : 18][lvl03(level)]; }
int audio_slot_file(int slot) { return slot == 41 ? 14 : slot == 42 ? 12 : slot; }   /* 0x7f0de0 +8 */
/* Engine slots (0x7f0de0, 0x4c each): the Gnsu20 sweep and the decel sweep
 * (record +0x10 flag, +0x14 index into the decel table at 0x7f1aa8; flag 0
 * = no decel recording, the accel sweep plays on the overrun too). */
static const struct { const char *gin, *dcl; } k_engine_slot[43] = {
    { "GIN_HondaS2000_Church.gin", "GIN_S2000_Church_DCL.gin" },       /* 0 */
    { "GIN_Ferrari_360.gin", "GIN_Ferrari_360_DCL.gin" },              /* 1 */
    { "GIN_Trueno_AE86.gin", "GIN_Trueno_DCL.gin" },                   /* 2 */
    { "GIN_Honda_S2000_5zigen.gin", "GIN_Honda_S2000_5zigen_DCL.gin" }, /* 3 */
    { "GIN_Honda_S2000_Spugen.gin", "GIN_Honda_S2000_Spugen_DCL.gin" }, /* 4 */
    { "GIN_Honda_S2000_spliced.gin", "GIN_Honda_S2000_2f2f_DCL.gin" }, /* 5 */
    { "GIN_MitsEclipse_2000.gin", "GIN_Eclipse_2000_DCL.gin" },        /* 6 */
    { "GIN_Nissan_300ZX_Street.gin", "GIN_300ZX_DCL.gin" },            /* 7 */
    { "GIN_Eclipse_5zigen.gin", "GIN_Mits_5zigen_DCL.gin" },           /* 8 */
    { "GIN_Nissan_Skyline.gin", NULL },                                /* 9 */
    { "GIN_Mazda_RX7.gin", "GIN_Mazda_RX7_DCL.gin" },                  /* 10 */
    { "GIN_RX8_Ramp_v1_CD.gin", "GIN_Mazda_RX8_DCL.gin" },             /* 11 */
    { "GIN_Mustang_Drag.gin", "GIN_Mustang_Drag_DCL.gin" },            /* 12 */
    { "GIN_Bronco_Comp.gin", "GIN_Bronco_DCL.gin" },                   /* 13 */
    { "GIN_MustSal_Ramp_V2_CD.gin", "GIN_Mustang_Saleen_DCL.gin" },    /* 14 */
    { "GIN_WRXSTi_Pull_09.gin", "GIN_WRX_STi_DCL.gin" },               /* 15 */
    { "GIN_WRX_Street.gin", "GIN_WRX_Street_DCL.gin" },                /* 16 */
    { "GIN_WRX_2F2F.gin", "GIN_WRX2F2F_DCL.gin" },                     /* 17 */
    { "GIN_Nissan_240SX.gin", "GIN_240SX_Decel.gin" },                 /* 18 */
    { "GIN_Toyota_GTS.gin", "GIN_Toyota_GTS_DCL.gin" },                /* 19 */
    { "GIN_Honda_Prelude.gin", "GIN_Honda_Prelude_DCL.gin" },          /* 20 */
    { "GIN_VW_Scirocco.gin", "GIN_VW_Scirocco_DCL.gin" },              /* 21 */
    { "GIN_Honda_S2000_APEX.gin", "GIN_HONDA_S2000_Apex_DCL.gin" },    /* 22 */
    { "GIN_Mazda_Miata.gin", "GIN_Mazda_Miata_DCL.gin" },              /* 23 */
    { "GIN_VW_Drag_GTi.gin", "GIN_VW_Drag_GTi_DCL.gin" },              /* 24 */
    { "GIN_G35_350ZX_Comp_v2_AB.gin", "GIN_Infinit_G35_DCL.gin" },     /* 25 */
    { "GIN_350Z_01d_shrt2.gin", "GIN_Infinit_G35_DCL.gin" },           /* 26 */
    { "GIN_350Z_Jason_shrt2.gin", "GIN_Nissan_350ZX_Jason_DCL.gin" },  /* 27 */
    { "GIN_VR6_Jetta_M3.gin", "GIN_VW_Jetta_M3_DCL.gin" },             /* 28 */
    { "GIN_VW_Cabriolet.gin", "GIN_VW_Cab_DCL.gin" },                  /* 29 */
    { "GIN_VR6_Jetta_M4.gin", "GIN_VW_Jetta_M4_DCL.gin" },             /* 30 */
    { "GIN_FordFocus_Road.gin", "GIN_Ford_Focus2_DCL.gin" },           /* 31 */
    { "GIN_FordFocus_comp2.gin", "GIN_Ford_Focus2_DCL.gin" },          /* 32 */
    { "GIN_Protege_Ramp_V2_CD.gin", "GIN_Protege_Lev2_DCL.gin" },      /* 33 */
    { "GIN_Protege_Ramp_Lev2_CD.gin", "GIN_Protege_Lev2_DCL.gin" },    /* 34 */
    { "GIN_Mustang_Nscr_COMP.gin", "GIN_Nascar_DCL.gin" },             /* 35 */
    { "GIN_Cavel_v1_Base.gin", "GIN_Cavel_DCL.gin" },                  /* 36 */
    { "GIN_Cavel_v1_Lev1.gin", "GIN_Cavel_DCL.gin" },                  /* 37 */
    { "GIN_Hummer.gin", NULL },                                        /* 38 */
    { "GIN_Porsche_Cayenne.gin", "GIN_Porsche_Cayenne_DCL.gin" },      /* 39 */
    { "GIN_Acura_ITR.gin", "GIN_Acura_ITR_DCL.gin" },                  /* 40 */
    { "GIN_MustSal_Ramp_V2_CD.gin", "GIN_Mustang_Saleen_DCL.gin" },    /* 41 (CAR_14's files) */
    { "GIN_Mustang_Drag.gin", "GIN_Mustang_Drag_DCL.gin" },            /* 42 (CAR_12's files) */
};
static const char *const k_gear_bank[16] = {
    "GEAR_SML_Base", "GEAR_SML_Lev1", "GEAR_SML_Lev2", "GEAR_SML_Lev3",
    "GEAR_MED_Base", "GEAR_MED_Lev1", "GEAR_MED_Lev2", "GEAR_MED_Lev3",
    "GEAR_LRG_Base", "GEAR_LRG_Lev1", "GEAR_LRG_Lev2", "GEAR_LRG_Lev3",
    "GEAR_TK_Base",  "GEAR_TK_Lev1",  "GEAR_TK_Lev2",  "GEAR_TK_Lev3" };

static void gin_ready(Ginsu20State *g);
static void gin_drop(Ginsu20State *g) {
    if (g->has_gin_data) {
        free_sweep(&g->accel_sweep);
        if (!g->decel_is_alias) free_sweep(&g->decel_sweep);
    }
    memset(g, 0, sizeof *g);
}
int audio_load_ginsu_sweeps(const char *dataroot, const char *carname) {
    Ginsu20State *g = &g_engine.gin;
    g_engine.hyb = NULL;
    g_engine.mwhyb = NULL;
    g_mwc.d = NULL;
    gin_drop(&g_engine.gin2);
    gin_drop(g);
    char dirp[512], up_car[64], up_f[256];
    snprintf(dirp, sizeof dirp, "%s/SOUND/ENGINE", dataroot);
    if (addcar_index(carname) >= 0) {   /* an add-on car: its own game's sweeps or silence, never a UG2 stand-in */
        char acl[640], dcl[640];
        g_peng_lvl = g_peng_want;
        g_engine.sample_mode = 0;
        if (!addcar_engine_gin(carname, 0, acl, dcl, sizeof acl) || !gin_load(acl, &g->accel_sweep)) {
            printf("engine sounds: %s: no own recordings (%s), engine silent\n", carname, acl);
            return 0;
        }
        int ok = gin_load(dcl, &g->decel_sweep);
        if (!ok) { g->decel_sweep = g->accel_sweep; g->decel_is_alias = 1; }
        g->slot_lo = g->slot_hi = 0.0f;   /* the sweep's own recorded range */
        printf("engine sounds: add-on %s: %s + %s\n", carname, acl, ok ? dcl : "(no decel)");
        /* Carbon: the exhaust layer too, both mixed as the game does (4 voices, hyb_tick) */
        const AcHyb *hy = addcar_hyb(carname);
        Ginsu20State *x = &g_engine.gin2;
        if (hy && addcar_engine_gin(carname, 1, acl, dcl, sizeof acl) && gin_load(acl, &x->accel_sweep)) {
            if (!gin_load(dcl, &x->decel_sweep)) { x->decel_sweep = x->accel_sweep; x->decel_is_alias = 1; }
            gin_ready(x);
            memset(g_engine.hl, 0, sizeof g_engine.hl);
            g_engine.hn = 0;
            g_engine.hyb = hy;
            mw_ctl_reset(carname, g_ptrans_want);   /* Carbon: its SFXCTL_Shifting / AccelTrans (k_cbctl) */
            printf("engine sounds: add-on %s exhaust: %s + %s\n", carname, acl, x->decel_is_alias ? "(no decel)" : dcl);
        }
        /* H5: MW: HybridMotor's mix on the two voices, played at the scaled rpm (MinRPM..MaxRPM) */
        const AcMwHyb *mh = hy ? NULL : addcar_mwhyb(carname);
        if (mh && mh->v.maxr > mh->v.minr) {
            g->slot_lo = mh->v.minr; g->slot_hi = mh->v.maxr;
            memset(g_engine.hl, 0, sizeof g_engine.hl);
            g_engine.hn = 0;
            g_engine.mwhyb = mh;
            mw_ctl_reset(carname, g_ptrans_want);   /* its SFXCTL chain (shiftpattern by transmission level) */
            printf("engine sounds: add-on %s: MW mix, rpm %d..%d\n", carname, (int)mh->v.minr, (int)mh->v.maxr);
        }
        goto loaded;
    }
    {   /* the game's own choice: car row x 4 + engine sound level -> engine slot */
        int slot = k_row_slot[car_audio_row(carname)][g_peng_want];
        g_peng_lvl = g_peng_want;
        char path[768];
        snprintf(path, sizeof path, "%s/%s", dirp, k_engine_slot[slot].gin);
        if (gin_load(path, &g->accel_sweep)) {
            int ok = 0;
            if (k_engine_slot[slot].dcl) {
                snprintf(path, sizeof path, "%s/%s", dirp, k_engine_slot[slot].dcl);
                ok = gin_load(path, &g->decel_sweep);
            }
            if (!ok) { g->decel_sweep = g->accel_sweep; g->decel_is_alias = 1; }
            g->slot_lo = carsfx_slot_rpm(slot, 0); g->slot_hi = carsfx_slot_rpm(slot, 1);
            printf("engine sounds: slot %d (row %d, engine sound level %d) %s + %s\n", slot, car_audio_row(carname),
                   g_peng_want, k_engine_slot[slot].gin, ok ? k_engine_slot[slot].dcl : "(no decel)");
            goto loaded;
        }
    }
    size_t cl = strlen(carname);
    if (cl >= sizeof up_car) return 0;
    for (size_t i = 0; i <= cl; i++) up_car[i] = (char)toupper((unsigned char)carname[i]);
    DIR *dir = opendir(dirp);
    if (!dir) return 0;
    char best[2][256] = { "", "" };            /* [0]=accel, [1]=decel */
    struct dirent *e;
    while ((e = readdir(dir))) {
        size_t fl = strlen(e->d_name);
        if (fl < 5 || fl >= sizeof up_f) continue;
        for (size_t i = 0; i <= fl; i++) up_f[i] = (char)toupper((unsigned char)e->d_name[i]);
        if (strncmp(up_f, "GIN_", 4) != 0 || strcmp(up_f + fl - 4, ".GIN") != 0) continue;
        if (!strstr(up_f, up_car)) continue;
        int dcl = strstr(up_f, "DCL") || strstr(up_f, "DECEL") ? 1 : 0;
        if (!best[dcl][0] || strlen(e->d_name) < strlen(best[dcl]))
            snprintf(best[dcl], sizeof best[dcl], "%s", e->d_name);
    }
    closedir(dir);
    if (!best[0][0]) return 0;
    char path[768];
    snprintf(path, sizeof path, "%s/%s", dirp, best[0]);
    if (!gin_load(path, &g->accel_sweep)) return 0;
    int n = 1;
    if (best[1][0]) {
        snprintf(path, sizeof path, "%s/%s", dirp, best[1]);
        if (gin_load(path, &g->decel_sweep)) n = 2;
    }
    if (n == 1) { g->decel_sweep = g->accel_sweep; g->decel_is_alias = 1; }
loaded:
    gin_ready(g);
    return g->decel_is_alias ? 1 : 2;
}
static void gin_ready(Ginsu20State *g) {
    for (int a = 0; a < 2; a++) {   /* same indexing as the callback: 1=accel */
        GinsuSweep *sw = a ? &g->accel_sweep : &g->decel_sweep;
        g->play_cursor[a] = (double)sw->grain[0];
        g->grain_idx[a] = 0;
        gin_voice_init(sw, &g->v[a]);
        /* each grain is one engine cycle: its length x its recorded rpm is
           the sweep's constant (32 kHz: 120 s x 32000 = 3.84e6) */
        double k = 0.0; int nk = 0;
        for (int j = 0; j < sw->n_grain; j++) {
            float r = gin_rpm_at(sw, 0.5f * ((float)sw->grain[j] + (float)sw->grain[j+1]));
            float len = (float)(sw->grain[j+1] - sw->grain[j]);
            if (r > 1.0f && len > 0.0f) { k += (double)r * len; nk++; }
        }
        sw->cyc_k = nk ? (float)(k / nk) : 120.0f * (float)sw->sample_rate;
    }
    g->erpm_g = g->erpm_t = 0.0f; g->eglide = 1; g->epk = 0;
    g->tick = 0; g->navg = 0; g->redline = 0; g->saw_up = 1; g->saw = 0.0f;
    g->has_gin_data = 1;
}

#define ENG_NBANKS 41   /* SOUND/ENGINE/CAR_00..CAR_40 in the retail data */

int audio_bank_for_car(const char *carname) {
    unsigned h = 5381;   /* djb2 of the car folder name -> stable per-car voice */
    for (const char *c = carname; *c; c++) h = h*33u + (unsigned char)*c;
    return (int)(h % ENG_NBANKS);
}

static void free_band(AudioSampleBand *sb) {
    free(sb->samples); memset(sb, 0, sizeof *sb);
}

int audio_load_engine_bank(const char *dataroot, int carbank) {
    for (int b = 0; b < 3; b++) { free_band(&g_engine.accel_bands[b]); free_band(&g_engine.decel_bands[b]); }
    free_band(&g_engine.idle_band);
    g_engine.sample_mode = 0;
    char path[512];
    snprintf(path, sizeof path, "%s/SOUND/ENGINE/CAR_%02d_ENG_MB_SPU.abk", dataroot, carbank);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *d = (unsigned char *)malloc((size_t)len);
    if (!d || fread(d, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(d); return 0; }
    fclose(f);
    if (len < 0x40 || memcmp(d, "ABKC", 4) != 0) { free(d); return 0; }
    long boff = rd32(d + 0x18), bsize = rd32(d + 0x24);
    if (boff + bsize > len || memcmp(d + boff, "BNKl", 4) != 0) { free(d); return 0; }
    /* collect the PT headers from the bank TOC */
    struct { uint32_t off, count, rate; } st[16]; int nst = 0;
    for (long p = boff; p < boff + 0x800 - 4 && nst < 16; p++) {
        if (memcmp(d + p, "PT\0\0", 4) != 0) continue;
        uint32_t off = 0, count = 0, rate = 22050;
        long q = p + 4;
        while (q < p + 0x30) {
            int tag = d[q++];
            if (tag == 0xFF || tag == 0xFE) break;
            if (tag == 0xFD) continue;
            int nlen = d[q++]; uint32_t v = 0;
            for (int k = 0; k < nlen; k++) v = v << 8 | d[q++];
            if (tag == 0x84) rate = v;
            else if (tag == 0x85) count = v;
            else if (tag == 0x88) off = v;
        }
        if (count && off) { st[nst].off = off; st[nst].count = count; st[nst].rate = rate; nst++; }
        p += 0x20;
    }
    /* Ginsu engine bank layout: [0]=idle, [1..3]=accel L/M/H, [4..6]=decel
       L/M/H, [7]=high/whine. ponytail: idle+whine unused — fold them in when
       the 3+3 blend feels thin at the extremes. */
    if (nst < 7) { free(d); return 0; }
    int loaded = 0;
    for (int b = 0; b < 7; b++) {
        /* stream 0 = idle, 1..3 = accel L/M/H, 4..6 = decel L/M/H */
        AudioSampleBand *sb = b == 0 ? &g_engine.idle_band
                            : b < 4 ? &g_engine.accel_bands[b-1]
                                    : &g_engine.decel_bands[b-4];
        uint32_t si = (uint32_t)b;
        if (boff + st[si].off >= len) continue;
        sb->samples = (int16_t *)malloc(st[si].count * sizeof(int16_t));
        if (!sb->samples) continue;
        eaxa_decode(d + boff + st[si].off, sb->samples, st[si].count);
        sb->sample_count = st[si].count;
        sb->srate = (float)st[si].rate;
        sb->base_freq = loop_base_freq(sb->samples, sb->sample_count, sb->srate);
        sb->playback_index = 0; sb->volume = 0;
        loaded++;
    }
    free(d);
    g_engine.sample_mode = (loaded == 7);
    return g_engine.sample_mode ? loaded : 0;
}

/* One decoded bank sample (EA-XA, see eaxa_decode). loop_end > 0 marks an
 * authored loop (PT tags 0x86/0x87). */
typedef struct { int16_t *s; uint32_t n, loop_start, loop_end; float rate; } Clip;
static Clip g_shift_clip[2], g_skid_clip, g_skidk[4];   /* g_skidk = FX_SKID clips 1..4 */
static float g_skidk_pos[4];
static float g_shift_pos = -1.0f, g_skid_pos;
static int g_shift_which;

static void clip_free(Clip *c) { free(c->s); memset(c, 0, sizeof *c); }

/* Decode samples want[0..nwant) of an .abk bank into out[]. Same PT tag
 * reader as audio_load_engine_bank; entries without a data offset are false
 * "PT" matches inside audio data and are skipped. The TOC scan stops at the
 * first sample's data (MB_Stich_Collision's 94-entry TOC runs to +0xeb0). */
static int s10a_decode(const unsigned char *d, long len, Clip *c, int max);
/* F7: a Carbon bank (no BNKl, an S10A block): entry k = the running index k (= bank sound k + 1
   of the BNKl banks; checked on the gear / turbo banks both games have) */
static int s10a_pick(const unsigned char *d, long len, const int *want, int nwant, Clip *out) {
    Clip tmp[32]; memset(tmp, 0, sizeof tmp);
    s10a_decode(d, len, tmp, 32);
    int loaded = 0;
    for (int w = 0; w < nwant; w++)
        if (want[w] >= 0 && want[w] < 32 && tmp[want[w]].s && !out[w].s) { out[w] = tmp[want[w]]; tmp[want[w]].s = NULL; loaded++; }
    for (int i = 0; i < 32; i++) free(tmp[i].s);
    return loaded;
}
static int abk_clips(const char *path, const int *want, int nwant, Clip *out) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *d = (unsigned char *)malloc((size_t)len);
    if (!d || fread(d, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(d); return 0; }
    fclose(f);
    int loaded = 0, found = 0;
    long boff = len >= 0x40 && !memcmp(d, "ABKC", 4) ? (long)rd32(d + 0x18) : -1;
    long bsize = boff >= 0 ? (long)rd32(d + 0x24) : 0;
    if (boff < 0 || boff + bsize > len || memcmp(d + boff, "BNKl", 4)) {
        int n = len >= 0x40 && !memcmp(d, "ABKC", 4) ? s10a_pick(d, len, want, nwant, out) : 0;
        free(d); return n;
    }
    long data0 = bsize;
    for (long p = boff; p < boff + bsize - 4 && p - boff < data0; p++) {
        if (memcmp(d + p, "PT\0\0", 4) != 0) continue;
        uint32_t off = 0, count = 0, rate = 22050, ls = 0, le = 0;
        long q = p + 4;
        while (q < p + 0x40) {
            int tag = d[q++];
            if (tag == 0xFF || tag == 0xFE) break;
            if (tag == 0xFD) continue;
            int nlen = d[q++]; uint32_t v = 0;
            for (int k = 0; k < nlen && k < 4; k++) v = v << 8 | d[q + k];
            q += nlen;
            if (tag == 0x84) rate = v; else if (tag == 0x85) count = v;
            else if (tag == 0x88) off = v; else if (tag == 0x86) ls = v;
            else if (tag == 0x87) le = v;
        }
        p += 3;
        if (!count || !off || boff + (long)off >= len) continue;
        if ((long)off < data0) data0 = off;
        int idx = found++;
        for (int w = 0; w < nwant; w++) {
            if (want[w] != idx || out[w].s) continue;
            out[w].s = (int16_t *)malloc(count * sizeof(int16_t));
            if (!out[w].s) continue;
            eaxa_decode(d + boff + off, out[w].s, count);
            out[w].n = count; out[w].rate = (float)rate;
            out[w].loop_start = ls < count ? ls : 0;
            out[w].loop_end = le > ls && le < count ? le : 0;
            loaded++;
        }
    }
    free(d);
    return loaded;
}

static int abk_clip(const char *path, int want, Clip *out) {
    return abk_clips(path, &want, 1, out);
}

int audio_load_shift_bank(const char *dataroot, const char *carname) {
    const char *bank = k_gear_bank[k_row_gear[car_audio_row(carname)][g_ptrans_want]];
    g_ptrans_lvl = g_ptrans_want;
    if (g_mwc.d) { g_mwc.lvl = g_ptrans_want; g_mwc.sp = &g_mwc.d->sh[g_mwc.lvl]; }   /* MW: ShiftSND(level) */
    char path[512];
    if (carname && addcar_shift_path(carname, g_ptrans_want, path, sizeof path)) bank = path;   /* F7: its own game's */
    else snprintf(path, sizeof path, "%s/SOUND/SHIFTING/%s.abk", dataroot, bank);
    clip_free(&g_shift_clip[0]); clip_free(&g_shift_clip[1]);
    g_shift_pos = -1.0f;
    int n = abk_clip(path, 0, &g_shift_clip[0]) + abk_clip(path, 1, &g_shift_clip[1]);
    printf("shift sounds: %s (transmission level %d), %d clips (%.2f / %.2f s)\n", bank, g_ptrans_want, n,
           g_shift_clip[0].n / (g_shift_clip[0].rate > 0 ? g_shift_clip[0].rate : 1.0f),
           g_shift_clip[1].n / (g_shift_clip[1].rate > 0 ? g_shift_clip[1].rate : 1.0f));
    return n > 0;
}

static char g_skid_root[512], g_skid_name[16];
static int skid_load(const char *bank);
int audio_load_skid_bank(const char *dataroot) {
    snprintf(g_skid_root, sizeof g_skid_root, "%s", dataroot);
    return skid_load("SKID_PAV");
}
int audio_set_skid_bank(const char *bank) {
    if (!g_skid_root[0] || !strcmp(bank, g_skid_name)) return g_skid_name[0] && !strcmp(bank, g_skid_name);
    return skid_load(bank);
}
/* the bank's sounds 0..4 (FX_SKID's sample players use 0..4 in all four
   banks: SKID_PAV 4,3,2,4,1,4, SKID_PAV2 0,4,4,3,2,1,4, SKIDS_DRIFT
   4,2,3,1,0, SKIDS_DRIFT2 4,2,3,0,1). They are set AFX_SKID, which the
   player's FX_SKID patch instance plays (carsfx.c player_skid, R2 11-01);
   the hand mix below (SKID_PAV's pairing) is only the fallback when the
   bank's program does not load (or OPENUG2_PSKID_HAND) */
static int skid_load(const char *bank) {
    char path[640];
    snprintf(g_skid_name, sizeof g_skid_name, "%s", bank);
    snprintf(path, sizeof path, "%s/SOUND/SKIDS/%s_MB.abk", g_skid_root, bank);
    clip_free(&g_skid_clip);
    int ok = abk_clip(path, 0, &g_skid_clip);
    /* FX_SKID's sample players use clips 4,3,2,4,1,4: three tonal squeals
       (1-3) each with the broadband rubber clip 4 (clip 0 is not used) */
    {   static const int want[4] = { 1, 2, 3, 4 };
        for (int k = 0; k < 4; k++) clip_free(&g_skidk[k]);
        int nk = abk_clips(path, want, 4, g_skidk);
        unsigned bytes = g_skid_clip.n * 2u;
        for (int k = 0; k < 4; k++) bytes += g_skidk[k].n * 2u;
        printf("skid sound: player %s_MB, FX_SKID clips 1-4 %s, %u KB PCM\n", bank, nk == 4 ? "loaded" : "missing",
               bytes / 1024); }
    for (int k = 0; k < 4; k++) g_skidk_pos[k] = 0.0f;
    g_skid_pos = 0.0f;
    printf("skid sound: %s (%.2f s, loop %u-%u)\n", ok ? bank : "synth",
           ok ? g_skid_clip.n / g_skid_clip.rate : 0.0f, g_skid_clip.loop_start, g_skid_clip.loop_end);
    return ok;
}

/* Collision clips: [0..5] heavy crunches (dull, 0.4-0.7 s, peak at onset),
 * [6..11] light knocks (0.1-0.3 s). Bank indices from decoding all 94 and
 * measuring length, zero-crossing rate and attack; the bright ones (5-7 kHz
 * crossings) are glass/hiss and are left out. */
#define N_COLL 12
static const int k_coll_ids[N_COLL] = { 4, 31, 47, 55, 74, 85,  0, 5, 34, 48, 63, 64 };
static Clip g_coll[N_COLL];
static volatile float g_impact_req;      /* main thread: strongest pending hit */
static int g_impact_used;                /* audio_impact ever called */
static int g_coll_cur = -1;
static float g_coll_pos, g_coll_vol, g_coll_age;

int audio_load_collision_bank(const char *dataroot) {
    char path[512];
    snprintf(path, sizeof path, "%s/SOUND/IG_GLOBAL/MB_Stich_Collision.abk", dataroot);
    for (int i = 0; i < N_COLL; i++) clip_free(&g_coll[i]);
    int n = abk_clips(path, k_coll_ids, N_COLL, g_coll);
    printf("collision sounds: %d of %d clips\n", n, N_COLL);
    return n;
}

/* 0x7f2238 (record +8 of 0x7f2230) at row x 4 + turbo level: the turbo
   bank (0x45eb30: [(level + row * 4) * 12 + 0x7f2238]) */
static const unsigned char k_row_turbo[33][4] = {
    { 0, 0, 1, 2 }, { 6, 7, 8, 8 }, { 6, 6, 7, 8 }, { 3, 3, 4, 5 }, { 3, 3, 4, 5 }, { 0, 0, 1, 2 },
    { 0, 0, 1, 2 }, { 0, 0, 1, 2 }, { 6, 7, 8, 8 }, { 12, 12, 13, 14 }, { 0, 0, 1, 2 }, { 6, 6, 7, 8 },
    { 0, 0, 1, 2 }, { 12, 12, 13, 14 }, { 12, 12, 13, 14 }, { 6, 7, 8, 8 }, { 3, 3, 4, 5 }, { 6, 6, 7, 8 },
    { 3, 4, 5, 5 }, { 0, 0, 1, 2 }, { 12, 12, 13, 14 }, { 12, 12, 13, 14 }, { 3, 3, 4, 5 }, { 0, 0, 1, 2 },
    { 0, 0, 1, 5 }, { 6, 7, 8, 8 }, { 6, 6, 7, 8 }, { 3, 3, 4, 5 }, { 0, 0, 1, 2 }, { 6, 7, 8, 8 },
    { 6, 6, 7, 8 }, { 6, 6, 7, 8 }, { 6, 6, 7, 8 } };
/* 0x45eb30 indexes with the raw level (0..3 in the parts data) */
static int turbo_lvl(int l) { return l < 0 ? 0 : l > 3 ? 3 : l; }
/* SPEED2.EXE 0x7f3338: 24-byte entries {bank, whine rate at no boost, at
 * full boost, third rate (unused here), 40.0f, 0.5f}. Read here as
 * playback Hz for the 22050 Hz whine loop (our reading; not traced in code). */
/* 0x7f3338 records: {bank name, whine volume +4, blow-off volume +8}
   (carsfx.c k_turbo_rec has the volumes it plays with) */
static const struct { const char *bank; float whine_vol, bov_vol; } k_turbo_bank[15] = {
    { "TURBO_SML1_0", 6500, 24500 }, { "TURBO_SML1_1", 6500, 24000 }, { "TURBO_SML1_2", 8500, 22500 },
    { "TURBO_SML2_0", 6500, 22000 }, { "TURBO_SML2_1", 7500, 22000 }, { "TURBO_SML2_2", 6000, 18500 },
    { "TURBO_MED_0",  6500, 24000 }, { "TURBO_MED_1",  9500, 24500 }, { "TURBO_MED_2",  8000, 24500 },
    { "TURBO_BIG_0",  6000, 20000 }, { "TURBO_BIG_1",  6000, 18000 }, { "TURBO_BIG_2",  9500, 18000 },
    { "TURBO_TRUCK_0",8500, 16500 }, { "TURBO_TRUCK_1",10500,24000 }, { "TURBO_TRUCK_2",7250, 18000 },
};
static float clip_at(const Clip *c, float pos);
/* F7: turbo bank ids 0..14 = k_turbo_bank (UG2's files), 15.. = an add-on car's own bank file
   (its game's SOUND/TURBO), registered by path for the session */
#define XTURBO_MAX 24
static char g_xturbo[XTURBO_MAX][160];
static const AcTsfx *g_xturbo_t[XTURBO_MAX];   /* H5: its turbosfx collection (addcar_tsfx) */
int audio_turbo_xid(const char *path) {
    if (!path || !path[0]) return -1;
    for (int i = 0; i < XTURBO_MAX; i++) {
        if (!g_xturbo[i][0]) {
            snprintf(g_xturbo[i], sizeof g_xturbo[i], "%s", path);
            g_xturbo_t[i] = addcar_tsfx(path);
            return 15 + i;
        }
        if (!strcmp(g_xturbo[i], path)) return 15 + i;
    }
    return -1;
}
const AcTsfx *audio_turbo_tsfx(int id) {
    return id >= 15 && id < 15 + XTURBO_MAX && g_xturbo[id - 15][0] ? g_xturbo_t[id - 15] : NULL;
}
int audio_turbo_path(int id, const char *dataroot, char *out, size_t cap) {
    if (id >= 0 && id < 15) { snprintf(out, cap, "%s/SOUND/TURBO/%s_MB.abk", dataroot, k_turbo_bank[id].bank); return 1; }
    if (id >= 15 && id < 15 + XTURBO_MAX && g_xturbo[id - 15][0]) { snprintf(out, cap, "%s", g_xturbo[id - 15]); return 1; }
    return 0;
}
/* the UG2 record whose whine / blow-off volumes an id plays at: an add-on bank takes the UG2
   bank of its size and stage -- only when its turbosfx collection is not known (audio_turbo_tsfx
   NULL); H5: the known ones play their own game's values (carsfx.c turbo_rec) */
int audio_turbo_vrec(int id) {
    if (id >= 0 && id < 15) return id;
    if (id < 15 || id >= 15 + XTURBO_MAX || !g_xturbo[id - 15][0]) return 0;
    const char *p = strrchr(g_xturbo[id - 15], '/'); p = p ? p + 1 : g_xturbo[id - 15];
    char u[64]; int n = 0;
    for (; p[n] && n < 63; n++) u[n] = (char)toupper((unsigned char)p[n]);
    u[n] = 0;
    int base = strstr(u, "SML2") ? 3 : strstr(u, "SML") ? 0 : strstr(u, "BIG") || strstr(u, "LRG") ? 9 : 6;
    const char *d = strstr(u, "_0_") ? "0" : strstr(u, "_1_") ? "1" : strstr(u, "_2_") ? "2" : "0";
    return base + (*d - '0');
}

/* a looping clip: authored loop points when present, else the whole clip */
static float loop_next(const Clip *c, float *pos, float step) {
    if (!c->n) return 0.0f;
    uint32_t ls = c->loop_end ? c->loop_start : 0, le = c->loop_end ? c->loop_end : c->n - 1;
    if (*pos >= (float)le || *pos < 0.0f) *pos = (float)ls;
    float v = clip_at(c, *pos);
    *pos += step;
    if (*pos >= (float)le) *pos -= (float)(le - ls);
    return v;
}

/* a one-shot voice; c = NULL when idle */
typedef struct { const Clip *c; float pos, vol; } Voice;
static float voice_next(Voice *v) {
    if (!v->c) return 0.0f;
    float s = clip_at(v->c, v->pos) * v->vol;
    v->pos += v->c->rate / 44100.0f;
    if (v->pos >= (float)v->c->n - 1.0f) v->c = NULL;
    return s;
}
static Voice g_bov, g_nos_voice, g_purge_voice;

static Clip g_turbo_whine, g_bov_clip[3];
static int g_pturbo_rec = -1;
int audio_player_turbo_rec(void) { return g_pturbo_rec; }
/* the player's levels (audio_set_player_perf) and what is loaded */
static int g_pturbo_lvl, g_pnos_lvl, g_pturbo_row = -1, g_pnos_bank = -1;
static char g_proot[512];
static int turbo_load_row(const char *dataroot, int row);
static int abk_bank(const char *path, Clip *out, int max);
static int bnkl_decode(const unsigned char *d, long len, long boff, Clip *out, int max, int want);
static Clip g_pturbob[8];
static Clip g_aiee_clip[AUDIO_ADDON_AIBANKS][16];   /* H5: MW add-on AI banks' CAR_xx_ENG_MB_EE sounds */
static int g_aiee_n[AUDIO_ADDON_AIBANKS];
int audio_aiee_ok(int b) { return b >= 0 && b < AUDIO_ADDON_AIBANKS && g_aiee_n[b] > 0; }
static int g_pturbob_n;
int audio_pturbo_patch(void) { return g_pturbob_n > 0; }

static char g_pturbo_car[32];   /* F7: an add-on player car (its own turbo banks), "" = UG2 */
/* the turbo id the player's car plays at a turbo level (-1: an add-on car with no turbo sound there) */
static int pturbo_id(int row, int level) {
    if (!g_pturbo_car[0]) return k_row_turbo[row][turbo_lvl(level)];
    char p[512];
    return addcar_turbo_path(g_pturbo_car, turbo_lvl(level), p, sizeof p) ? audio_turbo_xid(p) : -1;
}
int audio_load_turbo_bank(const char *dataroot, const char *carname) {
    snprintf(g_pturbo_car, sizeof g_pturbo_car, "%s", carname && addcar_index(carname) >= 0 ? carname : "");
    return turbo_load_row(dataroot, car_audio_row(carname));
}
static int turbo_load_row(const char *dataroot, int row) {
    int t = pturbo_id(row, g_pturbo_lvl);
    if (dataroot != g_proot) snprintf(g_proot, sizeof g_proot, "%s", dataroot);
    g_pturbo_row = row;
    char path[512];
    if (!audio_turbo_path(t, dataroot, path, sizeof path)) path[0] = 0;
    g_bov.c = NULL;   /* under audio_hold: nothing is mixing */
    clip_free(&g_turbo_whine);
    for (int i = 0; i < 3; i++) clip_free(&g_bov_clip[i]);
    static const int want[4] = { 0, 1, 2, 3 };
    Clip c[4]; memset(c, 0, sizeof c);
    int n = abk_clips(path, want, 4, c);
    g_turbo_whine = c[0];
    for (int i = 0; i < 3; i++) g_bov_clip[i] = c[i + 1];
    g_pturbo_rec = n ? t : -1;
    /* H5: an add-on bank with its own turbosfx: every bank sound, for its FX_TURBO patch (carsfx.c player_turbo_patch) */
    for (int i = 0; i < 8; i++) clip_free(&g_pturbob[i]);
    g_pturbob_n = n && t >= 15 && audio_turbo_tsfx(t) ? abk_bank(path, g_pturbob, 8) : 0;
    printf("turbo sounds: %s (row %d, turbo level %d), %d clips\n", path[0] ? path : "none (no turbo sound)", row,
           turbo_lvl(g_pturbo_lvl), n);
    return n;
}

/* Road noise / wind / nitrous: the clips each game event references. An
 * ABK carries its events as compiled EA patch modules (export table at
 * header +0x38 -> descriptor +8/+0xc = state template); sample-player nodes
 * in a template hold "00 00 03 00 ff 00 00 00" then the clip index.
 *   FX_ROADNOISE -> clip 0; FX_WIND -> clips 0, 1, 2 (light .. strong);
 *   FX_NITROUS -> clips 0, 1, 2 (by envelope: 1 engage, 0 burn loop,
 *   2 release); FX_PURGE ("SND: NitrousPurge" 0x45f2d0, the nitrous
 *   held at a standstill, 0x5ecdb0) the same way: 4 engage, 3 loop,
 *   5 release. */
static Clip g_road_clip[14], g_wind_clip[3], g_nos_clip[3], g_purge_clip[3];

/* ---- front-end sounds (SoundMgr 0x458520): an id < 0x17 plays that
   sample of GLOBAL/FE_COMMON_MB.abk (the FE_Common object, PlayCommonSample),
   0x17..0x5d plays FE/FE_MB.abk sample id - 0x17 (PlayFrontEndSample).
   FE_COMMON is loaded whole; FE_MB samples on first use. */
#define FE_COMMON_N 0x17
#define FE_MB_N (0x5e - 0x17)
/* by bank sound; the id -> bank sound maps are the PlayCommonSample /
   PlayFrontEndSample players' sample lists (member 0 = the id goes
   straight to the players' list index, clamped to the list's end) */
static Clip g_fecom[32], g_femb[80];
static int g_fecom_map[FE_COMMON_N], g_femb_map[FE_MB_N];
static char g_femb_path[512];
static int abk_bank_sel(const char *path, Clip *out, int max, int want);
static int abk_list(const char *path, const char *cls, int ply, int *out, int max);
/* list[min(id, n - 1)] (SNDAEMSI_playerplaybank) */
static void fe_map(const char *path, const char *cls, int *map, int nmap) {
    int lst[96], n = abk_list(path, cls, 0, lst, 96);
    for (int i = 0; i < nmap; i++) map[i] = n > 0 ? lst[i < n ? i : n - 1] : 0;
}
#define FE_VOICES 4
static struct { const Clip *volatile c; float pos; } g_fev[FE_VOICES];
static volatile int g_game_mute;

int audio_load_fe_banks(const char *dataroot) {
    char path[512];
    snprintf(path, sizeof path, "%s/SOUND/GLOBAL/FE_COMMON_MB.abk", dataroot);
    int n = abk_bank_sel(path, g_fecom, 32, -1);
    fe_map(path, "PlayCommonSample", g_fecom_map, FE_COMMON_N);
    snprintf(g_femb_path, sizeof g_femb_path, "%s/SOUND/FE/FE_MB.abk", dataroot);
#if OPENUG2_REVERB
    reverb_load(dataroot);   /* SOUND/FXEDIT: the reverb patches (reverb.c) */
#endif
    for (int i = 0; i < 80; i++) clip_free(&g_femb[i]);
    fe_map(g_femb_path, "PlayFrontEndSample", g_femb_map, FE_MB_N);
    printf("audio: FE_COMMON_MB %d samples; id -> bank sound:", n);
    for (int i = 0; i < FE_COMMON_N; i++) printf(" %d", g_fecom_map[i]);
    printf("; FE_MB id 0x17.. ->");
    for (int i = 0; i < FE_MB_N; i++) printf(" %d", g_femb_map[i]);
    printf("\n");
    return n;
}

void audio_fe_play(int id) {
    const Clip *c = NULL;
    if (id < 0) return;
    if (id < FE_COMMON_N) { int b = g_fecom_map[id]; c = b > 0 && b < 32 ? &g_fecom[b] : NULL; }
    else if (id < 0x5e) {
        int b = g_femb_map[id - FE_COMMON_N];
        Clip *k = b > 0 && b < 80 ? &g_femb[b] : NULL;
        if (k && !k->s && g_femb_path[0]) abk_bank_sel(g_femb_path, g_femb, 80, b);
        c = k;
    }
    if (!c || !c->s || !c->n) return;
    /* a free voice, else the oldest (furthest in) */
    int v = 0;
    for (int i = 0; i < FE_VOICES; i++) {
        if (!g_fev[i].c) { v = i; break; }
        if (g_fev[i].pos > g_fev[v].pos) v = i;
    }
    g_fev[v].c = NULL;
    __sync_synchronize();
    g_fev[v].pos = 0.0f;
    __sync_synchronize();
    g_fev[v].c = c;
}

/* EAXSound::PlayCameraSnapShot: EAXSound+8 = 1; SFX_Common::UpdateParams then
   releases the last FX_Camera and starts a new one -- CSIS FX_Camera in
   IG_GLOBAL/FX_Misc_MB.abk, its variant table = clip 0 (a new shot cuts the old) */
static char g_fxmisc_path[512];
static Clip g_camsnap;
void audio_camera_snapshot(void) {
    if (!g_camsnap.s && g_fxmisc_path[0]) abk_clip(g_fxmisc_path, 0, &g_camsnap);
    if (!g_camsnap.s || !g_camsnap.n) return;
    int v = -1;
    for (int i = 0; i < FE_VOICES && v < 0; i++) if (g_fev[i].c == &g_camsnap) v = i;
    if (v < 0) {
        v = 0;
        for (int i = 0; i < FE_VOICES; i++) {
            if (!g_fev[i].c) { v = i; break; }
            if (g_fev[i].pos > g_fev[v].pos) v = i;
        }
    }
    g_fev[v].c = NULL;
    __sync_synchronize();
    g_fev[v].pos = 0.0f;
    __sync_synchronize();
    g_fev[v].c = &g_camsnap;
}

void audio_pause_game(int on)
{
#ifdef OPENUG2_SIM_PRE_H
    if (getenv("OPENUG2_SIM_MUTELOG") && !g_game_mute != !on) printf("audio: game sounds %s\n", on ? "off" : "on");   /* test aid */
#endif
    g_game_mute = on;
}
static volatile float g_lv_master = 1.0f, g_lv_sfx = 1.0f, g_lv_engine = 1.0f, g_lv_tire = 1.0f,
                      g_lv_music = 1.0f;
static volatile int g_lv_stereo = 1;
void audio_set_levels(float master, float sfx, float engine, float tire, float music, int stereo) {
    g_lv_master = master; g_lv_sfx = sfx; g_lv_engine = engine; g_lv_tire = tire;
    g_lv_music = music; g_lv_stereo = stereo;
}

static void fe_voices_mix(float *acc, int n) {
    for (int v = 0; v < FE_VOICES; v++) {
        const Clip *c = g_fev[v].c;
        if (!c) continue;
        float pos = g_fev[v].pos, step = c->rate / 44100.0f;
        for (int i = 0; i < n; i++) {
            if (pos >= (float)c->n - 1.0f) { c = NULL; break; }
            acc[i] += clip_at(c, pos);
            pos += step;
        }
        g_fev[v].pos = pos;
        if (!c) g_fev[v].c = NULL;
    }
}

/* SetupLoadData 0x465830: table 0x7ed1a0 {Nitrous_00, Nitrous_01} by the
   nitrous level (obj +0xac): 2 or 3 -> 1, else 0 */
static int nos_bank_of(int level) { return level == 2 || level == 3; }
/* the player's FX_NITROUS / FX_PURGE clips from bank b (no audio_hold:
   the callers hold or run before audio_init) */
static int pnos_load(const char *dataroot, int b) {
    char path[512];
    g_nos_voice.c = NULL; g_purge_voice.c = NULL;
    for (int i = 0; i < 3; i++) { clip_free(&g_nos_clip[i]); clip_free(&g_purge_clip[i]); }
    /* FX_NITROUS (both banks): player 0 = list position 2 (bank sound 3),
       state 1 in the template = the engage; players 2/3 = position 0 (bank
       sound 1) = the burn loops; player 1 = position 1 (bank sound 2),
       started by the release member = the release. abk_clips index = bank
       sound - 1: engage 2, loop 0, release 1 (p2A 10-31d; it had engage and
       release swapped) */
    static const int nos_ids[3] = { 2, 0, 1 };
    snprintf(path, sizeof path, "%s/SOUND/NOS/Nitrous_0%d_MB.abk", dataroot, b);
    int n = abk_clips(path, nos_ids, 3, g_nos_clip);
    {   /* FX_PURGE: player 0 = position 5 (bank sound 6), state 1 = the
           engage; players 1/2 = position 3 (bank 4) the loops; player 3 =
           position 4 (bank 5), started by the release member = the release */
        static const int purge_ids[3] = { 5, 3, 4 };
        abk_clips(path, purge_ids, 3, g_purge_clip); }
    g_pnos_bank = b;
    unsigned bytes = 0;
    for (int i = 0; i < 3; i++) bytes += (g_nos_clip[i].n + g_purge_clip[i].n) * 2u;
    printf("nitrous sounds: player Nitrous_0%d (nitrous level %d), engage/loop/release %u/%u/%u samples, %u KB PCM\n",
           b, g_pnos_lvl, g_nos_clip[0].n, g_nos_clip[1].n, g_nos_clip[2].n, bytes / 1024);
    return n;
}

void audio_set_player_perf(int turbo_level, int nos_level) {
    int tchg = turbo_lvl(turbo_level) != turbo_lvl(g_pturbo_lvl);
    g_pturbo_lvl = turbo_level; g_pnos_lvl = nos_level;
    if (!g_proot[0]) return;                     /* nothing loaded yet: the loaders read the levels */
    int b = nos_bank_of(nos_level);
    int treload = tchg && g_pturbo_row >= 0 && pturbo_id(g_pturbo_row, turbo_level) != g_pturbo_rec;
    if (b == g_pnos_bank && !treload) return;
    audio_hold(1);
    if (b != g_pnos_bank) pnos_load(g_proot, b);
    if (treload) turbo_load_row(g_proot, g_pturbo_row);   /* by the row it last loaded */
    audio_hold(0);
}

int audio_load_env_banks(const char *dataroot) {
    char path[512]; int n = 0;
    for (int i = 0; i < 14; i++) clip_free(&g_road_clip[i]);
    for (int i = 0; i < 3; i++) clip_free(&g_wind_clip[i]);
    snprintf(g_proot, sizeof g_proot, "%s", dataroot);
    /* FX_ROADNOISE loops = variant table +0xe18 (bank entries 1..7 = clips 0..6),
       its +0xe70 table (clips 7..10), FX_ROADNOISE_TRANS = +0xea4 (clips 11..13);
       played by carsfx.c (CARSFX_RoadNoise) as set AFX_ROAD */
    static const int road_ids[14] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 }, wind_ids[3] = { 0, 1, 2 }, nos_ids[3] = { 2, 0, 1 };
    snprintf(path, sizeof path, "%s/SOUND/IG_GLOBAL/ROADNOISE_00_MB.abk", dataroot);
    int nroad = abk_clips(path, road_ids, 14, g_road_clip);
    n += nroad > 0;
    snprintf(path, sizeof path, "%s/SOUND/IG_GLOBAL/WIND_00_MB.abk", dataroot);
    n += abk_clips(path, wind_ids, 3, g_wind_clip);
    /* the player's nitrous bank by its nitrous level (audio_set_player_perf) */
    n += pnos_load(dataroot, nos_bank_of(g_pnos_lvl));
    printf("environment sounds: %d of 7 clips (road %d of 14 clips, clip 0 %u, wind %u/%u/%u, nitrous engage/loop/release "
           "= bank sounds %d/%d/%d (%u/%u/%u samples), purge = %d/%d/%d)\n", n,
           nroad, g_road_clip[0].n, g_wind_clip[0].n, g_wind_clip[1].n, g_wind_clip[2].n,
           nos_ids[0] + 1, nos_ids[1] + 1, nos_ids[2] + 1, g_nos_clip[0].n, g_nos_clip[1].n, g_nos_clip[2].n, 6, 4, 5);
    return n;
}

/* ---- the other cars' engines (g_carvoice, set by carsfx.c) ---- */
AudioCarVoice g_carvoice[AUDIO_CARVOICES];
int audio_car_row(const char *carname) { return car_audio_row(carname); }
/* an SPU engine bank: [0] idle, [1..3] accel L/M/H, [4..6] decel L/M/H
   (the layout audio_load_engine_bank reads) */
typedef struct { Clip c[7]; int ok; } AiBank;
static AiBank g_aibank[3 + AUDIO_ADDON_AIBANKS];   /* 3.. = the add-on cars' own (audio_load_ai_addon_banks) */
static Clip g_traffic_clip;
/* audio thread: each voice's loop cursors, smoothed gain, filter state */
typedef struct { float pos[7], gain, lp; } CarVoiceState;
static CarVoiceState g_cvs[AUDIO_CARVOICES];

int audio_load_ai_banks(const char *dataroot, const int *slot, int n) {
    static const int want[7] = { 0, 1, 2, 3, 4, 5, 6 };
    int ok = 0;
    for (int b = 0; b < 3; b++) {
        for (int k = 0; k < 7; k++) clip_free(&g_aibank[b].c[k]);
        g_aibank[b].ok = 0;
        if (b >= n || slot[b] < 0) continue;
        char path[512];
        snprintf(path, sizeof path, "%s/SOUND/ENGINE/CAR_%02d_ENG_MB_SPU.abk", dataroot, audio_slot_file(slot[b]));
        int got = abk_clips(path, want, 7, g_aibank[b].c);
        g_aibank[b].ok = got == 7;
        ok += g_aibank[b].ok;
        printf("car sounds: AI engine bank %d = slot %d, CAR_%02d_ENG_MB_SPU (%d of 7 loops)\n", b, slot[b],
               audio_slot_file(slot[b]), got);
    }
    memset(g_cvs, 0, sizeof g_cvs);
    return ok;
}

/* F7: an add-on car's own AI engine bank in the same 7-loop layout. MW has its own
   CAR_xx_ENG_MB_SPU.abk (the car's stock engineaudio's AI bank). Carbon has no AI banks: its
   loops come out of the car's own Gnsu20 sweeps (engine + exhaust layer), each loop a run of
   whole engine cycles around the band's rpm, every cycle resampled to the run's mean period so
   the loop holds one pitch and joins on a cycle boundary; the clip's rate is set so the mixer's
   rpm / ENG_CENTER step plays it at its real rpm. Never a UG2 stand-in. */
static int sweep_loop(const GinsuSweep *s, float rpm, Clip *out) {
    memset(out, 0, sizeof *out);
    if (!s->samples || s->n_grain < 8) return 0;
    float r = rpm < s->rpm_min ? s->rpm_min : rpm > s->rpm_max ? s->rpm_max : rpm;
    float c = gin_cyc(s, (double)gin_pos_at(s, r));
    int ncyc = (int)lrintf(0.12f * r / 60.0f); if (ncyc < 3) ncyc = 3; if (ncyc > s->n_grain - 2) ncyc = s->n_grain - 2;
    int c0 = (int)floorf(c) - ncyc / 2;
    if (c0 < 0) c0 = 0; if (c0 + ncyc > s->n_grain) c0 = s->n_grain - ncyc;
    uint32_t a = s->grain[c0], b = s->grain[c0 + ncyc];
    if (b <= a + 16u * (uint32_t)ncyc || b > s->total_samples) return 0;
    int P = (int)lrintf((float)(b - a) / (float)ncyc), n = P * ncyc;
    out->s = (int16_t *)malloc(((size_t)n + 1) * 2);
    if (!out->s) return 0;
    for (int k = 0; k < ncyc; k++) {
        double g0 = s->grain[c0 + k], g1 = s->grain[c0 + k + 1];
        for (int i = 0; i < P; i++) {
            double x = g0 + (g1 - g0) * (double)i / (double)P;
            long j = (long)x; float f = (float)(x - (double)j);
            out->s[k * P + i] = (int16_t)lrintf(gin_smp(s, j) * 32767.0f * (1.0f - f) + gin_smp(s, j + 1) * 32767.0f * f);
        }
    }
    out->s[n] = out->s[0];
    out->n = (uint32_t)n + 1; out->loop_start = 0; out->loop_end = (uint32_t)n;
    /* the run plays at the rpm the sweep was at there; the mixer's step assumes `rpm` */
    float at = gin_rpm_at(s, (float)(a + b) * 0.5f);
    out->rate = (float)s->sample_rate * (at > 100.0f ? rpm / at : 1.0f);
    return 1;
}
/* the second layer's loop added in, stretched to the first's length */
static void loop_mix_in(Clip *dst, const Clip *src) {
    if (!dst->s || !src->s || src->loop_end < 2) return;
    uint32_t n = dst->loop_end;
    for (uint32_t i = 0; i <= n; i++) {
        float x = (float)i / (float)n * (float)src->loop_end;
        uint32_t j = (uint32_t)x; float f = x - (float)j;
        float v = src->s[j] + (j < src->loop_end ? (src->s[j + 1] - src->s[j]) * f : 0.0f);
        float m = ((float)dst->s[i] + v) * 0.5f;
        dst->s[i] = (int16_t)(m > 32767.0f ? 32767.0f : m < -32768.0f ? -32768.0f : m);
    }
}
static int sweep_bank(const char *carname, AiBank *bk) {
    GinsuSweep sw[2][2]; memset(sw, 0, sizeof sw);   /* [layer][accel, decel] */
    char acl[512], dcl[512];
    int layers = 0;
    for (int L = 0; L < 2; L++)
        if (addcar_engine_gin(carname, L, acl, dcl, sizeof acl) && gin_load(acl, &sw[L][0]) && gin_load(dcl, &sw[L][1])) layers |= 1 << L;
    int got = 0;
    if (layers & 1) {
        static const float rpm[7] = { ENG_IDLE_RPM, 1500.0f, 4000.0f, 7000.0f, 1500.0f, 4000.0f, 7000.0f };
        for (int k = 0; k < 7; k++) {
            int d = k >= 4;
            if (!sweep_loop(&sw[0][d], rpm[k], &bk->c[k])) continue;
            got++;
            if (layers & 2) { Clip x; if (sweep_loop(&sw[1][d], rpm[k], &x)) { loop_mix_in(&bk->c[k], &x); clip_free(&x); } }
        }
    }
    for (int L = 0; L < 2; L++) { free_sweep(&sw[L][0]); free_sweep(&sw[L][1]); }
    return got;
}
#include "cbai_gin.inc"   /* a Carbon add-on opponent's 4-voice Ginsu (OPENUG2_CB_AI_GINSU) */
int audio_load_ai_addon_banks(const char *const *cars, int n) {
    static const int want[7] = { 0, 1, 2, 3, 4, 5, 6 };
    int ok = 0;
    for (int b = 0; b < AUDIO_ADDON_AIBANKS; b++) {
        AiBank *bk = &g_aibank[3 + b];
        for (int k = 0; k < 7; k++) clip_free(&bk->c[k]);
        bk->ok = 0;
        /* H5: an MW car's AI engine is CARSFX_AEMSEngine: its CAR_<CarID>_ENG_MB_EE patch (SPU_or_EE 1, MW PC
           0x4E8880); its sounds here, the patch in carsfx.c ai_ee_update */
        for (int v = 0; v < AUDIO_FXVOICES; v++) if (g_fxvoice[v].set == AFX_AIEE + b) g_fxvoice[v].on = 0;   /* the AI turbo load after it resets the mixer states */
        for (int k = 0; k < 16; k++) clip_free(&g_aiee_clip[b][k]);
        g_aiee_n[b] = 0;
        if (b < n && cars[b] && addcar_mwhyb(cars[b])) {
            char ep[512];
            if (addcar_ee_path(cars[b], 0, ep, sizeof ep)) g_aiee_n[b] = abk_bank(ep, g_aiee_clip[b], 16);
            printf("car sounds: AI EE bank %d = add-on %s, %d sounds\n", b, cars[b], g_aiee_n[b]);
        }
        cbg_free_bank(b);
        if (b >= n || !cars[b]) continue;
        char path[512];
        int got;
        const char *how;
        if (addcar_ai_spu_path(cars[b], path, sizeof path)) { got = abk_clips(path, want, 7, bk->c); how = path; }
        else if (cbg_load_bank(b, cars[b])) { got = 7; how = "its own engine sweeps (4-voice Ginsu)"; }
        else { got = sweep_bank(cars[b], bk); how = "its own engine sweeps"; }
        bk->ok = got == 7;
        if (!bk->ok) for (int k = 0; k < 7; k++) clip_free(&bk->c[k]);
        ok += bk->ok;
        printf("car sounds: AI engine bank %d = add-on %s from %s (%d of 7 loops)\n", 3 + b, cars[b], how, got);
    }
    return ok;
}

int audio_load_traffic_clip(const char *dataroot) {
    char path[512];
    clip_free(&g_traffic_clip);
    snprintf(path, sizeof path, "%s/SOUND/IG_GLOBAL/TRAFFIC_MB.abk", dataroot);
    int n = abk_clip(path, 0, &g_traffic_clip);
    printf("car sounds: traffic loop %u samples at %.0f Hz (loop %u..%u)\n", g_traffic_clip.n,
           g_traffic_clip.rate, g_traffic_clip.loop_start, g_traffic_clip.loop_end);
    return n;
}

/* ---- the other cars' sample effects (g_fxvoice, set by carsfx.c) ---- */
AudioFxVoice g_fxvoice[AUDIO_FXVOICES];
static Clip g_env_clip[8], g_woosh_clip[16], g_collall[94], g_scrape_clip, g_splash_clip;
typedef struct { Clip c[8]; } AiTurboBank;   /* by bank index */
static AiTurboBank g_aiturbo[8];
/* audio thread: cursor (negative = delay still running), last trig seen,
   smoothed gain */
typedef struct { float pos, gain; unsigned trig; int live; } FxVoiceState;
static FxVoiceState g_fvs[AUDIO_FXVOICES];

int audio_row_turbo(int row, int level) { return row >= 0 && row < 33 ? k_row_turbo[row][turbo_lvl(level)] : 0; }

int audio_load_carfx_banks(const char *dataroot, const int *coll, int ncoll) {
    char path[512]; int n = 0;
    static const int ids[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
    for (int i = 0; i < 8; i++) clip_free(&g_env_clip[i]);
    for (int i = 0; i < 16; i++) clip_free(&g_woosh_clip[i]);
    for (int i = 0; i < 94; i++) clip_free(&g_collall[i]);
    snprintf(path, sizeof path, "%s/SOUND/IG_GLOBAL/ENV_COMMON_MB.abK", dataroot);
    int ne = abk_clips(path, ids, 8, g_env_clip);
    if (!ne) {   /* the EXE spells it .abK; case-sensitive file systems */
        snprintf(path, sizeof path, "%s/SOUND/IG_GLOBAL/ENV_COMMON_MB.abk", dataroot);
        ne = abk_clips(path, ids, 8, g_env_clip);
    }
    snprintf(path, sizeof path, "%s/SOUND/IG_GLOBAL/MB_Stitch_Whoosh.abk", dataroot);
    int nw = abk_clips(path, ids, 16, g_woosh_clip);
    int want[94] = { 0 }, nwant = 0;
    for (int i = 0; i < ncoll; i++) {
        int dup = 0;
        for (int j = 0; j < nwant; j++) dup |= want[j] == coll[i];
        if (!dup && coll[i] >= 0 && coll[i] < 94) want[nwant++] = coll[i];
    }
    Clip tmp[94]; memset(tmp, 0, sizeof tmp);
    snprintf(path, sizeof path, "%s/SOUND/IG_GLOBAL/MB_Stich_Collision.abk", dataroot);
    int nc = abk_clips(path, want, nwant, tmp);
    for (int j = 0; j < nwant; j++) g_collall[want[j]] = tmp[j];
    clip_free(&g_scrape_clip);
    snprintf(path, sizeof path, "%s/SOUND/IG_GLOBAL/FX_Misc_MB.abk", dataroot);
    snprintf(g_fxmisc_path, sizeof g_fxmisc_path, "%s", path);
    int ns = abk_clip(path, 1, &g_scrape_clip);           /* the FX_Scrape patch's variant table: bank entry 2 */
    /* SND_BarrelSplash = FX_ROADNOISE_TRANS variant 3: that patch's variant
       table (the 2nd, file +0xe70) holds bank entries 8..11, so entry 11 = clip 10 */
    clip_free(&g_splash_clip);
    snprintf(path, sizeof path, "%s/SOUND/IG_GLOBAL/ROADNOISE_00_MB.abk", dataroot);
    int nsp = abk_clip(path, 10, &g_splash_clip);
    n = ne + nw + nc + ns + nsp;
    printf("car effects: ENV_COMMON %d of 8, woosh %d of 16, collision %d of %d clips, scrape %d, barrel splash %d\n",
           ne, nw, nc, nwant, ns, nsp);
    memset(g_fvs, 0, sizeof g_fvs);
    return n;
}

static int abk_bank(const char *path, Clip *out, int max);
int audio_load_ai_turbo_banks(const char *dataroot, const int *tbank, int n) {
    int ok = 0;
    for (int b = 0; b < 8; b++) {
        for (int k = 0; k < 8; k++) clip_free(&g_aiturbo[b].c[k]);
        char path[512];
        if (b >= n || !audio_turbo_path(tbank[b], dataroot, path, sizeof path)) continue;
        int got = abk_bank(path, g_aiturbo[b].c, 8);   /* FX_TURBO's list: bank sounds 1..5 */
        ok += got > 0;
        printf("car sounds: AI turbo bank %d = %s (%d sounds)\n", b, path, got);
    }
    for (int v = 0; v < AUDIO_FXVOICES; v++) g_fvs[v].live = 0;
    return ok;
}

/* every sound of an .abk bank by its bank index: the BNKl header's u16
   count at +6 and its table at +0x14 (entry i = self-relative offset of
   sound i's PT header, 0 = none). Entry 0 is 0 in every bank of the game,
   so abk_clips' running index k is bank sound k + 1; the AEMS patches'
   sample lists name bank sounds. */
static int abk_bank_sel(const char *path, Clip *out, int max, int want) {
    for (int i = 0; i < max; i++) if (want < 0 || i == want) clip_free(&out[i]);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *d = len > 0x40 ? (unsigned char *)malloc((size_t)len) : NULL;
    if (!d || fread(d, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(d); return 0; }
    fclose(f);
    long boff = !memcmp(d, "ABKC", 4) ? (long)rd32(d + 0x18) : -1;
    if (boff < 0 || boff + 0x18 > len || memcmp(d + boff, "BNKl", 4)) {   /* F7: a Carbon S10A bank */
        int n = 0;
        if (boff >= 0 && max > 1) {
            Clip tmp[32]; memset(tmp, 0, sizeof tmp);
            s10a_decode(d, len, tmp, 32);
            for (int i = 1; i < max && i <= 32; i++) {
                if ((want < 0 || i == want) && tmp[i - 1].s) { out[i] = tmp[i - 1]; tmp[i - 1].s = NULL; n++; }
            }
            for (int i = 0; i < 32; i++) free(tmp[i].s);
        }
        free(d); return n;
    }
    int loaded = bnkl_decode(d, len, boff, out, max, want);
    free(d);
    return loaded;
}
/* the sounds of the BNKl at boff by bank index (entry 0 is 0) */
static int bnkl_decode(const unsigned char *d, long len, long boff, Clip *out, int max, int want) {
    int cnt = d[boff + 6] | d[boff + 7] << 8, loaded = 0;
    for (int i = 0; i < cnt && i < max; i++) {
        long a = boff + 0x14 + 4 * i;
        if ((want >= 0 && i != want) || a + 4 > len || !rd32(d + a)) continue;
        long p = a + (long)rd32(d + a);
        if (p < 0 || p + 0x40 > len || memcmp(d + p, "PT\0\0", 4)) continue;
        uint32_t off = 0, count = 0, rate = 22050, ls = 0, le = 0;
        long q = p + 4;
        while (q < p + 0x40) {
            int tag = d[q++];
            if (tag == 0xFF || tag == 0xFE) break;
            if (tag == 0xFD) continue;
            int nlen = d[q++]; uint32_t v = 0;
            for (int k = 0; k < nlen && k < 4; k++) v = v << 8 | d[q + k];
            q += nlen;
            if (tag == 0x84) rate = v; else if (tag == 0x85) count = v;
            else if (tag == 0x88) off = v; else if (tag == 0x86) ls = v;
            else if (tag == 0x87) le = v;
        }
        if (!count || !off || boff + (long)off + (long)count / 2 > len) continue;
        out[i].s = (int16_t *)malloc(count * sizeof(int16_t));
        if (!out[i].s) continue;
        eaxa_decode(d + boff + off, out[i].s, count);
        out[i].n = count; out[i].rate = (float)rate;
        out[i].loop_start = ls < count ? ls : 0;
        out[i].loop_end = le > ls && le < count ? le : 0;
        loaded++;
    }
    return loaded;
}
static int abk_bank(const char *path, Clip *out, int max) { return abk_bank_sel(path, out, max, -1); }

/* the sample list of player ply of the AEMS class cls (the module
   descriptor = class entry of the header +0x38 table + 0x20; its players'
   template offsets at +0x18; a player's +4 = its list {n, n x {bank byte,
   bank sound, ?}}): out[pos] = the bank sound list position pos plays
   (0 = none). Returns the list length. */
static int abk_list(const char *path, const char *cls, int ply, int *out, int max) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *d = len > 0x40 ? (unsigned char *)malloc((size_t)len) : NULL;
    if (!d || fread(d, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(d); return 0; }
    fclose(f);
    int n = 0;
    long t = (long)rd32(d + 0x38);
    int nc = !memcmp(d, "ABKC", 4) && t > 0 && t + 4 <= len ? (int)rd32(d + t) : 0;
    for (int k = 0; k < nc && t + 16 + 12 * k <= len; k++) {
        long c = (long)rd32(d + t + 4 + 12 * k), nm = (long)rd32(d + t + 8 + 12 * k);
        if (nm <= 0 || nm + 4 + (long)strlen(cls) >= len || strcmp((const char *)d + nm + 4, cls)) continue;
        if (c <= 0 || c + 0x40 > len || ply >= d[c + 0x20]) break;
        long po = (long)rd32(d + c + 0x28) + (long)rd32(d + c + 0x38 + 4 * ply);
        long lst = po > 0 && po + 8 <= len ? (long)rd32(d + po + 4) : 0;
        if (lst <= 0 || lst + 4 > len) break;
        int cnt = (int)rd32(d + lst);
        for (int i = 0; i < cnt && i < max && lst + 16 + 12 * i <= len; i++)
            out[n++] = d[lst + 4 + 12 * i] == 0 ? (int)rd32(d + lst + 8 + 12 * i) : 0;
        break;
    }
    free(d);
    return n;
}

static Clip g_swtn_clip[32], g_pnos_clip[2][16], g_pskid_clip[2][16], g_prain_clip[16], g_pwind_clip[16], g_pmain_clip[32];
int audio_load_patch_bank(int set, const char *path) {
    Clip *c = set == AFX_PNOS ? g_pnos_clip[0] : set == AFX_PNOS1 ? g_pnos_clip[1] : set == AFX_PSKID ? g_pskid_clip[0] :
              set == AFX_PSKID1 ? g_pskid_clip[1] :
              set == AFX_PRAIN ? g_prain_clip : set == AFX_PWIND ? g_pwind_clip : set == AFX_PMAIN ? g_pmain_clip : NULL;
    if (!c) return 0;
    int max = set == AFX_PMAIN ? 32 : 16;
    audio_hold(1);
    for (int v = 0; v < AUDIO_FXVOICES; v++) if (g_fxvoice[v].set == set) { g_fxvoice[v].on = 0; g_fvs[v].live = 0; }
    int n = 0;
    if (path) n = abk_bank(path, c, max);
    else for (int i = 0; i < max; i++) clip_free(&c[i]);
    audio_hold(0);
    if (set == AFX_PNOS || set == AFX_PNOS1) {   /* the bank's PCM (the Vita's audio budget) */
        unsigned bytes = 0;
        for (int i = 0; i < max; i++) bytes += c[i].n * 2u;
        printf("[aipatch] nitrous set %d: %d sounds, %u KB PCM%s\n", set - AFX_PNOS, n, bytes / 1024, path ? "" : " (freed)");
    }
    if (set == AFX_PSKID || set == AFX_PSKID1) {
        unsigned bytes = 0;
        for (int i = 0; i < max; i++) bytes += c[i].n * 2u;
        printf("[aipatch] skid set %d: %d sounds, %u KB PCM%s\n", set - AFX_PSKID, n, bytes / 1024, path ? "" : " (freed)");
    }
    return n;
}

/* EA-XAS v1 (the S10A banks): 0x4c-byte frames of 128 samples, 4 groups of 32. Group g's u32 LE
   header at +4g packs the same fields as a v0 frame (coef index, hist2, shift, hist1; both history
   samples are output), its 30 nibbles are byte 0x10 + g + 4 row, high nibble first. (Layout checked
   against vgmstream's ea_xas_decoder.c as a format reference; no code copied.) */
static void xas1_decode(const unsigned char *d, int16_t *out, uint32_t nsamp) {
    static const float XC1[4] = { 0.0f, 0.9375f, 1.796875f, 1.53125f };
    static const float XC2[4] = { 0.0f, 0.0f, -0.8125f, -0.859375f };
    uint32_t n = 0;
    while (n < nsamp) {
        for (int g = 0; g < 4 && n < nsamp; g++) {
            uint32_t h = rd32(d + 4 * g);
            int ci = h & 15, shift = (h >> 16) & 15;
            float p2 = (int16_t)(h & 0xFFF0), p1 = (int16_t)((h >> 16) & 0xFFF0);
            out[n++] = (int16_t)p2;
            if (n < nsamp) out[n++] = (int16_t)p1;
            for (int r = 0; r < 15 && n < nsamp; r++) {
                int b = d[0x10 + g + 4 * r];
                for (int hi = 1; hi >= 0 && n < nsamp; hi--) {
                    int nib = hi ? b >> 4 : b & 15;
                    if (nib > 7) nib -= 16;
                    float v = (float)((nib * 4096) >> shift) + p1 * XC1[ci] + p2 * XC2[ci];
                    if (v > 32767.0f) v = 32767.0f; if (v < -32768.0f) v = -32768.0f;
                    p2 = p1; p1 = v;
                    out[n++] = (int16_t)v;
                }
            }
        }
        d += 0x4c;
    }
}
static uint32_t rd32be(const unsigned char *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
/* the S10A sample block of a Carbon .abk: entry k -> c[k] (mono XAS v1); returns the count */
static int s10a_decode(const unsigned char *d, long len, Clip *c, int max) {
    int got = 0;
    long b = -1;
    for (long i = 0x40; d && i + 12 <= len; i += 4) if (!memcmp(d + i, "S10A", 4)) { b = i; break; }
    int n = b >= 0 ? (int)rd32be(d + b + 8) : 0;
    for (int k = 0; k < n && k < max && b + 16 + 4 * k <= len; k++) {
        long o = (long)rd32be(d + b + 12 + 4 * k);
        if (o <= 0 || b + o + 16 > len) continue;           /* 0xffffffff: an empty slot */
        const unsigned char *h = d + b + o;
        uint32_t w0 = rd32be(h), w1 = rd32be(h + 4);
        int codec = (w0 >> 24) & 15, lp = (w1 >> 29) & 1;
        uint32_t ns = w1 & 0x1fffffff, ls = lp ? rd32be(h + 8) : 0;
        if (codec != 4 || (w0 >> 30) || ((w0 >> 18) & 0x3f) || !ns || ns > 4u << 20) continue;   /* mono XAS v1 only */
        int16_t *pcm = (int16_t *)malloc((size_t)ns * 2);
        if (!pcm) continue;
        /* the SNS blocks: u32 BE {flag 0x80 = last, size 24 bits incl. this header}, u32 samples, frames */
        long q = b + o + 8 + 4 * lp;
        uint32_t at = 0;
        while (at < ns && q + 8 <= len) {
            uint32_t bh = rd32be(d + q), bs = bh & 0xffffff, bn = rd32be(d + q + 4);
            if (bs < 8 || q + (long)bs > len) break;
            if (bn > ns - at) bn = ns - at;
            if ((long)((bn + 127) / 128) * 0x4c > (long)bs - 8) break;
            xas1_decode(d + q + 8, pcm + at, bn);
            at += bn; q += bs;
            if (bh & 0x80000000u) break;
        }
        if (at < ns) memset(pcm + at, 0, (size_t)(ns - at) * 2);
        c[k].s = pcm; c[k].n = ns; c[k].rate = (float)(w0 & 0x3ffff);
        c[k].loop_start = lp ? (ls < ns ? ls : 0) : 0; c[k].loop_end = lp ? ns : 0;
        got++;
    }
    return got;
}

static Clip g_ee_clip[2][16];
int audio_load_ee_bank(int set, const unsigned char *d, long len) {
    if (set != AFX_EEENG && set != AFX_EEEXH) return 0;
    Clip *c = g_ee_clip[set - AFX_EEENG];
    audio_hold(1);
    for (int v = 0; v < AUDIO_FXVOICES; v++) if (g_fxvoice[v].set == set) { g_fxvoice[v].on = 0; g_fvs[v].live = 0; }
    for (int i = 0; i < 16; i++) clip_free(&c[i]);
    /* H5: an MW EE bank (CAR_xx_ENG_MB_EE, CAR_TRANNY) carries a BNKl: its sounds by bank index, as the
       UG2 / MW patches' sample lists name them; a Carbon one the S10A after the patch */
    long boff = d && len > 0x40 && !memcmp(d, "ABKC", 4) ? (long)rd32(d + 0x18) : -1;
    int mwb = boff > 0 && boff + 0x18 <= len && !memcmp(d + boff, "BNKl", 4);
    int got = !d ? 0 : mwb ? bnkl_decode(d, len, boff, c, 16, -1) : s10a_decode(d, len, c, 16), n = got;
    audio_hold(0);
    unsigned kb = 0;
    for (int i = 0; i < 16; i++) kb += c[i].n * 2u / 1024;
    if (d) printf("audio: EE bank %d: %d of %d sounds, %u KB PCM\n", set - AFX_EEENG, got, n, kb);
    return got;
}
/* xmix (carsfx.c): the player add-on car's DMix on its Ginsu voices, set on the main thread */
static volatile float g_xd_gain[2] = { 1.0f, 1.0f }, g_xd_lpf[2] = { 25000.0f, 25000.0f }, g_xd_pmul = 1.0f;
void audio_addon_dmix(const float gain[2], const float lpf[2], float pmul) {
    for (int i = 0; i < 2; i++) { g_xd_gain[i] = gain ? gain[i] : 1.0f; g_xd_lpf[i] = lpf ? lpf[i] : 25000.0f; }
    g_xd_pmul = pmul > 0.0f ? pmul : 1.0f;
}
/* the mixmap inputs of the player's add-on car's SFXCTLs: SFXCTL_Physics' PhysicsRPM and accelerating
   flag, SFXCTL_Shifting's state, SFXCTL_HybridMotor's AvgDeltaRPM and AccelDeltaRPMThreshold */
int audio_addon_ctl(float *prpm, int *acc, int *updis, int *shift, float *dlast, float *dthr) {
    const EngineSynthState *e = &g_engine;
    if (!g_mwc.d) return 0;
    *prpm = g_mwc.prpm; *acc = g_mwc.acc; *updis = g_mwc.sst == SH_UP_DIS; *shift = g_mwc.sst != SH_NONE;
    if (e->mwhyb) { *dlast = ma_val(&g_mwc.dlt); *dthr = ((const AcMwHyb *)e->mwhyb)->v.adt; }
    else if (e->hyb) { *dlast = 0.25f * (e->hdr[0] + e->hdr[1] + e->hdr[2] + e->hdr[3]); *dthr = ((const AcHyb *)e->hyb)->l[0].v.f100; }
    else { *dlast = 0.0f; *dthr = 0.0f; }
    return 1;
}
int audio_hyb_ee(int L, int *rpm, int *thr, int *vol, int *o70) {
    const EngineSynthState *e = &g_engine;
    if (e->mwhyb && L == 0) {   /* H5: MW CARSFX_GinsuEngine::SetEngineParams: the scaled rpm, torque x 10.24, m_EngVolAEMS */
        /* o70 = m_EngVolRedLine (Csis::CAR MAX_RPM, the redline voice; UpdateVolumeRedlining) */
        *rpm = (int)e->hl[0].p; *thr = (int)(e->hT * 10.24f); *vol = (int)e->hl[0].o34; *o70 = g_mwc.d ? (int)g_mwc.redv : 0;
        return 1;
    }
    if (!e->hyb || L < 0 || L > 1) return 0;
    *rpm = (int)e->hl[L].p; *thr = (int)(e->hT * 10.24f); *vol = (int)e->hl[L].o34; *o70 = (int)e->hl[L].o70;
    return 1;
}

int audio_load_swtn_bank(const char *path, unsigned *loops) {
    for (int v = 0; v < AUDIO_FXVOICES; v++) if (g_fxvoice[v].set == AFX_SWTN) g_fvs[v].live = 0;
    int n = abk_bank(path, g_swtn_clip, 32);
    unsigned m = 0;
    for (int i = 0; i < 32; i++) if (g_swtn_clip[i].loop_end > 0) m |= 1u << i;
    if (loops) *loops = m;
    return n;
}

static const Clip *fx_clip(int set, int k) {
    if (k < 0) return NULL;
    switch (set) {
    case AFX_ENV:   return k < 8 ? &g_env_clip[k] : NULL;
    case AFX_WOOSH: return k < 16 ? &g_woosh_clip[k] : NULL;
    case AFX_COLL:  return k < 94 ? &g_collall[k] : NULL;
    case AFX_NOS:   /* g_nos_clip holds engage, loop, release: k = 0 loop, 1 engage, 2 release */
        return k == 0 ? &g_nos_clip[1] : k == 1 ? &g_nos_clip[0] : k == 2 ? &g_nos_clip[2] : NULL;
    case AFX_SKID:  return k == 0 ? &g_skid_clip : k <= 4 ? &g_skidk[k - 1] : NULL;
    case AFX_SCRAPE: return k == 0 ? &g_scrape_clip : NULL;
    case AFX_SPLASH: return k == 0 ? &g_splash_clip : NULL;
    case AFX_ROAD:  return k < 14 ? &g_road_clip[k] : NULL;
    case AFX_SWTN:  return k < 32 ? &g_swtn_clip[k] : NULL;
    case AFX_PNOS:  return k < 16 ? &g_pnos_clip[0][k] : NULL;
    case AFX_PNOS1: return k < 16 ? &g_pnos_clip[1][k] : NULL;
    case AFX_PSKID: return k < 16 ? &g_pskid_clip[0][k] : NULL;
    case AFX_PSKID1: return k < 16 ? &g_pskid_clip[1][k] : NULL;
    case AFX_PRAIN: return k < 16 ? &g_prain_clip[k] : NULL;
    case AFX_PWIND: return k < 16 ? &g_pwind_clip[k] : NULL;
    case AFX_PMAIN: return k < 32 ? &g_pmain_clip[k] : NULL;
    case AFX_EEENG: return k < 16 ? &g_ee_clip[0][k] : NULL;
    case AFX_EEEXH: return k < 16 ? &g_ee_clip[1][k] : NULL;
    case AFX_PTURBOB: return k < 8 ? &g_pturbob[k] : NULL;
    case AFX_AIEE: case AFX_AIEE + 1: case AFX_AIEE + 2: case AFX_AIEE + 3:
    case AFX_AIEE + 4: case AFX_AIEE + 5: case AFX_AIEE + 6: case AFX_AIEE_END:
        return k < 16 ? &g_aiee_clip[set - AFX_AIEE][k] : NULL;
    case AFX_PTURBO: return k == 0 ? &g_turbo_whine : k <= 3 ? &g_bov_clip[k - 1] : NULL;
    default:
        if (set >= AFX_TURBO && set < AFX_TURBO + 8 && k < 8) return &g_aiturbo[set - AFX_TURBO].c[k];
        return NULL;
    }
}

int audio_fx_loop(int set, int k) {
    const Clip *c = fx_clip(set, k);
    return c && c->loop_end > 0;
}

/* one buffer of an effect voice into acc[0..n) (mid) and side[0..n) (right
   minus left, halved): the clip at the voice's pitch, gain ramped across the
   buffer, equal-power pan */
/* The player add-on car's engine layers (its Ginsu voices and EE patches) against UG2's mix: at full
   throttle in a race the UG2 engine voice measures ~0.13 RMS, a Carbon car's four Ginsu voices + both EE
   patches ~0.25-0.35 (their samples are mastered near full scale; with the rest of the mix they clipped
   on the Vita), an MW car's ~0.16-0.2 (sim OPENUG2_SETRMS / ENGRAW, 11-30). A port level match. */
static float addon_eng_trim(void) {
    return g_engine.hyb ? 0.4f : g_engine.mwhyb ? 0.8f : 1.0f;
}
static void fx_voice_mix(int v, float *acc, float *side, int n) {
    AudioFxVoice *fv = &g_fxvoice[v];
    FxVoiceState *st = &g_fvs[v];
    unsigned trig = fv->trig;
    const Clip *c = fx_clip(fv->set, fv->clip);
    if (trig != st->trig) {
        st->trig = trig;
        st->pos = -fv->delay * 44100.0f;
        st->live = 1;
        st->gain = 0.0f;
    }
    if (!fv->on || !st->live || !c || !c->n) { st->gain = 0.0f; return; }
    float g1 = fv->gain;
    if (!(g1 > 0.0f)) g1 = 0.0f;
    if (g1 > 4.0f) g1 = 4.0f;
    if (fv->set == AFX_EEENG || fv->set == AFX_EEEXH) g1 *= addon_eng_trim();
    float pitch = fv->pitch;
    if (!(pitch > 0.25f && pitch < 4.0f)) pitch = 1.0f;
    float step = c->rate / 44100.0f * pitch;
    int loop = fv->loop;
    float p = fv->pan, km = 1.0f, ks = 0.0f;
    if (p > 1e-3f || p < -1e-3f) {             /* gL/gR = cos/sin of (p+1)pi/4, x sqrt2 */
        if (p > 1.0f) p = 1.0f; if (p < -1.0f) p = -1.0f;
        float a = (p + 1.0f) * 0.785398f, gl = cosf(a) * 1.414214f, gr = sinf(a) * 1.414214f;
        km = 0.5f * (gl + gr); ks = 0.5f * (gr - gl);
    }
    float g0 = st->gain, dg = (g1 - g0) / (float)n;
    if (g0 == 0.0f && g1 == 0.0f) {
        /* silent for the whole buffer: every sample would add 0, so only
           the cursor moves -- the same steps as below (loop_next's wrap,
           the one-shot's end), without reading or mixing the clip */
        uint32_t ls = c->loop_end ? c->loop_start : 0, le = c->loop_end ? c->loop_end : c->n - 1;
        for (int i = 0; i < n; i++) {
            if (st->pos < 0.0f) {
                st->pos += 1.0f;
                if (st->pos > 0.0f) st->pos = 0.0f;
                continue;
            }
            if (loop) {
                if (st->pos >= (float)le || st->pos < 0.0f) st->pos = (float)ls;
                st->pos += step;
                if (st->pos >= (float)le) st->pos -= (float)(le - ls);
            } else {
                if (st->pos >= (float)c->n - 1.0f) { st->live = 0; fv->done = 1; break; }
                st->pos += step;
            }
        }
        return;                               /* st->gain stays 0 = g1 */
    }
    for (int i = 0; i < n; i++) {
        g0 += dg;
        if (st->pos < 0.0f) {                 /* the stitch delay */
            st->pos += 1.0f;
            if (st->pos > 0.0f) st->pos = 0.0f;
            continue;
        }
        float s;
        if (loop) s = loop_next(c, &st->pos, step);
        else {
            if (st->pos >= (float)c->n - 1.0f) { st->live = 0; fv->done = 1; break; }
            s = clip_at(c, st->pos);
            st->pos += step;
        }
        s *= g0 * 0.6f;                      /* the traffic engine's level */
        acc[i] += s * km;
        side[i] += s * ks;
    }
    st->gain = g1;
}

/* one buffer of a car voice, added into acc[0..n). The loops play like the
   player's .abk path (idle below ~2200 rpm, 3 rpm bands, accel vs decel by
   load), at the voice's pitch; then the 1-pole low-pass. */
static void car_voice_mix(int v, float *acc, float *side, int n) {
    AudioCarVoice *cv = &g_carvoice[v];
    CarVoiceState *st = &g_cvs[v];
    int on = cv->on, bank = cv->bank;
    if (cbg_mix(v, acc, side, n)) return;   /* a Carbon add-on opponent: its own 4-voice Ginsu */
    float g1 = on ? cv->gain : 0.0f;
    if (g1 > 4.0f) g1 = 4.0f;
    if (g1 < 1e-4f && st->gain < 1e-4f) { st->gain = 0.0f; return; }
    float pitch = cv->pitch, rpm = cv->rpm, load = cv->load, fc = cv->cutoff;
    if (!(pitch > 0.25f && pitch < 4.0f)) pitch = 1.0f;
    if (load < 0.0f) load = 0.0f; if (load > 1.0f) load = 1.0f;
    const Clip *cl[7]; float step[7], w[7]; int nl = 0, idx[7];
    float lvl;
    if (bank < 0) {                       /* traffic: FX_TRAFFIC's loop */
        if (!g_traffic_clip.n) return;
        cl[0] = &g_traffic_clip; idx[0] = 0; w[0] = 1.0f;
        step[0] = g_traffic_clip.rate / 44100.0f * pitch; nl = 1;
        lvl = 0.6f;
    } else {
        if (bank >= 3 + AUDIO_ADDON_AIBANKS || !g_aibank[bank].ok) return;
        const AiBank *b = &g_aibank[bank];
        float wb[3]; eng_band_weights(rpm, wb);
        float wi = (2200.0f - rpm) / 1200.0f;
        if (wi < 0) wi = 0; if (wi > 1) wi = 1;
        if (wi > 1e-3f) { cl[nl] = &b->c[0]; idx[nl] = 0; w[nl] = wi;
                          step[nl++] = rpm / ENG_IDLE_RPM * b->c[0].rate / 44100.0f * pitch; }
        for (int k = 0; k < 3; k++)
            for (int a = 0; a < 2; a++) {
                float ww = wb[k] * (1.0f - wi) * (a ? 1.0f - load : load);
                int j = a ? 4 + k : 1 + k;
                if (ww < 1e-3f) continue;
                cl[nl] = &b->c[j]; idx[nl] = j; w[nl] = ww;
                step[nl++] = rpm / ENG_CENTER[k] * b->c[j].rate / 44100.0f * pitch;
            }
        lvl = 1.6f * 0.6f;                /* the player's .abk gain at a mid master volume */
    }
    float al = fc >= 20000.0f ? 1.0f : 1.0f - expf(-6.2831853f * (fc > 50.0f ? fc : 50.0f) / 44100.0f);
    float p = cv->pan, km = 1.0f, ks = 0.0f;
    if (p > 1e-3f || p < -1e-3f) {             /* as fx_voice_mix */
        if (p > 1.0f) p = 1.0f; if (p < -1.0f) p = -1.0f;
        float a = (p + 1.0f) * 0.785398f, gl = cosf(a) * 1.414214f, gr = sinf(a) * 1.414214f;
        km = 0.5f * (gl + gr); ks = 0.5f * (gr - gl);
    }
    float g0 = st->gain, dg = (g1 - g0) / (float)n;
    for (int i = 0; i < n; i++) {
        float s = 0.0f;
        for (int l = 0; l < nl; l++) s += loop_next(cl[l], &st->pos[idx[l]], step[l]) * w[l];
        st->lp += (s - st->lp) * al;
        g0 += dg;
        acc[i] += st->lp * g0 * lvl * km;
        side[i] += st->lp * g0 * lvl * ks;
    }
    st->gain = g1;
}

void audio_impact(float strength) {
    g_impact_used = 1;
    if (strength > g_impact_req) g_impact_req = strength;
}

/* a full-screen movie's sound (IG_PlayMovie): while set, the mixer plays
   it alone (the front end and the songs are stopped under a movie) */
static int (*volatile g_movie_pull)(void *u, float *lr, int n, int rate);
static void *volatile g_movie_user;
void audio_set_movie(int (*pull)(void *u, float *lr, int n, int rate), void *u) {
    if (pull) { g_movie_user = u; __sync_synchronize(); g_movie_pull = pull; return; }
    g_movie_pull = NULL;
    __sync_synchronize();
    audio_hold(1);      /* a callback still inside the old source has returned */
    audio_hold(0);
    g_movie_user = NULL;
}
void audio_hold(int on) {
    if (!g_audio_live) return;
    if (on) {
        g_audio_held = 0;
        __sync_synchronize();
        g_audio_hold = 1;
        __sync_synchronize();
        /* hold is set before busy is read and the mixer sets busy before it reads
           hold (both fenced): once busy is seen 0, every later callback sees the
           hold. A paused device (no callbacks) returns at once. One buffer is
           ~23 ms of audio and mixes in a few ms; 2 s means the mixer is stuck. */
        int i = 0;
        for (; i < 2000 && g_mix_busy; i++) SDL_Delay(1);
        if (i >= 2000) printf("audio: hold timed out with the mixer still busy (2 s)\n");
    } else {
        g_audio_hold = 0;
        __sync_synchronize();
    }
}

/* the game's speech (speech.c, GameSpeech's stream): mono s16 at its own
   rate, mixed on top of the game sound (not exclusive like the movie); it
   stops with the game sound under audio_pause_game */
static int (*volatile g_speech_pull)(void *u, int16_t *mono, int n);
static void *volatile g_speech_user;
static volatile int g_speech_rate = 22050;
static volatile float g_lv_speech = 1.0f;
void audio_set_speech(int (*pull)(void *u, int16_t *mono, int n), void *u, int rate) {
    if (pull) {
        g_speech_pull = NULL;
        __sync_synchronize();
        audio_hold(1); audio_hold(0);   /* the mixer has left any old source */
        g_speech_user = u; g_speech_rate = rate > 0 ? rate : 22050;
        __sync_synchronize();
        g_speech_pull = pull;
        return;
    }
    g_speech_pull = NULL;
    __sync_synchronize();
    audio_hold(1);
    audio_hold(0);
    g_speech_user = NULL;
}
void audio_set_speech_level(float v) { g_lv_speech = v; }
float audio_speech_gain(void) { return g_lv_master * g_lv_speech; }
/* linear resample of the pull to 44100 into acc[0..n) (audio thread) */
static int speech_mix(float *acc, int n) {   /* 1 = a clip is playing (SFXObj_Speech) */
    static int16_t buf[8192 + 4];
    static int have;
    static double pos;
    int (*pull)(void *, int16_t *, int) = g_speech_pull;
    static int live;   /* the last pull wrote samples */
    if (!pull) { have = 0; pos = 0.0; return live = 0; }
    double step = (double)g_speech_rate / 44100.0;
    int need = (int)(pos + n * step) + 2;
    if (need > 8192) need = 8192;
    if (need > have) {
        int got = pull(g_speech_user, buf + have, need - have);
        if (got < 0) got = 0;
        if (got < need - have)   /* a short read is silence, never the buffer's old samples (GitHub #47) */
            memset(buf + have + got, 0, sizeof(int16_t) * (size_t)(need - have - got));
        live = got > 0; have = need;
    }
    for (int i = 0; i < n; i++) {
        int i0 = (int)pos;
        if (i0 + 1 >= have) break;
        float fr = (float)(pos - i0);
        acc[i] = (buf[i0] * (1.0f - fr) + buf[i0 + 1] * fr) / 32768.0f;
        pos += step;
    }
    int used = (int)pos;
    if (used > have) used = have;
    memmove(buf, buf + used, sizeof(int16_t) * (size_t)(have - used));
    have -= used; pos -= used;
    return live;
}

static float clip_at(const Clip *c, float pos) {
    uint32_t i0 = (uint32_t)pos;
    if (i0 + 1 >= c->n) return 0.0f;
    float fr = pos - (float)i0;
    return (c->s[i0]*(1.0f-fr) + c->s[i0+1]*fr) / 32768.0f;
}

int carsfx_curve(unsigned type, unsigned x, int db);   /* carsfx.h: 0x468160 */
/* MAPOUTPUT.mxb map 0 (class-0 objects) master levels, mB: Music ch0 -1100,
   ch1 -900, SFX_Common (FE_COMMON sounds) -200; the player car's map 1 master
   is -300 and the port's 0.62 car gain stands for it. ch0 = front end / ch1 =
   in game follows their duck triggers (evt 11 FE speech -> ch0, evt 9 in-game
   speech -> ch1): GUESS (GAPS.md Audio). */
#define MIX_REF_MB   (-300)
#define MUS_FE_MB    (-1100)
#define MUS_IG_MB    (-900)
#define AMB_MB       (-200)   /* master 4, out 0x40000020 = SFXObj_Ambience (InitSFX: sub type 2) */
static float mb_gain(int mb) { return powf(10.0f, (float)mb / 2000.0f); }
/* the speech level: GetMasterVolume(1) = master * speech (GC 0x8007b23c) */
#define SPEECH_MIX 1.0f
/* Speech ducking = the mixmap's NFSEvtMixCtl ATR events (GC UpdateEvtMixCtl
   800b6ab8 / UpdateATREvent 800b68b4), triggered by SFXObj_Speech::UpdateParams
   (GC 800a3668): field 0 = speech playing in the front end (GameFlow state 3),
   field 1 = speech playing in game. Range scaled by MasterVol +0x2c
   (speech * master). Env word: time (w & 0xfff) * 16.667 ms, curve (w >> 12) & 0xf.
   Only map 0 (music, FE sounds, ambience, NIS) has speech triggers: the cars'
   map 1 is never ducked. Env_Duck / IntensityVsDucking are not used for it. */
typedef struct { int range; unsigned att, rel; int on, lvl0, out, env; float t, trel; } MixEvt;
static MixEvt g_evt_mus_fe = { -810, 0x8005, 0x8011 },   /* evt 11 -> Music ch0 */
              g_evt_mus_ig = { -1320, 0x8003, 0x802f },  /* evt 9 -> sub1 (clamp -1320) -> ch1 */
              g_evt_fe_ig = { -900, 0x2005, 0x2011 },    /* evt 2 -> SFX_Common */
              g_evt_fe_fe = { -689, 0x2008, 0x2011 };    /* evt 5 -> SFX_Common */
/* The cars' mixmap events and ctls (map 1 / 3 / 5, e.g. the sputter's
   ASR 0xa1013000 ducking master 0x40010000) run in carsfx.c md_update;
   the player's engine reads their sum as g_eng_dyn_mb. */
volatile int g_speech_state;
static volatile int g_fe_side = 1;
void audio_set_frontend(int fe) { g_fe_side = fe ? 1 : 0; }
/* the front end (title, main menu, shops, crib) has no game sound: only its
   own sounds, the speech and the music, as the pause menu (the dyno run under
   its chart screen excepted -- main.c decides) */
static volatile int g_fe_quiet;
void audio_fe_quiet(int on) { g_fe_quiet = on ? 1 : 0; }
static void evt_atr(MixEvt *e, int trig) {   /* UpdateATREvent */
    float A = (float)(e->att & 0xfff) * 16.666670f, R = (float)(e->rel & 0xfff) * 16.666670f, x;
    unsigned w;
    if (A <= e->t) {
        if (trig) {
            if (e->trel != 0.0f) { e->trel = 0.0f; e->on = 1; e->lvl0 = e->out; e->env = 0x7fff; e->t = 0.0f; return; }
            e->env = 0; e->trel = 0.0f; e->t = A; e->on = 0; e->lvl0 = 0; return;
        }
        if (e->trel == 0.0f) e->trel = e->t;
        float el = e->t - e->trel;
        if (R < el) { e->lvl0 = 0; e->env = 0x7fff; e->trel = 0.0f; e->on = 0; e->t = 0.0f; return; }
        x = 32767.0f - el * 32767.0f / R; w = e->rel;
    } else {
        if (!trig) { e->env = 0; e->on = 1; e->lvl0 = e->out; e->t = A; return; }
        x = e->t * 32767.0f / A; w = e->att;
    }
    int c = carsfx_curve((w >> 12) & 0xf, (unsigned)(int)x, 0);
    e->env = e->range < 0 ? c : 0x7fff - c;
}
static void evt_asr(MixEvt *e, unsigned sus) {   /* UpdateASREvent 800b6708: a one-shot pulse */
    float A = (float)(e->att & 0xfff) * 16.666670f, S = (float)(sus & 0xfff) * 16.666670f,
          R = (float)(e->rel & 0xfff) * 16.666670f, x;
    unsigned w;
    if (A <= e->t) {
        if (e->t - A <= S) { e->env = 0; return; }
        float el = e->t - (A + S);
        if (R <= el) { e->env = 0x7fff; e->t = 0.0f; return; }
        x = 32767.0f - el * 32767.0f / R; w = e->rel;
        if (x < 0.0f) x = 0.0f; if (x > 32767.0f) x = 32767.0f;
    } else { x = e->t * 32767.0f / A; w = e->att; }
    int c = carsfx_curve((w >> 12) & 0xf, (unsigned)(int)x, 0);
    e->env = e->range < 0 ? c : 0x7fff - c;
}
/* UpdateEvtMixCtl: the event's level in mB (0 = idle); sus >= 0 = ASR */
static int evt_update2(MixEvt *e, int trig, float dt, float scale, int sus) {
    if (e->t == 0.0f && !trig) { e->on = 0; e->trel = 0.0f; return e->out = 0; }
    e->t += dt * 1000.0f;
    if (sus >= 0) evt_asr(e, (unsigned)sus); else evt_atr(e, trig);
    float k = (32767.0f - (float)e->env) * (1.0f / 32768.0f);
    int o;
    if (!e->on) o = (int)(k * (float)e->range);
    else if (!trig) o = (int)(k * (float)e->lvl0);
    else o = (int)(k * (float)(e->range - e->lvl0)) + e->lvl0;
    e->out = o;
    return (int)(scale * (float)o);
}
static int evt_update(MixEvt *e, int trig, float dt, float scale) { return evt_update2(e, trig, dt, scale, -1); }
static volatile int g_duck_log_mus, g_duck_log_fe;   /* last levels, for the sim log */
void audio_duck_levels(int *mus, int *fe) { if (mus) *mus = g_duck_log_mus; if (fe) *fe = g_duck_log_fe; }
#ifdef OPENUG2_SIM_PRE_H
/* sim aid (OPENUG2_SIM_WAV): each bus's level every 0.1 s as "[mix]" lines
   -- the ducks (mB), the speech flag, RMS / peak dBFS of music, speech, the
   effect voices and the car voices (the bus gains applied) */
static int g_simwav;
static double g_sm_acc[4], g_sm_pk[4]; static int g_sm_n, g_sm_sp; static unsigned g_sm_t;
static double g_rv_us, g_rv_e, g_rv_es; static int g_rv_live, g_rv_n;   /* OPENUG2_REVERB_LOG: the reverb's share of the mixer, its level */
static void sim_mix_stats(const float *mus, float lvmus, const float *spk, float lvsp, const float *fxb,
                          const float *cars, float lvfx, int n, int ncar, int sp_on, int dmus, int dfe)
{
    if (!g_simwav) return;
    for (int i = 0; i < n; i++) {
        float x[4] = { 0.5f * (mus[i * 2] + mus[i * 2 + 1]) * lvmus, i < ncar ? spk[i] * lvsp : 0.0f,
                       i < ncar ? fxb[i] * lvfx : 0.0f, i < ncar ? cars[i] * lvfx : 0.0f };
        for (int k = 0; k < 4; k++) { g_sm_acc[k] += x[k] * x[k]; if (fabsf(x[k]) > g_sm_pk[k]) g_sm_pk[k] = fabsf(x[k]); }
    }
    g_sm_n += n; g_sm_sp |= sp_on;
    if (g_sm_n < 4410) return;
    double r[4], p[4];
    for (int k = 0; k < 4; k++) { r[k] = 10.0 * log10(g_sm_acc[k] / g_sm_n + 1e-12); p[k] = 20.0 * log10(g_sm_pk[k] + 1e-9); }
    printf("[mix] t %.1f speech %d duck mus %d fe %d | dB rms/peak mus %.1f/%.1f speech %.1f/%.1f fx %.1f/%.1f cars %.1f/%.1f\n",
           g_sm_t / 10.0, g_sm_sp, dmus, dfe, r[0], p[0], r[1], p[1], r[2], p[2], r[3], p[3]);
    memset(g_sm_acc, 0, sizeof g_sm_acc); memset(g_sm_pk, 0, sizeof g_sm_pk);
    g_sm_n = 0; g_sm_sp = 0; g_sm_t++;
}
#endif
static void audio_mix_body(void *ud, Uint8 *stream, int len);
static void audio_mix(void *ud, Uint8 *stream, int len) {
    g_mix_busy = 1;
    __sync_synchronize();
    audio_mix_body(ud, stream, len);
    __sync_synchronize();
    g_mix_busy = 0;
}
static void audio_mix_body(void *ud, Uint8 *stream, int len) {
    (void)ud;
    if (g_audio_hold) {   /* a reload is swapping the data under us */
        memset(stream, 0, (size_t)len);
        __sync_synchronize();
        g_audio_held = 1;
        return;
    }
    {   float req = g_impact_req;
        if (req > 0.0f) {
            g_impact_req = 0.0f;
            /* a new hit replaces the playing one once it has sounded for
               80 ms, or at once when clearly harder */
            if (g_coll_cur < 0 || g_coll_age > 0.08f || req > g_coll_vol + 0.2f) {
                g_rng = g_rng*1664525u + 1013904223u;
                int k = (int)(g_rng >> 16) % 6 + (req < 0.35f ? 6 : 0);
                if (g_coll[k].n) {
                    g_coll_cur = k; g_coll_pos = 0.0f; g_coll_age = 0.0f;
                    g_coll_vol = 0.35f + 0.65f * (req > 1.0f ? 1.0f : req);
                }
            }
        }
    }
    {   int ev = g_shift_event;
        if (ev) {
            g_shift_event = 0;
            g_shift_which = ev > 0 ? 0 : 1;
            if (!g_shift_clip[g_shift_which].n) g_shift_which = 0;
            if (g_shift_clip[g_shift_which].n) g_shift_pos = 0.0f;
        }
    }
    int (*mpull)(void *, float *, int, int) = g_movie_pull;   /* read once (CR1): a close can clear it */
    if (mpull) {   /* IG_PlayMovie: the movie's own sound, nothing else */
        __sync_synchronize();   /* pairs with audio_set_movie's user-then-pull */
        void *muser = g_movie_user;
        static float mv[2 * 4096];
        int16_t *o = (int16_t *)stream;
        int nm = len / 4;
        if (nm > 4096) nm = 4096;
        memset(stream, 0, (size_t)len);
        memset(mv, 0, sizeof(float) * 2 * (size_t)nm);
        mpull(muser, mv, nm, 44100);
        for (int i = 0; i < 2 * nm; i++) {
            float x = mv[i] * g_lv_master;
            if (x > 1.0f) x = 1.0f; if (x < -1.0f) x = -1.0f;
            o[i] = (int16_t)(x * 32767.0f);
        }
        return;
    }
    static float hit = 0.0f, lp = 0.0f;
    int16_t *out = (int16_t *)stream;
    int n = len / 4;                 /* stereo S16: the effects centred, the music in stereo */
    static float mus[2 * 4096];
    if (n > 4096) n = 4096;
    memset(mus, 0, sizeof(float) * 2 * (size_t)n);
    music_mix(mus, n, 44100);
    static float hp = 0.0f; static double sq = 0.0;
    EngineSynthState *e = &g_engine;
    float target = e->target_rpm, load = e->load, master = e->master_volume;
    float road = g_road_vol, skid = g_skid;
    float spd = g_speed_frac;
    if (spd < 0.0f) spd = 0.0f; if (spd > 1.0f) spd = 1.0f;
    int nos_on = g_nitro && g_nos_clip[1].n;
    if (nos_on != g_aux.nos_was) {   /* engage / release one-shot */
        const Clip *k = nos_on ? &g_nos_clip[0] : &g_nos_clip[2];
        if (k->n && (nos_on || g_aux.nos_vol > 0.1f)) {
            g_nos_voice.c = k; g_nos_voice.pos = 0.0f;
            g_nos_voice.vol = nos_on ? 1.0f : g_aux.nos_vol;
        }
        g_aux.nos_was = nos_on;
    }
    int purge_on = g_purge && g_purge_clip[1].n;
    if (purge_on != g_aux.purge_was) {
        const Clip *k = purge_on ? &g_purge_clip[0] : &g_purge_clip[2];
        if (k->n && (purge_on || g_aux.purge_vol > 0.1f)) {
            g_purge_voice.c = k; g_purge_voice.pos = 0.0f;
            g_purge_voice.vol = purge_on ? 1.0f : g_aux.purge_vol;
        }
        g_aux.purge_was = purge_on;
    }
    if (g_hit > hit) hit = g_hit; g_hit = 0.0f;   /* latch a new collision */
    static float cars[4096], fe[4096];
    int ncar = n < 4096 ? n : 4096;
    memset(fe, 0, sizeof(float) * (size_t)ncar);
    fe_voices_mix(fe, ncar);
    /* the speech first: its playing flag triggers the map-0 ducks */
    static float fxb[4096], fxs[4096], spk[4096], cars_s[4096];
    memset(spk, 0, sizeof(float) * (size_t)ncar);
    const int sp_on = speech_mix(spk, ncar);   /* the speech stream runs over the front end too (crib / FE calls) */
    const int fes = g_fe_side;
    g_speech_state = sp_on ? (fes ? 1 : 2) : 0;   /* SFXObj_Speech +4 / +8 for carsfx.c's events */
    const float dts = (float)n / 44100.0f, dsc = g_lv_speech * g_lv_master;
    /* both events run every buffer (their release outlives a FE/IG switch);
       evt 9 reaches ch1 through sub1, clamped to -1320 */
    int d_mfe = evt_update(&g_evt_mus_fe, sp_on && fes, dts, dsc),
        d_mig = evt_update(&g_evt_mus_ig, sp_on && !fes, dts, dsc),
        d_fe = evt_update(&g_evt_fe_ig, sp_on && !fes, dts, dsc) + evt_update(&g_evt_fe_fe, sp_on && fes, dts, dsc);
    d_mig += g_mus_ext_mb;   /* sub1's car-class inputs (nitrous, collisions, jump cam, speed ctl) */
    if (d_mig < -1320) d_mig = -1320;
    if (d_mig > 0) d_mig = 0;   /* sub1's up 0 */
    const int dmus = fes ? d_mfe : d_mig;
    g_duck_log_mus = dmus; g_duck_log_fe = d_fe;
    /* an ambience bed on the stream channel: SetupAmbientStreams sets the
       stream's volume from SFXObj_Ambience's output (map 0 master 4,
       0x40000020, -200 mB: the SFX slider (MasterVol f3 = settings +0x10,
       PC 0x471a23), the speech ducks evt 2 / 5 = d_fe), not the music
       object's (the music sliders f0 / f1). Its class-1 inputs (dyn 9,
       evts 0x17 / 0x18) join from carsfx.c (g_amb_ext_mb); the master
       clamps to [-level - 10000, +level] */
    const int bed = music_ambience_bed() >= 0;
    int d_amb = AMB_MB + d_fe + g_amb_ext_mb;
    if (d_amb > -AMB_MB) d_amb = -AMB_MB;
    if (d_amb < AMB_MB - 10000) d_amb = AMB_MB - 10000;
    const float lvm = g_lv_master,
                lvmus = bed ? 0.62f * mb_gain(d_amb - MIX_REF_MB) * g_lv_sfx * g_lv_master
                            : 0.62f * mb_gain((fes ? MUS_FE_MB : MUS_IG_MB) - MIX_REF_MB + dmus) * g_lv_music * g_lv_master,
                gfe = mb_gain(d_fe);   /* the FE_COMMON sounds' duck */
    if (!g_lv_stereo)   /* Mono: both channels the songs' mid */
        for (int i = 0; i < n; i++) mus[i * 2] = mus[i * 2 + 1] = 0.5f * (mus[i * 2] + mus[i * 2 + 1]);
    const float lvsp = SPEECH_MIX * g_lv_speech * lvm;
    if (g_game_mute || g_fe_quiet) {   /* paused / front end: the front-end sounds, the speech and the music only */
#ifdef OPENUG2_SIM_PRE_H
        sim_mix_stats(mus, lvmus, spk, lvsp, fe, fe, 0.62f * lvm * gfe, n, ncar, sp_on, dmus, d_fe);
#endif
        for (int i = 0; i < n; i++)
            for (int c = 0; c < 2; c++) {
                float x = fe[i] * 0.62f * lvm * gfe + (i < ncar ? spk[i] * lvsp : 0.0f) + mus[i * 2 + c] * lvmus;
                if (x > 1.0f) x = 1.0f; if (x < -1.0f) x = -1.0f;
                out[i * 2 + c] = (int16_t)(x * 32767.0f);
            }
        return;
    }
    memset(cars, 0, sizeof(float) * (size_t)ncar);
    memset(fxb, 0, sizeof(float) * (size_t)ncar);
    memset(fxs, 0, sizeof(float) * (size_t)ncar);
    memset(cars_s, 0, sizeof(float) * (size_t)ncar);
#ifdef OPENUG2_SIM_PRE_H
    {   /* sim only (OPENUG2_SND_TIMERS): the mixer's time on the car voices, the MW AI EE voices (607..670), the rest */
        static int on = -1; static double tc, te, tf, ts; static long nsm;
        if (on < 0) on = getenv("OPENUG2_SND_TIMERS") != NULL;
        if (on) {
            struct timespec t0, t1, t2, t3;
            timespec_get(&t0, TIME_UTC);
            for (int v = 0; v < AUDIO_CARVOICES; v++) car_voice_mix(v, cars, cars_s, ncar);
            timespec_get(&t1, TIME_UTC);
            for (int v = 0; v < 607; v++) fx_voice_mix(v, fxb, fxs, ncar);
            timespec_get(&t2, TIME_UTC);
            for (int v = 607; v < AUDIO_FXVOICES; v++) fx_voice_mix(v, fxb, fxs, ncar);
            timespec_get(&t3, TIME_UTC);
#define TSUS(a) ((double)(a).tv_sec * 1e6 + (double)(a).tv_nsec * 1e-3)
            tc += TSUS(t1) - TSUS(t0); tf += TSUS(t2) - TSUS(t1); te += TSUS(t3) - TSUS(t2);
#undef TSUS
            nsm += ncar;
            if (nsm >= 44100L * 10) {
                ts = (double)nsm / 44100.0;
                printf("[mixtime] %% of a core over %.1f s: car voices %.3f, fx 0..606 %.3f, MW AI EE fx 607..670 %.3f\n",
                       ts, tc / ts * 1e-4, tf / ts * 1e-4, te / ts * 1e-4);
                tc = te = tf = 0.0; nsm = 0;
            }
        } else {
            for (int v = 0; v < AUDIO_CARVOICES; v++) car_voice_mix(v, cars, cars_s, ncar);
            for (int v = 0; v < AUDIO_FXVOICES; v++) fx_voice_mix(v, fxb, fxs, ncar);
        }
    }
#else
    for (int v = 0; v < AUDIO_CARVOICES; v++) car_voice_mix(v, cars, cars_s, ncar);
    for (int v = 0; v < AUDIO_FXVOICES; v++) fx_voice_mix(v, fxb, fxs, ncar);
#endif
    if (!g_lv_stereo) {                                                  /* Mono */
        memset(fxs, 0, sizeof(float) * (size_t)ncar);
        memset(cars_s, 0, sizeof(float) * (size_t)ncar);
    }
    const float lve = g_lv_engine, lvt = g_lv_tire, lvs = g_lv_sfx;
    /* master 0x40010000's mixmap inputs (sub 5: sputter / bottom-out /
       nitrous / collision / traffic ducks, the speech duck, the view ctl) */
    master *= mb_gain(g_eng_dyn_mb);
#ifdef OPENUG2_SIM_PRE_H
    sim_mix_stats(mus, lvmus, spk, lvsp, fxb, cars, lvs * 0.62f * lvm, n, ncar, sp_on, dmus, d_fe);
#endif
#if OPENUG2_REVERB
    static float rvin[4096], rvl[4096], rvr[4096], pre[2 * 4096], rvw0;
    const int rv_on = g_reverb_on;
    const float rvw1 = rv_on ? reverb_send_level() : 0.0f, rvdw = (rvw1 - rvw0) / (float)(n > 0 ? n : 1);
    float rvw = rvw0;
#endif
    for (int i = 0; i < n; i++) {
        /* engine inertia: revs chase the target (~110ms), load a bit faster */
        e->current_rpm  += (target - e->current_rpm)  * 0.0002f;
        e->current_load += (load   - e->current_load) * 0.0005f;
        float w[3]; eng_band_weights(e->current_rpm, w);
        float eng = 0.0f;
        if (e->gin.has_gin_data) {
            /* native Gnsu20 path (GitHub #16), as the game's GinsuSynthesis
               (PC 0x466d30, GC HandlePacketRelease 800b0908): each sweep's
               recording plays on at its own rate (its own cycles one after
               another, not one cycle repeated), in 11 ms packets; where the rpm
               sits in it glides there in 6 packets (UpdateFrequency, 60 ms);
               when the playback is a whole engine cycle off it jumps by whole
               cycles with a 0.5 ms crossfade. 11-20 played one recorded cycle
               per engine cycle with no crossfade: the same cycle over and over
               between rpm steps (the steps players still heard in 0.2.1). The
               60 ms glide replaces the ~110 ms easing the rpm had here, which
               smoothed the rev limiter's bounce away. Accel/decel sweeps
               crossfade by load. */
            Ginsu20State *g = &e->gin;
            /* the rpm the sweeps play (0x47c3f8 -> ctl +0xf8): the engine
               rpm on the sound's 1000..10000 scale (SFXCTL_Physics 0x484c50:
               (tach - idle) / (limiter - idle) x 9000 + 1000) onto the engine
               slot's recorded min..max. Several decel recordings only cover
               high revs (Bronco_DCL 4629-5748): below its range the coast
               sound hands over to the accel sweep instead of playing a
               high-rev note at idle. */
            float lo = e->rpm_lo, hi = e->rpm_hi;
            if (!(hi > lo + 1.0f)) { lo = ENG_IDLE_RPM; hi = ENG_REDLINE_RPM; }
            float trr = -1.0f;   /* this sample's 60 Hz update: the rpm on 0..1, else -1 */
            if (g->navg == 0 || ++g->tick >= 735) {   /* the game's sound update, 60 Hz */
                g->tick = 0;
                float rf = (target - lo) / (hi - lo);
                if (rf < 0.0f) rf = 0.0f; if (rf > 1.0f) rf = 1.0f;
                float rs = 1000.0f + rf * 9000.0f;   /* SFXCTL_Physics +0x48 */
                float cur = rs;   /* (+0x128, GetRPM 0x45c530: this update's rpm before the dip) */
                /* the rev limiter's bounce (GitHub #16): UpdateRedlining
                   0x46f610 turns redlining on above 9800 (off below it), and
                   UpdateRPM 0x46f7d0 then takes a dip off the rpm that runs
                   0 -> 200 -> 0 in steps of 50 (0x468e30), one step per update;
                   the rpm then goes through the 3-sample Average */
                if (!g->redline) { if (cur > 9800.0f) { g->redline = 1; g->saw_up = 1; g->saw = 0.0f; } }
                else if (cur < 9800.0f) g->redline = 0;
                float rec = rs;
                if (g->redline) {
                    float tg = g->saw_up ? 200.0f : 0.0f;
                    g->saw = g->saw + 50.0f < tg ? g->saw + 50.0f : g->saw - 50.0f > tg ? g->saw - 50.0f : tg;
                    if (g->saw == tg) g->saw_up = !g->saw_up;
                    rec = rs - g->saw;
                }
                if (!g->navg) { g->avg[0] = g->avg[1] = g->avg[2] = rec; g->navg = 1; }
                else { g->avg[0] = g->avg[1]; g->avg[1] = g->avg[2]; g->avg[2] = rec; }
                float rr = ((g->avg[0] + g->avg[1] + g->avg[2]) / 3.0f - 1000.0f) / 9000.0f;
                if (rr < 0.0f) rr = 0.0f; if (rr > 1.0f) rr = 1.0f;
                trr = rr;
                if (e->hyb) {   /* Carbon: the shift / accel states turn 0x511eb0's smoothing off */
                    int ns = 0;
                    if (g_mwc.d && !mw_is_mw(g_mwc.d)) {
                        float ml = e->mw_ok ? e->mw_idle : lo, mh = e->mw_ok ? e->mw_red : hi;
                        cb_ctl_tick((target - ml) / (mh - ml), load * 100.0f, e->mw_gear, e->mw_top, e->mw_mph);
                        ns = g_mwc.sst == SH_NONE ? g_mwc.ast == AT_ATTACK : g_mwc.sst == SH_UP_ENG;
                    }
                    hyb_tick(e, rs, load * 100.0f, ns);
                }
                else if (e->mwhyb && g_mwc.d) {   /* MW: the SFXCTL chain; the Ginsu plays SFXCTL_Engine's EngRPM */
                    float ml = e->mw_ok ? e->mw_idle : lo, mh = e->mw_ok ? e->mw_red : hi;
                    mw_ctl_tick(e, (target - ml) / (mh - ml), load * 100.0f, e->mw_gear, e->mw_top, e->mw_mph, e->mw_dist);
                    trr = hyb_clamp01((g_mwc.erpm - 1000.0f) / 9000.0f);
                }
                else if (e->mwhyb) mwhyb_tick(e, rs, load * 100.0f);
            }
            float hw[2] = { e->hl[0].o38 / 32767.0f, e->hl[0].o3c / 32767.0f };
            /* xmix: an add-on car's DMix (its game's mixmap, carsfx.c): MW GinsuEngine VOL slot 2 / PITCH slot 4,
               Carbon CAR_ENG slot 2 / CAR slot 5, pitch slot 7, low pass slots 8 / 9 */
            const int xd = e->hyb || e->mwhyb;
            g_gin_pmul = xd ? g_xd_pmul : 1.0f;
            eng = gin_layer(g, trr, e->current_load, xd ? hw : NULL) * master * (xd ? g_xd_gain[0] : 1.0f);
            if (e->hyb) {   /* Carbon: each layer's SNDCTRL_lowpass (one pole at that corner) */
                static float lz0;
                float fc = g_xd_lpf[0];
                if (fc < 20000.0f) { lz0 += (eng - lz0) * (1.0f - expf(-6.2831853f * (fc > 50.0f ? fc : 50.0f) / 44100.0f)); eng = lz0; }
                else lz0 = eng;
            }
            if (e->hyb && e->gin2.has_gin_data) {   /* the exhaust layer: HybridMotor's two voices */
                float xw[2] = { e->hl[1].o38 / 32767.0f, e->hl[1].o3c / 32767.0f };
                float ex = gin_layer(&e->gin2, trr, e->current_load, xw) * master * g_xd_gain[1];
                static float lz1;
                float fc = g_xd_lpf[1];
                if (fc < 20000.0f) { lz1 += (ex - lz1) * (1.0f - expf(-6.2831853f * (fc > 50.0f ? fc : 50.0f) / 44100.0f)); ex = lz1; }
                else lz1 = ex;
                eng += ex;
            }
            g_gin_pmul = 1.0f;
            eng *= 0.55f;   /* sweeps are recorded near full scale */
            if (xd) eng *= addon_eng_trim();
            {   /* MW: both Ginsu voices take SNDCTRL_lowpass(m_GinsuLPFVal) (HybridMotor: the decel mix's
                   GINSU_LowPassCutoff and the distance filter); a one-pole low pass at that corner */
                static float lpz;
                float ml = g_mwc.lpf < g_xd_lpf[0] ? g_mwc.lpf : g_xd_lpf[0];   /* DualGinsu: min(m_GinsuLPFVal, slot 5) */
                if (e->mwhyb && g_mwc.d && ml < 20000.0f) {
                    float fc = ml > 50.0f ? ml : 50.0f;
                    lpz += (eng - lpz) * (1.0f - expf(-6.2831853f * fc / 44100.0f));
                    eng = lpz;
                } else lpz = eng;
            }
#ifdef OPENUG2_SIM_PRE_H
            {   static FILE *ew; static int ewi = -1;   /* test aid: the engine voice alone, f32 mono 44.1k */
                if (ewi < 0) { ewi = getenv("OPENUG2_SIM_ENGRAW") != NULL; if (ewi) ew = fopen(getenv("OPENUG2_SIM_ENGRAW"), "wb"); }
                if (ew) { float r2[2] = { eng, e->current_rpm }; fwrite(r2, 4, 2, ew); }
            }
#endif
        } else if (e->sample_mode) {
            /* Ginsu path: idle loop below ~2200rpm, crossfading into the 3
               RPM-band loop pairs; accel vs decel crossfaded by load */
            float wi = (2200.0f - e->current_rpm) / 1200.0f;   /* 1 at idle, 0 by 2200 */
            if (wi < 0) wi = 0; if (wi > 1) wi = 1;
            AudioSampleBand *ib = &e->idle_band;
            ib->playback_index += (e->current_rpm / ENG_IDLE_RPM) * (ib->srate / 44100.0f);
            while (ib->playback_index >= (float)ib->sample_count)
                ib->playback_index -= (float)ib->sample_count;
            ib->volume = wi * master;
            if (ib->volume > 1e-4f) {
                uint32_t i0 = (uint32_t)ib->playback_index;
                uint32_t i1 = i0 + 1 < ib->sample_count ? i0 + 1 : 0;
                float fr = ib->playback_index - (float)i0;
                eng += (ib->samples[i0]*(1.0f-fr) + ib->samples[i1]*fr) / 32768.0f * ib->volume;
            }
            for (int b = 0; b < 3; b++) {
                float ratio = e->current_rpm / ENG_CENTER[b];
                for (int a = 0; a < 2; a++) {
                    AudioSampleBand *sb = a ? &e->accel_bands[b] : &e->decel_bands[b];
                    sb->playback_index += ratio * (sb->srate / 44100.0f);
                    while (sb->playback_index >= (float)sb->sample_count)
                        sb->playback_index -= (float)sb->sample_count;
                    sb->volume = w[b] * (1.0f - wi)
                               * (a ? e->current_load : 1.0f - e->current_load) * master;
                    if (sb->volume < 1e-4f) continue;
                    uint32_t i0 = (uint32_t)sb->playback_index;
                    uint32_t i1 = i0 + 1 < sb->sample_count ? i0 + 1 : 0;
                    float fr = sb->playback_index - (float)i0;
                    float s = (sb->samples[i0]*(1.0f-fr) + sb->samples[i1]*fr) / 32768.0f;
                    eng += s * sb->volume;
                }
            }
            eng *= 1.6f;   /* the game loops are quieter than full scale */
        } else {
            float fund = ENG_FIRE_HZ(e->current_rpm);
            for (int b = 0; b < 3; b++) {
                AudioBand *bd = &e->bands[b];
                /* pitch = base_freq * (rpm / center) == the shared fundamental */
                bd->phase += fund / 44100.0f; if (bd->phase >= 1.0f) bd->phase -= 1.0f;
                bd->volume = w[b] * (0.30f + 0.70f*e->current_load) * master;
                if (bd->volume < 1e-4f) continue;
                float s = 0.0f;
                for (int h = 0; h < 4; h++)
                    s += ENG_HARM[b][h].amp *
                         sinf(6.2831853f * ENG_HARM[b][h].mult * bd->phase);
                eng += s * bd->volume;
            }
            eng *= 0.6f;   /* mix gain: matches the old synth's loudness */
        }

        /* --- auxiliary acoustics, layered over any engine mode --- */
        {
            AuxAudio *x = &g_aux;
            float rf = e->current_rpm / ENG_REDLINE_RPM;
            float anz = frand();
            x->boost += ((g_turbo_fitted ? g_turbo_boost : 0.0f) - x->boost) * 0.0005f;
            x->hiboost -= 1.5f / 44100.0f;
            if (x->boost > x->hiboost) x->hiboost = x->boost;
            /* the car's SOUND/TURBO bank plays through carsfx.c (CARSFX_Turbo) */
            if (!g_turbo_whine.n) {   /* no bank: synth whine, pitch and volume follow load * rpm */
                float tv = e->current_load * rf; if (tv > 1.0f) tv = 1.0f;
                if (!g_turbo_fitted) tv = 0.0f;
                x->turbo_phase += (1200.0f * (1.0f + 1.5f*rf)) / 44100.0f;
                if (x->turbo_phase >= 1.0f) x->turbo_phase -= 1.0f;
                eng += (sinf(6.2831853f*x->turbo_phase)*0.8f + anz*0.2f)
                     * tv * 0.045f * master;
            }
            /* blow-off valve: boost vented on a sharp lift-off (load falls
               from >0.7 to <0.15 within the ~150ms hiload memory) */
            x->hiload -= 4.5f / 44100.0f;
            if (e->current_load > x->hiload) x->hiload = e->current_load;
            if (g_turbo_fitted && x->hiload > 0.7f && e->current_load < 0.15f && rf > 0.3f &&
                x->bov_env < 0.01f && !g_bov.c) {
                x->hiload = 0.0f;
                if (!g_bov_clip[0].n) x->bov_env = 0.9f;   /* no bank; else carsfx.c */
            }
            eng += voice_next(&g_bov) * 0.5f * master;
            if (x->bov_env > 0.002f) {
                x->bov_hp += (anz - x->bov_hp) * 0.45f;   /* hissy top end */
                eng += (anz - x->bov_hp) * x->bov_env * 0.5f * master;
                x->bov_env *= 0.99975f;                   /* ~250ms tail */
            }
            /* no overrun pops: SPEED2.EXE / Speed.elf have no backfire sound
               event (CARFX_EXHAUST_BLOWOFF is the flame effect only); the
               overrun is the GIN decel sweep */
        }
        float nz = frand();
        float env;
        /* the road noise is CARSFX_RoadNoise in carsfx.c (AFX_ROAD voices);
           the wind: FX_WIND's three loops (light, mid, strong) by speed */
        env = 0.0f;
        if (g_wind_clip[0].n) {
            AuxAudio *x = &g_aux;
            float wg = spd * spd * 0.45f;
            if (wg > 0.001f) {
                float ws = 0.9f + 0.2f * spd;
                float t = spd * 2.0f;   /* 0..1: light -> mid, 1..2: mid -> strong */
                float w3[3] = { t < 1.0f ? 1.0f - t : 0.0f,
                                t < 1.0f ? t : 2.0f - t,
                                t > 1.0f ? t - 1.0f : 0.0f };
                for (int k = 0; k < 3; k++)
                    if (w3[k] > 0.001f)
                        env += loop_next(&g_wind_clip[k], &x->wind_pos[k],
                                         ws * g_wind_clip[k].rate / 44100.0f) * wg * w3[k];
            }
        }
        /* nitrous: engage one-shot, burn loop fading in under it, release */
        {   AuxAudio *x = &g_aux;
            x->nos_vol += ((nos_on ? 1.0f : 0.0f) - x->nos_vol) * (nos_on ? 0.0001f : 0.0006f);
            if (x->nos_vol > 0.002f)
                env += loop_next(&g_nos_clip[1], &x->nos_pos, g_nos_clip[1].rate / 44100.0f)
                     * x->nos_vol * 0.35f;
            env += voice_next(&g_nos_voice) * 0.35f;
            x->purge_vol += ((purge_on ? 1.0f : 0.0f) - x->purge_vol) * (purge_on ? 0.0001f : 0.0006f);
            if (x->purge_vol > 0.002f)
                env += loop_next(&g_purge_clip[1], &x->purge_pos, g_purge_clip[1].rate / 44100.0f)
                     * x->purge_vol * 0.35f;
            env += voice_next(&g_purge_voice) * 0.35f;
        }
        /* tyre screech: high-passed noise + a squeal square wave while drifting */
        hp += (nz - hp) * 0.5f;
        sq += 920.0/44100.0; if (sq >= 1.0) sq -= 1.0;
        float scr;
        if (g_pskid_patch) scr = 0.0f;   /* the player's FX_SKID instance plays the skids (carsfx.c player_skid) */
        else
        if (g_skid3_on && g_skidk[0].n && g_skidk[3].n) {
            /* retail FX_SKID: channel c plays squeal clip 3-c (wheelspin 3,
               cornering 2, slide/brake 1), each with the rubber clip 4 */
            float v[3] = { g_skid3[0], g_skid3[1], g_skid3[2] }, sum = 0.0f;
            scr = 0.0f;
            for (int c = 0; c < 4; c++) {
                const Clip *k = &g_skidk[c];
                float vol = c < 3 ? v[2 - c] : 0.0f;
                if (c == 3) { sum = v[0] + v[1] + v[2]; vol = sum > 1.0f ? 1.0f : sum; }
                if (!k->n) continue;
                uint32_t ls = k->loop_end ? k->loop_start : 0, le = k->loop_end ? k->loop_end : k->n - 1;
                if (vol > 0.001f) scr += clip_at(k, g_skidk_pos[c]) * vol * (c < 3 ? 0.45f : 0.35f);
                g_skidk_pos[c] += k->rate / 44100.0f;
                if (g_skidk_pos[c] >= (float)le) g_skidk_pos[c] -= (float)(le - ls);
            }
        } else
        if (g_skid_clip.n) {   /* the game's pavement skid loop */
            const Clip *k = &g_skid_clip;
            uint32_t ls = k->loop_end ? k->loop_start : 0, le = k->loop_end ? k->loop_end : k->n - 1;
            scr = skid > 0.001f ? clip_at(k, g_skid_pos) * skid * 2.2f : 0.0f;
            g_skid_pos += k->rate / 44100.0f;
            if (g_skid_pos >= (float)le) g_skid_pos -= (float)(le - ls);
        } else
            scr = ((nz - hp)*0.7f + (sq < 0.5 ? 0.15f : -0.15f)) * skid;
        if (g_shift_pos >= 0.0f) {   /* gear change one-shot */
            const Clip *k = &g_shift_clip[g_shift_which];
            scr += clip_at(k, g_shift_pos) * 0.3f;   /* under the engine, not over it */
            g_shift_pos += k->rate / 44100.0f;
            if (g_shift_pos >= (float)k->n - 1.0f) g_shift_pos = -1.0f;
        }
        /* collision: short noise burst that decays */
        float thud = frand() * hit; hit *= 0.9985f;
        if (g_impact_used && g_coll[0].n) thud = 0.0f;   /* real clips replace the noise */
        if (g_coll_cur >= 0) {
            const Clip *k = &g_coll[g_coll_cur];
            thud += clip_at(k, g_coll_pos) * g_coll_vol * 0.9f;
            g_coll_pos += k->rate / 44100.0f;
            g_coll_age += 1.0f / 44100.0f;
            if (g_coll_pos >= (float)k->n - 1.0f) g_coll_cur = -1;
        }
        float s = (eng + (i < ncar ? cars[i] : 0.0f)) * lve + scr * lvt +
                  (env + thud*0.8f + (i < ncar ? fxb[i] : 0.0f)) * lvs + (i < ncar ? fe[i] * gfe : 0.0f);
#if OPENUG2_REVERB
        /* fx bus 0: the car engines' send (SNDfxlevel(voice, 0, 0x82b078 x
           vol >> 23) from the engine objects 0x473e60 / 0x474030); GUESS:
           the send is the engine's dry signal x the wet level (the voice
           volume term of SNDPLATFORM_setfxlevel not applied twice) */
        rvw += rvdw;
        rvin[i] = (eng + (i < ncar ? cars[i] : 0.0f)) * lve * rvw;
#endif
        /* master gain ~1.8x the old 11000/32768, with a soft knee above
           half scale instead of hard clipping when everything plays at once */
        for (int c = 0; c < 2; c++) {
            float x = (s + (i < ncar ? (c ? fxs[i] : -fxs[i]) * lvs + (c ? cars_s[i] : -cars_s[i]) * lve : 0.0f)) * 0.62f * lvm +
                      mus[i * 2 + c] * lvmus + (i < ncar ? spk[i] : 0.0f) * lvsp;
#if OPENUG2_REVERB
            if (rv_on) { pre[i * 2 + c] = x; continue; }   /* the knee after the fx buses are added */
#endif
            float ax = x < 0.0f ? -x : x;
            if (ax > 0.5f) {
                float o = ax - 0.5f;
                ax = 0.5f + o / (1.0f + 2.0f * o);   /* -> 1.0 asymptotically */
                x = x < 0.0f ? -ax : ax;
            }
            int v = (int)(x * 32767.0f);
            if (v > 32767) v = 32767; if (v < -32768) v = -32768;
            out[i * 2 + c] = (int16_t)v;
        }
    }
#ifdef OPENUG2_SIM_PRE_H
    {   static int el = -1;   /* test aid: the engine voice per mix buffer */
        if (el < 0) el = getenv("OPENUG2_SIM_ENGLOG") != NULL;
        if (el && e->gin.has_gin_data)
            printf("englog: snd %.0f red %d saw %.0f target %.0f cur %.0f lo %.0f hi %.0f load %.2f grain %d/%d\n", (double)e->gin.erpm_t, e->gin.redline, (double)e->gin.saw, (double)target,
                   (double)e->current_rpm, (double)e->rpm_lo, (double)e->rpm_hi, (double)e->current_load,
                   (int)gin_cyc(&e->gin.accel_sweep, (double)e->gin.v[1].play), (int)gin_cyc(&e->gin.decel_sweep, (double)e->gin.v[0].play));
    }
#endif
#if OPENUG2_REVERB
    rvw0 = rvw1;
    if (rv_on) {
        /* SNDMIXI_modlapifxadd: the patch's output channels into the mix
           (level puVar7[0x1a + i]; GUESS: 1.0, its setter not found), then
           the bus is cleared */
#ifdef OPENUG2_SIM_PRE_H
        uint64_t rt0 = SDL_GetPerformanceCounter();
#endif
        int live = reverb_process(rvin, rvl, rvr, n < 4096 ? n : 4096);
#ifdef OPENUG2_SIM_PRE_H
        g_rv_us += (double)(SDL_GetPerformanceCounter() - rt0) * 1e6 / (double)SDL_GetPerformanceFrequency();
        g_rv_live += live;
#endif
        const float lvo = 0.62f * lvm;
#ifdef OPENUG2_SIM_PRE_H
        if (live) for (int i = 0; i < n; i++) { float a = rvl[i] * lvo, b = rvin[i] * 0.62f * lvm; g_rv_e += a * a; g_rv_es += b * b; }
        g_rv_n += n;
#endif
        for (int i = 0; i < n; i++)
            for (int c = 0; c < 2; c++) {
                float x = pre[i * 2 + c] + (live ? (c ? rvr[i] : rvl[i]) * lvo : 0.0f), ax = x < 0.0f ? -x : x;
                if (ax > 0.5f) {
                    float o = ax - 0.5f;
                    ax = 0.5f + o / (1.0f + 2.0f * o);   /* -> 1.0 asymptotically */
                    x = x < 0.0f ? -ax : ax;
                }
                int v = (int)(x * 32767.0f);
                if (v > 32767) v = 32767; if (v < -32768) v = -32768;
                out[i * 2 + c] = (int16_t)v;
            }
    }
#endif
}

#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#endif
/* audio thread cost: CPU time spent mixing vs audio time produced */
static volatile uint64_t g_mix_us, g_mix_samples;
static void audio_cb(void *ud, Uint8 *stream, int len) {
#ifdef OPENUG2_SIM_PRE_H
    /* sim aid (OPENUG2_REVERB_LOG): the mixer's time per buffer and the
       reverb's part of it, every ~10 s (OPENUG2_REVERB_OFF = the dry mix) */
    static double mix_us; static int bufs, live0;
    uint64_t t0 = SDL_GetPerformanceCounter();
    audio_mix(ud, stream, len);
    {   double us = (double)(SDL_GetPerformanceCounter() - t0) * 1e6 / (double)SDL_GetPerformanceFrequency();
        mix_us += us;
        g_mix_us += (uint64_t)us;   /* audio_cost_pct as on the Vita */
        g_mix_samples += (uint64_t)(len / 4);
    }
    if (++bufs >= 430) {
        static int log = -1;
        if (log < 0) log = getenv("OPENUG2_REVERB_LOG") != NULL;
        if (log)
            printf("[reverb] cost: mixer %.1f us per %d-sample buffer, reverb %.1f us (%d of %d buffers live) = %.1f%% of the dry mix, patch %d send %.3f"
                   " | dB rms send %.1f wet L %.1f\n",
                   mix_us / bufs, len / 4, g_rv_us / bufs, g_rv_live - live0, bufs,
                   mix_us > g_rv_us ? 100.0 * g_rv_us / (mix_us - g_rv_us) : 0.0, reverb_patch(), reverb_send_level(),
                   10.0 * log10(g_rv_es / (g_rv_n + 1) + 1e-12), 10.0 * log10(g_rv_e / (g_rv_n + 1) + 1e-12));
        mix_us = 0.0; g_rv_us = 0.0; bufs = 0; live0 = g_rv_live = 0; g_rv_e = g_rv_es = 0.0; g_rv_n = 0;
    }
#elif defined(__vita__)
    uint64_t t0 = sceKernelGetProcessTimeWide();
    audio_mix(ud, stream, len);
    g_mix_us += sceKernelGetProcessTimeWide() - t0;
    g_mix_samples += (uint64_t)(len / 4);
#else
    audio_mix(ud, stream, len);
#endif
}

float audio_cost_pct(void) {
    uint64_t us = g_mix_us, n = g_mix_samples;
    g_mix_us = 0; g_mix_samples = 0;
    return n ? (float)((double)us / ((double)n / 44100.0 * 1e6) * 100.0) : 0.0f;
}

/* asserts the crossfade math: pure bands at the centers, 50/50 at the
 * midpoints, and the weights always partition to 1. */
void audio_selftest(void) {
    float w[3];
    eng_band_weights(1000.0f, w); assert(w[0]==1.0f && w[1]==0.0f && w[2]==0.0f);
    eng_band_weights(1500.0f, w); assert(w[0]==1.0f);
    eng_band_weights(2750.0f, w); assert(fabsf(w[0]-0.5f)<1e-4f && fabsf(w[1]-0.5f)<1e-4f);
    eng_band_weights(4000.0f, w); assert(w[1]==1.0f);
    eng_band_weights(5500.0f, w); assert(fabsf(w[1]-0.5f)<1e-4f && fabsf(w[2]-0.5f)<1e-4f);
    eng_band_weights(8000.0f, w); assert(w[2]==1.0f && w[0]==0.0f);
    for (float r = 800.0f; r <= 8200.0f; r += 37.0f) {
        eng_band_weights(r, w);
        assert(fabsf(w[0]+w[1]+w[2]-1.0f) < 1e-4f);
    }
    /* gearbox: a 20s 0->top ramp must climb 1..6 with rpm in [idle, redline]
     * and no flapping; the way back down must land in 1st. */
    int gear = 1, maxg = 1; float st = 0.0f;
    for (int i = 0; i <= 1200; i++) {
        eng_gearbox_step(i/1200.0f, 1.0f, 1.0f/60.0f, &gear, &st);
        assert(gear >= 1 && gear <= ENG_GEARS);
        assert(g_engine.target_rpm >= ENG_IDLE_RPM - 1.0f &&
               g_engine.target_rpm <= ENG_REDLINE_RPM + 1.0f);
        if (gear > maxg) maxg = gear;
    }
    assert(maxg == ENG_GEARS);
    for (int i = 1200; i >= 0; i--)
        eng_gearbox_step(i/1200.0f, 0.0f, 1.0f/60.0f, &gear, &st);
    assert(gear == 1);
    g_engine.target_rpm = ENG_IDLE_RPM; g_engine.load = 0.0f;   /* reset */
}

#ifdef OPENUG2_SIM_PRE_H
static int sim_wav_thread(void *path)
{
    FILE *f = fopen((const char *)path, "wb");
    if (!f) { printf("audio: sim wav %s not writable\n", (const char *)path); return 0; }
    static const unsigned char h[44] = { 'R','I','F','F', 0,0,0,0, 'W','A','V','E', 'f','m','t',' ', 16,0,0,0, 1,0, 2,0,
                                         0x44,0xac,0,0, 0x10,0xb1,2,0, 4,0, 16,0, 'd','a','t','a', 0,0,0,0 };
    fwrite(h, 1, 44, f);
    static int16_t buf[2 * 1024];
    Uint32 t0 = SDL_GetTicks(); uint64_t done = 0; unsigned blocks = 0;
    for (;;) {
        uint64_t want = (uint64_t)(SDL_GetTicks() - t0) * 441 / 10;
        while (done + 1024 <= want) {
            audio_cb(NULL, (Uint8 *)buf, sizeof buf);
            fwrite(buf, 1, sizeof buf, f);
            done += 1024;
            if (++blocks % 43 == 0) {   /* keep the header's sizes current (~1 s) */
                uint32_t d = (uint32_t)(done * 4), r = d + 36;
                long at = ftell(f);
                fseek(f, 4, SEEK_SET); fwrite(&r, 4, 1, f);
                fseek(f, 40, SEEK_SET); fwrite(&d, 4, 1, f);
                fseek(f, at, SEEK_SET); fflush(f);
            }
        }
        SDL_Delay(5);
    }
    return 0;
}
#endif
SDL_AudioDeviceID audio_init(void) {
    SDL_AudioSpec want; SDL_memset(&want, 0, sizeof want);
    want.freq = 44100; want.format = AUDIO_S16SYS; want.channels = 2;
    want.samples = 1024; want.callback = audio_cb;
    SDL_AudioDeviceID adev = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
    if (adev) SDL_PauseAudioDevice(adev, 0);
    g_audio_live = adev != 0;
    if (!adev) printf("audio: no output device (%s)\n", SDL_GetError());
#ifdef OPENUG2_SIM_PRE_H
    if (!adev && getenv("OPENUG2_SIM_WAV")) {   /* sim aid: mix in real time into a WAV */
        g_simwav = 1; g_audio_live = 1;
        SDL_CreateThread(sim_wav_thread, "simwav", (void *)getenv("OPENUG2_SIM_WAV"));
        printf("audio: sim mix -> %s\n", getenv("OPENUG2_SIM_WAV"));
    }
#endif
    g_shift_event = 0;   /* the selftest's gear changes are not real shifts */
    return adev;
}
