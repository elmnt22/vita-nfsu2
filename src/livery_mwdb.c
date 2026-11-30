/* livery_mwdb.c -- Most Wanted's car-part database and preset rides, for the add-on car liveries
   (livery.h; format: E:/re-tools/out/LIVERY_RE_MW.md section 4, reference reader
   E:/re-tools/livery/mw/carparts.py).

   Read from the player's own expansion/mw/GLOBAL/GLOBALB.BUN on the first livery request only
   (a car with no livery never opens it): the file's top-level chunks are walked with seeks and
   only two are read,
     0x80034602 CarPartPack: 0x34606 strings (offset x 4), 0x3460C attribute tables (int16 n,
                int16 index[n]), 0x34605 attributes {u32 name hash, u32 value}, 0x34604 parts,
                0x0E bytes {u32 hash, i8 PartID, u8 group | upgrade << 5, i8, u8 type index,
                u16 name offset, u16 attribute table, u16 model table};
     0x00030220 PresetCar[] 0x290 bytes: +0x08 CarTypeName[32], +0x28 PresetName[32],
                +0x60 u32 PartNameHashes[139] (0 empty, 1 keep the current part).
   Kept: the paint (PartID 76), vinyl colour (77), vinyl (79) and decal texture (80) parts with
   the attributes the composite uses, and the presets' livery slots. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "livery.h"

#define MWDB_GLOBALB "ux0:data/NFSU2/expansion/mw/GLOBAL/GLOBALB.BUN"

typedef struct {
    uint32_t hash;
    signed char partid;
    unsigned char group;                /* GroupNumber & 0x1f */
    char name[32];
    char tex[32];                       /* vinyl TEXTURE */
    int r, g, b, gloss;                 /* paint / colour RED GREEN BLUE GLOSS */
    int numcolours, remap;              /* vinyl NUMCOLOURS, REMAP */
    uint32_t dname;                     /* decal NAME */
} MwPart;

static MwPart *g_parts; static int g_nparts;
typedef struct { char car[32], name[32]; uint32_t slot[139]; } MwPreset;
static MwPreset *g_pre; static int g_npre;
static int g_state;                     /* 0 not read, 1 read, -1 failed (not retried) */

static uint32_t rd32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t bhash(const char *s) { uint32_t h = 0xffffffffu; for (; *s; s++) h = h * 33u + (unsigned char)*s; return h; }

