/* audio.h — OpenUG2 Audio module: a procedural engine/road/skid/thud synth
 * (no audio assets). The main thread writes the g_* controls, the SDL audio
 * thread reads them — benign float races. */
#ifndef OPENUG2_AUDIO_H
#define OPENUG2_AUDIO_H

#include <SDL.h>
#include <stdint.h>

/* --- engine synth: 3 RPM bands (idle/powerband/scream) crossfaded by RPM,
 * timbre + volume shaped by load. All bands pitch-track the same engine
 * fundamental (base_freq * rpm/center); what crossfades is the harmonic mix. */
#define ENG_IDLE_RPM      1000.0f
#define ENG_REDLINE_RPM   8000.0f
#define ENG_UPSHIFT_RPM   7000.0f
#define ENG_DOWNSHIFT_RPM 3200.0f
#define ENG_SHIFT_S       0.15f     /* clutch/shift-cut window, seconds */
#define ENG_GEARS         6

typedef struct {
    float base_freq;      /* fundamental at this band's center RPM */
    float phase;          /* phase accumulator (audio thread) */
    float volume;         /* rpm-weight * load mix (audio thread) */
} AudioBand;

/* Ginsu-style sample band: a decoded PCM loop from the game's own .abk
 * engine bank, pitch-shifted by a fractional read cursor. */
typedef struct {
    int16_t *samples;       /* decoded 16-bit mono PCM loop */
    uint32_t sample_count;
    float playback_index;   /* fractional read cursor (audio thread) */
    float base_freq;        /* estimated fundamental of the recording, Hz */
    float srate;            /* recording sample rate, Hz */
    float volume;           /* rpm-weight * accel/decel mix (audio thread) */
} AudioSampleBand;

/* A decoded Gnsu20 RPM sweep (SOUND/ENGINE/GIN_*.gin): one continuous
 * recording of the engine revving rpm_min -> rpm_max, with the file's own
 * rpm->sample-position curve and cycle-aligned grain (loop point) table. */
typedef struct {
    int16_t *samples;
    uint32_t total_samples;
    float rpm_min, rpm_max;
    uint32_t sample_rate;
    uint32_t *rpm_pos;      /* n_rpm+1 sample positions at evenly spaced RPMs */
    int n_rpm;
    uint32_t *grain;        /* n_grain+1 ascending cycle-aligned loop points */
    int n_grain;
    float cyc_k;            /* grain length x its recorded rpm (the sweep's mean): a grain
                               is one engine cycle, so it plays at length x rpm / cyc_k */
} GinsuSweep;

/* One GinsuSynthesis voice (SPEED2.EXE 0x466d30 HandlePacketRelease, GC
 * 800b0908): the recording plays on at its own rate in 11 ms packets; the
 * rpm's place in it (nominal) glides to its target in 6 packets
 * (UpdateFrequency 0x467230, 60 ms from SetGinsuParams 0x473e60); when the
 * playback drifts a whole engine cycle from nominal it jumps by whole cycles
 * with a 0.5 ms crossfade, at most once per 11 ms (SetSynthData 0x467160). */
typedef struct {
    float buf[1024]; int n;  /* the packet being played (recording rate) */
    double rd; float last;   /* read cursor in it; the previous packet's last sample */
    long  play;              /* +0x2c playback position in the recording */
    float nominal, target;   /* +0x30 / +0x34 positions for the rpm */
    int   glide, hold;       /* +0x38 packets left to the target, +0x3c samples before a jump */
    int   P, X, H;           /* +0x14 packet, +0x18 crossfade, +0x10 hold (samples) */
} GinVoice;

