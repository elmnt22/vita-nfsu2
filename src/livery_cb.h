/* livery_cb.h -- the Carbon livery backend's own tables (livery_cbdb.c), shared with its
   compositor (livery_cb.c). Not for callers: they use livery.h. */
#ifndef OPENUG2_LIVERY_CB_H
#define OPENUG2_LIVERY_CB_H
#include <stdint.h>
#include "livery.h"

#ifndef CB_ROOT
#define CB_ROOT "ux0:data/NFSU2/expansion/carbon"
#endif

/* a vinyl part of GLOBALB's car-part DB (chunk 0x80034602, parts carrying VINYLLANGUAGEHASH) */
typedef struct {
    uint32_t hash;          /* part name hash (0x7cd930) = the VINYLS.BIN key */
    uint32_t root;          /* PART_NAME_BASE_HASH: the variant family */
    uint32_t spec;          /* SPECIFICCARNAME (0xffffffff = any car) */
    uint32_t brand;         /* BRAND_NAME */
    uint32_t group;         /* GROUPLANGUAGEHASH */
    uint32_t vname;         /* VINYLLANGUAGEHASH */
    uint32_t upg;           /* PARTID_UPGRADE_GROUP: category & 0x1f, tier >> 5 & 7 */
    uint32_t online;        /* ONLINE (3 = online only) */
    uint32_t mirror;        /* MIRROR */
    uint32_t colorid[4];    /* COLOR0..3ID: the vinyl's own colours a slot recolours */
    uint32_t colorlang[4];  /* COLOR0..3LANGUAGEHASH: the slots' labels */
    int ncol;               /* colour slots: the first n with a label */
    const char *name;       /* its part name (string table copy) */
} CbVinyl;

int cbdb_load(void);                                   /* 1 = GLOBALB's tables are read */
const CbVinyl *cbdb_vinyl(uint32_t hash);
uint32_t cbdb_resolve(uint32_t vinyl, const char *car); /* the car's own variant (SPECIFICCARNAME) */
int cbdb_swatch(uint32_t hash, unsigned char rgb[3]);   /* swatch part (RED/GREEN/BLUE) by name hash */
int cbdb_catalogue(const char *car, uint32_t vinyl, float C[6]);   /* 0x7c68a0; 0 = not drawn */
uint32_t cbdb_hash(const char *s);
uint32_t cbdb_hash_from(const char *s, uint32_t h);
/* livery.txt "layers" tokens -> spec (livery.c) */
int cbdb_parse_layer(const char *tok, LiveryCbLayer *out);
/* livery_cb.c: the whole livery into tgt (512 x 512 x 4, R G B A, A = coverage); returns the
   layers drawn, LIVERY_CB_LAYERS + 1 for the preset's texture, -1 nothing to draw */
int livery_cb_render(const char *src, const LiverySpec *spec, unsigned char *tgt, unsigned *npath);
extern int livery_cb_force_raster;

#endif