static void pack_parse(const unsigned char *b, long n)
{
    long str = -1, slen = 0, atab = -1, alen = 0, attr = -1, nattr = 0, parts = -1, plen = 0;
    for (long q = 0; q + 8 <= n; ) {
        uint32_t id = rd32(b + q), sz = rd32(b + q + 4);
        if (q + 8 + (long)sz > n) break;
        if (id == 0x34606u) { str = q + 8; slen = sz; }
        else if (id == 0x3460Cu) { atab = q + 8; alen = sz / 2; }
        else if (id == 0x34605u) { attr = q + 8; nattr = sz / 8; }
        else if (id == 0x34604u) { parts = q + 8; plen = sz; }
        q += 8 + sz;
    }
    if (str < 0 || atab < 0 || attr < 0 || parts < 0) return;
    const uint32_t A_TEXTURE = bhash("TEXTURE"), A_NUMCOLOURS = bhash("NUMCOLOURS"), A_REMAP = bhash("REMAP"),
                   A_RED = bhash("RED"), A_GREEN = bhash("GREEN"), A_BLUE = bhash("BLUE"), A_GLOSS = bhash("GLOSS"),
                   A_NAME = bhash("NAME");
    int cap = 0;
    for (long q = parts; q + 14 <= parts + plen; q += 14) {
        signed char pid = (signed char)b[q + 4];
        if (pid == 76 || pid == 77 || pid == 79 || pid == 80) cap++;
    }
    g_parts = (MwPart *)calloc((size_t)(cap ? cap : 1), sizeof *g_parts);
    if (!g_parts) return;
    for (long q = parts; q + 14 <= parts + plen; q += 14) {
        const unsigned char *r = b + q;
        signed char pid = (signed char)r[4];
        if (!(pid == 76 || pid == 77 || pid == 79 || pid == 80)) continue;
        MwPart *p = &g_parts[g_nparts++];
        p->hash = (uint32_t)(r[0] | r[1] << 8) | (uint32_t)(r[2] | r[3] << 8) << 16;
        p->partid = pid; p->group = r[5] & 0x1f;
        unsigned no = r[8] | r[9] << 8, ao = r[10] | r[11] << 8;
        if ((long)no * 4 < slen) snprintf(p->name, sizeof p->name, "%s", (const char *)b + str + no * 4L);
        if (ao == 0xffffu || (long)ao >= alen) continue;
        int na = (int16_t)(b[atab + ao * 2L] | b[atab + ao * 2L + 1] << 8);
        for (int k = 0; k < na && ao + 1 + k < alen; k++) {
            long ai = (int16_t)(b[atab + (ao + 1 + k) * 2L] | b[atab + (ao + 1 + k) * 2L + 1] << 8);
            if (ai < 0 || ai >= nattr) continue;
            uint32_t key = rd32(b + attr + ai * 8), v = rd32(b + attr + ai * 8 + 4);
            if (key == A_TEXTURE) { if ((long)v * 4 < slen) snprintf(p->tex, sizeof p->tex, "%s", (const char *)b + str + v * 4L); }
            else if (key == A_NUMCOLOURS) p->numcolours = (int)v;
            else if (key == A_REMAP) p->remap = (int)v;
            else if (key == A_RED) p->r = (int)v;
            else if (key == A_GREEN) p->g = (int)v;
            else if (key == A_BLUE) p->b = (int)v;
            else if (key == A_GLOSS) p->gloss = (int)v;
            else if (key == A_NAME) p->dname = v;
        }
    }
}

static void presets_parse(const unsigned char *b, long n)
{
    int cnt = (int)(n / 0x290);
    g_pre = (MwPreset *)calloc((size_t)(cnt ? cnt : 1), sizeof *g_pre);
    if (!g_pre) return;
    for (int i = 0; i < cnt; i++) {
        const unsigned char *r = b + i * 0x290L;
        MwPreset *p = &g_pre[g_npre++];
        memcpy(p->car, r + 0x08, 31); memcpy(p->name, r + 0x28, 31);
        for (int s = 0; s < 139; s++) p->slot[s] = rd32(r + 0x60 + s * 4);
    }
}

static int db_load(void)
{
    if (g_state) return g_state > 0;
    g_state = -1;
    FILE *f = fopen(MWDB_GLOBALB, "rb");
    if (!f) { printf("livery: no %s (MW liveries off)\n", MWDB_GLOBALB); return 0; }
    unsigned t0 = livery_now();
    unsigned char h[8];
    long o = 0;
    while (fseek(f, o, SEEK_SET) == 0 && fread(h, 1, 8, f) == 8) {
        uint32_t id = rd32(h), sz = rd32(h + 4);
        if (id == 0x80034602u || id == 0x30220u) {
            unsigned char *b = (unsigned char *)malloc(sz ? sz : 1);
            if (b && fread(b, 1, sz, f) == sz) {
                if (id == 0x80034602u && !g_parts) pack_parse(b, (long)sz);
                else if (id == 0x30220u && !g_pre) presets_parse(b, (long)sz);
            }
            free(b);
            if (g_parts && g_pre) break;
        }
        o += 8 + (long)sz;
    }
    fclose(f);
    if (!g_parts || !g_pre) {
        printf("livery: MW GLOBALB: part pack %s, presets %s (MW liveries off)\n", g_parts ? "ok" : "MISSING", g_pre ? "ok" : "MISSING");
        free(g_parts); free(g_pre); g_parts = NULL; g_pre = NULL; g_nparts = g_npre = 0;
        return 0;
    }
    g_state = 1;
    printf("livery: MW part database: %d livery parts, %d presets, %u ms\n", g_nparts, g_npre, livery_now() - t0);
    return 1;
}

