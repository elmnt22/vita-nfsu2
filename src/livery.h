/* livery.h -- add-on car liveries (E:/re-tools/out/LIVERY_PLAN.md, phases L1-L3): an MW / Carbon
   add-on car's own game's vinyl + colours over its base paint, its preset (cover) liveries and
   decals, read at runtime from the player's raw retail files (nothing converted, every file
   optional). Game-neutral: livery.c dispatches to a backend per game (livery_mw.c: Most Wanted,
   E:/re-tools/out/LIVERY_RE_MW.md; Carbon: a later backend with the same entry points).

   The result is the car's skin texture (MW: DUMMY_SKIN1, which the game puts in place of
   <CAR>_SKIN1 / GLOBAL_SKIN1 / SPOILER_SKIN1 / ROOF_SKIN), built once per livery change on the
   CPU, so drawing costs nothing extra. */
#ifndef OPENUG2_LIVERY_H
#define OPENUG2_LIVERY_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { LIVERY_GAME_NONE = 0, LIVERY_GAME_MW = 1, LIVERY_GAME_CARBON = 2 };   /* = CC_GAME_* */
#define LIVERY_SIZE 512                 /* the skin's side (MW DUMMY_SKIN1-4: 512x512 ARGB32) */
#define LIVERY_COLOURS 4                /* MW VINYL_COLOUR0_0..3 (car slots 79-82) */
#define LIVERY_DECAL_ZONES 6            /* MW DECAL_FRONT_WINDOW .. DECAL_RIGHT_QUARTER (slots 70-75) */
#define LIVERY_DECAL_SLOTS 8            /* DECAL_<zone>_TEX0..7 (slots 83-130): DUMMY_DECAL1-6, NUMBER_L/R */
#define LIVERY_CB_LAYERS 20             /* Carbon: vinyl layers of a livery (LIVERY_RE_CB.md 2) */
/* one Carbon vinyl layer (the exe's customisation struct +0x484, 0x2c bytes each). Logos,
   numbers and race flags are vinyls too: Carbon has no separate decal path. */
typedef struct {
    uint32_t vinyl;                     /* vinyl part hash (CARS/VINYLS/VINYLS.BIN key); 0 = empty */
    unsigned char xf[8];                /* packed transform 0x7b0de0: s16 tx, ty; rot; shear; sx; sy */
    uint32_t swatch[4];                 /* colour slot n: swatch part hash (0 = the vinyl's own colour) */
    unsigned char sat[4], val[4];       /* colour slot n: its saturation / brightness bytes */
} LiveryCbLayer;

/* One livery, as the source game's car slots hold it: part NAME HASHES of that game's part
   database (0 = the slot is empty). */
typedef struct {
    int game;                           /* LIVERY_GAME_* */
    uint32_t paint;                     /* BASE_PAINT part (MW slot 76); 0 = base_rgba below */
    uint32_t base_rgba;                 /* with no paint part: R | G<<8 | B<<16 | GLOSS<<24 */
    uint32_t vinyl;                     /* VINYL_LAYER0 part (MW slot 77, part id 79); 0 none */
    uint32_t colour[LIVERY_COLOURS];    /* VINYL_COLOUR0_0..3 parts (part id 77); 0 = the game's
                                           default for an empty slot */
    uint32_t decal_zone[LIVERY_DECAL_ZONES];                  /* zone model parts (slots 70-75) */
    uint32_t decal[LIVERY_DECAL_ZONES][LIVERY_DECAL_SLOTS];   /* decal texture parts (83-130) */
    char preset[32];                    /* the preset it came from ("" = custom) */
    /* Carbon (game 2): paint = a swatch part hash; the layer stack, bottom first */
    uint32_t precomp;                   /* the preset's PRECOMPVINYLS texture (0 = none) */
    uint32_t cb_mirror;                 /* bit n: layer n mirrored */
    int cb_n;                           /* layers used */
    LiveryCbLayer cb[LIVERY_CB_LAYERS];
} LiverySpec;

/* A preset ride (MW GLOBALB chunk 0x30220 PresetCar) of an add-on car. */
typedef struct {
    char name[32];                      /* PresetName, e.g. "M3GTRCAREERSTART" */
    char car[32];                       /* CarTypeName (the source game's car folder) */
    LiverySpec spec;
} LiveryPreset;

/* the game of an add-on car that can wear a livery (0 = none: a UG2 car, or a game with no
   backend yet). No file is read. */
int livery_game(const char *car);
/* 1 = the car's livery art is there (MW: CARS/<CAR>/VINYLS.BIN); logs once per car when not */
int livery_available(const char *car);

