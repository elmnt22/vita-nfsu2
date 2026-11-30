/* livery_cbdb.c -- Carbon livery tables from the player's own expansion/carbon/GLOBAL/GLOBALB.BUN
   (E:/re-tools/out/LIVERY_RE_CB.md parts 1-2; reference scripts E:/re-tools/livery/cb livery.py,
   carparts.py, lang.py). Read on the first livery request only, four top-level chunks found by
   walking the chunk headers (nothing else of the 14 MB file is read):
     0x80034602  car-part DB: 0x34606 strings (offsets x4), 0x34605 attributes {key, value},
                 0x3460c lists {u16 n, u16 idx[n]}, 0x34604 parts {u16 slot info, u16 list (u16s)}.
                 Vinyl parts carry VINYLLANGUAGEHASH; their key is the part name hash 0x7cd930
                 (selector -1: PART_NAME_BASE_HASH; 2: base + "_" lo [+ "_" hi]). Swatches carry
                 RED/GREEN/BLUE, keyed by bin hash of their name.
     0x00030220  presets, 0x600 each: +8 car, +0x28 name, +0x1d0 paint swatch, +0x1d4 precomp
                 texture, +0x290 20 layers x 0x2c {vinyl, xf[8], 4 x {swatch, S, V, pad2}}.
     0x8003CE0D  per-car anchor catalogue (0x7c68a0): ce0e header, ce0f cars, ce10 points, ce11
                 {vinyl, s8 i0 i1 j0 j1}.
     0x00034600  car types (0xd0 each: +0 name, +0x40 ManufacturerName): a car's brand when no
                 car-specific vinyl names one (menu filter 0x588af0).
   The menu's strings (LANGUAGES/English_Frontend.bin + English_Global.bin, chunk 0x39000) are
   read only when a menu list is asked for, and only the hashes the menus use are kept. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "livery.h"
#include "livery_cb.h"

#define CB_GLOBALB CB_ROOT "/GLOBAL/GLOBALB.BUN"

enum { K_NAME_OFFSET = 0x7d65a926u, K_UPG = 0x9239cf16u, K_SEL = 0x927097f6u, K_OFFS = 0xbb318b8fu,
       K_BASE = 0x900449d3u, K_GROUP = 0x29008b14u, K_VNAME = 0x6223c6f9u, K_MIRROR = 0x6bfa56dau,
       K_SPEC = 0x8e73b5dcu, K_BRAND = 0xebb03e66u, K_ONLINE = 0x70fbb1e4u, K_RED = 0x0000d99au,
       K_GREEN = 0x02ddc8f0u, K_BLUE = 0x00136707u };
static const uint32_t K_COLORID[4] = { 0xd90271fbu, 0xd902763cu, 0xd9027a7du, 0xd9027ebeu };
static const uint32_t K_COLORLANG[4] = { 0x65f58556u, 0xb5548ed7u, 0x04b39858u, 0x5412a1d9u };
#define GENERIC_BRAND 0x13c3abfcu
#define VIRUS_GROUP 0xfe7fed72u
#define CAMO_GROUP 0x14170f4eu
#define PINSTRIPE_GROUP 0x27208678u

typedef struct { uint32_t hash; unsigned char rgb[3]; const char *name; } CbSwatch;
typedef struct {
    char car[32], name[32];
    uint32_t paint, precomp;
    LiveryCbLayer L[LIVERY_CB_LAYERS];
    int n;
} CbPreset;
typedef struct { uint32_t car, brand; } CbBrand;

static int g_state;                         /* 0 not read, 1 read, -1 failed (not retried) */
static char *g_str; static long g_nstr;     /* the part DB's string table */
static CbVinyl *g_vin; static int g_nvin;
static CbSwatch *g_sw; static int g_nsw;
static CbPreset *g_pre; static int g_npre;
static CbBrand *g_brand; static int g_nbrand;
static unsigned char *g_cat; static long g_ncat;   /* catalogue chunk payload */
static int g_cat_npts, g_cat_ncars; static uint32_t g_cat_ref; static int g_cat_nvin;
static const unsigned char *g_cat_cars, *g_cat_pts, *g_cat_vin;

