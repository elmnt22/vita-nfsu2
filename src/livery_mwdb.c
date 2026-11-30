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
    unsigned char level;                /* upgrade level, GroupNumber >> 5 */
    signed char shape;                  /* decal zone part: SHAPE 0 SQUARE, 1 RECT, 2 WIDE; -1 none */
    char name[32];
    char tex[32];                       /* vinyl TEXTURE */
    int r, g, b, gloss;                 /* paint / colour RED GREEN BLUE GLOSS */
    int numcolours, remap;              /* vinyl NUMCOLOURS, REMAP */
    uint32_t dname;                     /* decal NAME */
    uint32_t lang, brand;               /* LANGUAGEHASH, BRAND_NAME */
    int nremap;                         /* vinyl NUMREMAPCOLOURS (0x6212682b): pickers shown */
} MwPart;
#define KEEP(pid) (((pid) >= 70 && (pid) <= 77) || (pid) == 79 || (pid) == 80)   /* zones, paint, colours, vinyls, decals */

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
                   A_NAME = bhash("NAME"), A_LANG = bhash("LANGUAGEHASH"), A_BRAND = bhash("BRAND_NAME"),
                   A_SHAPE = bhash("SHAPE"), A_NREMAP = 0x6212682bu,
                   S_SQUARE = bhash("SQUARE"), S_RECT = bhash("RECT"), S_WIDE = bhash("WIDE");
    int cap = 0;
    for (long q = parts; q + 14 <= parts + plen; q += 14) {
        signed char pid = (signed char)b[q + 4];
        if (KEEP(pid)) cap++;
    }
    g_parts = (MwPart *)calloc((size_t)(cap ? cap : 1), sizeof *g_parts);
    if (!g_parts) return;
    for (long q = parts; q + 14 <= parts + plen; q += 14) {
        const unsigned char *r = b + q;
        signed char pid = (signed char)r[4];
        if (!KEEP(pid)) continue;
        MwPart *p = &g_parts[g_nparts++];
        p->hash = (uint32_t)(r[0] | r[1] << 8) | (uint32_t)(r[2] | r[3] << 8) << 16;
        p->partid = pid; p->group = r[5] & 0x1f; p->level = r[5] >> 5; p->shape = -1;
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
            else if (key == A_LANG) p->lang = v;
            else if (key == A_BRAND) p->brand = v;
            else if (key == A_NREMAP) p->nremap = (int)v;
            else if (key == A_SHAPE) p->shape = (signed char)(v == S_SQUARE ? 0 : v == S_RECT ? 1 : v == S_WIDE ? 2 : -1);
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
    /* '0'..'5': decal zone z's model part (slots 70-75); name NULL = the data's first one */
    int pid = kind == 'p' ? 76 : kind == 'c' ? 77 : kind == 'v' ? 79 : kind == 'd' ? 80 :
              kind >= '0' && kind <= '5' ? 70 + kind - '0' : -1;
    if ((!name && pid > 75) || pid < 0 || !db_load()) return 0;
    for (int i = 0; i < g_nparts; i++) if (g_parts[i].partid == pid && (!name || eqi(g_parts[i].name, name))) return g_parts[i].hash;
    return 0;
}
const char *livery_mwdb_part_name(uint32_t hash)
{
    if (!hash || !db_load()) return "-";
    for (int i = 0; i < g_nparts; i++) if (g_parts[i].hash == hash) return g_parts[i].name;
    return "?";
}

/* ---- decals ---- */
static const char *const k_shape[3] = { "_SQUARE", "_RECT", "_WIDE" };
/* a zone's SHAPE: the zone part's, else the data's for that zone (every MW zone part of a
   window says WIDE, of a door / quarter RECT) */
static int zone_shape(uint32_t zone_part, int z)
{
    const MwPart *zp = part_of(zone_part, 70 + z);
    if (zp && zp->shape >= 0) return zp->shape;
    for (int i = 0; i < g_nparts; i++) if (g_parts[i].partid == 70 + z && g_parts[i].shape >= 0) return g_parts[i].shape;
    return -1;
}
static uint32_t hash_on(uint32_t h, const char *s) { for (; *s; s++) h = h * 33u + (unsigned char)*s; return h; }
int livery_mwdb_decal_keys(const LiverySpec *spec, uint32_t key[LIVERY_DECAL_ZONES][LIVERY_DECAL_SLOTS])
{
    int n = 0;
    if (!db_load()) return 0;
    for (int z = 0; z < LIVERY_DECAL_ZONES; z++) {
        if (!spec->decal_zone[z]) continue;   /* no zone part: the game has no zone model there */
        int sh = zone_shape(spec->decal_zone[z], z);
        if (sh < 0) continue;
        for (int j = 0; j < LIVERY_DECAL_SLOTS; j++) {
            const MwPart *d = part_of(spec->decal[z][j], 80);
            if (!d || !d->dname) continue;
            key[z][j] = hash_on(d->dname, k_shape[sh]);   /* bStringHash("_"+SHAPE, NAME) */
            n++;
        }
    }
    return n;
}

