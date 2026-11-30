/* addcar -- World Expansion: Cars. The Most Wanted (2005) and Carbon cars that Underground 2
   does not have, driven as UG2 cars (CARS_PLAN.md). Read from the player's own files in
   ux0:data/NFSU2/expansion/{mw,carbon}/CARS; each car's model is converted once (carconv) into
   ux0:data/NFSU2/cache/addcars/<NAME>/. Their car types follow the 46 retail ones (type 46 on)
   in GLOBALB's car table, which is extended in memory (n2_read_patch, addcar_table). */
#ifndef ADDCAR_H
#define ADDCAR_H
#include <stddef.h>
#include <stdint.h>

#define ADDCAR_RETAIL_TYPES 46
#define ADDCAR_MAX 64

/* Settings switch (boot_settings.inc, "World Expansion: Cars"): on when the raw car files are
   there and cars_off.txt is not; addcar_set_enabled writes / removes cars_off.txt */
int addcar_enabled(void);
void addcar_set_enabled(int on);
int addcar_files_present(void);

/* at boot, before the first GLOBALB read: finds the cars and sets the nfsu2.h hooks */
void addcar_init(const char *dataroot);
int addcar_count(void);                  /* add-on cars in the table (0 = off) */
const char *addcar_name(int i);          /* its UG2 name (type ADDCAR_RETAIL_TYPES + i) */
int addcar_index(const char *name);      /* -1 = not an add-on car */
int addcar_is_type(int type);            /* 1 = type is an add-on car */
int addcar_game(int i);                  /* its game: CC_GAME_MW 1 / CC_GAME_CARBON 2 */
const char *addcar_src(int i);           /* its source game's CARS/<folder> (liveries: livery.c) */
const char *addcar_lot_twin(const char *name);   /* career lot: the UG2 car it unlocks with (NULL = open) */
/* C7: car i's source game (CC_GAME_*), its badge / brand texture name suffixes in that game's
   front end (brand NULL: UG2 has the make's logo); the logo cache path (shop.c builds it) */
int addcar_logo(int i, const char **badge, const char **brand);
const char *addcar_logo_file(void);
/* C6: the car's own engine sound sweeps (accel, decel paths); layer 0 = the engine (MW's only
   one), 1 = Carbon's exhaust. 0 = not an add-on car / no such layer. */
int addcar_engine_gin(const char *name, int layer, char *acl, char *dcl, size_t cap);
/* F0: a Carbon car's engineaudio fields (layout +0xb4..+0x120) for the engine [0] and exhaust [1]
   layers, as SFXCTL_HybridMotor / SFXCTL_HybridNGEngine read them (NFSC 0x511eb0); NULL = none */
typedef struct {
    float b4; int bc; float c0; int c4; float c8, d0; int d4, d8;
    float e0, e4, e8, f0, f8; int fc; float f100, f104, f10c; int f110; float f114, f118, f11c, f120;
} AcHybL;
/* l[k].id: the collection's +0x124 (its car_<id>_{eng,exh}_mb_ee.abk); ee: its +0x28..+0xb0 ints */
typedef struct { const char *name; struct { AcHybL v; unsigned cap; int id; int ee[35]; } l[2]; } AcHyb;
const AcHyb *addcar_hyb(const char *name);
/* H5: an MW car's engineaudio fields read by SFXCTL_HybridMotor (speed.exe 1.3 UpdateParams 0x4C5900,
   UpdateDualMixEng 0x4BD650, SetupSFX 0x4B4B60); addcar_mwhyb.h. NULL for a UG2 or Carbon car. */
typedef struct {
    float al, as, gl, gs;        /* AEMSMix_L/S_RPM, GINSUMix_L/S_RPM */
    float dal, das, dgl, dgs;    /* DECEL_AEMSMix_L/S_RPM, DECEL_GINSUMix_L/S_RPM */
    float negs;                  /* Ginsu_ACL_Neg_S_RPM */
    float adt, ddt;              /* AccelDeltaRPMThreshold, DecelDeltaRPMThreshold */
    float fin, fout;             /* GINSU_DECEL_FADE_IN / _OUT */
    float minr, maxr;            /* MinRPM, MaxRPM (m_GinsuScaledRPM) */
    unsigned dmin, dmax;         /* GINSU_Decel_MinRPM / MaxRPM */
    unsigned aemsv, daemsv, gav, gdv;   /* AEMSVol, DECEL_AEMSVol, GINSUAccelVol, GinsuDecelVol */
    unsigned lpf;                /* GINSU_LowPassCutoff */
    unsigned carid;              /* CarID: its CAR_<id>_ENG_MB_EE.abk (Csis::CAR car_class) */
} AcMwHybV;
typedef struct { const char *name; AcMwHybV v; } AcMwHyb;
const AcMwHyb *addcar_mwhyb(const char *name);
/* H5: a turbo bank's turbosfx collection (MW / Carbon CARSFX_Turbo; addcar_tsfx.h), by its file
   path (.../mw/SOUND/TURBO/<stem>.abk or .../carbon/...); NULL = not an add-on bank */
