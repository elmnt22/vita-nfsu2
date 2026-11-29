/* carconv -- Most Wanted (2005) / Carbon car models -> Underground 2's car format
   (World Expansion: Cars). Shared by the game's on-device conversion and the PC
   test tool (carconv.c with CARCONV_MAIN). */
#ifndef CARCONV_H
#define CARCONV_H
#include <stddef.h>
#include <stdint.h>

#define CC_VERSION 5   /* bumped whenever the converted output changes (2: collision hull <CAR>_CV, 3: no steering wheel, 4: stray parts, 5: whole-body kits as KITWnn) */
enum { CC_GAME_MW = 1, CC_GAME_CARBON = 2 };

typedef struct {
    long objects_in, objects_out, dropped_damage, dropped_lod, dropped_morph, dropped_stray, renamed;
    long meshes, groups, verts, tris, bad;
    long stride_min, stride_max, bad_normals;
} CcStats;

/* One car's GEOMETRY.BIN (raw bytes of the source game) -> UG2 layout, malloc'd in
   *out. src_name = the car's folder/mesh prefix in the source game, dst_name = its
   name in UG2 (the same unless it clashes with a UG2 car). Returns 0 on success. */
int cc_geometry(const unsigned char *in, size_t n, int game, const char *src_name,
                const char *dst_name, unsigned char **out, size_t *outn, CcStats *st);
uint32_t cc_hash(const char *s);   /* bStringHash */
#endif