/* carparts.py Livery.part: the first part (pack order) with that hash and PartID */
static const MwPart *part_of(uint32_t hash, int partid)
{
    if (!hash || !db_load()) return NULL;
    for (int i = 0; i < g_nparts; i++) if (g_parts[i].hash == hash && g_parts[i].partid == partid) return &g_parts[i];
    return NULL;
}

/* ---- for livery_mw.c ---- */
/* MW packing (composite.py pack_colour): GLOSS<<24 | BLUE<<16 | GREEN<<8 | RED */
static uint32_t pack(const MwPart *p) { return ((((uint32_t)p->gloss << 8 | (uint32_t)p->b) << 8 | (uint32_t)p->g) << 8) | (uint32_t)p->r; }
int livery_mwdb_paint(uint32_t hash, uint32_t *packed)
{
    const MwPart *p = part_of(hash, 76);
    if (!p) return 0;
    *packed = pack(p); return 1;
}
int livery_mwdb_colour(uint32_t hash, uint32_t *packed)
{
    const MwPart *p = part_of(hash, 77);
    if (!p) return 0;
    *packed = pack(p); return 1;
}
int livery_mwdb_vinyl(uint32_t hash, const char **tex, int *numcolours, int *remap)
{
    const MwPart *p = part_of(hash, 79);
    if (!p) return 0;
    *tex = p->tex; *numcolours = p->numcolours; *remap = p->remap;
    return 1;
}
int livery_mwdb_decal_name(uint32_t hash, uint32_t *name)
{
    const MwPart *p = part_of(hash, 80);
    if (!p || !p->dname) return 0;
    *name = p->dname; return 1;
}

/* ---- livery.h ---- */
static void preset_spec(const MwPreset *p, LiveryPreset *out)
{
    memset(out, 0, sizeof *out);
    snprintf(out->name, sizeof out->name, "%s", p->name);
    snprintf(out->car, sizeof out->car, "%s", p->car);
    LiverySpec *s = &out->spec;
    s->game = LIVERY_GAME_MW;
#define SLOTV(k) (p->slot[k] > 1 ? p->slot[k] : 0)   /* 0 empty / 1 keep: nothing of the preset's own */
    s->paint = SLOTV(76);
    s->vinyl = SLOTV(77);
    for (int j = 0; j < LIVERY_COLOURS; j++) s->colour[j] = SLOTV(79 + j);
    for (int z = 0; z < LIVERY_DECAL_ZONES; z++) {
        s->decal_zone[z] = SLOTV(70 + z);
        for (int j = 0; j < LIVERY_DECAL_SLOTS; j++) s->decal[z][j] = SLOTV(83 + z * 8 + j);
    }
#undef SLOTV
    snprintf(s->preset, sizeof s->preset, "%s", p->name);
}
int livery_mwdb_presets(const char *src, LiveryPreset *out, int cap)
{
    int n = 0;
    if (!src || !db_load()) return 0;
    for (int i = 0; i < g_npre && n < cap; i++)
        if (!strcmp(g_pre[i].car, src)) preset_spec(&g_pre[i], &out[n++]);
    return n;
}
static int eqi(const char *a, const char *b) {
    for (; *a && *b; a++, b++) if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return 0;
    return !*a && !*b;
}
int livery_mwdb_preset_find(const char *name, LiveryPreset *out)
{
    if (!name || !db_load()) return 0;
    for (int i = 0; i < g_npre; i++) if (eqi(g_pre[i].name, name)) { preset_spec(&g_pre[i], out); return 1; }
    return 0;
}
uint32_t livery_mwdb_part_by_name(int kind, const char *name)
{
    int pid = kind == 'p' ? 76 : kind == 'c' ? 77 : kind == 'v' ? 79 : kind == 'd' ? 80 : -1;
    if (!name || pid < 0 || !db_load()) return 0;
    for (int i = 0; i < g_nparts; i++) if (g_parts[i].partid == pid && eqi(g_parts[i].name, name)) return g_parts[i].hash;
    return 0;
}
const char *livery_mwdb_part_name(uint32_t hash)
{
    if (!hash || !db_load()) return "-";
    for (int i = 0; i < g_nparts; i++) if (g_parts[i].hash == hash) return g_parts[i].name;
    return "?";
}