static uint32_t rd32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static unsigned rd16(const unsigned char *p) { return p[0] | p[1] << 8; }
static float rdf(const unsigned char *p) { uint32_t u = rd32(p); float f; memcpy(&f, &u, 4); return f; }
uint32_t cbdb_hash_from(const char *s, uint32_t h) { for (; *s; s++) h = h * 33u + (unsigned char)*s; return h; }
uint32_t cbdb_hash(const char *s) { return cbdb_hash_from(s, 0xffffffffu); }
static int eqi(const char *a, const char *b) {
    for (; *a && *b; a++, b++) if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return 0;
    return !*a && !*b;
}

/* ---- car-part DB ---- */
typedef struct { uint32_t k, v; } Attr;
static const char *pstr(long off) { return off >= 0 && off < g_nstr ? g_str + off : ""; }
static uint32_t aget(const Attr *a, int n, uint32_t k, uint32_t def) {
    for (int i = n - 1; i >= 0; i--) if (a[i].k == k) return a[i].v;   /* dict(): the last one wins */
    return def;
}
static int ahas(const Attr *a, int n, uint32_t k) { for (int i = 0; i < n; i++) if (a[i].k == k) return 1; return 0; }

static void parts_parse(const unsigned char *b, long n)
{
    const unsigned char *at = NULL, *ls = NULL, *pt = NULL, *st = NULL;
    long nat = 0, nls = 0, npt = 0, nst = 0;
    for (long o = 0; o + 8 <= n; ) {
        uint32_t c = rd32(b + o), z = rd32(b + o + 4);
        if ((long)z > n - o - 8) break;
        if (c == 0x34605) { at = b + o + 8; nat = z / 8; }
        else if (c == 0x3460c) { ls = b + o + 8; nls = z; }
        else if (c == 0x34604) { pt = b + o + 8; npt = z / 4; }
        else if (c == 0x34606) { st = b + o + 8; nst = z; }
        o += 8 + z;
    }
    if (!at || !ls || !pt || !st) return;
    g_str = (char *)malloc((size_t)nst + 1);
    if (!g_str) return;
    memcpy(g_str, st, (size_t)nst); g_str[nst] = 0; g_nstr = nst;
    g_vin = (CbVinyl *)calloc(1024, sizeof *g_vin);
    g_sw = (CbSwatch *)calloc(512, sizeof *g_sw);
    if (!g_vin || !g_sw) return;
    Attr A[128];
    for (long i = 0; i < npt; i++) {
        long lo = (long)rd16(pt + i * 4 + 2) * 2;
        if (lo + 2 > nls) continue;
        int na = (int)rd16(ls + lo);
        if (na > 128 || lo + 2 + na * 2 > nls) continue;
        for (int k = 0; k < na; k++) {
            long ix = rd16(ls + lo + 2 + k * 2);
            A[k].k = ix < nat ? rd32(at + ix * 8) : 0; A[k].v = ix < nat ? rd32(at + ix * 8 + 4) : 0;
        }
        if (ahas(A, na, K_RED) && g_nsw < 512) {   /* a swatch */
            CbSwatch *s = &g_sw[g_nsw++];
            s->name = pstr((long)aget(A, na, K_NAME_OFFSET, 0) * 4);
            s->hash = cbdb_hash(s->name);
            s->rgb[0] = (unsigned char)aget(A, na, K_RED, 0); s->rgb[1] = (unsigned char)aget(A, na, K_GREEN, 0);
            s->rgb[2] = (unsigned char)aget(A, na, K_BLUE, 0);
        }
        if (!ahas(A, na, K_VNAME)) continue;   /* not a vinyl */
        uint32_t sel = aget(A, na, K_SEL, 0xffffffffu), base = aget(A, na, K_BASE, 0xffffffffu), h = base;
        if (sel != 0xffffffffu) {
            if (sel != 2) continue;            /* 0 / 1: not used by vinyl parts */
            uint32_t of = aget(A, na, K_OFFS, 0xffffffffu);
            uint32_t s2[2] = { of & 0xffff, of >> 16 };
            for (int q = 0; q < 2; q++)
                if (s2[q] != 0xffff) h = cbdb_hash_from(pstr((long)s2[q] * 4), cbdb_hash_from("_", h));
        }
        CbVinyl *v = NULL;
        for (int q = 0; q < g_nvin; q++) if (g_vin[q].hash == h) { v = &g_vin[q]; break; }   /* keeps its place */
        if (!v) { if (g_nvin >= 1024) continue; v = &g_vin[g_nvin++]; }
        memset(v, 0, sizeof *v);
        v->hash = h; v->root = ahas(A, na, K_BASE) ? base : h;
        v->spec = aget(A, na, K_SPEC, 0xffffffffu); v->brand = aget(A, na, K_BRAND, 0);
        v->group = aget(A, na, K_GROUP, 0); v->vname = aget(A, na, K_VNAME, 0);
        v->upg = aget(A, na, K_UPG, 0); v->online = aget(A, na, K_ONLINE, 0); v->mirror = aget(A, na, K_MIRROR, 0);
        v->ncol = -1;
        for (int c = 0; c < 4; c++) {
            v->colorid[c] = aget(A, na, K_COLORID[c], 0);
            v->colorlang[c] = aget(A, na, K_COLORLANG[c], 0);
            if (v->ncol < 0 && (v->colorlang[c] == 0 || v->colorlang[c] == 0xffffffffu)) v->ncol = c;
        }
        if (v->ncol < 0) v->ncol = 4;
        v->name = pstr((long)aget(A, na, K_NAME_OFFSET, 0) * 4);
    }
}