typedef struct {
    GinsuSweep accel_sweep, decel_sweep;
    GinVoice v[2];          /* per-sweep synthesis voice (0 decel, 1 accel) */
    float erpm_g, erpm_t;   /* the rpm on the slot scale: glided, and its target */
    int   eglide, epk;      /* its glide (packets left, output samples into the packet) */
    int   tick;             /* output samples into the 60 Hz SFXCTL update */
    float avg[3]; int navg; /* SFXCTL_Engine's Average(3) of the sound rpm (1000..10000) */
    int   redline, saw_up;  /* UpdateRedlining 0x46f610 state; UpdateRPM's dip direction (+0x120) */
    float saw;              /* UpdateRPM 0x46f7d0's limiter dip, 0..200 (+0x124) */
    double play_cursor[2];  /* per-sweep cursor (accel, decel); double: a float's step at 131072+
                               samples is 1/64, a 2 % staircase on a 0.72 increment (GitHub #16) */
    int   grain_idx[2];     /* per-sweep grain (engine cycle) being played */
    float slot_lo, slot_hi; /* the engine slot's recorded min / max rpm (0x7f0de0 +0x20 / +0x1c);
                               0 = the sweep's own range */
    int   decel_is_alias;   /* decel_sweep shares accel's buffers (no _DCL file) */
    int   has_gin_data;
} Ginsu20State;

typedef struct {
    float current_rpm;              /* audio thread: smoothed toward target */
    volatile float target_rpm;      /* main thread writes */
    volatile float load;            /* main thread writes: 0 coast .. 1 full throttle */
    float current_load;             /* audio thread: smoothed load */
    AudioBand bands[3];             /* low / mid / high (procedural fallback) */
    AudioSampleBand accel_bands[3]; /* .abk Ginsu loops under load */
    AudioSampleBand decel_bands[3]; /* .abk Ginsu loops on coast */
    AudioSampleBand idle_band;      /* stationary loop, blended out by ~2200rpm */
    Ginsu20State gin;               /* native Gnsu20 sweeps (preferred) */
    Ginsu20State gin2;              /* a Carbon car's exhaust layer (has_gin_data 0 = none) */
    const void *hyb;                /* its AcHyb (addcar.h): the 4-voice mix, NULL = the UG2 mix */
    const void *mwhyb;              /* H5: an MW car's AcMwHyb (addcar.h): HybridMotor's Ginsu mix, NULL = none */
    struct { float bc, c0, c4, o34, o38, o3c, o70, p; } hl[2];   /* HybridNGEngine / HybridMotor state */
    float hthr[4], hdr[4], hrs, hT; int hn; /* throttle and rpm-change Average(4)s, the previous rpm, the throttle */
    int sample_mode;                /* 1 = .abk loops loaded, 0 = synth fallback */
    volatile float master_volume;   /* main thread writes */
    volatile float rpm_lo, rpm_hi;  /* main thread writes: target_rpm's idle and limiter (engine record
                                       +0x1f0 / +0x1f8, SFXCTL_Physics +0x78 / +0x7c); 0 = 1000..8000 */
    /* main thread writes, add-on cars: IDLE / RED_LINE of the car's own sim (mw_ok 0 = use rpm_lo/hi),
       the gear (0 R, 1 N, 2 = 1st), top gear, speed in mph */
    volatile float mw_idle, mw_red, mw_mph;
    volatile float mw_dist;         /* carsfx writes: camera to the player's car, m (SFXCTL_3DCarPos DMix 1) */
    volatile int mw_gear, mw_top, mw_ok;
} EngineSynthState;

/* an engine rpm on the sound's 1000..10000 scale (the pre-race scene's rev
   patterns) as an rpm of the player's engine (0x46f7d0's inverse) */
float eng_eax_to_rpm(float eax);

extern EngineSynthState g_engine;
extern volatile float g_road_vol;   /* tyre/wind noise, scales with speed */
extern volatile float g_hit;        /* collision thud amplitude (main sets, cb decays) */
extern volatile float g_skid;       /* tyre-screech volume while drifting */
/* the retail skid controller's channels (wheelspin, cornering, slide/brake),
   0..1, played by FX_SKID's pairs; used instead of g_skid while g_skid3_on */
extern volatile float g_skid3[3];
extern volatile int g_skid3_on;
/* the same per side ([0] right FR+RR = SFXCTL_Skid +0x194.., [1] left
   FL+RL = +0x1a0..): the player's two FX_SKID instances (0x4608d0) */
extern volatile float g_skid3s[2][3];
/* the player's FX_SKID patch instances run (carsfx.c player_skid, fx
   voices 531..544): the hand mix of g_skid3 / g_skid stays silent */
