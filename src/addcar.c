/* addcar.c -- World Expansion: Cars (see addcar.h, E:/re-tools/out/CARS_PLAN.md).
   The list: CARS_CENSUS.md 11-27 with the user's rules (11-27, 11-28): a car UG2 has stays
   UG2's; a car in both MW and Carbon comes from MW; facelifts / other generations of a UG2 car
   are added (MW's 2006 WRX STI as IMPREZASTI06, Carbon's Evo IX). Carbon's 240SX and ECLIPSE are
   UG2's own cars remodelled (same body to the cm, checked 11-28 in the sim): left out. */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "addcar.h"
#include "carconv.h"

#define AC_RAW  "ux0:data/NFSU2/expansion"
#define AC_OFF  AC_RAW "/cars_off.txt"
#define AC_SWITCH AC_RAW "/cars_on.txt"
#define REC 0x890

/* name (UG2, <= 13 chars: "CARS\<name>\GEOMETRY.BIN" fills the record's 32 bytes), game,
   source folder, make, template = the UG2 car whose record it starts from (drivetrain and
   class; its handling until C5 reads the car's own) */
typedef struct { const char *name; int game; const char *src, *make, *tmpl; } AcCar;
static const AcCar k_cars[] = {
    /* Most Wanted */
    { "911GT2",       CC_GAME_MW, "911GT2",       "PORSCHE",     "SUPRA" },
    { "911TURBO",     CC_GAME_MW, "911TURBO",     "PORSCHE",     "IMPREZAWRX" },
    { "997S",         CC_GAME_MW, "997S",         "PORSCHE",     "350Z" },
    { "A4",           CC_GAME_MW, "A4",           "AUDI",        "A3" },
    { "BMWM3",        CC_GAME_MW, "BMWM3",        "BMW",         "350Z" },
    { "BMWM3GTR",     CC_GAME_MW, "BMWM3GTR",     "BMW",         "SUPRA" },
    { "BMWM3GTRE46",  CC_GAME_MW, "BMWM3GTRE46",  "BMW",         "SUPRA" },
    { "CAMARO",       CC_GAME_MW, "CAMARO",       "CHEVROLET",   "GTO" },
    { "CARRERAGT",    CC_GAME_MW, "CARRERAGT",    "PORSCHE",     "SUPRA" },
    { "CAYMANS",      CC_GAME_MW, "CAYMANS",      "PORSCHE",     "350Z" },
    { "CLIO",         CC_GAME_MW, "CLIO",         "RENAULT",     "CELICA" },
    { "CLK500",       CC_GAME_MW, "CLK500",       "MERCEDES",    "G35" },
    { "COBALTSS",     CC_GAME_MW, "COBALTSS",     "CHEVROLET",   "CIVIC" },
    { "CORVETTE",     CC_GAME_MW, "CORVETTE",     "CHEVROLET",   "GTO" },
    { "CORVETTEC6R",  CC_GAME_MW, "CORVETTEC6R",  "CHEVROLET",   "GTO" },
    { "CTS",          CC_GAME_MW, "CTS",          "CADILLAC",    "G35" },
    { "DB9",          CC_GAME_MW, "DB9",          "ASTONMARTIN", "G35" },
    { "ECLIPSEGT",    CC_GAME_MW, "ECLIPSEGT",    "MITSUBISHI",  "ECLIPSE" },
    { "ELISE",        CC_GAME_MW, "ELISE",        "LOTUS",       "RX8" },
    { "FORDGT",       CC_GAME_MW, "FORDGT",       "FORD",        "SUPRA" },
    { "GALLARDO",     CC_GAME_MW, "GALLARDO",     "LAMBORGHINI", "IMPREZAWRX" },
    { "GTI",          CC_GAME_MW, "GTI",          "VOLKSWAGEN",  "GOLF" },
    { "IMPREZASTI06", CC_GAME_MW, "IMPREZAWRX",   "SUBARU",      "IMPREZAWRX" },
    { "MONARO",       CC_GAME_MW, "MONARO",       "VAUXHALL",    "GTO" },
    { "MURCIELAGO",   CC_GAME_MW, "MURCIELAGO",   "LAMBORGHINI", "IMPREZAWRX" },
    { "PUNTO",        CC_GAME_MW, "PUNTO",        "FIAT",        "CIVIC" },
    { "RX8SPEEDT",    CC_GAME_MW, "RX8SPEEDT",    "MAZDA",       "RX8" },
    { "SL500",        CC_GAME_MW, "SL500",        "MERCEDES",    "G35" },
    { "SL65",         CC_GAME_MW, "SL65",         "MERCEDES",    "G35" },
    { "SLR",          CC_GAME_MW, "SLR",          "MERCEDES",    "SUPRA" },
    { "VIPER",        CC_GAME_MW, "VIPER",        "DODGE",       "GTO" },
    /* Carbon (not in MW) */
    { "300C",         CC_GAME_CARBON, "300C",          "CHRYSLER",   "G35" },
    { "997GT3RS",     CC_GAME_CARBON, "997GT3RS",      "PORSCHE",    "SUPRA" },
    { "997TT",        CC_GAME_CARBON, "997TT",         "PORSCHE",    "IMPREZAWRX" },
    { "BRERA",        CC_GAME_CARBON, "BRERA",         "ALFAROMEO",  "TT" },
    { "CAMARON",      CC_GAME_CARBON, "CAMARON",       "CHEVROLET",  "GTO" },
    { "CCX",          CC_GAME_CARBON, "CCX",           "KOENIGSEGG", "SUPRA" },
    { "CHALLENGER71", CC_GAME_CARBON, "CHALLENGER71",  "DODGE",      "MUSTANGGT" },
    { "CHALLENGERN",  CC_GAME_CARBON, "CHALLENGERN",   "DODGE",      "GTO" },
    { "CHARGER06",    CC_GAME_CARBON, "CHARGER06",     "DODGE",      "GTO" },
    { "CHARGER69",    CC_GAME_CARBON, "CHARGER69",     "DODGE",      "MUSTANGGT" },
    { "CHEVELLE",     CC_GAME_CARBON, "CHEVELLE",      "CHEVROLET",  "MUSTANGGT" },
    { "CORVETTEZ06",  CC_GAME_CARBON, "CORVETTEZ06",   "CHEVROLET",  "GTO" },
    { "CUDA",         CC_GAME_CARBON, "CUDA",          "PLYMOUTH",   "MUSTANGGT" },
    { "EUROPA",       CC_GAME_CARBON, "EUROPA",        "LOTUS",      "RX8" },
    { "JAGUARXK",     CC_GAME_CARBON, "JAGUARXK",      "JAGUAR",     "G35" },
    { "LANCEREVO9",   CC_GAME_CARBON, "LANCEREVO9",    "MITSUBISHI", "LANCEREVO8" },
    { "MAZDASPEED3",  CC_GAME_CARBON, "MAZDASPEED3",   "MAZDA",      "CIVIC" },
    { "MR2",          CC_GAME_CARBON, "MR2",           "TOYOTA",     "RX8" },
    { "MURCIELAGO640",CC_GAME_CARBON, "MURCIELAGO640", "LAMBORGHINI","IMPREZAWRX" },
    { "MUSTANGSHLBYN",CC_GAME_CARBON, "MUSTANGSHLBYN", "FORD",       "MUSTANGGT" },
    { "MUSTANGSHLBYO",CC_GAME_CARBON, "MUSTANGSHLBYO", "FORD",       "MUSTANGGT" },
    { "R32",          CC_GAME_CARBON, "R32",           "VOLKSWAGEN", "GOLF" },
    { "R8",           CC_GAME_CARBON, "R8",            "AUDI",       "IMPREZAWRX" },
    { "ROADRUNNER",   CC_GAME_CARBON, "ROADRUNNER",    "PLYMOUTH",   "MUSTANGGT" },
    { "ZONDA",        CC_GAME_CARBON, "ZONDA",         "PAGANI",     "SUPRA" },
};
#define NCARS ((int)(sizeof k_cars / sizeof k_cars[0]))

static int g_n, g_idx[ADDCAR_MAX];       /* the cars whose raw files are there, k_cars order */
static char g_dataroot[512];

static long long fsize(const char *p)
{
    FILE *f = fopen(p, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END); long long n = ftell(f); fclose(f);
    return n;
}
static const char *game_dir(int game) { return game == CC_GAME_CARBON ? "carbon" : "mw"; }
static void raw_path(char *out, size_t cap, const AcCar *c, const char *file)
{
    snprintf(out, cap, AC_RAW "/%s/CARS/%s/%s", game_dir(c->game), c->src, file);
}
static void cache_dir(char *out, size_t cap, const AcCar *c)
{
    snprintf(out, cap, "%s/cache/addcars/%s", g_dataroot, c->name);
}

int addcar_files_present(void)
{
    char p[512];
    for (int i = 0; i < NCARS; i++) {
        raw_path(p, sizeof p, k_cars + i, "GEOMETRY.BIN");
        if (fsize(p) > 0) return 1;
    }
    return 0;
}
int addcar_enabled(void)
{
    static int known, on;
    if (!known) {
        on = fsize(AC_SWITCH) >= 0 || (addcar_files_present() && fsize(AC_OFF) < 0);
        known = 1;
    }
    return on;
}
void addcar_set_enabled(int on)
{
    if (on) { remove(AC_OFF); }
    else { FILE *f = fopen(AC_OFF, "wb"); if (f) { fputs("World Expansion: Cars ticked off in Settings\n", f); fclose(f); } remove(AC_SWITCH); }
}

int addcar_count(void) { return g_n; }
const char *addcar_name(int i) { return i >= 0 && i < g_n ? k_cars[g_idx[i]].name : NULL; }
int addcar_index(const char *name)
{
    if (!name) return -1;
    for (int i = 0; i < g_n; i++) if (!strcmp(k_cars[g_idx[i]].name, name)) return i;
    return -1;
}
int addcar_game(int i) { return i >= 0 && i < g_n ? k_cars[g_idx[i]].game : 0; }
const char *addcar_src(int i) { return i >= 0 && i < g_n ? k_cars[g_idx[i]].src : NULL; }   /* liveries (livery.c) */
int addcar_is_type(int type) { return type >= ADDCAR_RETAIL_TYPES && type < ADDCAR_RETAIL_TYPES + g_n; }

/* ---- conversion into the cache ---- */
static unsigned char *read_all(const char *p, long *n)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *d = malloc(*n > 0 ? (size_t)*n : 1);
    if (d && fread(d, 1, (size_t)*n, f) != (size_t)*n) { free(d); d = NULL; }
    fclose(f);
    return d;
}
static int write_all(const char *p, const void *d, size_t n)
{
    FILE *f = fopen(p, "wb");
    if (!f) return 0;
    int ok = fwrite(d, 1, n, f) == n;
    if (fclose(f)) ok = 0;
    if (!ok) remove(p);
    return ok;
}
/* the marker: "carconv VERSION GAME SOURCE_SIZE" */
static int cache_ok(const AcCar *c)
{
    char p[600], raw[600], want[96], got[96] = {0};
    cache_dir(p, sizeof p, c); strcat(p, "/carconv.txt");
    raw_path(raw, sizeof raw, c, "GEOMETRY.BIN");
    snprintf(want, sizeof want, "carconv %d %d %lld\n", CC_VERSION, c->game, fsize(raw));
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    size_t k = fread(got, 1, sizeof got - 1, f); fclose(f); got[k] = 0;
    return !strcmp(got, want);
}
static int convert(const AcCar *c)
{
    char dir[600], p[700], raw[600];
    snprintf(dir, sizeof dir, "%s/cache", g_dataroot); mkdir(dir, 0777);
    snprintf(dir, sizeof dir, "%s/cache/addcars", g_dataroot); mkdir(dir, 0777);
    cache_dir(dir, sizeof dir, c); mkdir(dir, 0777);
    raw_path(raw, sizeof raw, c, "GEOMETRY.BIN");
    long n = 0; unsigned char *in = read_all(raw, &n);
    if (!in) { printf("addcar: %s: no %s\n", c->name, raw); return 0; }
    unsigned char *out = NULL; size_t on = 0; CcStats st;
    int r = cc_geometry(in, (size_t)n, c->game, c->src, c->name, &out, &on, &st);
    free(in);
    printf("addcar: %s (%s %s): objects %ld -> %ld, %ld tris, bad %ld, %ld -> %lu KB%s\n", c->name,   /* no %zu: the Vita's printf has none (F9 crash) */
           game_dir(c->game), c->src, st.objects_in, st.objects_out, st.tris, st.bad, n >> 10, (unsigned long)(on >> 10), r ? " -- FAILED" : "");
    if (r) return 0;
    snprintf(p, sizeof p, "%s/GEOMETRY.BIN", dir);
    int ok = write_all(p, out, on);
    free(out);
    /* textures: MW's car TPK is UG2's layout, copied (Carbon's: C3) */
    raw_path(raw, sizeof raw, c, "TEXTURES.BIN");
    unsigned char *t = read_all(raw, &n);
    snprintf(p, sizeof p, "%s/TEXTURES.BIN", dir);
    if (t) { ok &= write_all(p, t, (size_t)n); free(t); }
    if (!ok) return 0;
    snprintf(p, sizeof p, "%s/carconv.txt", dir);
    raw_path(raw, sizeof raw, c, "GEOMETRY.BIN");
    char m[96]; int ml = snprintf(m, sizeof m, "carconv %d %d %lld\n", CC_VERSION, c->game, fsize(raw));
    return write_all(p, m, (size_t)ml);
}
/* ---- F1: the source game's shared car materials ----
   MW / Carbon cars name textures their own game keeps in GLOBAL/GLOBALB.BUN, not in the car's
   pack: tyres (TIRE_STYLE01/_N, TIRE_BACK, TREAD), brake rotors, DOORLINE, RADIATOR, the
   DRIVER_CUTOUT silhouette, METAL_SWATCH, grilles ... UG2's GLOBALB has a few of the names
   (CARBONFIBRE, GRILL_01/02, INTERCOOLER, CARBOTTOM) and none of the rest, so those parts drew
   flat. The textures the converted cars' 0x134012 slots name are copied out of the source
   GLOBALB into one small pack per game in UG2's TPK layout (0x7c rows, n2_tpk_decode):
   cache/addcars/_<GAME>_GLOBALTEX.BIN (MW 21 textures 0.5 MB, Carbon 28 0.9 MB). Carbon's rows
   (TPK version 8: 0x59 bytes + name) are UG2's fields 0x10 earlier, same format tags. Left
   out: the window / defroster / mask slots (UG2's glass draws them). The MW plate (LICENSEPLATE
   0x4c95c6f8, in BASE_A / KIT00_BODY: MW speed.exe never swaps it, a static GLOBALB texture) is
   copied: left out it was unresolved and the plate drew black. Each pack also gets
   LICENSEPLATE for the game's own plate model (CARS/PLATES): MW GLOBALB, Carbon GLOBAL/InGameA.bun. */