static void presets_parse(const unsigned char *b, long n)
{
    g_npre = (int)(n / 0x600);
    g_pre = (CbPreset *)calloc((size_t)(g_npre ? g_npre : 1), sizeof *g_pre);
    if (!g_pre) { g_npre = 0; return; }
    for (int i = 0; i < g_npre; i++) {
        const unsigned char *r = b + (long)i * 0x600;
        CbPreset *p = &g_pre[i];
        memcpy(p->car, r + 8, 31); memcpy(p->name, r + 0x28, 31);
        p->paint = rd32(r + 0x1d0); p->precomp = rd32(r + 0x1d4);
        for (int l = 0; l < LIVERY_CB_LAYERS; l++) {
            const unsigned char *x = r + 0x290 + l * 0x2c;
            if (!rd32(x)) continue;            /* non-zero vinyls are drawn, in order */
            LiveryCbLayer *L = &p->L[p->n++];
            L->vinyl = rd32(x); memcpy(L->xf, x + 4, 8);
            for (int c = 0; c < 4; c++) { L->swatch[c] = rd32(x + 0xc + c * 8); L->sat[c] = x[0x10 + c * 8]; L->val[c] = x[0x11 + c * 8]; }
        }
    }
}

static void catalogue_parse(void)
{
    const unsigned char *h = NULL;
    for (long o = 0; o + 8 <= g_ncat; ) {
        uint32_t c = rd32(g_cat + o), z = rd32(g_cat + o + 4);
        if ((long)z > g_ncat - o - 8) break;
        if (c == 0x3ce0e) h = g_cat + o + 8;
        else if (c == 0x3ce0f) g_cat_cars = g_cat + o + 8;
        else if (c == 0x3ce10) g_cat_pts = g_cat + o + 8;
        else if (c == 0x3ce11) g_cat_vin = g_cat + o + 8;
        o += 8 + z;
    }
    if (!h || !g_cat_cars || !g_cat_pts || !g_cat_vin) { g_cat_ncars = 0; return; }
    g_cat_npts = (int)rd32(h); g_cat_ncars = (int)rd32(h + 4); g_cat_ref = rd32(h + 16); g_cat_nvin = (int)rd32(h + 20);
}

