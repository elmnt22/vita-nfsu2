/* livery_store.c -- the add-on car livery side record (see livery_store.h). */
#include "livery_store.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#ifdef __vita__
#define STORE_FILE "ux0:data/NFSU2/garage_livery.txt"
#else
#define STORE_FILE "garage_livery.txt"
#endif
#define STORE_PROFILE_FILE "LIVERY.TXT"
#define STORE_MAX 128                   /* records in memory; the oldest preview goes first */

typedef struct { uint32_t id; int keep; unsigned age; LiverySpec spec; } Rec;
static Rec *g_rec; static int g_n, g_loaded; static unsigned g_age;

/* ---- one record as a text line: "L id game paint base vinyl c0..c3 z0..z5 d0..d47 precomp
   mirror n {vinyl xf sw0..3 sat val} preset" (hex; preset "-" when none) ---- */
static int spec_text(const LiverySpec *s, char *b, int cap)
{
    int n = 0;
#define P(...) do { if (n < cap) { int k_ = snprintf(b + n, (size_t)(cap - n), __VA_ARGS__); if (k_ > 0) n += k_; } } while (0)
    P("%x %x %x %x", (unsigned)s->game, (unsigned)s->paint, (unsigned)s->base_rgba, (unsigned)s->vinyl);
    for (int c = 0; c < LIVERY_COLOURS; c++) P(" %x", (unsigned)s->colour[c]);
    for (int z = 0; z < LIVERY_DECAL_ZONES; z++) P(" %x", (unsigned)s->decal_zone[z]);
    for (int z = 0; z < LIVERY_DECAL_ZONES; z++)
        for (int j = 0; j < LIVERY_DECAL_SLOTS; j++) P(" %x", (unsigned)s->decal[z][j]);
    int cn = s->cb_n < 0 ? 0 : s->cb_n > LIVERY_CB_LAYERS ? LIVERY_CB_LAYERS : s->cb_n;
    P(" %x %x %x", (unsigned)s->precomp, (unsigned)s->cb_mirror, (unsigned)cn);
    for (int l = 0; l < cn; l++) {
        const LiveryCbLayer *y = &s->cb[l];
        P(" %x ", (unsigned)y->vinyl);
        for (int i = 0; i < 8; i++) P("%02x", y->xf[i]);
        for (int c = 0; c < 4; c++) P(" %x", (unsigned)y->swatch[c]);
        P(" ");
        for (int c = 0; c < 4; c++) P("%02x%02x", y->sat[c], y->val[c]);
    }
    char pre[sizeof s->preset];
    snprintf(pre, sizeof pre, "%s", s->preset);
    for (char *q = pre; *q; q++) if (isspace((unsigned char)*q)) *q = '_';
    P(" %s", pre[0] ? pre : "-");
#undef P
    return n < cap;
}
static uint32_t text_id(const char *t)
{
    uint32_t h = 0x811c9dc5u;
    for (; *t; t++) h = (h ^ (unsigned char)*t) * 0x01000193u;
    return h ? h : 1u;
}
static int hexbytes(const char *t, unsigned char *out, int n)
{
    for (int i = 0; i < n; i++) {
        unsigned v;
        if (sscanf(t + i * 2, "%2x", &v) != 1) return 0;
        out[i] = (unsigned char)v;
    }
    return 1;
}
/* a line back into a spec (the id is checked against the text) */
static int spec_parse(const char *line, uint32_t *id, LiverySpec *s)
{
    memset(s, 0, sizeof *s);
    unsigned v[4]; int k = 0;
    if (sscanf(line, "L %x%n", &v[0], &k) != 1) return 0;
    *id = v[0];
    const char *body = line + k;
    while (*body == ' ') body++;
    const char *q = body;
#define U(dst) do { unsigned u_; int kk_ = 0; if (sscanf(q, " %x%n", &u_, &kk_) != 1) return 0; (dst) = u_; q += kk_; } while (0)
    unsigned g; U(g); s->game = (int)g;
    U(s->paint); U(s->base_rgba); U(s->vinyl);
    for (int c = 0; c < LIVERY_COLOURS; c++) U(s->colour[c]);
    for (int z = 0; z < LIVERY_DECAL_ZONES; z++) U(s->decal_zone[z]);
    for (int z = 0; z < LIVERY_DECAL_ZONES; z++)
        for (int j = 0; j < LIVERY_DECAL_SLOTS; j++) U(s->decal[z][j]);
    unsigned cn; U(s->precomp); U(s->cb_mirror); U(cn);
    if (cn > LIVERY_CB_LAYERS) return 0;
    s->cb_n = (int)cn;
    for (int l = 0; l < (int)cn; l++) {
        LiveryCbLayer *y = &s->cb[l];
        char hx[40];
        U(y->vinyl);
        int kk = 0;
        if (sscanf(q, " %39s%n", hx, &kk) != 1 || !hexbytes(hx, y->xf, 8)) return 0;
        q += kk;
        for (int c = 0; c < 4; c++) U(y->swatch[c]);
        unsigned char sv[8];
        kk = 0;
        if (sscanf(q, " %39s%n", hx, &kk) != 1 || !hexbytes(hx, sv, 8)) return 0;
        q += kk;
        for (int c = 0; c < 4; c++) { y->sat[c] = sv[c * 2]; y->val[c] = sv[c * 2 + 1]; }
    }
#undef U
    char pre[64] = "";
    if (sscanf(q, " %63s", pre) == 1 && strcmp(pre, "-")) snprintf(s->preset, sizeof s->preset, "%s", pre);
    char chk[4096];
    if (!spec_text(s, chk, sizeof chk) || text_id(chk) != *id) return 0;   /* damaged or another version */
    return 1;
}