extern volatile int g_pskid_patch;
extern volatile int g_turbo_fitted; /* 0 mutes turbo whine + blow-off (main sets) */
extern volatile float g_turbo_boost; /* turbo pressure 0..1 (main sets; drives the whine) */
extern volatile float g_speed_frac;  /* |speed| / top speed 0..1: road + wind loops */
extern volatile int g_nitro;         /* 1 while nitrous is burning */
extern volatile int g_purge;         /* 1 while nitrous is purged (held at a standstill, 0x5ecdb0) */
extern volatile int g_sput_out;      /* CAR_SputOutput value (carsfx.c): its mix event ducks the player engine */
extern volatile int g_speech_state;  /* audio.c: bit 0 speech playing in the front end, bit 1 in game (SFXObj_Speech) */
extern volatile int g_eng_dyn_mb;    /* carsfx.c: the mixmap inputs of master 0x40010000 (the player's engine), mB */
extern volatile int g_amb_ext_mb;   /* carsfx.c: map 0 master 4's (ambience) class-1 inputs, mB */
extern volatile int g_mus_ext_mb;    /* carsfx.c: map 0 sub 1's inputs from the car classes (in-game music duck), mB */

/* RPM crossfade weights for the 3 bands (pure function, used by the synth
 * and the selftest). */
void eng_band_weights(float rpm, float w[3]);

/* 6-speed virtual gearbox: per-frame step. speed_frac = |speed|/top (0..1),
 * dt in seconds. Advances *gear / *shift_t and writes g_engine.target_rpm +
 * .load; during a shift the load is cut and revs sag toward idle. */
void eng_gearbox_step(float speed_frac, float throttle, float dt,
                      int *gear, float *shift_t);
/* the retail sim (n2sim) shifted: +1 up, -1 down, for the shift sound */
void eng_shift_event(int dir);
/* Manual gearbox: the same ratios, but the driver shifts. Gears run
 * R (-1) <-> N (0) <-> 1..6; shift_req is +1/-1 for one step. Refused: past
 * 6th, a downshift that would put the revs over redline + 300, and N -> R
 * above ~7 km/h. In N the engine free-revs on the throttle; R uses 1st's
 * ratio. At the limiter the revs bounce. */
void eng_gearbox_manual(float speed_frac, float throttle, float dt,
                        int *gear, float *shift_t, int shift_req);
/* rpm the gearbox would show in `gear` at speed_frac */
float eng_gear_rpm(float speed_frac, int gear);
/* Manual drivetrain: multiplier on throttle for the physics. Weak low in
 * the revs, full from 4000-7500, fading to the limiter; 0 at the limiter
 * (gears 1-5) and during the 0.15 s shift cut. 1st slips the clutch off the
 * line (treated as >= 4000 rpm). */
float eng_manual_thrust(float speed_frac, int gear, float shift_t);

/* Pick an engine bank (0..40) for a car folder name. Deterministic name
 * hash — every car gets a stable, distinct voice. NOT the game's authentic
 * assignment: no car->bank table exists in the data; the real per-car
 * recordings are the named Gnsu20 files (SOUND/ENGINE/GIN_*.gin). */
int audio_bank_for_car(const char *carname);

/* Load the game's engine sound bank (SOUND/ENGINE/CAR_%02d_ENG_MB_SPU.abk)
 * into g_engine's idle/accel/decel bands, freeing any previous bank. Call
 * BEFORE audio_init (no locking). Returns loops decoded (7), 0 = synth. */
int audio_load_engine_bank(const char *dataroot, int carbank);

/* Load the car's native Gnsu20 sweeps: scans SOUND/ENGINE for GIN_*.gin
 * whose filename contains the car folder name (accel) and its _DCL/Decel
 * variant (decel; falls back to the accel sweep if absent). Call BEFORE
 * audio_init. Returns sweeps loaded (1-2), 0 = none (use the .abk bank). */
int audio_load_ginsu_sweeps(const char *dataroot, const char *carname);

/* Game sample banks for effects (SOUND/SHIFTING, SOUND/SKIDS): shift
 * one-shots follow the car (reload on car switch, inside audio_hold), the
 * pavement skid loop is global. Return 1 when loaded. */