static void cartypes_parse(const unsigned char *b, long n)
{
    g_nbrand = (int)(n / 0xd0);
    g_brand = (CbBrand *)calloc((size_t)(g_nbrand ? g_nbrand : 1), sizeof *g_brand);
    if (!g_brand) { g_nbrand = 0; return; }
    for (int i = 0; i < g_nbrand; i++) {
        char nm[17], mf[33];
        memcpy(nm, b + (long)i * 0xd0, 16); nm[16] = 0;
        memcpy(mf, b + (long)i * 0xd0 + 0x40, 32); mf[32] = 0;
        g_brand[i].car = cbdb_hash(nm); g_brand[i].brand = cbdb_hash(mf);
    }
}

int cbdb_load(void)
{
    if (g_state) return g_state > 0;
    g_state = -1;
    unsigned t0 = livery_now();
    FILE *f = fopen(CB_GLOBALB, "rb");
    if (!f) { printf("livery: carbon: no %s: no Carbon liveries (cars look as before)\n", CB_GLOBALB); return 0; }
    static const uint32_t want[4] = { 0x80034602u, 0x00030220u, 0x8003ce0du, 0x00034600u };
    long off[4] = { -1, -1, -1, -1 }, len[4] = { 0, 0, 0, 0 }, o = 0;
    unsigned char h[8];
    while (fseek(f, o, SEEK_SET) == 0 && fread(h, 1, 8, f) == 8) {
        uint32_t c = rd32(h), z = rd32(h + 4);
        for (int k = 0; k < 4; k++) if (c == want[k] && off[k] < 0) { off[k] = o + 8; len[k] = (long)z; }
        o += 8 + (long)z;
    }
    unsigned char *buf[4] = { NULL, NULL, NULL, NULL };
    int ok = 1;
    for (int k = 0; k < 4; k++) {
        if (off[k] < 0 || len[k] <= 0 || len[k] > 0x400000) { ok = 0; break; }
        buf[k] = (unsigned char *)malloc((size_t)len[k]);
        if (!buf[k] || fseek(f, off[k], SEEK_SET) || fread(buf[k], 1, (size_t)len[k], f) != (size_t)len[k]) { ok = 0; break; }
    }
    fclose(f);
    if (ok) {
        parts_parse(buf[0], len[0]);
        presets_parse(buf[1], len[1]);
        g_cat = buf[2]; g_ncat = len[2]; buf[2] = NULL;
        catalogue_parse();
        cartypes_parse(buf[3], len[3]);
    }
    for (int k = 0; k < 4; k++) free(buf[k]);
    if (!ok || !g_nvin || !g_cat_ncars) {
        printf("livery: carbon: %s: livery chunks missing or damaged: no Carbon liveries\n", CB_GLOBALB);
        return 0;
    }
    g_state = 1;
    printf("livery: carbon: %d vinyl parts, %d swatches, %d presets, catalogue %d cars x %d points (%u ms)\n",
           g_nvin, g_nsw, g_npre, g_cat_ncars, g_cat_npts, livery_now() - t0);
    return 1;
}

const CbVinyl *cbdb_vinyl(uint32_t hash)
{
    if (!cbdb_load()) return NULL;
    for (int i = 0; i < g_nvin; i++) if (g_vin[i].hash == hash) return &g_vin[i];
    return NULL;
}

/* livery.py resolve_vinyl: a boss vinyl's member of its family authored for this car */
uint32_t cbdb_resolve(uint32_t vh, const char *car)
{
    const CbVinyl *v = cbdb_vinyl(vh);
    if (!v) return vh;
    uint32_t ch = cbdb_hash(car);
    if (v->spec == ch) return vh;
    for (int i = 0; i < g_nvin; i++) if (g_vin[i].root == v->root && g_vin[i].spec == ch) return g_vin[i].hash;
    return vh;
}

int cbdb_swatch(uint32_t hash, unsigned char rgb[3])
{
    if (!cbdb_load() || !hash) return 0;
    for (int i = g_nsw - 1; i >= 0; i--) if (g_sw[i].hash == hash) { memcpy(rgb, g_sw[i].rgb, 3); return 1; }   /* dict: last wins */
    return 0;
}