#define GT_VERSION 6
static unsigned gt_u32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24; }
static void gt_w32(unsigned char *p, unsigned v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static int gt_skip(uint32_t k)
{
    switch (k) {
    case 0x7b220ddfu: case 0x1b0763a0u: case 0xd195be56u: case 0xe7e4ef49u: case 0x4cdebfcau:
    case 0x60f8b13cu: case 0x0ab88f5du: case 0x1b049702u: /* WINDOW_*, REAR_DEFROSTER, WINDOW_MASK */
        return 1;
    }
    return 0;
}
static void gt_path(char *out, size_t cap, int game, const char *ext)
{
    snprintf(out, cap, "%s/cache/addcars/_%s_GLOBALTEX.%s", g_dataroot, game == CC_GAME_CARBON ? "CARBON" : "MW", ext);
}
/* the slot keys of every converted car of this game */
static void gt_slots(const unsigned char *d, long b, long e, uint32_t *keys, int *n, int cap)
{
    while (b + 8 <= e) {
        unsigned id = gt_u32(d + b), sz = gt_u32(d + b + 4);
        long s = b + 8;
        if ((long)sz > e - s) return;
        if (id & 0x80000000u) gt_slots(d, s, s + sz, keys, n, cap);
        else if (id == 0x134012u)
            for (long k = 0; k + 8 <= (long)sz; k += 8) {
                uint32_t v = gt_u32(d + s + k); int j;
                for (j = 0; j < *n && keys[j] != v; j++) {}
                if (j == *n && *n < cap && !gt_skip(v)) keys[(*n)++] = v;
            }
        b = s + sz;
    }
}
/* the marker: version, the GLOBALB's size, the summed size of the game's converted models */
static void gt_marker(int game, char *m, size_t cap)
{
    char p[600];
    long long sum = 0;
    for (int i = 0; i < NCARS; i++) {
        if (k_cars[i].game != game) continue;
        cache_dir(p, sizeof p, k_cars + i); strcat(p, "/GEOMETRY.BIN");
        long long s = fsize(p);
        if (s > 0) sum += s;
    }
    snprintf(p, sizeof p, AC_RAW "/%s/GLOBAL/GLOBALB.BUN", game_dir(game));
    snprintf(m, cap, "globaltex %d %lld %lld\n", GT_VERSION, fsize(p), sum);
}
typedef struct { unsigned char rec[0x70]; const unsigned char *px, *pal; unsigned pxn, paln; } GtTex;
static int gt_build(int game)
{
    char p[600], m[96];
    uint32_t want[512]; int nw = 0;
    for (int i = 0; i < NCARS; i++) {
        if (k_cars[i].game != game) continue;
        cache_dir(p, sizeof p, k_cars + i); strcat(p, "/GEOMETRY.BIN");
        long n = 0; unsigned char *g = read_all(p, &n);
        if (g) { gt_slots(g, 0, n, want, &nw, 512); free(g); }
    }
    if (nw < 512) {   /* the game's own plate model's texture (car_mod.h n2_mod_plate) */
        int j; for (j = 0; j < nw && want[j] != 0x4c95c6f8u; j++) {}
        if (j == nw) want[nw++] = 0x4c95c6f8u;
    }
    if (nw < 512) {   /* CARSHADOW, the add-on cars' ambient ground shadow (main.c, DrawAmbientShadow) */
        int j; for (j = 0; j < nw && want[j] != 0xe43d65fbu; j++) {}
        if (j == nw) want[nw++] = 0xe43d65fbu;
    }
    static GtTex tx[64]; int nt = 0;
    unsigned char *lm = NULL; long lmn = 0;   /* 0x135200 records, written to _<GAME>_LIGHTMAT.BIN */
    unsigned char *keep[16]; int nkeep = 0;   /* the TPK chunks textures were taken from */
    /* GLOBALB; Carbon's LICENSEPLATE is in GLOBAL/InGameA.bun (its GLOBALB has only a 0x135200 reference) */
    static const char *const k_gfile[2] = { "GLOBALB.BUN", "InGameA.bun" };
    for (int gf = 0; gf < (game == CC_GAME_CARBON ? 2 : 1); gf++) {
    snprintf(p, sizeof p, AC_RAW "/%s/GLOBAL/%s", game_dir(game), k_gfile[gf]);
    FILE *f = fopen(p, "rb");
    if (!f) { printf("addcar: no %s (shared car textures)\n", p); if (!gf) return 0; continue; }
    unsigned char h[8];
    long pos = 0;
    while (fseek(f, pos, SEEK_SET) == 0 && fread(h, 1, 8, f) == 8) {
        unsigned id = gt_u32(h), sz = gt_u32(h + 4);
        long next = pos + 8 + (long)sz;
        if (!gf && id == 0x00135200u && sz <= 1024) {   /* the game's light materials (carfx_load_game_materials) */
            unsigned char *g2 = realloc(lm, (size_t)(lmn + 8 + sz));
            if (g2) {
                lm = g2; memcpy(lm + lmn, h, 8);
                if (fread(lm + lmn + 8, 1, sz, f) == sz) lmn += 8 + (long)sz;
            }
            pos = next; continue;
        }
        if (id != 0xb3300000u || nkeep >= 16) { pos = next; continue; }
        unsigned char *c = malloc(sz ? sz : 1);
        if (!c || fread(c, 1, sz, f) != sz) { free(c); break; }
        /* b3310000 { 33310001 version, 33310004 rows }, b3320000 { 33320002 pixels } */
        long hb = -1, he = 0, rows = -1, rowsn = 0, px = -1; unsigned ver = 0;
        for (long o = 0; o + 8 <= (long)sz;) {
            unsigned cid = gt_u32(c + o), cs = gt_u32(c + o + 4);
            if ((long)cs > (long)sz - o - 8) break;
            if (cid == 0xb3310000u) { hb = o + 8; he = hb + cs; }
            if (cid == 0xb3320000u)
                for (long q = o + 8; q + 8 <= o + 8 + (long)cs;) {
                    unsigned qi = gt_u32(c + q), qs = gt_u32(c + q + 4);
                    if (qi == 0x33320002u) {   /* 0x80-aligned from the chunk header, past the 0x11 filler */
                        long r = q + 8, run = 0;
                        while (r + run < q + 8 + (long)qs && c[r + run] == 0x11) run++;
                        run &= ~3L;
                        long a = run - (run + 8) % 0x80;
                        px = r + (a >= 0 ? a : run);
                    }
                    q += 8 + qs;
                }
            o += 8 + cs;
        }
        for (long o = hb; hb >= 0 && o + 8 <= he;) {
            unsigned cid = gt_u32(c + o), cs = gt_u32(c + o + 4);
            if (cid == 0x33310001u) ver = gt_u32(c + o + 8);
            if (cid == 0x33310004u) { rows = o + 8; rowsn = cs; }
            o += 8 + cs;
        }
        int took = 0;
        if (rows >= 0 && px >= 0) {
            long e = rows + rowsn, r = rows;
            if (ver < 8) while (r < e && c[r] == 0x11) r++;
            while (r < e && nt < 64) {
                const unsigned char *q = c + r;
                GtTex t; memset(&t, 0, sizeof t);
                unsigned key, off, paloff, size, palsz;
                long step;
                if (ver >= 8) {   /* Carbon: 12 pad, key +0xc ... w/h +0x28, tag +0x2e, name length +0x58 */
                    if (r + 0x59 > e) break;
                    step = 0x59 + q[0x58];
                    key = gt_u32(q + 0xc); off = gt_u32(q + 0x14); paloff = gt_u32(q + 0x18);
                    size = gt_u32(q + 0x1c); palsz = gt_u32(q + 0x20);
                    int nl = q[0x58] < 23 ? q[0x58] : 23;
                    memcpy(t.rec, q + 0x59, (size_t)nl);
                    t.rec[23] = 0;
                    gt_w32(t.rec + 0x18, key); gt_w32(t.rec + 0x1c, gt_u32(q + 0x10));
                    gt_w32(t.rec + 0x2c, size); gt_w32(t.rec + 0x30, palsz);
                    memcpy(t.rec + 0x38, q + 0x28, 0x20);   /* w, h, shifts, tag, mips, order, usage, blend, wz: +0x28.. -> +0x38.. */
                } else {          /* UG2 / MW: 0x7c rows, the record from +12 */
                    if (r + 0x7c > e) break;
                    step = 0x7c;
                    memcpy(t.rec, q + 12, 0x70);
                    key = gt_u32(q + 12 + 0x18); off = gt_u32(q + 12 + 0x24); paloff = gt_u32(q + 12 + 0x28);
                    size = gt_u32(q + 12 + 0x2c); palsz = gt_u32(q + 12 + 0x30);
                }
                r += step;
                int j, dup = 0;
                for (j = 0; j < nw && want[j] != key; j++) {}
                for (int k = 0; k < nt; k++) if (gt_u32(tx[k].rec + 0x18) == key) dup = 1;
                if (j == nw || dup || !(t.rec[0] >= 'A' && t.rec[0] <= 'Z')) continue;
                if (px + (long)off + (long)size > (long)sz || (palsz >= 1024 && px + (long)paloff + (long)palsz > (long)sz)) continue;
                t.px = c + px + off; t.pxn = size;
                if (palsz >= 1024) { t.pal = c + px + paloff; t.paln = palsz; }
                tx[nt++] = t; took = 1;
            }
        }
        if (took) keep[nkeep++] = c; else free(c);
        pos = next;
    }
    fclose(f);
    }
    if (lm) {
        gt_path(p, sizeof p, game, "LIGHTMAT");
        if (!write_all(p, lm, (size_t)lmn)) printf("addcar: %s light materials not written\n", game_dir(game));
        free(lm);
    }
    /* b3300000 { b3310000 { 33310004 rows } b3320000 { 33320002 0x78 filler, pixels 0x80-aligned } } */
    long pxn = 0;
    for (int i = 0; i < nt; i++) {
        pxn = (pxn + 0x7f) & ~0x7fL; gt_w32(tx[i].rec + 0x24, (unsigned)pxn); pxn += tx[i].pxn;
        if (tx[i].pal) { pxn = (pxn + 0x7f) & ~0x7fL; gt_w32(tx[i].rec + 0x28, (unsigned)pxn); pxn += tx[i].paln; }
    }
    pxn = (pxn + 0x7f) & ~0x7fL;
    long rowsz = 0x7cL * nt, hsz = 8 + rowsz, psz = 8 + 0x78 + pxn, tot = 8 + 8 + hsz + 8 + psz;
    unsigned char *o = calloc((size_t)tot, 1);
    int ok = 0;
    if (o && nt) {
        unsigned char *w = o;
        gt_w32(w, 0xb3300000u); gt_w32(w + 4, (unsigned)(tot - 8)); w += 8;
        gt_w32(w, 0xb3310000u); gt_w32(w + 4, (unsigned)hsz); w += 8;
        gt_w32(w, 0x33310004u); gt_w32(w + 4, (unsigned)rowsz); w += 8;
        for (int i = 0; i < nt; i++, w += 0x7c) memcpy(w + 12, tx[i].rec, 0x70);
        gt_w32(w, 0xb3320000u); gt_w32(w + 4, (unsigned)psz); w += 8;
        gt_w32(w, 0x33320002u); gt_w32(w + 4, (unsigned)(0x78 + pxn)); w += 8;
        memset(w, 0x11, 0x78); w += 0x78;
        for (int i = 0; i < nt; i++) {
            memcpy(w + gt_u32(tx[i].rec + 0x24), tx[i].px, tx[i].pxn);
            if (tx[i].pal) memcpy(w + gt_u32(tx[i].rec + 0x28), tx[i].pal, tx[i].paln);
        }
        gt_path(p, sizeof p, game, "BIN");
        ok = write_all(p, o, (size_t)tot);
    }
    free(o);
    for (int i = 0; i < nkeep; i++) free(keep[i]);
    printf("addcar: %s shared car textures: %d of %d slot names, %ld KB%s\n", game_dir(game), nt, nw, tot >> 10, ok ? "" : " -- not written");
    if (!ok) return 0;
    gt_marker(game, m, sizeof m);
    gt_path(p, sizeof p, game, "txt");
    return write_all(p, m, strlen(m));
}
static int gt_ok(int game)
{
    char p[600], want[96], got[96] = {0};
    gt_marker(game, want, sizeof want);
    gt_path(p, sizeof p, game, "txt");
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    size_t k = fread(got, 1, sizeof got - 1, f); fclose(f); got[k] = 0;
    return !strcmp(got, want);
}
const unsigned char *addcar_global_pack(const char *car, long *len)
{
    static unsigned char *pk[3]; static long pl[3]; static int tried[3];
    int i = addcar_index(car);
    if (i < 0) return NULL;
    int g = k_cars[g_idx[i]].game;
    if (g < 1 || g > 2) return NULL;
    if (!pk[g] && !tried[g]) {
        char p[600];
        if (!gt_ok(g)) gt_build(g);
        gt_path(p, sizeof p, g, "BIN");
        pk[g] = read_all(p, &pl[g]);
        tried[g] = 1;
    }
    *len = pl[g];
    return pk[g];
}

/* the game's light materials (GLOBALB 0x135200 records, copied by gt_build); NULL if none */
const unsigned char *addcar_light_materials(int g, long *len)
{
    static unsigned char *lm[3]; static long ln[3]; static int tried[3];
    *len = 0;
    if (g < 1 || g > 2) return NULL;
    if (!tried[g]) {
        char p[600];
        tried[g] = 1;
        if (!gt_ok(g)) gt_build(g);
        gt_path(p, sizeof p, g, "LIGHTMAT");
        lm[g] = read_all(p, &ln[g]);
    }
    *len = ln[g];
    return lm[g];
}

int addcar_prepare_needed(void)
{
    if (!g_n) return 0;
    for (int i = 0; i < g_n; i++) if (!cache_ok(k_cars + g_idx[i])) return 1;
    for (int g = CC_GAME_MW; g <= CC_GAME_CARBON; g++)
        for (int i = 0; i < g_n; i++) if (k_cars[g_idx[i]].game == g) { if (!gt_ok(g)) return 1; break; }
    return 0;
}
int addcar_prepare(void (*progress)(float frac))
{
    int bad = 0;
    for (int i = 0; i < g_n; i++) {
        if (progress) progress((float)i / (float)(g_n ? g_n : 1));
        const AcCar *c = k_cars + g_idx[i];
        if (!cache_ok(c) && !convert(c)) bad++;
    }
    for (int g = CC_GAME_MW; g <= CC_GAME_CARBON; g++) {   /* F1: the shared car materials, after the models */
        int any = 0;
        for (int i = 0; i < g_n; i++) if (k_cars[g_idx[i]].game == g) any = 1;
        if (any && !gt_ok(g)) gt_build(g);
    }
    if (progress) progress(1.0f);
    return bad;
}

/* nfsu2.h n2_car_dir: an add-on car's folder (converted on its first use) */
static const char *car_dir(const char *car)
{
    int i = addcar_index(car);
    if (i < 0) return NULL;
    static char dir[ADDCAR_MAX][600];
    const AcCar *c = k_cars + g_idx[i];
    if (!dir[i][0]) {
        if (!cache_ok(c) && !convert(c)) printf("addcar: %s could not be converted\n", c->name);
        cache_dir(dir[i], sizeof dir[i], c);
    }
    return dir[i];
}

/* ---- stance (H4, 1:1 with the car's own game) ----
   Each car's four GLOBALB wheel rows from its own game's physics at rest and its own render rule
   (addcar_stance.inc, E:/re-tools/vlt/mstance_gen.py): the rest compression of each axle's spring
   (SPRING_STIFFNESS, SPRING_PROGRESSION, the car's MASS and FRONT_WEIGHT_BIAS) less its RIDE_HEIGHT,
   plus the render radius, less the body's ecar RideHeight and WheelWell clamp gives the hub over the
   model origin; x, the outer face and R are its TireOffsets, the width its TireSkidWidth and the contact
   y MW's physics wheel ((TRACK_WIDTH - SECTION_WIDTH) / 2). UG2 stands the model origin avg(R - z)
   over the ground, so the tyres touch as in the car's own game. */
typedef struct { const char *name; float w[4][6]; float origin; } AcStance;
static const AcStance k_stance[] = {
#include "addcar_stance.inc"
};
static const AcStance *stance_for(const char *name)
{
    for (size_t i = 0; i < sizeof k_stance / sizeof *k_stance; i++)
        if (!strcmp(k_stance[i].name, name)) return k_stance + i;
    return NULL;
}
static void put_f(unsigned char *r, int off, float v) { memcpy(r + off, &v, 4); }
/* GLOBALB wheel row i at rec+0x120+0x30*i: x, y (contact = tyre centre), z (hub over the model
   origin), 0, R, width, 0, outer face, outer face with the wide body kit */
static void put_stance(unsigned char *r, const AcStance *s)
{
    for (int i = 0; i < 4; i++) {
        int o = 0x120 + 0x30 * i;
        put_f(r, o + 0x00, s->w[i][0]);
        put_f(r, o + 0x04, s->w[i][1]);
        put_f(r, o + 0x08, s->w[i][2]);
        put_f(r, o + 0x10, s->w[i][3]);
        put_f(r, o + 0x14, s->w[i][4]);
        put_f(r, o + 0x1c, s->w[i][5]);
        put_f(r, o + 0x20, s->w[i][5]);
    }
}

/* ---- render placement (H4, 1:1 with the car's own game) ----
   The car's own ecar values, as MW's CarRenderConn / CarRenderInfo use them (decomp World/CarRender.cpp
   UpdateWheelYRenderOffset, World/CarRenderConn.cpp; Carbon's ecar carries the same fields). Wheels
   FL FR RR RL as MW. Per wheel the tyre's outer face is |TireOffsets.y| plus the body kit's
   KitWheelOffsetFront / Rear[kit] (mm); the drawn tyre is TireSkidWidth[wheel] * TireSkidWidthKitScale
   [kit].x (front) / .y (rear) wide (0 = the wheel model's own width) and TireOffsets.w (at least 0.1 m)
   in radius, whatever wheel model is fitted (MW scales the model to both). */
static const AcRender k_render[] = {
#include "addcar_render.inc"
};
const AcRender *addcar_render(const char *name)
{
    if (!name) return NULL;
    for (size_t i = 0; i < sizeof k_render / sizeof *k_render; i++)
        if (!strcmp(k_render[i].name, name)) return k_render + i;
    return NULL;
}
int addcar_wheel_render(const char *name, int kit, int w, float *outer, float *width, float *radius)
{
    const AcRender *r = addcar_render(name);
    if (!r || w < 0 || w > 3) return 0;
    int front = w < 2, kk = kit >= 0 && kit < 8 ? kit : 0;
    float off = (front ? r->kit_off_front[kk] : r->kit_off_rear[kk]) * 0.001f;
    float y = r->tire[w][1];
    *outer = fabsf(y) + off;
    float ks = front ? r->kit_width[kk][0] : r->kit_width[kk][1];
    *width = r->skid_width[w] * ks;
    *radius = fmaxf(r->tire[w][3], 0.1f);   /* Tweak_MinRenderTireRadius */
    return 1;
}

/* ---- powertrain (C5) ----
   Each car's own engine, gearbox, drive and mass from its game's attributes.bin (engine TORQUE /
   IDLE / RED_LINE / MAX_RPM, transmission GEAR_RATIO / FINAL_GEAR / TORQUE_SPLIT = front share,
   pvehicle MASS in kg), written over the template's GLOBALB values. Torque: the record's units
   are 0.0013 per MW ft-lb and 0.00126 per Carbon ft-lb (median peak ratio over the cars each game
   shares with UG2: 10 MW 0.00128, 15 Carbon 0.00126; the games' records agree, refit 11-30). Gear
   ratios and final drive carry over as they are (the shared cars' match exactly). Some cars'
   pvehicle points at a powertrain under another (hashed) collection: IMPREZASTI06, RX8SPEEDT,
   CORVETTEZ06, R32, and R8 (which uses the story car's, 'darius'). */
typedef struct { const char *name; float mass, idle, red, maxrpm, torque[9], final, reverse, fwd[6]; int ngear; float rear; } AcPower;
static const AcPower k_power[] = {
    { "300C", 1.888f, 800.0f, 6200.0f, 7200.0f, { 0.1134f, 0.1991f, 0.3402f, 0.4763f, 0.4599f, 0.4196f, 0.3742f, 0.3289f, 0.2948f }, 4.250f, -2.800f, { 3.590f, 2.190f, 1.410f, 1.050f, 0.830f, 0.000f }, 5, 1.00f },
    { "911GT2", 1.440f, 950.0f, 6750.0f, 7750.0f, { 0.1950f, 0.3055f, 0.4550f, 0.5655f, 0.5330f, 0.4589f, 0.4147f, 0.3861f, 0.3796f }, 3.440f, -2.600f, { 3.820f, 2.050f, 1.410f, 1.120f, 0.920f, 0.750f }, 6, 1.00f },
    { "911TURBO", 1.590f, 950.0f, 8400.0f, 9400.0f, { 0.1365f, 0.2470f, 0.3900f, 0.5070f, 0.4290f, 0.3640f, 0.3185f, 0.2925f, 0.2860f }, 3.440f, -3.200f, { 3.820f, 2.050f, 1.410f, 1.120f, 0.920f, 0.750f }, 6, 0.50f },
    { "997GT3RS", 1.360f, 900.0f, 8200.0f, 9200.0f, { 0.2205f, 0.3289f, 0.4523f, 0.5078f, 0.4788f, 0.4208f, 0.3641f, 0.3200f, 0.2873f }, 3.550f, -2.900f, { 3.820f, 2.150f, 1.560f, 1.210f, 1.000f, 0.850f }, 6, 1.00f },
    { "997S", 1.423f, 800.0f, 7300.0f, 8300.0f, { 0.1690f, 0.2275f, 0.2990f, 0.3835f, 0.3744f, 0.3510f, 0.3250f, 0.3055f, 0.2925f }, 3.200f, -3.100f, { 3.910f, 2.320f, 1.610f, 1.280f, 1.080f, 0.880f }, 6, 1.00f },
    { "997TT", 1.422f, 900.0f, 7300.0f, 8300.0f, { 0.2318f, 0.3150f, 0.4763f, 0.5342f, 0.5040f, 0.4435f, 0.3830f, 0.3364f, 0.3024f }, 3.750f, -2.900f, { 3.310f, 1.950f, 1.410f, 1.130f, 0.970f, 0.820f }, 6, 0.50f },
    { "A4", 1.579f, 800.0f, 7400.0f, 8400.0f, { 0.1248f, 0.1729f, 0.2587f, 0.3172f, 0.2873f, 0.2600f, 0.2353f, 0.2145f, 0.2015f }, 3.866f, -2.800f, { 3.670f, 2.050f, 1.462f, 1.133f, 0.919f, 0.778f }, 6, 0.50f },
    { "BMWM3", 1.350f, 800.0f, 8500.0f, 9500.0f, { 0.1937f, 0.2327f, 0.2886f, 0.3458f, 0.3679f, 0.3575f, 0.3315f, 0.3055f, 0.2964f }, 3.850f, -3.790f, { 3.400f, 2.085f, 1.500f, 1.250f, 1.090f, 0.910f }, 6, 1.00f },
    { "BMWM3GTR", 1.350f, 800.0f, 8500.0f, 9500.0f, { 0.1937f, 0.2327f, 0.2886f, 0.3458f, 0.3679f, 0.3575f, 0.3315f, 0.3055f, 0.2964f }, 3.850f, -3.790f, { 3.400f, 2.085f, 1.500f, 1.250f, 1.090f, 0.910f }, 6, 1.00f },
    { "BMWM3GTRE46", 1.300f, 800.0f, 8500.0f, 9500.0f, { 0.2210f, 0.3263f, 0.4420f, 0.5564f, 0.6071f, 0.5876f, 0.5343f, 0.4875f, 0.4550f }, 3.400f, -3.200f, { 4.100f, 2.530f, 1.670f, 1.230f, 1.000f, 0.830f }, 6, 1.00f },
    { "BRERA", 1.579f, 800.0f, 6200.0f, 7200.0f, { 0.1071f, 0.1499f, 0.2255f, 0.3163f, 0.3049f, 0.2684f, 0.2356f, 0.2142f, 0.1978f }, 4.100f, -2.800f, { 3.670f, 2.050f, 1.462f, 1.150f, 0.919f, 0.745f }, 6, 0.50f },
    { "CAMARO", 1.386f, 800.0f, 6000.0f, 7000.0f, { 0.1885f, 0.2860f, 0.4420f, 0.4979f, 0.4290f, 0.3705f, 0.3315f, 0.3055f, 0.2860f }, 3.070f, -2.600f, { 2.800f, 1.900f, 1.400f, 1.100f, 0.870f, 0.000f }, 5, 1.00f },
    { "CAMARON", 1.420f, 800.0f, 6500.0f, 7500.0f, { 0.2180f, 0.3919f, 0.7081f, 1.0345f, 1.0231f, 0.9148f, 0.7925f, 0.7018f, 0.6287f }, 4.250f, -2.700f, { 3.500f, 1.830f, 1.290f, 1.040f, 0.860f, 0.730f }, 6, 1.00f },
    { "CARRERAGT", 1.400f, 800.0f, 8400.0f, 9400.0f, { 0.1885f, 0.2275f, 0.3185f, 0.4550f, 0.5655f, 0.5135f, 0.4745f, 0.4446f, 0.4290f }, 4.300f, -2.190f, { 2.800f, 1.870f, 1.360f, 1.070f, 0.900f, 0.750f }, 6, 1.00f },
    { "CAYMANS", 1.345f, 950.0f, 7300.0f, 8300.0f, { 0.1794f, 0.2288f, 0.3003f, 0.3653f, 0.3432f, 0.3172f, 0.3003f, 0.2860f, 0.2717f }, 3.550f, -2.900f, { 3.310f, 1.950f, 1.410f, 1.130f, 0.970f, 0.820f }, 6, 1.00f },
    { "CCX", 1.180f, 800.0f, 7600.0f, 8600.0f, { 0.1323f, 0.1600f, 0.2230f, 0.3188f, 0.3969f, 0.3604f, 0.3326f, 0.3112f, 0.3011f }, 4.600f, -3.000f, { 2.800f, 1.773f, 1.267f, 1.000f, 0.833f, 0.710f }, 6, 1.00f },
    { "CHALLENGER71", 1.724f, 800.0f, 6000.0f, 7000.0f, { 0.2092f, 0.3289f, 0.5632f, 0.6590f, 0.6111f, 0.5342f, 0.4675f, 0.4133f, 0.3717f }, 3.750f, -2.600f, { 3.750f, 1.990f, 1.270f, 0.925f, 0.750f, 0.000f }, 5, 1.00f },
    { "CHALLENGERN", 1.386f, 800.0f, 6400.0f, 7400.0f, { 0.1890f, 0.3780f, 0.6804f, 0.8240f, 0.7938f, 0.6892f, 0.5935f, 0.5254f, 0.4687f }, 4.525f, -2.600f, { 3.650f, 1.900f, 1.350f, 1.050f, 0.825f, 0.700f }, 6, 1.00f },
    { "CHARGER06", 1.891f, 800.0f, 5800.0f, 6800.0f, { 0.2344f, 0.3541f, 0.5468f, 0.6174f, 0.5720f, 0.5040f, 0.4334f, 0.3830f, 0.3427f }, 3.600f, -3.170f, { 3.700f, 2.000f, 1.350f, 1.070f, 0.850f, 0.000f }, 5, 1.00f },
    { "CHARGER69", 1.668f, 800.0f, 6000.0f, 7000.0f, { 0.2633f, 0.3982f, 0.6161f, 0.6943f, 0.6426f, 0.5670f, 0.5040f, 0.4599f, 0.4284f }, 4.000f, -2.600f, { 3.750f, 2.000f, 1.250f, 0.900f, 0.700f, 0.000f }, 5, 1.00f },
    { "CHEVELLE", 1.588f, 800.0f, 6500.0f, 7500.0f, { 0.2331f, 0.3515f, 0.5431f, 0.6124f, 0.5670f, 0.5002f, 0.4448f, 0.4057f, 0.3780f }, 4.200f, -2.600f, { 3.750f, 2.000f, 1.250f, 0.900f, 0.700f, 0.000f }, 5, 1.00f },
    { "CLIO", 1.402f, 800.0f, 7500.0f, 8500.0f, { 0.1300f, 0.1599f, 0.2119f, 0.2873f, 0.2834f, 0.2600f, 0.2340f, 0.2145f, 0.2054f }, 3.940f, -2.800f, { 3.910f, 2.110f, 1.480f, 1.100f, 0.900f, 0.760f }, 6, 1.00f },
    { "CLK500", 1.629f, 800.0f, 6700.0f, 7700.0f, { 0.1430f, 0.2210f, 0.3900f, 0.4420f, 0.4225f, 0.3575f, 0.3120f, 0.2860f, 0.2665f }, 3.100f, -2.800f, { 4.100f, 2.860f, 1.920f, 1.450f, 1.120f, 0.960f }, 6, 1.00f },
    { "COBALTSS", 1.273f, 800.0f, 6500.0f, 7500.0f, { 0.1105f, 0.1430f, 0.1963f, 0.2340f, 0.2340f, 0.2145f, 0.1950f, 0.1794f, 0.1690f }, 4.050f, -2.600f, { 3.380f, 1.760f, 1.180f, 0.900f, 0.710f, 0.000f }, 5, 0.00f },
    { "CORVETTE", 1.470f, 800.0f, 6500.0f, 7500.0f, { 0.1300f, 0.1950f, 0.2730f, 0.3900f, 0.5200f, 0.4810f, 0.4355f, 0.3965f, 0.3640f }, 3.420f, -2.700f, { 2.970f, 2.070f, 1.510f, 1.150f, 0.920f, 0.740f }, 6, 1.00f },
    { "CORVETTEC6R", 1.300f, 800.0f, 7000.0f, 8000.0f, { 0.1989f, 0.2925f, 0.4329f, 0.6734f, 0.7501f, 0.6799f, 0.5863f, 0.5161f, 0.4576f }, 3.100f, -2.500f, { 2.970f, 1.900f, 1.430f, 1.100f, 0.900f, 0.750f }, 6, 1.00f },
    { "CORVETTEZ06", 1.420f, 800.0f, 7000.0f, 8000.0f, { 0.1928f, 0.3465f, 0.6262f, 0.9148f, 0.9059f, 0.8089f, 0.6930f, 0.6061f, 0.5393f }, 4.350f, -2.700f, { 3.600f, 1.830f, 1.290f, 1.050f, 0.860f, 0.730f }, 6, 1.00f },
    { "CTS", 1.595f, 800.0f, 6700.0f, 7700.0f, { 0.1170f, 0.1755f, 0.2808f, 0.3692f, 0.3601f, 0.3328f, 0.2951f, 0.2717f, 0.2574f }, 3.300f, -3.000f, { 3.570f, 2.040f, 1.340f, 1.000f, 0.850f, 0.000f }, 5, 1.00f },
    { "CUDA", 1.642f, 800.0f, 5500.0f, 6500.0f, { 0.2923f, 0.3843f, 0.6224f, 0.9085f, 0.9085f, 0.8051f, 0.6955f, 0.6124f, 0.5494f }, 3.400f, -2.600f, { 2.400f, 1.310f, 0.920f, 0.800f, 0.700f, 0.000f }, 5, 1.00f },
    { "DB9", 1.710f, 800.0f, 6800.0f, 7800.0f, { 0.1560f, 0.2340f, 0.3380f, 0.4550f, 0.5460f, 0.5070f, 0.4550f, 0.4186f, 0.3939f }, 3.540f, -2.500f, { 3.070f, 1.974f, 1.435f, 1.148f, 0.935f, 0.775f }, 6, 1.00f },
    { "ECLIPSEGT", 1.578f, 800.0f, 6500.0f, 7500.0f, { 0.1560f, 0.1885f, 0.2405f, 0.2990f, 0.3393f, 0.3120f, 0.2821f, 0.2600f, 0.2405f }, 3.500f, -2.800f, { 3.214f, 2.238f, 1.535f, 1.171f, 1.000f, 0.790f }, 6, 0.00f },
    { "ELISE", 0.861f, 800.0f, 8300.0f, 9300.0f, { 0.1170f, 0.1352f, 0.1586f, 0.1820f, 0.1937f, 0.1898f, 0.1742f, 0.1612f, 0.1547f }, 4.000f, -3.250f, { 3.300f, 2.050f, 1.481f, 1.166f, 0.916f, 0.815f }, 6, 1.00f },
    { "EUROPA", 0.995f, 800.0f, 8000.0f, 9000.0f, { 0.1058f, 0.1247f, 0.1525f, 0.1877f, 0.1966f, 0.1714f, 0.1487f, 0.1323f, 0.1197f }, 4.200f, -3.250f, { 3.300f, 2.050f, 1.481f, 1.200f, 1.010f, 0.870f }, 6, 1.00f },
    { "FORDGT", 1.545f, 800.0f, 6500.0f, 7500.0f, { 0.2613f, 0.3484f, 0.4797f, 0.5668f, 0.5902f, 0.5226f, 0.4797f, 0.4433f, 0.4147f }, 3.360f, -3.000f, { 2.610f, 1.710f, 1.230f, 0.940f, 0.770f, 0.630f }, 6, 1.00f },
    { "GALLARDO", 1.614f, 800.0f, 8000.0f, 9000.0f, { 0.1560f, 0.2470f, 0.3445f, 0.4485f, 0.4888f, 0.4355f, 0.3913f, 0.3627f, 0.3380f }, 3.820f, -2.625f, { 2.563f, 1.850f, 1.423f, 1.138f, 0.939f, 0.810f }, 6, 0.50f },
    { "GTI", 1.328f, 800.0f, 7000.0f, 8000.0f, { 0.1118f, 0.1807f, 0.2509f, 0.2431f, 0.2249f, 0.2093f, 0.1950f, 0.1833f, 0.1742f }, 3.940f, -2.660f, { 3.360f, 2.090f, 1.470f, 1.100f, 0.870f, 0.775f }, 6, 0.00f },
    { "IMPREZASTI06", 1.480f, 800.0f, 7000.0f, 8000.0f, { 0.1625f, 0.1950f, 0.2470f, 0.3250f, 0.3549f, 0.3185f, 0.2795f, 0.2470f, 0.2210f }, 3.600f, -3.000f, { 3.636f, 2.375f, 1.761f, 1.346f, 0.971f, 0.756f }, 6, 0.50f },
    { "JAGUARXK", 1.595f, 800.0f, 6000.0f, 7000.0f, { 0.1159f, 0.1940f, 0.3049f, 0.3956f, 0.4070f, 0.3780f, 0.3402f, 0.3049f, 0.2848f }, 3.820f, -2.500f, { 2.700f, 1.800f, 1.350f, 1.070f, 0.870f, 0.750f }, 6, 1.00f },
    { "LANCEREVO9", 1.490f, 850.0f, 7000.0f, 8000.0f, { 0.1247f, 0.2344f, 0.4057f, 0.4511f, 0.4057f, 0.3503f, 0.3112f, 0.2797f, 0.2646f }, 4.600f, -2.500f, { 3.200f, 1.800f, 1.275f, 1.000f, 0.800f, 0.670f }, 6, 0.50f },
    { "MAZDASPEED3", 1.238f, 800.0f, 6700.0f, 7700.0f, { 0.1033f, 0.1424f, 0.2129f, 0.2608f, 0.2369f, 0.2142f, 0.1940f, 0.1764f, 0.1663f }, 4.625f, -2.800f, { 3.800f, 2.170f, 1.535f, 1.171f, 0.922f, 0.725f }, 6, 0.00f },
    { "MONARO", 1.693f, 800.0f, 6200.0f, 7200.0f, { 0.1438f, 0.1918f, 0.2493f, 0.3356f, 0.4212f, 0.3835f, 0.3354f, 0.3068f, 0.2873f }, 3.460f, -3.280f, { 2.970f, 2.070f, 1.430f, 1.100f, 0.840f, 0.570f }, 6, 1.00f },
    { "MR2", 1.529f, 800.0f, 7200.0f, 8200.0f, { 0.1273f, 0.1663f, 0.2495f, 0.3011f, 0.3011f, 0.2646f, 0.2293f, 0.2029f, 0.1814f }, 3.750f, -2.800f, { 3.230f, 2.015f, 1.391f, 1.070f, 0.850f, 0.000f }, 5, 1.00f },
    { "MURCIELAGO", 1.653f, 800.0f, 8000.0f, 9000.0f, { 0.1820f, 0.2145f, 0.3380f, 0.5525f, 0.6227f, 0.5850f, 0.5200f, 0.4680f, 0.4420f }, 3.000f, -3.100f, { 2.940f, 2.056f, 1.520f, 1.179f, 1.030f, 0.914f }, 6, 0.50f },
    { "MURCIELAGO640", 1.653f, 800.0f, 8000.0f, 9000.0f, { 0.2041f, 0.2633f, 0.4196f, 0.5872f, 0.6615f, 0.6224f, 0.5531f, 0.4914f, 0.4435f }, 3.320f, -3.100f, { 2.940f, 2.056f, 1.520f, 1.179f, 1.030f, 0.914f }, 6, 0.50f },
    { "MUSTANGSHLBYN", 1.778f, 750.0f, 6250.0f, 7250.0f, { 0.3604f, 0.4750f, 0.7686f, 1.1227f, 1.1214f, 0.9941f, 0.8820f, 0.7812f, 0.7056f }, 4.250f, -2.600f, { 3.400f, 1.780f, 1.250f, 0.970f, 0.800f, 0.670f }, 6, 1.00f },
    { "MUSTANGSHLBYO", 1.597f, 800.0f, 5500.0f, 6500.0f, { 0.2772f, 0.3654f, 0.5909f, 0.8631f, 0.8631f, 0.7648f, 0.6602f, 0.5821f, 0.5216f }, 3.400f, -2.600f, { 2.400f, 1.310f, 1.000f, 0.800f, 0.700f, 0.000f }, 5, 1.00f },
    { "PUNTO", 1.100f, 800.0f, 6500.0f, 7500.0f, { 0.1170f, 0.1560f, 0.2015f, 0.2340f, 0.2340f, 0.2106f, 0.1911f, 0.1742f, 0.1599f }, 3.700f, -2.500f, { 3.545f, 2.158f, 1.480f, 1.121f, 0.921f, 0.730f }, 6, 0.00f },
    { "R32", 1.328f, 800.0f, 7000.0f, 8000.0f, { 0.1399f, 0.1877f, 0.2533f, 0.2533f, 0.2381f, 0.2192f, 0.1978f, 0.1827f, 0.1663f }, 4.650f, -2.660f, { 3.360f, 2.090f, 1.470f, 1.100f, 0.860f, 0.720f }, 6, 0.50f },
    { "R8", 1.590f, 800.0f, 7000.0f, 8000.0f, { 0.2709f, 0.5292f, 0.8014f, 0.8001f, 0.7560f, 0.7106f, 0.6426f, 0.5758f, 0.5204f }, 2.900f, -2.800f, { 2.940f, 2.056f, 1.520f, 1.179f, 0.970f, 0.820f }, 6, 0.50f },
    { "ROADRUNNER", 1.560f, 800.0f, 6500.0f, 7500.0f, { 0.2369f, 0.3578f, 0.5544f, 0.6250f, 0.5783f, 0.5103f, 0.4536f, 0.4145f, 0.3856f }, 4.350f, -2.600f, { 3.750f, 2.000f, 1.250f, 0.900f, 0.700f, 0.000f }, 5, 1.00f },
    { "RX8SPEEDT", 1.400f, 800.0f, 7000.0f, 8000.0f, { 0.2014f, 0.2397f, 0.2973f, 0.3356f, 0.3874f, 0.3978f, 0.3640f, 0.3341f, 0.3068f }, 2.700f, -3.790f, { 2.800f, 1.700f, 1.380f, 1.160f, 1.050f, 0.930f }, 6, 1.00f },
    { "SL500", 1.590f, 800.0f, 6200.0f, 7200.0f, { 0.1560f, 0.2730f, 0.4368f, 0.4550f, 0.4290f, 0.3705f, 0.3250f, 0.2990f, 0.2860f }, 2.820f, -3.420f, { 4.380f, 2.860f, 1.920f, 1.450f, 1.120f, 0.960f }, 6, 1.00f },
    { "SL65", 1.950f, 800.0f, 5950.0f, 6950.0f, { 0.2275f, 0.5200f, 0.8125f, 0.7800f, 0.6890f, 0.6240f, 0.5720f, 0.5330f, 0.5135f }, 2.650f, -3.160f, { 3.590f, 2.190f, 1.410f, 1.040f, 0.830f, 0.000f }, 5, 1.00f },
    { "SLR", 1.700f, 800.0f, 7000.0f, 8000.0f, { 0.2080f, 0.2860f, 0.4160f, 0.6201f, 0.6799f, 0.6149f, 0.5317f, 0.4732f, 0.4433f }, 3.060f, -3.170f, { 3.400f, 2.190f, 1.410f, 1.000f, 0.831f, 0.000f }, 5, 1.00f },
    { "VIPER", 1.550f, 800.0f, 6000.0f, 7000.0f, { 0.1950f, 0.3575f, 0.5850f, 0.6799f, 0.6513f, 0.5759f, 0.5200f, 0.4940f, 0.4875f }, 3.070f, -2.600f, { 2.660f, 1.780f, 1.300f, 1.000f, 0.740f, 0.500f }, 6, 1.00f },
    { "ZONDA", 1.280f, 800.0f, 7000.0f, 8000.0f, { 0.1613f, 0.2079f, 0.3314f, 0.4637f, 0.5229f, 0.4914f, 0.4372f, 0.3881f, 0.3503f }, 4.050f, -2.190f, { 2.750f, 1.773f, 1.267f, 1.000f, 0.833f, 0.710f }, 6, 1.00f },
};
/* GLOBALB powertrain: mass (t) +0x220, idle / redline / limiter +0x300, torque[9] +0x310 (idle..limiter);
   four gearbox blocks (stock, then the three upgrade levels) at +0x2c0 / +0x460 / +0x4a0 / +0x4e0:
   final drive +0x08 and +0x0c, rear share +0x10, gear count +0x18 (int), reverse +0x20, forward
   ratios +0x28. The upgrade levels keep the template's step on the final drive (taller each level). */
/* F2: stock speed limiter (+0x3a0, mph) = the car's top speed in its own game: MW / Carbon have no
   limiter, so it is where msim (their physics, src/msim.c) settles at full throttle on flat asphalt
   (mean of 240-300 s; RX8SPEEDT from a 50 m/s rolling start, its stock box holds 2nd from rest).
   re-tools msimtest/top/tops.c -> tops_avg.txt, apply.py; 11-30. Perf parts clear it as for UG2 cars. */
typedef struct { const char *name; float mph; } AcLimit;
static const AcLimit k_limit[] = {
    { "300C", 152.0f },
    { "911GT2", 198.0f },
    { "911TURBO", 208.0f },
    { "997GT3RS", 202.0f },
    { "997S", 200.0f },
    { "997TT", 192.0f },
    { "A4", 181.0f },
    { "BMWM3", 188.0f },
    { "BMWM3GTR", 188.0f },
    { "BMWM3GTRE46", 242.0f },
    { "BRERA", 151.0f },
    { "CAMARO", 178.0f },
    { "CAMARON", 182.0f },
    { "CARRERAGT", 216.0f },
    { "CAYMANS", 196.0f },
    { "CCX", 202.0f },
    { "CHALLENGER71", 169.0f },
    { "CHALLENGERN", 183.0f },
    { "CHARGER06", 164.0f },
    { "CHARGER69", 169.0f },
    { "CHEVELLE", 168.0f },
    { "CLIO", 187.0f },
    { "CLK500", 199.0f },
    { "COBALTSS", 172.0f },
    { "CORVETTE", 205.0f },
    { "CORVETTEC6R", 239.0f },
    { "CORVETTEZ06", 183.0f },
    { "CTS", 184.0f },
    { "CUDA", 183.0f },
    { "DB9", 196.0f },
    { "ECLIPSEGT", 184.0f },
    { "ELISE", 189.0f },
    { "EUROPA", 163.0f },
    { "FORDGT", 235.0f },
    { "GALLARDO", 196.0f },
    { "GTI", 173.0f },
    { "IMPREZASTI06", 199.0f },
    { "JAGUARXK", 168.0f },
    { "LANCEREVO9", 171.0f },
    { "MAZDASPEED3", 152.0f },
    { "MONARO", 200.0f },
    { "MR2", 159.0f },
    { "MURCIELAGO", 225.0f },
    { "MURCIELAGO640", 203.0f },
    { "MUSTANGSHLBYN", 183.0f },
    { "MUSTANGSHLBYO", 183.0f },
    { "PUNTO", 165.0f },
    { "R32", 156.0f },
    { "R8", 236.0f },
    { "ROADRUNNER", 169.0f },
    { "RX8SPEEDT", 210.0f },
    { "SL500", 198.0f },
    { "SL65", 207.0f },
    { "SLR", 213.0f },
    { "VIPER", 203.0f },
    { "ZONDA", 202.0f },
};
/* F3: handling -- tyre grip (static / dynamic, front +0x1ec/+0x1f0, rear +0x20c/+0x210), drag +0x370,
   aero +0x374/+0x378, steering gain +0x380, brakes front / rear +0x384/+0x388. UG2 keeps these nearly
   constant per car; each is a least-squares fit on its source VLT field over the cars that game shares
   with UG2 (MW 11, Carbon 16), slope dropped where r < 0.3 (= UG2 mean), clamped to UG2's range.
   Carbon grip (r 0.32..0.52) and MW aero (r 0.66 / 0.70) follow the car (vlt/handling_gen.py).
   Drag is then lowered where UG2's theoretical top speed (0x5b5930) fell short of the car's own-game
   top speed (F2), so the limiter is reachable: 31 cars, two passes of msimtest/top/apply.py. */
static const int k_hoff[10] = { 0x1ec, 0x1f0, 0x20c, 0x210, 0x370, 0x374, 0x378, 0x380, 0x384, 0x388 };
typedef struct { const char *name; float v[10]; } AcHandling;
static const AcHandling k_handling[] = {
    { "300C", { 1.62557f, 1.39518f, 1.62561f, 1.43063f, 0.000414589f, 0.150537f, 0.153535f, 1.09319f, 0.493966f, 0.482158f } },
    { "911GT2", { 1.69747f, 1.48843f, 1.65191f, 1.53917f, 0.000394822f, 0.185f, 0.18f, 1.11042f, 0.524589f, 0.472814f } },
    { "911TURBO", { 1.68198f, 1.4728f, 1.65191f, 1.54955f, 0.000366409f, 0.172145f, 0.169198f, 1.11042f, 0.524589f, 0.451237f } },
    { "997GT3RS", { 1.69668f, 1.48316f, 1.72066f, 1.51442f, 0.000373374f, 0.151669f, 0.158187f, 1.10494f, 0.493966f, 0.466117f } },
    { "997S", { 1.65543f, 1.44153f, 1.66216f, 1.44573f, 0.000332125f, 0.164182f, 0.16366f, 1.10038f, 0.530295f, 0.449943f } },
    { "997TT", { 1.69668f, 1.48316f, 1.72066f, 1.49766f, 0.000414589f, 0.15098f, 0.155355f, 1.09906f, 0.493966f, 0.466117f } },
    { "A4", { 1.67313f, 1.45195f, 1.65736f, 1.49764f, 0.000302315f, 0.15091f, 0.15443f, 1.10028f, 0.525731f, 0.462026f } },
    { "BMWM3", { 1.67313f, 1.4728f, 1.65409f, 1.50802f, 0.00041428f, 0.185f, 0.18f, 1.11042f, 0.533148f, 0.472814f } },
    { "BMWM3GTR", { 1.67313f, 1.4728f, 1.65409f, 1.50802f, 0.00041428f, 0.185f, 0.18f, 1.11042f, 0.533148f, 0.472814f } },
    { "BMWM3GTRE46", { 1.70853f, 1.50407f, 1.64754f, 1.57031f, 0.000346681f, 0.185f, 0.18f, 1.12381f, 0.544559f, 0.429661f } },
    { "BRERA", { 1.62557f, 1.38052f, 1.63224f, 1.43063f, 0.000412961f, 0.150488f, 0.153333f, 1.07555f, 0.51116f, 0.490178f } },
    { "CAMARO", { 1.64658f, 1.43111f, 1.665f, 1.42496f, 0.000387709f, 0.140293f, 0.147047f, 1.09704f, 0.524589f, 0.529431f } },
    { "CAMARON", { 1.67297f, 1.45383f, 1.6654f, 1.4675f, 0.000412554f, 0.151423f, 0.157176f, 1.08731f, 0.485369f, 0.450075f } },
    { "CARRERAGT", { 1.69968f, 1.49364f, 1.65191f, 1.54955f, 0.000416919f, 0.185f, 0.18f, 1.09436f, 0.53486f, 0.472814f } },
    { "CAYMANS", { 1.66871f, 1.45195f, 1.65954f, 1.46649f, 0.000326909f, 0.158874f, 0.159968f, 1.11042f, 0.530409f, 0.451237f } },
    { "CCX", { 1.74408f, 1.52715f, 1.78697f, 1.5647f, 0.000347007f, 0.15157f, 0.157782f, 1.08143f, 0.502563f, 0.490178f } },
    { "CHALLENGER71", { 1.61964f, 1.37465f, 1.61014f, 1.42225f, 0.000412554f, 0.150655f, 0.154021f, 1.09906f, 0.502563f, 0.474137f } },
    { "CHALLENGERN", { 1.64927f, 1.42451f, 1.63224f, 1.44738f, 0.000416623f, 0.150685f, 0.154142f, 1.09319f, 0.485369f, 0.458096f } },
    { "CHARGER06", { 1.66112f, 1.45383f, 1.65435f, 1.46414f, 0.00041052f, 0.150587f, 0.153737f, 1.09906f, 0.485369f, 0.458096f } },
    { "CHARGER69", { 1.62557f, 1.38785f, 1.61014f, 1.42644f, 0.00041052f, 0.150685f, 0.154142f, 1.102f, 0.554146f, 0.474137f } },
    { "CHEVELLE", { 1.60186f, 1.36585f, 1.61014f, 1.43063f, 0.00041052f, 0.150783f, 0.154546f, 1.09319f, 0.554146f, 0.474137f } },
    { "CLIO", { 1.65543f, 1.44153f, 1.66063f, 1.46649f, 0.000282114f, 0.145602f, 0.150738f, 1.11042f, 0.527442f, 0.494391f } },
    { "CLK500", { 1.66871f, 1.45716f, 1.65736f, 1.49764f, 0.000302108f, 0.156219f, 0.158122f, 1.10373f, 0.529724f, 0.472814f } },
    { "COBALTSS", { 1.65543f, 1.44153f, 1.66238f, 1.44573f, 0.0002717f, 0.14162f, 0.147969f, 1.10373f, 0.522307f, 0.515967f } },
    { "CORVETTE", { 1.66428f, 1.45195f, 1.6602f, 1.46649f, 0.000356059f, 0.156219f, 0.158122f, 1.09704f, 0.529154f, 0.481445f } },
    { "CORVETTEC6R", { 1.69968f, 1.48322f, 1.64973f, 1.52878f, 0.000320019f, 0.185f, 0.18f, 1.11042f, 0.544559f, 0.429661f } },
    { "CORVETTEZ06", { 1.67594f, 1.4575f, 1.68156f, 1.48344f, 0.000411563f, 0.151f, 0.155438f, 1.10219f, 0.515781f, 0.484063f } },
    { "CTS", { 1.67756f, 1.46238f, 1.65736f, 1.48726f, 0.000350546f, 0.15091f, 0.15443f, 1.10373f, 0.536001f, 0.449943f } },
    { "CUDA", { 1.69668f, 1.48316f, 1.69856f, 1.49766f, 0.00041052f, 0.150587f, 0.153737f, 1.10612f, 0.536952f, 0.490178f } },
    { "DB9", { 1.67313f, 1.46238f, 1.65573f, 1.50802f, 0.000416542f, 0.1748f, 0.171044f, 1.10373f, 0.537142f, 0.451237f } },
    { "ECLIPSEGT", { 1.65809f, 1.44257f, 1.66063f, 1.4478f, 0.000403237f, 0.15091f, 0.15443f, 1.11042f, 0.524589f, 0.451237f } },
    { "ELISE", { 1.65543f, 1.44153f, 1.66063f, 1.46649f, 0.000232802f, 0.134984f, 0.143355f, 1.11042f, 0.522307f, 0.537544f } },
    { "EUROPA", { 1.62557f, 1.39518f, 1.63224f, 1.44738f, 0.00028743f, 0.150439f, 0.153131f, 1.08731f, 0.554146f, 0.52226f } },
    { "FORDGT", { 1.7019f, 1.48478f, 1.65082f, 1.53398f, 0.000266827f, 0.182763f, 0.176581f, 1.09704f, 0.530295f, 0.472814f } },
    { "GALLARDO", { 1.69968f, 1.49364f, 1.65027f, 1.57031f, 0.000416731f, 0.185f, 0.18f, 1.10373f, 0.536001f, 0.408084f } },
    { "GTI", { 1.66428f, 1.45195f, 1.66063f, 1.46649f, 0.000413148f, 0.145602f, 0.150738f, 1.11042f, 0.524589f, 0.515967f } },
    { "IMPREZASTI06", { 1.65543f, 1.44153f, 1.66063f, 1.46649f, 0.000343037f, 0.15091f, 0.15443f, 1.10105f, 0.531436f, 0.472814f } },
    { "JAGUARXK", { 1.74408f, 1.54182f, 1.74276f, 1.53118f, 0.000412554f, 0.151078f, 0.15576f, 1.08143f, 0.485369f, 0.474137f } },
    { "LANCEREVO9", { 1.72038f, 1.51249f, 1.72066f, 1.51442f, 0.000408892f, 0.151472f, 0.157378f, 1.10494f, 0.493966f, 0.474137f } },
    { "MAZDASPEED3", { 1.67297f, 1.45383f, 1.6875f, 1.48928f, 0.000393996f, 0.150734f, 0.154344f, 1.10494f, 0.550707f, 0.506219f } },
    { "MONARO", { 1.66871f, 1.44987f, 1.65933f, 1.48726f, 0.000272525f, 0.158874f, 0.159968f, 1.10105f, 0.531322f, 0.483602f } },
    { "MR2", { 1.67297f, 1.45383f, 1.6875f, 1.48928f, 0.000408413f, 0.151177f, 0.156164f, 1.09906f, 0.519757f, 0.498199f } },
    { "MURCIELAGO", { 1.69968f, 1.48843f, 1.65191f, 1.53917f, 0.000416165f, 0.185f, 0.18f, 1.10373f, 0.536001f, 0.408084f } },
    { "MURCIELAGO640", { 1.76779f, 1.57114f, 1.76487f, 1.54794f, 0.000414589f, 0.151718f, 0.158389f, 1.09906f, 0.519757f, 0.442055f } },
    { "MUSTANGSHLBYN", { 1.67297f, 1.45383f, 1.6875f, 1.48928f, 0.000414589f, 0.151472f, 0.157378f, 1.10494f, 0.468175f, 0.434034f } },
    { "MUSTANGSHLBYO", { 1.67297f, 1.45383f, 1.6654f, 1.47252f, 0.000416623f, 0.150587f, 0.153737f, 1.09319f, 0.519757f, 0.482158f } },
    { "PUNTO", { 1.64658f, 1.43111f, 1.66282f, 1.42496f, 0.000288227f, 0.13f, 0.14f, 1.11042f, 0.527442f, 0.494391f } },
    { "R32", { 1.67594f, 1.4575f, 1.68156f, 1.48344f, 0.000411563f, 0.151f, 0.155438f, 1.10219f, 0.515781f, 0.484063f } },
    { "R8", { 1.67594f, 1.4575f, 1.68156f, 1.48344f, 0.000400003f, 0.151f, 0.155438f, 1.10219f, 0.515781f, 0.484063f } },
    { "ROADRUNNER", { 1.62557f, 1.38785f, 1.61014f, 1.42644f, 0.00041052f, 0.15098f, 0.155355f, 1.10494f, 0.554146f, 0.474137f } },
    { "RX8SPEEDT", { 1.66227f, 1.44864f, 1.66f, 1.47045f, 0.000295865f, 0.140293f, 0.147047f, 1.10318f, 0.530909f, 0.479091f } },
    { "SL500", { 1.66871f, 1.44674f, 1.65954f, 1.46649f, 0.000306591f, 0.164182f, 0.16366f, 1.10373f, 0.529724f, 0.507337f } },
    { "SL65", { 1.70411f, 1.48843f, 1.65191f, 1.53917f, 0.000411839f, 0.185f, 0.18f, 1.11042f, 0.547412f, 0.397296f } },
    { "SLR", { 1.69968f, 1.48843f, 1.65191f, 1.53917f, 0.000402033f, 0.182763f, 0.176581f, 1.10507f, 0.544559f, 0.440449f } },
    { "VIPER", { 1.68198f, 1.47801f, 1.65627f, 1.5184f, 0.000389584f, 0.158874f, 0.159968f, 1.10373f, 0.53244f, 0.429661f } },
    { "ZONDA", { 1.74408f, 1.53595f, 1.78697f, 1.5647f, 0.000381969f, 0.151816f, 0.158793f, 1.08731f, 0.502563f, 0.490178f } },
};
static void put_power(unsigned char *r, const char *name)
{
    const AcPower *p = NULL;
    for (size_t i = 0; i < sizeof k_power / sizeof *k_power; i++)
        if (!strcmp(k_power[i].name, name)) { p = k_power + i; break; }
    if (!p) { printf("addcar: %s keeps its template's powertrain\n", name); return; }
    static const int gb[4] = { 0x2c0, 0x460, 0x4a0, 0x4e0 };
    float f0; memcpy(&f0, r + gb[0] + 8, 4);
    put_f(r, 0x220, p->mass);
    put_f(r, 0x300, p->idle); put_f(r, 0x304, p->red); put_f(r, 0x308, p->maxrpm);
    for (size_t i = 0; i < sizeof k_limit / sizeof *k_limit; i++) if (!strcmp(k_limit[i].name, name)) put_f(r, 0x3a0, k_limit[i].mph);
    for (size_t i = 0; i < sizeof k_handling / sizeof *k_handling; i++)
        if (!strcmp(k_handling[i].name, name)) for (int j = 0; j < 10; j++) put_f(r, k_hoff[j], k_handling[i].v[j]);
    for (int i = 0; i < 9; i++) put_f(r, 0x310 + 4 * i, p->torque[i]);
    for (int l = 0; l < 4; l++) {
        float fl; memcpy(&fl, r + gb[l] + 8, 4);
        float fd = p->final * (f0 > 0.5f && fl > 0.5f ? fl / f0 : 1.0f);
        put_f(r, gb[l] + 0x08, fd); put_f(r, gb[l] + 0x0c, fd);
        put_f(r, gb[l] + 0x10, p->rear);
        memcpy(r + gb[l] + 0x18, &p->ngear, 4);
        put_f(r, gb[l] + 0x20, p->reverse);
        for (int g = 0; g < 6; g++) put_f(r, gb[l] + 0x28 + 4 * g, p->fwd[g]);
    }
}

/* ---- front-end logos (C7) ----
   Each car's model badge (SECONDARY_LOGO_<badge>) and brand mark (CARSELECT_MANUFACTURER_<brand>)
   as its own game's car select shows them, read from that game's front end (MW FrontB.lzc,
   Carbon FRONTB1.BUN; the other game's copy if its own lacks it) into one cache by shop.c. A
   NULL brand = a make UG2 has: its own logo stays. Carbon marks its Corvettes, 1969/71 Dodges
   and Shelbys apart from the parent make; those keep the mark. */
typedef struct { const char *name, *badge, *brand; } AcLogo;
static const AcLogo k_logo[] = {
    { "911GT2", "911GT2", "PORSCHE" },
    { "911TURBO", "911TURBO", "PORSCHE" },
    { "997S", "997S", "PORSCHE" },
    { "A4", "A4_32", NULL },
    { "BMWM3", "M3", "BMW" },
    { "BMWM3GTR", "M3_GTR", "BMW" },
    { "BMWM3GTRE46", "M3_GTRE46", "BMW" },
    { "CAMARO", "CAMARO", "CHEVROLET" },
    { "CARRERAGT", "CARRERA_GT", "PORSCHE" },
    { "CAYMANS", "CAYMANS", "PORSCHE" },
    { "CLIO", "CLIO", "RENAULT" },
    { "CLK500", "CLK500", "MERCEDES" },
    { "COBALTSS", "COBALTSS", "CHEVROLET" },
    { "CORVETTE", "CORVETTE_CAR", "CORVETTE" },
    { "CORVETTEC6R", "CORVETTEC6R", "CORVETTE" },
    { "CTS", "CTS", NULL },
    { "DB9", "DB9", "ASTON_MARTIN" },
    { "ECLIPSEGT", "ECLIPSEGT", NULL },
    { "ELISE", "ELISE", "LOTUS" },
    { "FORDGT", "FORDGT", NULL },
    { "GALLARDO", "GALLARDO", "LAMBORGHINI" },
    { "GTI", "GTI", NULL },
    { "IMPREZASTI06", "IMPREZZAWRX", NULL },
    { "MONARO", "MONARO", "VAUXHALL" },
    { "MURCIELAGO", "MURCIELAGO", "LAMBORGHINI" },
    { "PUNTO", "PUNTO", "FIAT" },
    { "RX8SPEEDT", "RX8SPEED", NULL },
    { "SL500", "SL500", "MERCEDES" },
    { "SL65", "SL65", "MERCEDES" },
    { "SLR", "SLR", "MERCEDES" },
    { "VIPER", "VIPER", "DODGE" },
    { "300C", "300C", "CHRYSLER" },
    { "997GT3RS", "GT3RS", "PORSCHE" },
    { "997TT", "997TT", "PORSCHE" },
    { "BRERA", "BRERA", "ALFA_ROMEO" },
    { "CAMARON", "CAMARO_CONCEPT", "CHEVROLET" },
    { "CCX", "CCX", "KOENIGSEGG" },
    { "CHALLENGER71", "CHALLENGER71", "DODGE_VINTAGE" },
    { "CHALLENGERN", "CHALLENGERN", "DODGE" },
    { "CHARGER06", "CHARGER06", "DODGE" },
    { "CHARGER69", "CHARGER69", "DODGE_VINTAGE" },
    { "CHEVELLE", "CHEVELLE", "CHEVROLET" },
    { "CORVETTEZ06", "Z06", "CORVETTE" },
    { "CUDA", "CUDA", "PLYMOUTH" },
    { "EUROPA", "EUROPA", "LOTUS" },
    { "JAGUARXK", "XK", "JAGUAR" },
    { "LANCEREVO9", "LANCEREVO9", NULL },
    { "MAZDASPEED3", "MAZDASPEED3", NULL },
    { "MR2", "MR2", NULL },
    { "MURCIELAGO640", "MURCIELAGO_LP640", "LAMBORGHINI" },
    { "MUSTANGSHLBYN", "MUSTANGSHLBYN", "SHELBY" },
    { "MUSTANGSHLBYO", "MUSTANGSHLBYO", "SHELBY_VINTAGE" },
    { "R32", "R32", NULL },
    { "R8", "R8", NULL },
    { "ROADRUNNER", "ROADRUNNER", "PLYMOUTH" },
    { "ZONDA", "ZONDA", "PAGANI" },
};
int addcar_logo(int i, const char **badge, const char **brand)
{
    const char *n = addcar_name(i);
    *badge = *brand = NULL;
    if (!n) return 0;
    for (size_t k = 0; k < sizeof k_logo / sizeof *k_logo; k++)
        if (!strcmp(k_logo[k].name, n)) { *badge = k_logo[k].badge; *brand = k_logo[k].brand; break; }
    return k_cars[g_idx[i]].game;
}
const char *addcar_logo_file(void)
{
    static char p[600];
    char d[600];
    snprintf(d, sizeof d, "%s/cache", g_dataroot); mkdir(d, 0777);
    snprintf(d, sizeof d, "%s/cache/addcars", g_dataroot); mkdir(d, 0777);
    snprintf(p, sizeof p, "%s/cache/addcars/logos_v1.bin", g_dataroot);
    return p;
}

/* ---- C6 / F7 engine sound: each car's own recordings, never a UG2 stand-in ----
   MW (speed.exe): pvehicle "engineaudio" -> the accel / decel Gnsu20 sweeps (engineaudio
   2cee0a54 / 3a7c2f3d). Carbon (NFSC.exe 0x53b570): pvehicle 9c256c4c[engine level - 1]
   -> caraudio, whose engine (layout +0) and exhaust (+0xc) engineaudio each name an
   en_ / ex_ accel + decel sweep (E:/re-tools/vlt/audio/engmap.py, stock level). */
typedef struct { const char *name, *acl, *dcl, *xacl, *xdcl; } AcEng;
static const AcEng k_eng[] = {
    { "911GT2", "mw/SOUND/ENGINE/GIN_POR_GT4R.gin", "mw/SOUND/ENGINE/GIN_POR_GT4R_DCL.gin", NULL, NULL },
    { "911TURBO", "mw/SOUND/ENGINE/GIN_POR_996.gin", "mw/SOUND/ENGINE/GIN_POR_996_DCL.gin", NULL, NULL },
    { "997S", "mw/SOUND/ENGINE/GIN_POR_996.gin", "mw/SOUND/ENGINE/GIN_POR_996_DCL.gin", NULL, NULL },
    { "A4", "mw/SOUND/ENGINE/GIN_VR6_Jetta_M3.gin", "mw/SOUND/ENGINE/GIN_VW_Jetta_M3_DCL.gin", NULL, NULL },
    { "BMWM3", "mw/SOUND/ENGINE/GIN_TVR_Cerbera.gin", "mw/SOUND/ENGINE/GIN_TVR_Cerbera_DCL.gin", NULL, NULL },
    { "BMWM3GTR", "mw/SOUND/ENGINE/GIN_TVR_Cerbera.gin", "mw/SOUND/ENGINE/GIN_TVR_Cerbera_DCL.gin", NULL, NULL },
    { "BMWM3GTRE46", "mw/SOUND/ENGINE/GIN_TVR_Cerbera.gin", "mw/SOUND/ENGINE/GIN_TVR_Cerbera_DCL.gin", NULL, NULL },
    { "CAMARO", "mw/SOUND/ENGINE/GIN_MustSal_Ramp_V2_CD.gin", "mw/SOUND/ENGINE/GIN_Mustang_Saleen_DCL.gin", NULL, NULL },
    { "CARRERAGT", "mw/SOUND/ENGINE/GIN_POR_Carrera_GT.gin", "mw/SOUND/ENGINE/GIN_POR_Carrera_GT_DCL.gin", NULL, NULL },
    { "CAYMANS", "mw/SOUND/ENGINE/GIN_POR_996.gin", "mw/SOUND/ENGINE/GIN_POR_996_DCL.gin", NULL, NULL },
    { "CLIO", "mw/SOUND/ENGINE/GIN_TVR_Tuscan.gin", "mw/SOUND/ENGINE/GIN_TVR_Tuscan_DCL.gin", NULL, NULL },
    { "CLK500", "mw/SOUND/ENGINE/GIN_MBZ_SL65.gin", "mw/SOUND/ENGINE/GIN_MBZ_SL65_DCL.gin", NULL, NULL },
    { "COBALTSS", "mw/SOUND/ENGINE/GIN_Protege_Ramp_Lev2_CD.gin", "mw/SOUND/ENGINE/GIN_Protege_Lev2_DCL.gin", NULL, NULL },
    { "CORVETTE", "mw/SOUND/ENGINE/GIN_Corvette_Z06.gin", "mw/SOUND/ENGINE/GIN_Corvette_Z06_DCL.gin", NULL, NULL },
    { "CORVETTEC6R", "mw/SOUND/ENGINE/GIN_Corv_z06_dyn.gin", "mw/SOUND/ENGINE/GIN_Corv_z06_dyn_DCL.gin", NULL, NULL },
    { "CTS", "mw/SOUND/ENGINE/GIN_FordFocus_Road.gin", "mw/SOUND/ENGINE/GIN_Ford_Focus2_DCL.gin", NULL, NULL },
    { "DB9", "mw/SOUND/ENGINE/GIN_DB9.gin", "mw/SOUND/ENGINE/GIN_DB9_DCL.gin", NULL, NULL },
    { "ECLIPSEGT", "mw/SOUND/ENGINE/GIN_MitsEclipse_2000.gin", "mw/SOUND/ENGINE/GIN_Eclipse_2000_DCL.gin", NULL, NULL },
    { "ELISE", "mw/SOUND/ENGINE/GIN_Lotus_Elise.gin", "mw/SOUND/ENGINE/GIN_Lotus_Elise_DCL.gin", NULL, NULL },
    { "FORDGT", "mw/SOUND/ENGINE/GIN_Mustang_Drag.gin", "mw/SOUND/ENGINE/GIN_Mustang_Drag_DCL.gin", NULL, NULL },
    { "GALLARDO", "mw/SOUND/ENGINE/GIN_Gallardo.gin", "mw/SOUND/ENGINE/GIN_Gallardo_DCL.gin", NULL, NULL },
    { "GTI", "mw/SOUND/ENGINE/GIN_VW_Cabriolet.gin", "mw/SOUND/ENGINE/GIN_VW_Cab_DCL.gin", NULL, NULL },
    { "IMPREZASTI06", "mw/SOUND/ENGINE/GIN_WRXSTi_Pull_09.gin", "mw/SOUND/ENGINE/GIN_WRX_STi_DCL.gin", NULL, NULL },
    { "MONARO", "mw/SOUND/ENGINE/GIN_BMW_M5.gin", "mw/SOUND/ENGINE/GIN_BMW_M5_DCL.gin", NULL, NULL },
    { "MURCIELAGO", "mw/SOUND/ENGINE/GIN_Murcielago.gin", "mw/SOUND/ENGINE/GIN_Murcielago_DCL.gin", NULL, NULL },
    { "PUNTO", "mw/SOUND/ENGINE/GIN_Honda_S2000_APEX.gin", "mw/SOUND/ENGINE/GIN_HONDA_S2000_Apex_DCL.gin", NULL, NULL },
    { "RX8SPEEDT", "mw/SOUND/ENGINE/GIN_RX8_Ramp_v1_CD.gin", "mw/SOUND/ENGINE/GIN_Mazda_RX8_DCL.gin", NULL, NULL },
    { "SL500", "mw/SOUND/ENGINE/GIN_MBZ_CLK500.gin", "mw/SOUND/ENGINE/GIN_MBZ_CLK500_Dcl.gin", NULL, NULL },
    { "SL65", "mw/SOUND/ENGINE/GIN_MBZ_SL65.gin", "mw/SOUND/ENGINE/GIN_MBZ_SL65_DCL.gin", NULL, NULL },
    { "SLR", "mw/SOUND/ENGINE/GIN_MBZ_SLR.gin", "mw/SOUND/ENGINE/GIN_MBZ_SLR_DCL.gin", NULL, NULL },
    { "VIPER", "mw/SOUND/ENGINE/GIN_Viper_B.gin", "mw/SOUND/ENGINE/GIN_Viper_B_DCL.gin", NULL, NULL },
    { "300C", "carbon/SOUND/ENGINE/GIN/en_acl_85.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_85.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_72.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_72.gin" },
    { "997GT3RS", "carbon/SOUND/ENGINE/GIN/en_acl_46.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_46.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_45.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_45.gin" },
    { "997TT", "carbon/SOUND/ENGINE/GIN/en_acl_46.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_46.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_42.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_42.gin" },
    { "BRERA", "carbon/SOUND/ENGINE/GIN/en_acl_25.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_25.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_09.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_09.gin" },
    { "CAMARON", "carbon/SOUND/ENGINE/GIN/en_acl_85.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_85.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_82.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_82.gin" },
    { "CCX", "carbon/SOUND/ENGINE/GIN/en_acl_85.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_85.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_65.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_65.gin" },
    { "CHALLENGER71", "carbon/SOUND/ENGINE/GIN/en_acl_79.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_79.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_79.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_79.gin" },
    { "CHALLENGERN", "carbon/SOUND/ENGINE/GIN/en_acl_85.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_85.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_72.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_72.gin" },
    { "CHARGER06", "carbon/SOUND/ENGINE/GIN/en_acl_85.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_85.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_72.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_72.gin" },
    { "CHARGER69", "carbon/SOUND/ENGINE/GIN/en_acl_79.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_79.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_79.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_79.gin" },
    { "CHEVELLE", "carbon/SOUND/ENGINE/GIN/en_acl_76.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_76.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_76.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_76.gin" },
    { "CORVETTEZ06", "carbon/SOUND/ENGINE/GIN/en_acl_85.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_85.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_72.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_72.gin" },
    { "CUDA", "carbon/SOUND/ENGINE/GIN/en_acl_79.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_79.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_79.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_79.gin" },
    { "EUROPA", "carbon/SOUND/ENGINE/GIN/en_acl_00.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_00.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_61.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_61.gin" },
    { "JAGUARXK", "carbon/SOUND/ENGINE/GIN/en_acl_87.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_87.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_87.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_87.gin" },
    { "LANCEREVO9", "carbon/SOUND/ENGINE/GIN/en_acl_83.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_83.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_83.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_83.gin" },
    { "MAZDASPEED3", "carbon/SOUND/ENGINE/GIN/en_acl_83.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_83.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_33.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_33.gin" },
    { "MR2", "carbon/SOUND/ENGINE/GIN/en_acl_84.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_84.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_84.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_84.gin" },
    { "MURCIELAGO640", "carbon/SOUND/ENGINE/GIN/en_acl_62.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_62.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_62.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_62.gin" },
    { "MUSTANGSHLBYN", "carbon/SOUND/ENGINE/GIN/en_acl_12.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_12.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_35.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_14.gin" },
    { "MUSTANGSHLBYO", "carbon/SOUND/ENGINE/GIN/en_acl_76.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_76.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_76.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_76.gin" },
    { "R32", "carbon/SOUND/ENGINE/GIN/en_acl_25.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_25.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_30.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_30.gin" },
    { "R8", "carbon/SOUND/ENGINE/GIN/en_acl_62.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_62.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_62.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_62.gin" },
    { "ROADRUNNER", "carbon/SOUND/ENGINE/GIN/en_acl_79.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_79.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_79.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_79.gin" },
    { "ZONDA", "carbon/SOUND/ENGINE/GIN/en_acl_62.gin", "carbon/SOUND/ENGINE/GIN/en_dcl_62.gin", "carbon/SOUND/ENGINE/GIN/ex_acl_62.gin", "carbon/SOUND/ENGINE/GIN/ex_dcl_62.gin" },
};
int addcar_engine_gin(const char *name, int layer, char *acl, char *dcl, size_t cap)
{
    for (size_t k = 0; k < sizeof k_eng / sizeof *k_eng; k++) {
        const AcEng *e = &k_eng[k];
        if (strcmp(e->name, name)) continue;
        const char *a = layer ? e->xacl : e->acl, *d = layer ? e->xdcl : e->dcl;
        if (!a) return 0;
        snprintf(acl, cap, "%s/%s", AC_RAW, a);
        snprintf(dcl, cap, "%s/%s", AC_RAW, d);
        return 1;
    }
    return 0;
}

#include "addcar_hyb.h"
const AcHyb *addcar_hyb(const char *name)
{
    for (size_t k = 0; k < sizeof k_hyb / sizeof *k_hyb; k++) if (!strcmp(k_hyb[k].name, name)) return &k_hyb[k];
    return NULL;
}
#include "addcar_mwhyb.h"
const AcMwHyb *addcar_mwhyb(const char *name)
{
    if (!name) return NULL;
    for (size_t k = 0; k < sizeof k_mwhyb / sizeof *k_mwhyb; k++) if (!strcmp(k_mwhyb[k].name, name)) return &k_mwhyb[k];
    return NULL;
}
#include "addcar_tsfx.h"
const AcTsfx *addcar_tsfx(const char *path)
{
    if (!path) return NULL;
    int carbon = strstr(path, "/carbon/SOUND/TURBO/") != NULL;
    if (!carbon && !strstr(path, "/mw/SOUND/TURBO/")) return NULL;
    const char *p = strrchr(path, '/'); p = p ? p + 1 : path;
    char u[64]; size_t n = 0;
    for (; p[n] && p[n] != '.' && n < sizeof u - 1; n++) u[n] = (char)tolower((unsigned char)p[n]);
    u[n] = 0;
    for (size_t k = 0; k < sizeof k_tsfx / sizeof *k_tsfx; k++)
        if (k_tsfx[k].carbon == carbon && !strcmp(k_tsfx[k].stem, u)) return &k_tsfx[k];
    return NULL;
}
int addcar_ee_path(const char *name, int layer, char *out, size_t cap)
{
    const AcMwHyb *mw = addcar_mwhyb(name);
    if (mw) {
        if (layer == 1) {   /* the CAR_TRANNY patch (CARSFX_Engine: player cars whose engineaudio sets Tranny) */
            snprintf(out, cap, "%s/mw/SOUND/ENGINE/CAR_TRANNY.abk", AC_RAW);
            return 1;
        }
        if (layer != 0) return 0;
        snprintf(out, cap, "%s/mw/SOUND/ENGINE/CAR_%02u_ENG_MB_EE.abk", AC_RAW, mw->v.carid);
        return 1;
    }
    const AcHyb *h = addcar_hyb(name);
    if (!h || layer < 0 || layer > 1 || h->l[layer].id < 0) return 0;
    snprintf(out, cap, "%s/carbon/SOUND/ENGINE/car_%02d_%s_mb_ee.abk", AC_RAW, h->l[layer].id, layer ? "exh" : "eng");
    return 1;
}

#include "addcar_snd.h"
static const AcSnd *snd_of(const char *name, int *game)
{
    int i = addcar_index(name);
    if (i < 0) return NULL;
    *game = addcar_game(i);
    for (size_t k = 0; k < sizeof k_snd / sizeof *k_snd; k++) if (!strcmp(k_snd[k].name, name)) return &k_snd[k];
    return NULL;
}
static int lvl4(int l) { return l < 0 ? 0 : l > 3 ? 3 : l; }
int addcar_shift_path(const char *name, int level, char *out, size_t cap)
{
    int g; const AcSnd *s = snd_of(name, &g);
    if (!s) return 0;
    snprintf(out, cap, "%s/%s/SOUND/SHIFTING/%s.abk", AC_RAW, game_dir(g), s->shift[lvl4(level)]);
    return 1;
}
int addcar_turbo_path(const char *name, int level, char *out, size_t cap)
{
    int g; const AcSnd *s = snd_of(name, &g);
    if (!s || !s->turbo[lvl4(level)][0]) return 0;
    snprintf(out, cap, "%s/%s/SOUND/TURBO/%s.abk", AC_RAW, game_dir(g), s->turbo[lvl4(level)]);
    return 1;
}
int addcar_ai_spu_path(const char *name, char *out, size_t cap)
{
    int g; const AcSnd *s = snd_of(name, &g);
    if (!s || s->spu < 0 || g != CC_GAME_MW) return 0;
    snprintf(out, cap, "%s/mw/SOUND/ENGINE/CAR_%02d_ENG_MB_SPU.abk", AC_RAW, s->spu);
    return 1;
}
int addcar_swtn_path(const char *name, char *out, size_t cap)
{
    int g; const AcSnd *s = snd_of(name, &g);
    if (!s || s->swtn < 0) return 0;
    if (g == CC_GAME_CARBON) snprintf(out, cap, "%s/carbon/SOUND/ENGINE/swtn_car_%02d_mb.abk", AC_RAW, s->swtn);
    else snprintf(out, cap, "%s/mw/SOUND/ENGINE/SWTN_CAR_%02d_MB.abk", AC_RAW, s->swtn);
    return 1;
}

/* ---- the car table ---- */
static void put_str(unsigned char *r, int off, int cap, const char *s)
{
    memset(r + off, 0, (size_t)cap);
    size_t l = strlen(s); if (l > (size_t)cap - 1) l = (size_t)cap - 1;
    memcpy(r + off, s, l);
}
unsigned char *addcar_table(const unsigned char *payload, size_t n, size_t *outn)
{
    if (!g_n || n < 8 + REC || (n - 8) % REC) return NULL;
    size_t nret = (n - 8) / REC;
    if (nret != ADDCAR_RETAIL_TYPES) { printf("addcar: GLOBALB has %lu car types, not %d -- no add-on cars\n", (unsigned long)nret, ADDCAR_RETAIL_TYPES); return NULL; }
    size_t on = n + (size_t)g_n * REC;
    unsigned char *o = malloc(on);
    if (!o) return NULL;
    memcpy(o, payload, n);
    for (int i = 0; i < g_n; i++) {
        const AcCar *c = k_cars + g_idx[i];
        const unsigned char *t = NULL;
        for (size_t k = 0; k < nret; k++)
            if (!strcmp((const char *)payload + 8 + k * REC, c->tmpl)) { t = payload + 8 + k * REC; break; }
        if (!t) t = payload + 8 + 22 * REC;   /* 350Z */
        unsigned char *r = o + n + (size_t)i * REC;
        memcpy(r, t, REC);
        char path[64];
        put_str(r, 0x00, 32, c->name);
        put_str(r, 0x20, 32, c->name);
        snprintf(path, sizeof path, "CARS\\%s\\GEOMETRY.BIN", c->name); put_str(r, 0x40, 32, path);
        snprintf(path, sizeof path, "CARS\\%s\\GEOMETRY.LZC", c->name); put_str(r, 0x60, 32, path);
        put_str(r, 0xc0, 16, c->make);
        uint32_t h = 0xffffffffu;
        for (const char *s = c->name; *s; s++) h = h * 33 + (unsigned char)*s;
        memcpy(r + 0xd0, &h, 4);
        const AcStance *st = stance_for(c->name);
        if (st) put_stance(r, st);
        else printf("addcar: %s has no stance entry -- template wheels\n", c->name);
        put_power(r, c->name);
    }
    *outn = on;
    return o;
}

/* nfsu2.h n2_read_patch: GLOBALB.BUN read whole -> its 0x34600 chunk tagged 0 (skipped) and the
   extended table appended at the end, so nothing else in the file moves */
static unsigned char *read_patch(const char *path, unsigned char *buf, long *len)
{
    size_t pl = strlen(path);
    if (!g_n || pl < 11) return buf;
    const char *tail = path + pl - 11;
    char low[12]; for (int i = 0; i < 11; i++) low[i] = (char)((tail[i] >= 'a' && tail[i] <= 'z') ? tail[i] - 32 : tail[i]);
    low[11] = 0;
    if (strcmp(low, "GLOBALB.BUN") || (pl > 11 && tail[-1] != '/' && tail[-1] != '\\')) return buf;
    long at = -1; uint32_t sz = 0;
    for (long o = 0; o + 8 <= *len; ) {
        uint32_t id, s; memcpy(&id, buf + o, 4); memcpy(&s, buf + o + 4, 4);
        if ((long)s > *len - o - 8) break;
        if (id == 0x34600) { at = o; sz = s; break; }
        o += 8 + (long)s;
    }
    if (at < 0) return buf;
    size_t tn = 0;
    unsigned char *t = addcar_table(buf + at + 8, sz, &tn);
    if (!t) return buf;
    long pad = (16 - (*len % 16)) % 16;
    unsigned char *nb = realloc(buf, (size_t)(*len + pad + 8 + (long)tn));
    if (!nb) { free(t); return buf; }
    memset(nb + *len, 0, (size_t)pad);
    if (pad) { /* never: retail GLOBALB is 16-aligned; a short pad could not hold a chunk header */ }
    long w = *len + pad;
    uint32_t id = 0x34600, s = (uint32_t)tn;
    memcpy(nb + w, &id, 4); memcpy(nb + w + 4, &s, 4); memcpy(nb + w + 8, t, tn);
    uint32_t zero = 0; memcpy(nb + at, &zero, 4);   /* the retail table: now a skipped chunk */
    free(t);
    *len = w + 8 + (long)tn;
    return nb;
}

extern unsigned char *(*n2_read_patch)(const char *path, unsigned char *buf, long *len);
extern const char *(*n2_car_dir)(const char *car);

void addcar_init(const char *dataroot)
{
    snprintf(g_dataroot, sizeof g_dataroot, "%s", dataroot);
    g_n = 0;
    if (!addcar_enabled()) {
        printf("addcar: off (%s)\n", addcar_files_present() ? "ticked off in Settings: " AC_OFF : "no car files in " AC_RAW "/{mw,carbon}/CARS");
        return;
    }
    char p[512];
    for (int i = 0; i < NCARS && g_n < ADDCAR_MAX; i++) {
        raw_path(p, sizeof p, k_cars + i, "GEOMETRY.BIN");
        if (fsize(p) > 0) g_idx[g_n++] = i;
    }
    n2_read_patch = read_patch;
    n2_car_dir = car_dir;
    printf("addcar: %d add-on cars (types %d..%d)\n", g_n, ADDCAR_RETAIL_TYPES, ADDCAR_RETAIL_TYPES + g_n - 1);
}

/* F5: the career car lot. UG2 opens its cars by stage (the GLOBALB car unlock records); an add-on car opens
   with the UG2 car of its rating's stage (perf_rating bands fitted on UG2's cars, re-tools vlt/lot_gen.py) */
typedef struct { const char *name, *twin; } AcLot;
static const AcLot k_lot[] = {   /* name, the UG2 car it unlocks with */
    { "300C", "RSX" },   /* 256 */
    { "911GT2", "IMPREZAWRX" },   /* 423 */
    { "911TURBO", "IMPREZAWRX" },   /* 402 */
    { "997GT3RS", "IMPREZAWRX" },   /* 464 */
    { "997S", "IMPREZAWRX" },   /* 333 */
    { "997TT", "IMPREZAWRX" },   /* 475 */
    { "A4", "RSX" },   /* 230 */
    { "BMWM3", "IMPREZAWRX" },   /* 384 */
    { "BMWM3GTR", "IMPREZAWRX" },   /* 384 */
    { "BMWM3GTRE46", "IMPREZAWRX" },   /* 707 */
    { "BRERA", "COROLLA" },   /* 197 */
    { "CAMARO", "350Z" },   /* 278 */
    { "CAMARON", "IMPREZAWRX" },   /* 810 */
    { "CARRERAGT", "IMPREZAWRX" },   /* 508 */
    { "CAYMANS", "350Z" },   /* 319 */
    { "CCX", "IMPREZAWRX" },   /* 389 */
    { "CHALLENGER71", "IMPREZAWRX" },   /* 377 */
    { "CHALLENGERN", "IMPREZAWRX" },   /* 647 */
    { "CHARGER06", "350Z" },   /* 297 */
    { "CHARGER69", "IMPREZAWRX" },   /* 443 */
    { "CHEVELLE", "IMPREZAWRX" },   /* 432 */
    { "CLIO", "RSX" },   /* 268 */
    { "CLK500", "350Z" },   /* 283 */
    { "COBALTSS", "SENTRA" },   /* 205 */
    { "CORVETTE", "IMPREZAWRX" },   /* 339 */
    { "CORVETTEC6R", "IMPREZAWRX" },   /* 572 */
    { "CORVETTEZ06", "IMPREZAWRX" },   /* 786 */
    { "CTS", "RSX" },   /* 240 */
    { "CUDA", "IMPREZAWRX" },   /* 465 */
    { "DB9", "IMPREZAWRX" },   /* 339 */
    { "ECLIPSEGT", "RSX" },   /* 267 */
    { "ELISE", "IMPREZAWRX" },   /* 327 */
    { "EUROPA", "RSX" },   /* 239 */
    { "FORDGT", "IMPREZAWRX" },   /* 399 */
    { "GALLARDO", "IMPREZAWRX" },   /* 387 */
    { "GTI", "350Z" },   /* 280 */
    { "IMPREZASTI06", "IMPREZAWRX" },   /* 334 */
    { "JAGUARXK", "RSX" },   /* 230 */
    { "LANCEREVO9", "IMPREZAWRX" },   /* 369 */
    { "MAZDASPEED3", "RSX" },   /* 229 */
    { "MONARO", "RSX" },   /* 238 */
    { "MR2", "RSX" },   /* 209 */
    { "MURCIELAGO", "IMPREZAWRX" },   /* 449 */
    { "MURCIELAGO640", "IMPREZAWRX" },   /* 516 */
    { "MUSTANGSHLBYN", "IMPREZAWRX" },   /* 735 */
    { "MUSTANGSHLBYO", "IMPREZAWRX" },   /* 436 */
    { "PUNTO", "RSX" },   /* 235 */
    { "R32", "350Z" },   /* 311 */
    { "R8", "IMPREZAWRX" },   /* 574 */
    { "ROADRUNNER", "IMPREZAWRX" },   /* 427 */
    { "RX8SPEEDT", "350Z" },   /* 282 */
    { "SL500", "350Z" },   /* 289 */
    { "SL65", "IMPREZAWRX" },   /* 358 */
    { "SLR", "IMPREZAWRX" },   /* 407 */
    { "VIPER", "IMPREZAWRX" },   /* 362 */
    { "ZONDA", "IMPREZAWRX" },   /* 426 */
};
const char *addcar_lot_twin(const char *name)
{
    for (size_t i = 0; name && i < sizeof k_lot / sizeof *k_lot; i++) if (!strcmp(k_lot[i].name, name)) return k_lot[i].twin;
    return NULL;
}