static Rec *find(uint32_t id)
{
    for (int i = 0; i < g_n; i++) if (g_rec[i].id == id) return &g_rec[i];
    return NULL;
}
static Rec *slot_new(void)
{
    if (!g_rec && !(g_rec = (Rec *)calloc(STORE_MAX, sizeof *g_rec))) return NULL;
    if (g_n < STORE_MAX) return &g_rec[g_n++];
    int best = -1;   /* full: the oldest preview, else the oldest record */
    for (int i = 0; i < g_n; i++) if (!g_rec[i].keep && (best < 0 || g_rec[i].age < g_rec[best].age)) best = i;
    for (int i = 0; best < 0 && i < g_n; i++) if (best < 0 || g_rec[i].age < g_rec[best].age) best = i;
    return &g_rec[best];
}
static int add(uint32_t id, const LiverySpec *s, int keep)
{
    Rec *r = find(id);
    if (r) { r->age = ++g_age; if (keep && !r->keep) { r->keep = 1; return 1; } return 0; }
    if (!(r = slot_new())) return 0;
    r->id = id; r->keep = keep; r->age = ++g_age; r->spec = *s;
    return keep;
}
static int load_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char *line = (char *)malloc(8192);
    int n = 0, bad = 0;
    while (line && fgets(line, 8192, f)) {
        uint32_t id; LiverySpec s;
        if (line[0] != 'L') continue;
        if (spec_parse(line, &id, &s)) { add(id, &s, 1); n++; } else bad++;
    }
    free(line);
    fclose(f);
    printf("livery: side record %s: %d liveries%s\n", path, n, bad ? " (some lines unreadable, skipped)" : "");
    return n;
}
static void write_file(const char *path)
{
    char tmp[600]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) { printf("livery: %s not written\n", path); return; }
    char *b = (char *)malloc(4096);
    int ok = b != NULL, n = 0;
    for (int i = 0; ok && i < g_n; i++) {
        if (!g_rec[i].keep || !spec_text(&g_rec[i].spec, b, 4096)) continue;
        ok &= fprintf(f, "L %x %s\n", (unsigned)g_rec[i].id, b) > 0;
        n++;
    }
    free(b);
    ok &= fclose(f) == 0;
    if (!ok) { remove(tmp); printf("livery: %s not written\n", path); return; }
    remove(path);
    if (rename(tmp, path) != 0) { remove(tmp); printf("livery: %s not written (rename)\n", path); return; }
    (void)n;
}
static void ensure_loaded(void)
{
    if (g_loaded) return;
    g_loaded = 1;
    load_file(STORE_FILE);
}

uint32_t livery_store_put(const LiverySpec *spec, int keep)
{
    char b[4096];
    if (!spec || !spec_text(spec, b, sizeof b)) return 0;
    ensure_loaded();
    uint32_t id = text_id(b);
    if (add(id, spec, keep)) write_file(STORE_FILE);
    return id;
}
int livery_store_get(uint32_t id, LiverySpec *out)
{
    if (!id) return 0;
    ensure_loaded();
    Rec *r = find(id);
    if (!r) return 0;
    if (out) *out = r->spec;
    return 1;
}
void livery_store_keep(uint32_t id)
{
    ensure_loaded();
    Rec *r = find(id);
    if (r && !r->keep) { r->keep = 1; write_file(STORE_FILE); }
}
void livery_store_save_dir(const char *dir)
{
    if (!dir) return;
    ensure_loaded();
    int any = 0;
    for (int i = 0; i < g_n; i++) any |= g_rec[i].keep;
    if (!any) return;
    char p[600]; snprintf(p, sizeof p, "%s/%s", dir, STORE_PROFILE_FILE);
    write_file(p);
}
void livery_store_load_dir(const char *dir)
{
    if (!dir) return;
    ensure_loaded();
    char p[600]; snprintf(p, sizeof p, "%s/%s", dir, STORE_PROFILE_FILE);
    int before = 0;
    for (int i = 0; i < g_n; i++) before += g_rec[i].keep;
    load_file(p);
    int after = 0;
    for (int i = 0; i < g_n; i++) after += g_rec[i].keep;
    if (after != before) write_file(STORE_FILE);
}