/* 0x7c68a0: the vinyl's anchor points on this car vs the reference car -> [sx 0 0 sy tx ty] */
int cbdb_catalogue(const char *car, uint32_t vinyl, float C[6])
{
    if (!cbdb_load()) return 0;
    uint32_t ch = cbdb_hash(car);
    int ci = -1, ri = -1, vi = -1;
    for (int i = 0; i < g_cat_ncars; i++) {
        uint32_t c = rd32(g_cat_cars + i * 4);
        if (c == ch && ci < 0) ci = i;
        if (c == g_cat_ref && ri < 0) ri = i;
    }
    for (int i = 0; i < g_cat_nvin; i++) if (rd32(g_cat_vin + i * 8) == vinyl) vi = i;   /* dict: last wins */
    if (ci < 0 || ri < 0 || vi < 0) return 0;
    const unsigned char *ix = g_cat_vin + vi * 8 + 4;
    int i0 = (signed char)ix[0], i1 = (signed char)ix[1], j0 = (signed char)ix[2], j1 = (signed char)ix[3];
#define PT(car, k, c) rdf(g_cat_pts + (((long)(car) * g_cat_npts + (k)) * 2 + (c)) * 4)
    float sx = 1.0f, sy = 1.0f, tx = 0.0f, ty = 0.0f;
    if (i0 >= 0 && i1 >= 0) sx = (PT(ci, i1, 0) - PT(ci, i0, 0)) / (PT(ri, i1, 0) - PT(ri, i0, 0));
    if (j0 >= 0 && j1 >= 0) sy = (PT(ci, j1, 1) - PT(ci, j0, 1)) / (PT(ri, j1, 1) - PT(ri, j0, 1));
    if (i0 >= 0) tx = PT(ci, i0, 0) - sx * PT(ri, i0, 0);
    if (j0 >= 0) ty = PT(ci, j0, 1) - sy * PT(ri, j0, 1);
#undef PT
    C[0] = sx; C[1] = 0.0f; C[2] = 0.0f; C[3] = sy; C[4] = tx; C[5] = ty;
    return 1;
}

/* ---- presets ---- */
static void preset_spec(const CbPreset *p, LiveryPreset *out)
{
    memset(out, 0, sizeof *out);
    snprintf(out->name, sizeof out->name, "%s", p->name);
    snprintf(out->car, sizeof out->car, "%s", p->car);
    LiverySpec *s = &out->spec;
    s->game = LIVERY_GAME_CARBON;
    s->paint = p->paint; s->precomp = p->precomp;
    s->cb_n = p->n; memcpy(s->cb, p->L, sizeof p->L);
    s->cb_mirror = 0;                       /* the record holds no mirror mask (LIVERY_RE_CB.md F) */
    s->vinyl = p->n ? p->L[0].vinyl : 0;
    snprintf(s->preset, sizeof s->preset, "%s", p->name);
}
int livery_cbdb_presets(const char *src, LiveryPreset *out, int cap)
{
    if (!cbdb_load()) return 0;
    int n = 0;
    for (int i = 0; i < g_npre && n < cap; i++) if (eqi(g_pre[i].car, src)) preset_spec(&g_pre[i], &out[n++]);
    return n;
}
int livery_cbdb_preset_find(const char *name, LiveryPreset *out)
{
    if (!cbdb_load()) return 0;
    for (int i = 0; i < g_npre; i++) if (eqi(g_pre[i].name, name)) { preset_spec(&g_pre[i], out); return 1; }
    return 0;
}
uint32_t livery_cbdb_part_by_name(int kind, const char *name)
{
    if (!cbdb_load() || !name) return 0;
    if (kind == 'v') { for (int i = 0; i < g_nvin; i++) if (eqi(g_vin[i].name, name)) return g_vin[i].hash; return 0; }
    if (kind == 'p' || kind == 'c') { for (int i = 0; i < g_nsw; i++) if (eqi(g_sw[i].name, name)) return g_sw[i].hash; }
    return 0;
}
const char *livery_cbdb_part_name(uint32_t hash)
{
    if (!hash || !cbdb_load()) return "-";
    for (int i = 0; i < g_nvin; i++) if (g_vin[i].hash == hash) return g_vin[i].name;
    for (int i = 0; i < g_nsw; i++) if (g_sw[i].hash == hash) return g_sw[i].name;
    return "-";
}