/* ---- menus: strings (LANGUAGES/English.bin chunk 0x39000 {u32 ?, n, table offset, string
   offset}, table {u32 hash, u32 string offset}) ---- */
#define MWDB_LANG "ux0:data/NFSU2/expansion/mw/LANGUAGES/English.bin"
static unsigned char *g_lang; static long g_lang_len; static int g_lang_state;
static const char *mw_str(uint32_t h)
{
    if (!g_lang_state) {
        g_lang_state = -1;
        FILE *f = fopen(MWDB_LANG, "rb");
        unsigned char hd[8]; long o = 0;
        while (f && fseek(f, o, SEEK_SET) == 0 && fread(hd, 1, 8, f) == 8) {
            uint32_t id = rd32(hd), sz = rd32(hd + 4);
            if (id == 0x39000u && sz >= 16 && sz < (4u << 20)) {
                g_lang = (unsigned char *)malloc(sz);
                if (g_lang && fread(g_lang, 1, sz, f) == sz) { g_lang_len = (long)sz; g_lang_state = 1; }
                else { free(g_lang); g_lang = NULL; }
                break;
            }
            o += 8 + (long)sz;
        }
        if (f) fclose(f);
        if (g_lang_state < 0) printf("livery: no MW string table (%s): part names instead\n", MWDB_LANG);
    }
    if (g_lang_state < 0 || !h) return NULL;
    uint32_t n = rd32(g_lang + 4), toff = rd32(g_lang + 8), soff = rd32(g_lang + 12);
    for (uint32_t i = 0; i < n && (long)toff + (long)i * 8 + 8 <= g_lang_len; i++)
        if (rd32(g_lang + toff + i * 8) == h) {
            long so = (long)soff + (long)rd32(g_lang + toff + i * 8 + 4);
            return so < g_lang_len ? (const char *)g_lang + so : NULL;
        }
    return NULL;
}
void livery_mwdb_menu_free(void) { free(g_lang); g_lang = NULL; g_lang_len = 0; g_lang_state = 0; }

/* the labels' hashes as speed.exe holds them, in its menu order (file 0x3bc825.. for the vinyl
   groups, 0x3a5fa7.. for the decal zones) */
static const char *const k_group_key[LIVERY_VINYL_GROUPS] = {
    "CO_VINYL_FLAME", "CO_VINYL_TRIBAL", "CO_VINYL_STRIPE", "CO_VINYL_RACE_FLAG",
    "CO_VINYL_NATIONAL_FLAG", "CO_VINYL_BODY", "CO_VINYL_UNIQUE", "CO_VINYL_CONTEST" };
static const char *const k_group_name[LIVERY_VINYL_GROUPS] = {
    "FLAME", "TRIBAL", "STRIPE", "RACE_FLAG", "NATIONAL_FLAG", "BODY", "UNIQUE", "CONTEST" };
static const char *const k_zone_key[LIVERY_DECAL_ZONES] = {
    "CO_DECAL_WINDSHIELD", "CO_DECAL_REAR_WINDOW", "CO_DECAL_LEFT_DOOR", "CO_DECAL_RIGHT_DOOR",
    "CO_DECAL_LEFT_QUARTER", "CO_DECAL_RIGHT_QUARTER" };
/* FE_ATTRIB.bin frontend collections under carparts (LIVERY_RE_MW.md section 4), by level */
static const int k_vinyl_price[8] = { 0, 500, 600, 700, 800, 1000, 1200, 1500 };
static const int k_paint_price[4] = { 0, 500, 1000, 1500 };
#define DECAL_PRICE 100

static void item_of(const MwPart *p, LiveryItem *it)
{
    memset(it, 0, sizeof *it);
    it->part = p->hash;
    const char *s = mw_str(p->lang);
    snprintf(it->name, sizeof it->name, "%s", s ? s : p->name);
    snprintf(it->tex, sizeof it->tex, "%s", p->tex);
    it->group = p->group; it->level = p->level;
    it->rgba[0] = (unsigned char)p->r; it->rgba[1] = (unsigned char)p->g; it->rgba[2] = (unsigned char)p->b;
    it->rgba[3] = (unsigned char)p->gloss;
}