int audio_load_shift_bank(const char *dataroot, const char *carname);
int audio_load_skid_bank(const char *dataroot);
/* the player's skid bank by name (CARSFX_Skids::SetupLoadData 0x465b90:
   0x7ed1f8 [(engine class == 2) + 2 x drift] = "SKID_PAV", "SKID_PAV2",
   "SKIDS_DRIFT" or "SKIDS_DRIFT2"): reloads FX_SKID's bank sounds 0..4 when
   the name changes. Inside audio_hold (or before audio_init). Returns 1
   when that bank is loaded. */
int audio_set_skid_bank(const char *bank);
/* the player car's engine sound level (CarPreSetup 0x4593b0: EAXCar +0x94
   = 3 / 2 / 1 with perf part 0x18 / 0x13 / 0xf fitted, else 0) and its
   transmission level (+0xa4 = 0x5995e0(1), 0..3): the engine slot is the
   0x7f2230 record at row x 4 + engine level, the shift bank (0x45c376,
   driver type 1 only) record +4 at row x 4 + transmission level. Only
   records them: returns 1 when the loaded engine / shift sounds were built
   for other levels (the caller reloads them: audio_load_ginsu_sweeps,
   audio_load_shift_bank, carsfx_player_car read the levels). */
int audio_set_player_engine_level(int engine_level, int trans_level);
int audio_player_engine_level(void);
/* the engine slot (0x7f0de0 index 0..42) of an audio row at an engine sound
   level 0..3 (0x7f2230 record +0) */
int audio_row_engine_slot(int row, int level);
/* an engine slot's CAR_xx / SWTN_CAR_xx file number (slot record +8: slots
   41 and 42 reuse 14 and 12) */
int audio_slot_file(int slot);
/* IG_GLOBAL/MB_Stich_Collision.abk: a few heavy crunches and light knocks
 * (picked by measured length/brightness; the bank carries no labels). */
int audio_load_collision_bank(const char *dataroot);
/* SOUND/TURBO bank for the car: the same per-car audio row SPEED2.EXE uses
 * (car type -> row, row x 4 + the turbo level set by audio_set_player_perf
 * -> turbo bank, CARSFX_Turbo::SetupSFX 0x45eb30), clip 0 = whine loop,
 * 1-3 = blow-off; carsfx.c plays it (set AFX_PTURBO). Reload on car switch
 * (inside audio_hold). Returns clips. */
int audio_load_turbo_bank(const char *dataroot, const char *carname);
/* the player car's turbo (perf cat 4) and nitrous (cat 2) upgrade levels
   (0x5995e0): SetupSFX 0x45eb30 picks the turbo bank by row x 4 + turbo
   level, SetupSFX 0x45f210 / SetupLoadData 0x465830 the nitrous bank
   (levels 2/3 Nitrous_01, else Nitrous_00, FX_NITROUS + FX_PURGE). Reloads
   the bank that changed (takes audio_hold itself; main thread). */
void audio_set_player_perf(int turbo_level, int nos_level);
/* the loaded bank's 0x7f3338 record index (carsfx.c k_turbo_rec), -1 none */
int audio_player_turbo_rec(void);
/* The clips the game's FX_ROADNOISE, FX_WIND and FX_NITROUS events play. Global; load once before audio_init. Returns clips loaded. */
int audio_load_env_banks(const char *dataroot);
/* The other cars' engines (carsfx.c sets them once a frame): voices
 * 0..7 are the AI racers (CARSFX_AIEngine: an SPU engine bank's idle +
 * accel/decel loops, band-mixed like the player's .abk path), 8..13 the
 * traffic (FX_TRAFFIC's loop). gain is relative to the player's engine. */