/* livery.txt layer token: NAME[,tx,ty,rot,shear,sx,sy[,m]][@NN:S:V]... (custom.py pack_xf;
   @NN = SWATCH_COLORNN into the next colour slot). 0 = no such vinyl, 1 ok, 3 ok + mirrored */
int cbdb_parse_layer(const char *tok, LiveryCbLayer *out)
{
    char nm[64]; int k = 0;
    memset(out, 0, sizeof *out);
    while (tok[k] && tok[k] != ',' && tok[k] != '@' && k < 63) { nm[k] = tok[k]; k++; }
    nm[k] = 0;
    out->vinyl = livery_cbdb_part_by_name('v', nm);
    if (!out->vinyl) return 0;
    double tx = 0, ty = 0, sx = 1, sy = 1; int rot = 0, sh = 0, m = 0;
    const char *p = tok + k;
    if (*p == ',') {
        sscanf(p + 1, "%lf,%lf,%d,%d,%lf,%lf,%d", &tx, &ty, &rot, &sh, &sx, &sy, &m);
    }
    int itx = (int)(tx * 512 + (tx < 0 ? -0.5 : 0.5)), ity = (int)(ty * 512 + (ty < 0 ? -0.5 : 0.5));
    out->xf[0] = (unsigned char)itx; out->xf[1] = (unsigned char)(itx >> 8);
    out->xf[2] = (unsigned char)ity; out->xf[3] = (unsigned char)(ity >> 8);
    out->xf[4] = (unsigned char)rot; out->xf[5] = (unsigned char)sh;
    out->xf[6] = (unsigned char)((int)(sx * 16 + 0.5) - 16); out->xf[7] = (unsigned char)((int)(sy * 16 + 0.5) - 16);
    int c = 0;
    for (const char *q = strchr(tok, '@'); q && c < 4; q = strchr(q + 1, '@')) {
        int nn = 0, S = 0, V = 0; char sw[32];
        if (sscanf(q + 1, "%d:%d:%d", &nn, &S, &V) != 3) continue;
        snprintf(sw, sizeof sw, "SWATCH_COLOR%02d", nn);
        out->swatch[c] = cbdb_hash(sw); out->sat[c] = (unsigned char)S; out->val[c] = (unsigned char)V; c++;
    }
    return m ? 3 : 1;
}

/* ---- the Car Shop's menus (0x588af0 filter; LIVERY_RE_CB.md B) ---- */
typedef struct { uint32_t hash; char *s; } CbStr;
static CbStr *g_lang; static int g_nlang, g_lang_state;

static int lang_wanted(uint32_t h)
{
    for (int i = 0; i < g_nvin; i++) {
        if (g_vin[i].group == h || g_vin[i].vname == h) return 1;
        for (int c = 0; c < 4; c++) if (g_vin[i].colorlang[c] == h) return 1;
    }
    return 0;
}
static void lang_load(void)
{
    if (g_lang_state) return;
    g_lang_state = 1;
    static const char *const files[2] = { CB_ROOT "/LANGUAGES/English_Frontend.bin", CB_ROOT "/LANGUAGES/English_Global.bin" };
    int cap = 1024;
    g_lang = (CbStr *)calloc((size_t)cap, sizeof *g_lang);
    if (!g_lang) return;
    for (int fi = 0; fi < 2; fi++) {
        FILE *f = fopen(files[fi], "rb");
        if (!f) { printf("livery: carbon: no %s: menu labels fall back to part names\n", files[fi]); continue; }
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        unsigned char *d = n > 0 && n < 0x800000 ? (unsigned char *)malloc((size_t)n) : NULL;
        if (d && fread(d, 1, (size_t)n, f) == (size_t)n) {
            for (long o = 0; o + 8 <= n; ) {
                uint32_t c = rd32(d + o), z = rd32(d + o + 4);
                long b = o + 8;
                if ((long)z > n - b) break;
                if (c == 0x39000 && z >= 12) {
                    uint32_t cnt = rd32(d + b), ho = rd32(d + b + 4), so = rd32(d + b + 8);
                    for (uint32_t i = 0; i < cnt && (long)(ho + i * 8 + 8) <= (long)z; i++) {
                        uint32_t h = rd32(d + b + ho + i * 8), so2 = so + rd32(d + b + ho + i * 8 + 4);
                        if (so2 >= z || !lang_wanted(h) || g_nlang >= cap) continue;
                        const char *s = (const char *)d + b + so2;
                        size_t L = 0;
                        while (L < z - so2 && s[L]) L++;
                        char *cp = (char *)malloc(L + 1);
                        if (!cp) continue;
                        memcpy(cp, s, L); cp[L] = 0;
                        g_lang[g_nlang].hash = h; g_lang[g_nlang++].s = cp;
                    }
                }
                o = b + (long)z;
            }
        }
        free(d); fclose(f);
    }
}
static const char *lang(uint32_t h)
{
    lang_load();
    for (int i = 0; i < g_nlang; i++) if (g_lang[i].hash == h) return g_lang[i].s;
    return NULL;
}
void livery_cbdb_menu_free(void)
{
    for (int i = 0; i < g_nlang; i++) free(g_lang[i].s);
    free(g_lang); g_lang = NULL; g_nlang = 0; g_lang_state = 0;
}

