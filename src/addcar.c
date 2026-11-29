/* addcar.c -- World Expansion: Cars (see addcar.h, E:/re-tools/out/CARS_PLAN.md).
   The list: CARS_CENSUS.md 11-27 with the user's rules (11-27, 11-28): a car UG2 has stays
   UG2's; a car in both MW and Carbon comes from MW; facelifts / other generations of a UG2 car
   are added (MW's 2006 WRX STI as IMPREZASTI06, Carbon's Evo IX). Carbon's 240SX and ECLIPSE are
   UG2's own cars remodelled (same body to the cm, checked 11-28 in the sim): left out. */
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
    printf("addcar: %s (%s %s): objects %ld -> %ld, %ld tris, bad %ld, %ld -> %zu KB%s\n", c->name,
           game_dir(c->game), c->src, st.objects_in, st.objects_out, st.tris, st.bad, n >> 10, on >> 10, r ? " -- FAILED" : "");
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
int addcar_prepare(void (*progress)(float frac))
{
    int bad = 0;
    for (int i = 0; i < g_n; i++) {
        if (progress) progress((float)i / (float)(g_n ? g_n : 1));
        const AcCar *c = k_cars + g_idx[i];
        if (!cache_ok(c) && !convert(c)) bad++;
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
    if (nret != ADDCAR_RETAIL_TYPES) { printf("addcar: GLOBALB has %zu car types, not %d -- no add-on cars\n", nret, ADDCAR_RETAIL_TYPES); return NULL; }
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
