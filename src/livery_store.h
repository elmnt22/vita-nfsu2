/* livery_store.h -- where an add-on car's livery lives (LIVERY_PLAN.md L4 / L5).

   A garage car keeps its livery WITHOUT any change to the UG2 profile / garage format: its
   N2CarConfig carries only a 32-bit id in a field an add-on car never uses (LIVERY_CFG_ID:
   UG2's 4th vinyl layer, which the Car Shop never offers an add-on car), and the LiverySpec
   behind that id is a side record -- a text file beside the working garage
   (garage_livery.txt, next to garage.txt) and a copy beside each saved profile
   (profiles/<name>/LIVERY.TXT). The id is a hash of the spec's own text, so records from any
   save merge without clashes and a garage line copied anywhere (tuned slot, career car, the
   shop's preview) still names the same livery. An id with no record (an old save, a lost
   side file) is plain paint: the car looks as it did before liveries.

   Game-neutral: MW (one vinyl layer + 4 colours + decals) and Carbon (up to 20 layers with a
   transform, 4 swatches and S/V bytes each) are the same LiverySpec, stored whole. */
#ifndef OPENUG2_LIVERY_STORE_H
#define OPENUG2_LIVERY_STORE_H
#include <stdint.h>
#include "livery.h"

#ifdef __cplusplus
extern "C" {
#endif

/* the field of an add-on car's N2CarConfig that holds its livery id (0 = plain paint) */
#define LIVERY_CFG_ID(cfg) ((cfg)->vinyl[3])

/* spec's id (never 0), the spec kept in memory. keep = 1: also written to the side files
   (an installed / bought / chosen livery); 0: a shop preview, forgotten when room is needed */
uint32_t livery_store_put(const LiverySpec *spec, int keep);
/* the spec of id; 0 = unknown id (plain paint) */
int livery_store_get(uint32_t id, LiverySpec *out);
/* id becomes kept (written to the side files) */
void livery_store_keep(uint32_t id);
/* the side record of a profile folder: write every kept record there / merge its records in */
void livery_store_save_dir(const char *dir);
void livery_store_load_dir(const char *dir);

/* a preset's shown label: the data's display name when it has one, else a clean name from
   its PresetName (MW: M3GTRCAREERSTART "cover", BLn "Blacklist #n", CS_CAR_nn "Challenge
   Series nn", ...) */
void livery_preset_label(const LiveryPreset *p, char *out, int cap);
/* the car's presets with identical liveries folded (the first kept). Returns how many. */
int livery_presets_unique(const char *car, LiveryPreset *out, int cap);
/* an AI opponent's preset: deterministic per (car, opponent slot); -1 = plain paint */
int livery_opponent_pick(const char *car, int slot, int npresets);

#ifdef __cplusplus
}
#endif
#endif