/* Composite `spec` for `car` into rgba (LIVERY_SIZE^2 x 4 bytes, R G B A; A = the game's gloss
   channel). cover (optional, LIVERY_SIZE^2 bytes): 255 where the vinyl touches the texel (its
   mask is not 0: rgba there is the composite), 0 where rgba is the base paint alone (and the
   swatch texels), for a renderer that keeps its own paint shading there. Returns 1 when done, 0 when the car's files or the spec's
   parts are missing (rgba then untouched). All scratch memory is freed before it returns. */
int livery_build(const char *car, const LiverySpec *spec, unsigned char *rgba, unsigned char *cover);
/* the spec's base paint colour (R, G, B, gloss); 0 = spec has no paint part */
int livery_base_colour(const LiverySpec *spec, unsigned char rgba[4]);

/* L3: the car's own presets (CarTypeName == its source folder), in the data's order.
   Returns how many (up to cap). */
int livery_presets(const char *car, LiveryPreset *out, int cap);
/* any preset by name (the game's PresetName, case-insensitive); 0 = none */
int livery_preset_find(int game, const char *name, LiveryPreset *out);
/* a part's hash by its name in the game's part database (kind: 'p' paint, 'c' vinyl colour,
   'v' vinyl, 'd' decal texture, '0'..'5' decal zone z's model part, name NULL = the
   data's first); 0 = not there */
uint32_t livery_part_by_name(int game, int kind, const char *name);
/* a part's name (for logs); "-" when none */
const char *livery_part_name(int game, uint32_t hash);

/* Test switch (until the shop's Vinyls menu, L4): ux0:data/NFSU2/livery.txt, one car per line:
     <CAR> preset <PRESETNAME>
     <CAR> vinyl <VINYL> [c1 [c2 [c3]]] [paint <PAINT>]     (colour parts by name, '-' = empty)
   e.g. "BMWM3GTRE46 preset M3GTRCAREERSTART", "BMWM3GTR vinyl FLAME03 VINYL_L1_COLOR04
   VINYL_L1_COLOR16 VINYL_L1_COLOR22". The file is read when a car loads; 1 = a line for car. */
int livery_test_spec(const char *car, LiverySpec *out);

/* the clock for the logged timings (main.c: SDL_GetTicks); NULL = no timings */
void livery_set_clock(unsigned (*ms)(void));

/* ---- decals (MW: separate geometry, not in the skin; LIVERY_RE_MW.md section 3) ----
   A zone's mesh <CAR>[_KITnn]_DECAL_<ZONE>_<SHAPE>_<SIZE>_A carries placeholder materials
   DUMMY_DECAL1..6 (slots 0-5) and DUMMY_NUMBER_LEFT / _RIGHT (slots 6, 7: the two digits of
   the car's number, themselves decal parts "0".."9" whose NAME is NUMBER_LEFT_n /
   NUMBER_RIGHT_n); CarRenderInfo::UpdateDecalTextures 0x74da80 puts in each the texture
   bStringHash("_" + the zone part's SHAPE, the decal part's NAME). */
enum { LIVERY_TEX_DXT1 = 1, LIVERY_TEX_DXT3 = 3, LIVERY_TEX_ARGB32 = 32 };
typedef struct { int w, h, fmt; unsigned char *data; long len; } LiveryTex;   /* base level only */
/* the texture keys the spec puts in each zone's slots (0 = slot empty) */
int livery_decal_keys(const LiverySpec *spec, uint32_t key[LIVERY_DECAL_ZONES][LIVERY_DECAL_SLOTS]);
/* one texture of the game's shared car texture pack (MW CARS/TEXTURES.BIN: the decal art),
   read and unpacked alone; 1 = out filled (free with livery_tex_free) */
int livery_shared_tex(int game, uint32_t key, LiveryTex *out);
void livery_tex_free(LiveryTex *t);

/* ---- what the Car Shop's livery menus need (L4; nothing here draws) ----
   Names are the game's own strings (MW LANGUAGES/English.bin chunk 0x39000, by the part's
   LANGUAGEHASH; the menu labels by the hashes speed.exe holds, e.g. CO_VINYL_FLAME). Prices are
   FE_ATTRIB.bin's frontend/carparts collections (LIVERY_RE_MW.md section 4): vinyls by upgrade
   level 500/600/700/800/1000/1200/1500, paint 500/1000/1500, every decal 100. */
typedef struct { int group; char label[32]; } LiveryGroup;
typedef struct {
    uint32_t part; char name[32];       /* the part's hash and its shown name */
    char tex[32];                       /* vinyl: TEXTURE */
    int group, level, price;            /* group (menu category), upgrade level, cost */
    int pickers;                        /* vinyl: colour pickers the menu shows (NUMREMAPCOLOURS);
                                           0 = fixed colours (REMAP 0) */
    unsigned char rgba[4];              /* colour / paint: R G B gloss */
} LiveryItem;
#define LIVERY_VINYL_GROUPS 8           /* MW: FLAME .. CONTEST (group 8 = internal, not shown) */
/* the vinyl categories in the game's menu order with their labels */
int livery_vinyl_groups(int game, LiveryGroup *out, int cap);
/* the vinyls car can wear (its VINYLS.BIN holds the art), menu order: by group, then the
   part pack's order. Returns how many (up to cap). */
