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
/* C7: car i's source game (CC_GAME_*), its badge / brand texture name suffixes in that game's
   front end (brand NULL: UG2 has the make's logo); the logo cache path (shop.c builds it) */
int addcar_logo(int i, const char **badge, const char **brand);
const char *addcar_logo_file(void);
/* C6: the car's own engine sound sweeps (accel, decel paths); layer 0 = the engine (MW's only
   one), 1 = Carbon's exhaust. 0 = not an add-on car / no such layer. */
int addcar_engine_gin(const char *name, int layer, char *acl, char *dcl, size_t cap);

/* converts every car whose cache is missing or older (progress 0..1 for the loading
   screen); returns how many failed. Also done on demand by the first load of a car. */
int addcar_prepare(void (*progress)(float frac));

/* GLOBALB 0x34600 payload (8 filler bytes + 0x890 records) -> the same plus the add-on
   cars' records, malloc'd; NULL when there are none (the shop's own GLOBALB reader) */
unsigned char *addcar_table(const unsigned char *payload, size_t n, size_t *outn);
#endif