#define AUDIO_CARVOICES 14
typedef struct {
    volatile int   on;
    volatile int   bank;     /* AI: loaded bank 0..2; -1 = the traffic loop */
    volatile float rpm;      /* ENG_IDLE_RPM..ENG_REDLINE_RPM band-mixer scale */
    volatile float load;     /* 0 coast .. 1 full throttle */
    volatile float gain;     /* linear, relative to the player's engine */
    volatile float pitch;    /* playback ratio (Doppler, detune) */
    volatile float cutoff;   /* low-pass, Hz */
    volatile float pan;      /* -1 left .. 0 centre .. +1 right (equal power, like the fx voices) */
    /* a Carbon add-on opponent's 4-voice Ginsu (audio.c cbai_gin.inc, OPENUG2_CB_AI_GINSU): its SFXCTL rpm
       (1000..10000), throttle 0..100, the shift / accel state that turns the mix smoothing off; per layer
       (engine, exhaust) the mixmap's gain (linear, relative to the player's engine), pan, low pass Hz;
       the mixmap pitch multiplier */
    volatile float rs, thr; volatile int ns;
    volatile float xg[2], xpan[2], xlpf[2], xpm;
} AudioCarVoice;
extern AudioCarVoice g_carvoice[AUDIO_CARVOICES];
/* the car's audio row (the same table the player's turbo/shift use) */
int audio_car_row(const char *carname);
/* SOUND/ENGINE/CAR_xx_ENG_MB_SPU.abk for the AI engine slots slot[0..n)
   (0x7f0de0 index 0..42; the file is the slot record's +4 name, xx =
   audio_slot_file) into banks 0..n-1 (call inside audio_hold). Returns
   banks loaded. */
int audio_load_ai_banks(const char *dataroot, const int *slot, int n);
/* F7: the add-on opponents' own engine banks, bank numbers 3.. (carsfx_ai_addon_cars) */
#define AUDIO_ADDON_AIBANKS 8   /* = CARSFX_AI_MAX: every add-on opponent can have its own */
int audio_load_ai_addon_banks(const char *const *cars, int n);
/* IG_GLOBAL/TRAFFIC_MB.abk clip 0 (FX_TRAFFIC). Before audio_init. */
int audio_load_traffic_clip(const char *dataroot);
/* The other cars' sample effects (carsfx.c sets them once a frame): AI
 * turbo / nitrous / skids / stereo, traffic woosh / horn / stereo /
 * bottom-out. A voice plays clip `clip` of bank set `set`, looped or once;
 * bumping `trig` (re)starts it from the top after `delay` seconds; a
 * one-shot that ran out sets `done` (cleared by the next trig). gain is
 * linear, relative to the player's engine, like g_carvoice. */
enum { AFX_ENV = 1,     /* IG_GLOBAL/ENV_COMMON_MB clips 0..7 */
       AFX_WOOSH,       /* IG_GLOBAL/MB_Stitch_Whoosh clips 0..15 */
       AFX_COLL,        /* IG_GLOBAL/MB_Stich_Collision clips 0..93 (the ones asked for) */
       AFX_NOS,         /* SOUND/NOS/Nitrous_00 clips 0..2 */
       AFX_SKID,        /* SOUND/SKIDS/SKID_PAV_MB clips 0..4 */
       AFX_SCRAPE,      /* IG_GLOBAL/FX_Misc_MB clip 1 (FX_Scrape), clip 0 here */
       AFX_PTURBO,      /* the player's SOUND/TURBO bank (audio_load_turbo_bank), clips 0..3 */
       AFX_SPLASH,      /* IG_GLOBAL/ROADNOISE_00_MB clip 10 (SND_BarrelSplash), clip 0 here */
       AFX_ROAD,        /* IG_GLOBAL/ROADNOISE_00_MB clips 0..13 (FX_ROADNOISE / _TRANS) */
       AFX_SWTN,        /* the player's SOUND/ENGINE/SWTN_CAR_xx_MB bank, bank sounds 0..31 (CAR_Sputter) */
       AFX_PNOS,        /* the AI FX_NITROUS patch's SOUND/NOS/Nitrous_00 bank, bank sounds 0..15 */
       AFX_PNOS1,       /* the same for Nitrous_01 (set AFX_PNOS + bank, 0x7ed1a0 index) */
       AFX_PSKID,       /* the AI FX_SKID patch's SOUND/SKIDS bank (engine class not 2), bank sounds 0..15 */
       AFX_PSKID1,      /* the same for the engine class 2 cars' bank (SKID_PAV2 / SKIDS_DRIFT2) */
       AFX_PRAIN,       /* CARSFX_Rain's FX_Weather patch: IG_GLOBAL/FX_Rain_MB bank sounds 0..15 */
       AFX_PWIND,       /* CARSFX_WindWeather's FX_WIND_Weather patch: IG_GLOBAL/WIND_00_MB bank sounds 0..15 */
       AFX_PMAIN,       /* the URL planes' FX_MAIN_MEM patch: IG_GLOBAL/FX_MAIN_MEM_MB bank sounds 0..31 */
       AFX_EEENG,       /* a Carbon add-on car's CAR_ENG patch bank (the S10A after it), sounds 0..15 */
       AFX_EEEXH,       /* its CAR patch bank (the exhaust layer's _ee.abk), sounds 0..15 */
       AFX_AIEE,        /* H5: + b (b < AUDIO_ADDON_AIBANKS): MW add-on AI bank b's CAR_xx_ENG_MB_EE, bank sounds 0..15 */
       AFX_AIEE_END = AFX_AIEE + AUDIO_ADDON_AIBANKS - 1,
       AFX_PTURBOB,     /* H5: the player's add-on SOUND/TURBO bank for its FX_TURBO patch, bank sounds 0..7 */
       AFX_TURBO };     /* + n: AI turbo bank n (audio_load_ai_turbo_banks), bank sounds 0..7 */