int livery_mwdb_vinyl_groups(LiveryGroup *out, int cap)
{
    int n = 0;
    for (int g = 0; g < LIVERY_VINYL_GROUPS && n < cap; g++) {
        const char *s = mw_str(bhash(k_group_key[g]));
        out[n].group = g; snprintf(out[n].label, sizeof out[n].label, "%s", s ? s : k_group_name[g]); n++;
    }
    return n;
}
int livery_mwdb_vinyls(const char *src, LiveryItem *out, int cap)
{
    if (!db_load()) return 0;
    size_t np = (size_t)(g_nparts ? g_nparts : 1);
    const char **tex = (const char **)malloc(sizeof *tex * np);
    int *ix = (int *)malloc(sizeof *ix * np);
    unsigned char *has = (unsigned char *)calloc(np, 1);
    int nv = 0, n = 0;
    if (tex && ix && has) {
        for (int i = 0; i < g_nparts; i++)
            if (g_parts[i].partid == 79 && g_parts[i].group < LIVERY_VINYL_GROUPS && g_parts[i].tex[0]) { ix[nv] = i; tex[nv++] = g_parts[i].tex; }
        if (livery_mw_vinyls_has(src, tex, nv, has))
            for (int g = 0; g < LIVERY_VINYL_GROUPS; g++)
                for (int k = 0; k < nv && n < cap; k++) {
                    const MwPart *p = &g_parts[ix[k]];
                    if (p->group != g || !has[k]) continue;
                    item_of(p, &out[n]);
                    out[n].price = k_vinyl_price[p->level & 7];
                    out[n].pickers = p->remap ? p->nremap : 0;
                    n++;
                }
    }
    free(tex); free(ix); free(has);
    return n;
}
int livery_mwdb_colour_list(int kind, LiveryItem *out, int cap)
{
    if (!db_load()) return 0;
    const uint32_t brand[3] = { bhash("GLOSS"), bhash("METAL"), bhash("PEARL") };
    int n = 0;
    for (int i = 0; i < g_nparts && n < cap; i++) {
        const MwPart *p = &g_parts[i];
        if (kind == 'c' && p->partid == 77) { item_of(p, &out[n]); n++; }
        else if (kind == 'p' && p->partid == 76) {
            int g = p->brand == brand[0] ? 0 : p->brand == brand[1] ? 1 : p->brand == brand[2] ? 2 : -1;
            if (g < 0) continue;   /* TRAFFIC / COP paints: not the player's */
            item_of(p, &out[n]); out[n].group = g; out[n].price = k_paint_price[p->level & 3]; n++;
        }
    }
    return n;
}
const char *livery_mwdb_zone_label(int zone)
{
    if (zone < 0 || zone >= LIVERY_DECAL_ZONES) return "";
    const char *s = mw_str(bhash(k_zone_key[zone]));
    return s ? s : k_zone_key[zone] + 9;
}
int livery_mwdb_decal_list(int zone, int digits, LiveryItem *out, int cap)
{
    if (zone < 0 || zone >= LIVERY_DECAL_ZONES || !db_load()) return 0;
    int sh = zone_shape(0, zone);
    if (sh < 0) return 0;
    uint32_t num[2][10];
    for (int d = 0; d < 10; d++) {
        char b[24];
        snprintf(b, sizeof b, "NUMBER_LEFT_%d", d); num[0][d] = bhash(b);
        snprintf(b, sizeof b, "NUMBER_RIGHT_%d", d); num[1][d] = bhash(b);
    }
    size_t np = (size_t)(g_nparts ? g_nparts : 1);
    uint32_t *key = (uint32_t *)malloc(sizeof *key * np);
    int *ix = (int *)malloc(sizeof *ix * np);
    unsigned char *has = (unsigned char *)calloc(np, 1);
    int nk = 0, n = 0;
    if (key && ix && has) {
        for (int i = 0; i < g_nparts; i++) {
            const MwPart *p = &g_parts[i];
            if (p->partid != 80 || !p->dname) continue;
            int side = 0;
            for (int d = 0; d < 10; d++) { if (p->dname == num[0][d]) side = 1; if (p->dname == num[1][d]) side = 2; }
            if (side != digits) continue;
            ix[nk] = i; key[nk++] = hash_on(p->dname, k_shape[sh]);
        }
        if (livery_mw_shared_has(key, nk, has))
            for (int k = 0; k < nk && n < cap; k++) {
                if (!has[k]) continue;
                item_of(&g_parts[ix[k]], &out[n]); out[n].price = DECAL_PRICE; n++;
            }
    }
    free(key); free(ix); free(has);
    return n;
}
