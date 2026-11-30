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
   'v' vinyl, 'd' decal texture); 0 = not there */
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

/* ---- backend entry points (livery.c dispatches; not for callers) ---- */
int livery_mw_build(const char *src, const LiverySpec *spec, unsigned char *rgba, unsigned char *cover);
int livery_mw_available(const char *src);
int livery_mw_base_colour(const LiverySpec *spec, unsigned char rgba[4]);
int livery_mwdb_presets(const char *src, LiveryPreset *out, int cap);
int livery_mwdb_preset_find(const char *name, LiveryPreset *out);
uint32_t livery_mwdb_part_by_name(int kind, const char *name);
const char *livery_mwdb_part_name(uint32_t hash);
unsigned livery_now(void);

#ifdef __cplusplus
}
#endif
#endif