/* ---- presets for menus and opponents ---- */
void livery_preset_label(const LiveryPreset *p, char *out, int cap)
{
    if (!cap) return;
    out[0] = 0;
    if (!p) return;
    const char *n = p->name;
    size_t l = strlen(n);
    int num = 0;
    /* MW PresetCar has no display name (LIVERY_RE_MW.md 4): the PresetName's own words */
    if (l >= 11 && !strcmp(n + l - 11, "CAREERSTART")) snprintf(out, (size_t)cap, "cover");
    else if (!strncmp(n, "E3_DEMO", 7)) snprintf(out, (size_t)cap, "E3 demo");
    else if (sscanf(n, "BL%d", &num) == 1 && num > 0) snprintf(out, (size_t)cap, "Blacklist #%d", num);
    else if (sscanf(n, "CS_CAR_%d", &num) == 1) snprintf(out, (size_t)cap, "Challenge %d", num);
    else if (!strncmp(n, "CE_", 3)) snprintf(out, (size_t)cap, "Collector's Edition");
    /* Carbon: CS_<CAR> = the car's Challenge Series ride; T<n>_[<CLASS>_]<CREW> = a crew
       member's ride at tier n; BONUS_* = MW's bonus cars */
    else if (!strncmp(n, "CS_", 3)) snprintf(out, (size_t)cap, "Challenge");
    else if (!strncmp(n, "BONUS_", 6)) snprintf(out, (size_t)cap, "Bonus");
    else if (!strcmp(n, "CastrolGT")) snprintf(out, (size_t)cap, "Castrol");
    else if (n[0] == 'T' && n[1] >= '1' && n[1] <= '9' && n[2] == '_') {
        const char *who = strrchr(n, '_') + 1;
        char w[24]; int o = 0;
        for (; who[o] && o < (int)sizeof w - 1; o++) w[o] = o ? (char)tolower((unsigned char)who[o]) : who[o];
        w[o] = 0;
        snprintf(out, (size_t)cap, "%s, tier %c", w, n[1]);
    } else {
        /* the bare name, without the car's own name around it (BMWM3GTRE46_CROSSCHASE) */
        size_t cl = strlen(p->car);
        if (cl && cl + 1 < l && !strncmp(n, p->car, cl) && n[cl] == '_') n += cl + 1;
        if (!strcmp(n, "CROSSCHASE")) n = "CROSS_CHASE";
        if (!strncmp(n, "OPM_", 4)) { snprintf(out, (size_t)cap, "Magazine demo"); return; }
        int o = 0, up = 1;
        for (const char *q = n; *q && o < cap - 1; q++) {
            char c = *q == '_' ? ' ' : *q;
            /* short words stay capitals (GT, WRX, ROG): they're initials */
            size_t wl = q == n || q[-1] == '_' ? strcspn(q, "_") : 0;
            if (wl && wl <= 3) up = 2;
            out[o++] = up ? (char)toupper((unsigned char)c) : (char)tolower((unsigned char)c);
            if (c == ' ') up = 1; else if (up == 1) up = 0;
        }
        out[o] = 0;
    }
}
static int spec_same(const LiverySpec *a, const LiverySpec *b)
{
    LiverySpec x = *a, y = *b;
    memset(x.preset, 0, sizeof x.preset); memset(y.preset, 0, sizeof y.preset);
    return !memcmp(&x, &y, sizeof x);
}
int livery_presets_unique(const char *car, LiveryPreset *out, int cap)
{
    int n = livery_presets(car, out, cap), m = 0;
    for (int i = 0; i < n; i++) {
        int dup = 0;
        for (int j = 0; j < m && !dup; j++) dup = spec_same(&out[j].spec, &out[i].spec);
        if (!dup) { if (m != i) out[m] = out[i]; m++; }
    }
    return m;
}
int livery_opponent_pick(const char *car, int slot, int npresets)
{
    if (!car || npresets <= 0) return -1;
    uint32_t h = 0x811c9dc5u;
    for (const char *q = car; *q; q++) h = (h ^ (unsigned char)*q) * 0x01000193u;
    h = (h ^ (uint32_t)(slot + 1)) * 0x01000193u;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    int k = (int)(h % (uint32_t)(npresets + 1));   /* one in (n + 1): plain paint */
    return k == npresets ? -1 : k;
}