/* 0..199 the AI and traffic effects, 200.. the collisions (5 hits x 12
   stitch samples, 16 scrapes), 276/277 the player's turbo whine/blow-off,
   278.. the water-drum sloshes (8 x 3 voices), 302.. the player's road
   noise (2 loops, 2 base loops, 2 transitions), 308.. the player's
   bottom-out (13 landing + 13 bump-stop stitch samples), 334/335 the
   player's CAR_Sputter players (overrun pops), 336.. its jump-cam
   landing stitch (13), 349/350 the CAR_SWTN shift sweeteners (disengage,
   engage), 351 + 15 k the AI car k's patch players (FX_TURBO whine 2,
   blow-off 2, FX_NITROUS 4, FX_SKID 7), 471.. the rain's FX_Weather
   players (4), 475.. the weather wind's FX_WIND_Weather players (4),
   479.. the planes' ENV_STATIC voices (3, CSTATEMGR_Planes' states),
   482.. the URL planes' FX_MAIN_MEM players (3 states x 5), 497.. the
   trains' ENV_STATIC voices (6, CSTATEMGR_Trains), 503.. the fountains'
   (4, CSTATEMGR_Enviro), 507.. the drive-by whoosh stitches (CARSFX_DriveBy:
   2 entry + 2 exit slots x 4 samples), 523.. the in-game car part
   sounds (EAXCommon::PlayCarPartSnd: 2 slots x 4 stitch samples), 531..
   the player's FX_SKID patch players (CARSFX_Skids: 2 instances x 7), 545..
   the AI cars' second FX_NITROUS instances (8 x 4), 577 / 578 the second
   CAR_SWTN instances (disengage / engage), 579.. the road transition
   stitches (AUD_RoadTransitions: 2 sides x 4), 587.. a Carbon add-on car's
   EE patch players (CAR_ENG 8, CAR 8) */
#define AUDIO_FXVOICES 671   /* 603..606: the player's add-on FX_TURBO patch (whine 2, blow-off 2);
                                607 + 8 k: MW add-on AI car k's CAR_xx_ENG_MB_EE patch (8 players) */
typedef struct {
    volatile int on;
    volatile int set, clip, loop;
    volatile unsigned trig;
    volatile float delay;
    volatile float gain, pitch;
    volatile float pan;     /* -1 left .. 0 centre .. +1 right (equal power) */
    volatile int done;
} AudioFxVoice;
extern AudioFxVoice g_fxvoice[AUDIO_FXVOICES];
/* the global car-effect banks: ENV_COMMON, the woosh stitch bank,
   collision clips coll[0..ncoll) (the collision and bottom-out stitches')
   and the scrape loop. Before audio_init. Returns clips loaded. */