int livery_vinyls(const char *car, LiveryItem *out, int cap);
/* the colours a vinyl's pickers offer (kind 'c', MW: the 80 VINYL_L1_COLORnn swatches) or the
   base paints (kind 'p', group = GLOSS 0 / METAL 1 / PEARL 2 in BRAND_NAME), pack order */
int livery_colour_list(int game, int kind, LiveryItem *out, int cap);
/* a decal zone's label (MW CO_DECAL_WINDSHIELD ..); "" = none */
const char *livery_decal_zone_label(int game, int zone);
/* the decals a zone offers: digits = 0 the brand decals (slots 0-5), 1 / 2 the left / right
   number digits (slots 6 / 7); only those whose art for the zone's shape is in the shared
   pack. Returns how many. */
int livery_decal_list(int game, int zone, int digits, LiveryItem *out, int cap);
/* the menus' string table and part lists are kept after the first call; this frees them */
void livery_menu_free(void);
/* Carbon: a vinyl's colour slots (the first n with a COLORnLANGUAGEHASH): label and the
   vinyl's own colour there (COLORnID). Returns how many. */
typedef struct { char label[32]; unsigned char rgba[4]; } LiverySlot;
int livery_vinyl_slots(int game, uint32_t vinyl, LiverySlot *out, int cap);
/* a key that changes whenever the spec's skin would (Carbon: the exe's 0x7b0b00 layer key);
   for the caller's "already built" check */
uint32_t livery_spec_key(const LiverySpec *spec);
/* 1 = car's skin for spec is still being baked on a worker thread (Carbon rasterising: up to
   ~40 ms on a PC); ask again next frame. 0 = livery_build returns at once (or fails). */
int livery_pending(const char *car, const LiverySpec *spec);

/* ---- backend entry points (livery.c dispatches; not for callers) ---- */
int livery_mw_build(const char *src, const LiverySpec *spec, unsigned char *rgba, unsigned char *cover);
int livery_mw_available(const char *src);
int livery_mw_base_colour(const LiverySpec *spec, unsigned char rgba[4]);
int livery_mwdb_presets(const char *src, LiveryPreset *out, int cap);
int livery_mwdb_preset_find(const char *name, LiveryPreset *out);
uint32_t livery_mwdb_part_by_name(int kind, const char *name);
const char *livery_mwdb_part_name(uint32_t hash);
int livery_mwdb_decal_keys(const LiverySpec *spec, uint32_t key[LIVERY_DECAL_ZONES][LIVERY_DECAL_SLOTS]);
int livery_mw_shared_tex(uint32_t key, LiveryTex *out);
int livery_mw_vinyls_has(const char *src, const char *const *tex, int n, unsigned char *has);
int livery_mw_shared_has(const uint32_t *keys, int n, unsigned char *has);
int livery_mwdb_vinyl_groups(LiveryGroup *out, int cap);
int livery_mwdb_vinyls(const char *src, LiveryItem *out, int cap);
int livery_mwdb_colour_list(int kind, LiveryItem *out, int cap);
const char *livery_mwdb_zone_label(int zone);
int livery_mwdb_decal_list(int zone, int digits, LiveryItem *out, int cap);
void livery_mwdb_menu_free(void);
int livery_cb_build(const char *src, const LiverySpec *spec, unsigned char *rgba, unsigned char *cover);
int livery_cb_available(const char *src);
int livery_cb_base_colour(const LiverySpec *spec, unsigned char rgba[4]);
uint32_t livery_cb_key(const LiverySpec *spec);
int livery_cb_pending(const char *src, const LiverySpec *spec);
int livery_cb_vinyl_mirror(uint32_t vinyl);   /* its MIRROR attribute: a new layer's mirror bit */
int livery_cbdb_presets(const char *src, LiveryPreset *out, int cap);
int livery_cbdb_preset_find(const char *name, LiveryPreset *out);
uint32_t livery_cbdb_part_by_name(int kind, const char *name);
const char *livery_cbdb_part_name(uint32_t hash);
int livery_cbdb_vinyl_groups(LiveryGroup *out, int cap);
int livery_cbdb_vinyls(const char *src, LiveryItem *out, int cap);
int livery_cbdb_colour_list(int kind, LiveryItem *out, int cap);
int livery_cbdb_vinyl_slots(uint32_t vinyl, LiverySlot *out, int cap);
void livery_cbdb_menu_free(void);
unsigned livery_now(void);

#ifdef __cplusplus
}
#endif
#endif