/* the car's brand for the filter: what its own car-specific vinyls (two-tone 11, stock 20) name
   (MUSTANGSHLBYN: SHELBY, CORVETTEZ06: CORVETTE), else the car type's ManufacturerName */
static uint32_t car_brand(const char *src)
{
    uint32_t ch = cbdb_hash(src);
    for (int i = 0; i < g_nvin; i++) {
        int cat = (int)(g_vin[i].upg & 0x1f);
        if (g_vin[i].spec == ch && (cat == 11 || cat == 20) && g_vin[i].brand && g_vin[i].brand != GENERIC_BRAND) return g_vin[i].brand;
    }
    for (int i = 0; i < g_nbrand; i++) if (g_brand[i].car == ch) return g_brand[i].brand;
    return GENERIC_BRAND;
}
static int listed(const CbVinyl *v, uint32_t ch, uint32_t bh)
{
    int g = (int)(v->upg & 0x1f);
    if (!(v->brand == GENERIC_BRAND || v->brand == bh)) return 0;
    if (!(v->spec == 0xffffffffu || v->spec == ch)) return 0;
    if (g == 14 || g == 15 || g >= 25) return 0;            /* boss / custom: never listed */
    if (v->online == 3 || v->group == VIRUS_GROUP) return 0;
    if (v->group == CAMO_GROUP || v->group == PINSTRIPE_GROUP) return 0;   /* Collector's Edition only */
    return 1;
}
/* Prices. Carbon's own costs were not found: its vinyl parts carry no price attribute, and its
   GLOBAL/FE_ATTRIB.bin has vinyls_<category> collections but no {Level, ?, f32 Cost} arrays like
   MW's (LIVERY_RE_CB.md I). The MW rule stands in (LIVERY_RE_MW.md 4, FE_ATTRIB vinyls / paint),
   keyed by the vinyl's tier (PARTID_UPGRADE_GROUP bits 5-7) as MW level tier + 1: tier 0 500,
   FLAME tier 1 600, tier 2 700; every body paint is an L1 swatch, so 500. */
static const int k_cb_vinyl_price[8] = { 0, 500, 600, 700, 800, 1000, 1200, 1500 };
static const int k_cb_paint_price = 500;