int audio_load_carfx_banks(const char *dataroot, const int *coll, int ncoll);
/* the AI racers' SOUND/TURBO banks (0x7f3338 index each, at most
   CARSFX_AI_MAX distinct) into sets AFX_TURBO + 0..n-1, sounds by bank
   index (inside audio_hold) */
int audio_load_ai_turbo_banks(const char *dataroot, const int *tbank, int n);
/* the player's SWTN_CAR_xx_MB.abk bank sounds 0..31 (by bank index, as
   the patch sample lists name them) into set AFX_SWTN (inside audio_hold
   or before audio_init); bit k of *loops = sound k has a loop. Returns
   sounds loaded. */
int audio_load_swtn_bank(const char *path, unsigned *loops);
/* an AEMS patch's own bank (set AFX_PNOS, AFX_PNOS1, AFX_PSKID, AFX_PSKID1, AFX_PRAIN, AFX_PWIND or AFX_PMAIN): every sound by its
   bank index (the BNKl table; index 0 is the null entry in every bank),
   as the patch's sample lists name them. path NULL frees the set. Takes
   audio_hold itself. Returns sounds loaded. */
int audio_load_patch_bank(int set, const char *path);
/* F0: a Carbon add-on car's EE patch bank (the S10A bank after the patch in its car_NN_{eng,exh}_mb_ee.abk:
   SNR headers, EA-XAS v1) into set AFX_EEENG / AFX_EEEXH by S10A index; d NULL frees the set. Takes
   audio_hold itself. Returns sounds loaded. */
int audio_load_ee_bank(int set, const unsigned char *d, long len);
/* F0: the EE patch inputs from layer L's (0 = the engine collection, SFXCTL_HybridNGEngine; 1 = the
   exhaust, SFXCTL_HybridMotor) controller: rpm (+0xb4), throttle x 10.24, +0x34 volume, +0x70.
   0 = the car has no Carbon mix. */
int audio_hyb_ee(int L, int *rpm, int *thr, int *vol, int *o70);
/* MW add-on cars: the engineaudio Tranny flag (the CAR_TRANNY patch); the SFXCTL_Shifting state is active */
int audio_mw_tranny(const char *carname);
/* the player's add-on turbo bank (set AFX_PTURBOB) is loaded: its FX_TURBO patch plays the turbo */
int audio_pturbo_patch(void);
/* MW add-on AI bank b (audio_load_ai_addon_banks) has its EE patch's sounds (set AFX_AIEE + b) */
int audio_aiee_ok(int b);
/* MW add-on AI car k's SFXCTL chain from its own msim state; out = EngRPM, EngTorque, m_iEngineVol (car NULL: reset) */
int audio_mw_ai(int k, const char *car, float pct, float thr, int gear, int top, float mph, float dt, float out[3]);
/* AI car k's chain (after audio_mw_ai): SFXCTL_Physics rpm, accelerating, and the shift / accel-attack
   state that turns a Carbon car's mix smoothing off (0x511eb0); 0 = no chain */
int audio_mw_ai_state(int k, float *prpm, int *acc, int *ns);
/* bank b (3 + ..) plays a Carbon car's own 4-voice Ginsu (cbai_gin.inc) */
int audio_cbai_gin(int b);
int audio_mw_shifting(void);
/* xmix (carsfx.c, the EA mixmap): the player's add-on car's DMix on its Ginsu voices -- layer gain (1 = the
   static level), low pass Hz (>= 20000 = off), pitch multiplier; and its SFXCTL mixmap inputs
   (PhysicsRPM, accelerating, up-shift disengage, shifting, AvgDeltaRPM, AccelDeltaRPMThreshold); 0 = none */
void audio_addon_dmix(const float gain[2], const float lpf[2], float pmul);
int audio_addon_ctl(float *prpm, int *acc, int *updis, int *shift, float *dlast, float *dthr);
/* sound k of set has an authored loop */
int audio_fx_loop(int set, int k);
/* the turbo bank index (0x7f3338) of an audio row at a turbo upgrade
   level 0..3 (0x7f2238 record +8 at row x 4 + level, 0x45eb30; the AI
   cars' own fitted level, MatchAICarPerformanceToPlayer 0x532010) */