typedef struct AcTsfx { int carbon; const char *stem; int spool; float charge; int bov1, bov2; float leak; } AcTsfx;
const AcTsfx *addcar_tsfx(const char *path);
/* the EE patch file of layer 0 (engine, car_<id>_eng_mb_ee.abk) / 1 (exhaust, _exh_); 0 = none.
   H5: an MW car: layer 0 = its CAR_<CarID>_ENG_MB_EE.abk (CARSFX_DualGinsuEng::SetupLoadData's
   BankName_mainRAM), no layer 1 */
int addcar_ee_path(const char *name, int layer, char *out, size_t cap);
/* F7: the car's own game's banks: shift (SOUND/SHIFTING) by transmission level, turbo
   (SOUND/TURBO, 0 = the car has no turbo sound at that level) by turbo level, and the MW AI
   engine bank (CAR_xx_ENG_MB_SPU; 0 = none, Carbon has no AI banks). Full .abk paths. */
int addcar_shift_path(const char *name, int level, char *out, size_t cap);
int addcar_turbo_path(const char *name, int level, char *out, size_t cap);
int addcar_ai_spu_path(const char *name, char *out, size_t cap);
/* its own SWTN_CAR_nn (CAR_Sputter) bank; 0 = its game gives it none */
int addcar_swtn_path(const char *name, char *out, size_t cap);

/* F1: the car's own game's shared car materials (from its GLOBALB) as a UG2-layout TPK for
   n2_tpk_open / n2_tpk_decode, kept; NULL for a UG2 car or when the source GLOBALB is missing */
const unsigned char *addcar_global_pack(const char *car, long *len);
/* the game's (CC_GAME_MW / CC_GAME_CARBON) GLOBALB light materials, 0x135200 records, kept */
const unsigned char *addcar_light_materials(int game, long *len);

/* converts every car whose cache is missing or older (progress 0..1 for the loading
   screen); returns how many failed. Also done on demand by the first load of a car. */
int addcar_prepare(void (*progress)(float frac));
/* F8: 1 = some car (or a game's shared materials) still has to be converted (addcar_prepare) */
int addcar_prepare_needed(void);

/* H4: the car's own game's render placement (its ecar collection; addcar_render.inc). Wheels
   FL FR RR RL (MW's order). body: DegPerG, MaxGs, DegPerSec (MW CarBodyMotion). */
typedef struct {
    const char *name;
    float tire[4][4];            /* TireOffsets: x, y (tyre outer face), z, w (render radius) */
    float skid_width[4];         /* TireSkidWidth: the drawn tyre width per wheel */
    unsigned char kit_off_front[8], kit_off_rear[8];   /* KitWheelOffsetFront / Rear per kit, mm */
    float kit_width[8][2];       /* TireSkidWidthKitScale per kit (front, rear); 0 = the model's width */
    float ride_height, wheel_well, extra_pitch, camber_front, camber_rear, wheel_hop_scale;   /* in, in, deg */
    float max_tire_steer, steer_speed, shift_angle, shift_speed;                             /* deg, deg/s */
    float engine_rev, engine_rev_angle, engine_rev_speed, vib_freq, vib_max, vib_min;
    float road_noise, reflection_offset, extra_rear_tire_offset;
    float body_roll[3], body_squat[3], body_dive[3];
    float skid_fx[2], slip_fx[2];
    int spoke_count;             /* WheelSpokeCount (0x80: the left wheels mirrored) */
} AcRender;
const AcRender *addcar_render(const char *name);   /* NULL = not an add-on car */
/* wheel w (FL FR RR RL) with body kit `kit` (the KITnn number; 0 = stock): the tyre's outer face
   |y|, its drawn width (0 = the wheel model's own) and radius; 0 = not an add-on car */
int addcar_wheel_render(const char *name, int kit, int w, float *outer, float *width, float *radius);

/* GLOBALB 0x34600 payload (8 filler bytes + 0x890 records) -> the same plus the add-on
   cars' records, malloc'd; NULL when there are none (the shop's own GLOBALB reader) */
unsigned char *addcar_table(const unsigned char *payload, size_t n, size_t *outn);
#endif