int livery_cbdb_vinyl_groups(LiveryGroup *out, int cap)
{
    if (!cbdb_load()) return 0;
    int n = 0;
    for (int g = 0; g < 25 && n < cap; g++) {
        if (g == 14 || g == 15) continue;
        const CbVinyl *v = NULL;
        for (int i = 0; i < g_nvin && !v; i++)
            if ((int)(g_vin[i].upg & 0x1f) == g && g_vin[i].group != VIRUS_GROUP && g_vin[i].group != CAMO_GROUP &&
                g_vin[i].group != PINSTRIPE_GROUP && g_vin[i].online != 3) v = &g_vin[i];
        if (!v) continue;
        const char *l = lang(v->group);
        out[n].group = g;
        snprintf(out[n].label, sizeof out[n].label, "%s", l ? l : v->name);
        n++;
    }
    return n;
}
int livery_cbdb_vinyls(const char *src, LiveryItem *out, int cap)
{
    if (!cbdb_load()) return 0;
    uint32_t ch = cbdb_hash(src), bh = car_brand(src);
    int n = 0;
    for (int g = 0; g < 25; g++)
        for (int i = 0; i < g_nvin && n < cap; i++) {
            const CbVinyl *v = &g_vin[i];
            if ((int)(v->upg & 0x1f) != g || !listed(v, ch, bh)) continue;
            LiveryItem *it = &out[n++];
            memset(it, 0, sizeof *it);
            const char *l = lang(v->vname);
            it->part = v->hash;
            snprintf(it->name, sizeof it->name, "%s", l ? l : v->name);
            snprintf(it->tex, sizeof it->tex, "%s", v->name);
            it->group = g; it->level = (int)(v->upg >> 5 & 7);
            it->price = k_cb_vinyl_price[(it->level + 1) & 7];
            it->pickers = v->ncol;
        }
    return n;
}
/* a swatch's family: 1 SWATCH_COLORnn (the vinyl colour slots and the presets' paints), 2 a body
   paint type (GLOSS / METALLIC / PEARL / MATTE / CANDY / CHROME / IRID _L1_COLORnn), 0 other
   (rim MAG*, COP, TRAFFIC, VINYL_L1_*) */
static int swatch_kind(const char *nm)
{
    static const char *const paint[] = { "GLOSS_", "METALLIC_", "PEARL_", "MATTE_", "CANDY_", "CHROME_", "IRID_" };
    if (!strncmp(nm, "SWATCH_COLOR", 12)) return 1;
    for (int k = 0; k < (int)(sizeof paint / sizeof *paint); k++)
        if (!strncmp(nm, paint[k], strlen(paint[k])) && strstr(nm, "_L1_COLOR")) return 2;
    return 0;
}
/* 'c' vinyl colours: SWATCH_COLORnn; 'p' body paints: the paint types, then SWATCH_COLORnn */
int livery_cbdb_colour_list(int kind, LiveryItem *out, int cap)
{
    if (!cbdb_load()) return 0;
    int n = 0;
    for (int pass = kind == 'p' ? 2 : 1; pass >= 1; pass--)
    for (int i = 0; i < g_nsw && n < cap; i++) {
        if (swatch_kind(g_sw[i].name) != pass) continue;
        LiveryItem *it = &out[n++];
        memset(it, 0, sizeof *it);
        it->part = g_sw[i].hash;
        snprintf(it->name, sizeof it->name, "%s", g_sw[i].name);
        memcpy(it->rgba, g_sw[i].rgb, 3); it->rgba[3] = 255;
        it->level = 1;
        if (kind == 'p') it->price = k_cb_paint_price;   /* vinyl colours are free, as UG2's */
    }
    return n;
}
/* a newly added layer's mirror bit: the vinyl part's MIRROR (the likely source, LIVERY_RE_CB.md F) */
int livery_cb_vinyl_mirror(uint32_t vinyl)
{
    const CbVinyl *v = cbdb_load() ? cbdb_vinyl(vinyl) : NULL;
    return v && v->mirror == 1;
}
int livery_cbdb_vinyl_slots(uint32_t vinyl, LiverySlot *out, int cap)
{
    const CbVinyl *v = cbdb_vinyl(vinyl);
    if (!v) return 0;
    int n = 0;
    for (int c = 0; c < v->ncol && n < cap; c++, n++) {
        const char *l = lang(v->colorlang[c]);
        snprintf(out[n].label, sizeof out[n].label, "%s", l ? l : "");
        for (int b = 0; b < 4; b++) out[n].rgba[b] = (unsigned char)(v->colorid[c] >> (8 * b));   /* file order R G B A */
    }
    return n;
}