int audio_row_turbo(int row, int level);
/* F7: turbo bank ids: 0..14 UG2's, 15.. an add-on car's own file (audio_turbo_xid registers a
   path); the bank's path; the UG2 record whose volumes it plays at */
int audio_turbo_xid(const char *path);
int audio_turbo_path(int id, const char *dataroot, char *out, size_t cap);
int audio_turbo_vrec(int id);
/* H5: an add-on bank id's turbosfx collection (addcar.h AcTsfx: its game's Vol_Spool, ChargeTime,
   blow-off volumes, Leak_Rate); NULL for UG2's ids 0..14 */
struct AcTsfx;
const struct AcTsfx *audio_turbo_tsfx(int id);
/* One impact, strength 0..1 (from the car's sudden velocity change). */
void audio_impact(float strength);

/* Pause the mixer around a sound reload: audio_hold(1) returns once the
 * audio thread is outputting silence and touching no engine/clip data;
 * audio_hold(0) resumes. No-op before audio_init. */
void audio_hold(int on);
/* IG_PlayMovie: while pull is set the mixer plays only it (n stereo float
   frames at rate into lr, 0..1 scaled by the master volume); NULL stops
   and returns once the mixer has left the old source. */
void audio_set_movie(int (*pull)(void *u, float *lr, int n, int rate), void *u);
/* the game's speech (speech.c): pull gives n mono s16 samples at rate (the
   rest zero); mixed on top of the game sound at master * the speech level,
   silent while audio_pause_game is on. NULL stops (returns once the mixer
   has left the old source). */
void audio_set_speech(int (*pull)(void *u, int16_t *mono, int n), void *u, int rate);
/* the Speech option (AOSpeechVol, 0..1); audio_speech_gain = master * speech */
void audio_set_speech_level(float v);
/* GameFlow state 3 (front end) vs in game: picks the music channel and which
   speech duck events fire (SFXObj_Speech fields 0 / 1) */
void audio_set_frontend(int fe);
void audio_fe_quiet(int on);   /* 1: no game sound (engine, tyres, fx) under a front-end screen */
/* the current speech ducks in mB (music, FE sounds), for logs */
void audio_duck_levels(int *mus, int *fe);
float audio_speech_gain(void);
/* front-end sounds: SoundMgr 0x458520 ids (< 0x17 FE_COMMON_MB, else FE_MB id - 0x17) */
int  audio_load_fe_banks(const char *dataroot);
void audio_fe_play(int id);
void audio_camera_snapshot(void);   /* EAXSound::PlayCameraSnapShot (FX_Camera) */
/* The Audio options (0x83aa28.., applied by SoundMgr FUN_00469050), 0..1:
   master on everything; engine on the cars' engines; tire on the skids;
   sfx on the other effects; music on the songs (the caller passes the
   front-end or in-game music level). stereo 0 = Mono (0x83aa50). How
   0x469050 maps them onto its mixer channels is not decoded: this split
   is the port's. */
void audio_set_levels(float master, float sfx, float engine, float tire, float music, int stereo);
/* the generic control's sounds (the 0x837fe0 table, type 0 = GENERIC; filled by 0x50cf40) */
enum { FE_SND_UP = 0, FE_SND_DOWN = 1, FE_SND_LEFT = 2, FE_SND_RIGHT = 3, FE_SND_SELECT = 4,
       FE_SND_BACK = 5, FE_SND_START = 6, FE_SND_WRONG = 7, FE_SND_DIALOG = 10,
       FE_SND_SLIDER_LEFT = 8, FE_SND_SLIDER_RIGHT = 9 };
/* the in-game pause: only the front-end sounds and the music sound */
void audio_pause_game(int on);

/* Open + start the synth device. Returns 0 if unavailable (engine runs silent). */
SDL_AudioDeviceID audio_init(void);
/* Share of one CPU core the mixer used since the last call (percent);
 * resets the counters. Vita only (0 elsewhere). */
float audio_cost_pct(void);
void audio_selftest(void);   /* asserts the band-crossfade math */

#endif
