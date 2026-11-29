/* carconv.c -- Most Wanted (2005) / Carbon car models -> Underground 2's car format.

   A car GEOMETRY.BIN is one 0x80134000 solid list in all three games:
     0x80134001 list header (0x134002 info, 0x134003/0x134004 object tables)
     0x80134010 one object per part and LOD (<CAR>_KIT00_BODY_A, ...):
       0x134011 header   MW: UG2's layout up to +0x94, floats at +0x98/+0x9c, name at
                         +0xa0; UG2: floats at +0x94/+0x98, two zero words, name at
                         +0xa4. +0x10 = bStringHash(name) in both.
       0x134012 texture keys, 0x134013 material hashes (CARSKIN, MOLDINGS, ...),
       0x13401a markers (80 B each): the same in MW and UG2, copied.
       0x80134100 mesh: MW 0x134900 v0x12 + N vertex streams (one per effect run),
                  0x134b02 shading groups (0x68 B: +0x18 texture slot per pass,
                  +0x1d material index, +0x30 effect, +0x38 flags, +0x3c vertices,
                  +0x40 triangles), 0x134b03 indices per group (stream-relative)
                  -> UG2 v0x10: one stream of 36 B vertices (pos, normal, colour,
                  uv), 60 B groups (+0 bmin, +12 index count, +16 bmax, +28 texture
                  slot, +32 material index, +52 index start, +56 flags), indices
                  rebased onto the one stream.
       0x134c02 group names, 0x134017/18/19: not read by UG2's loader, dropped.
   Carbon keeps each object JDLZ-packed: 0x134004 rows {hash, offset, packed size,
   size, 0x200, 0} point at 0x55441122 blocks {magic, out size, block size incl. this
   24 B header, out offset, in offset, 0}, which come OUT OF ORDER.

   Kept: every part and kit at LOD A-C. Dropped: damage models (UG2 has none), LOD
   D/E (the port draws A-C, main.c ai_car_lod), Carbon Autosculpt morph targets (_T<n>).
   Format notes and census: E:/re-tools/out/CARS_PLAN.md, CARS_CENSUS.md. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "carconv.h"

typedef struct { uint8_t *p; size_t n, cap; int oom; } Buf;
static void need(Buf *b, size_t k)
{
    if (b->oom || b->n + k <= b->cap) return;
    size_t c = b->cap ? b->cap : 1 << 20;
    while (c < b->n + k) c *= 2;
    uint8_t *np = realloc(b->p, c);
    if (!np) { b->oom = 1; return; }
    b->p = np; b->cap = c;
}
static void put(Buf *b, const void *d, size_t k) { need(b, k); if (b->oom) return; memcpy(b->p + b->n, d, k); b->n += k; }
static void put32(Buf *b, uint32_t v) { put(b, &v, 4); }
static void putz(Buf *b, size_t k) { need(b, k); if (b->oom) return; memset(b->p + b->n, 0, k); b->n += k; }
static void putfill(Buf *b, size_t k) { need(b, k); if (b->oom) return; memset(b->p + b->n, 0x11, k); b->n += k; }
static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static size_t open_chunk(Buf *b, uint32_t id) { put32(b, id); size_t at = b->n; put32(b, 0); return at; }
static void close_chunk(Buf *b, size_t at) { if (b->oom) return; uint32_t s = (uint32_t)(b->n - at - 4); memcpy(b->p + at, &s, 4); }
static void pad4(Buf *b, size_t at) { size_t k = (b->n - at - 4) & 3; if (k) putz(b, 4 - k); }
/* 0x11 filler so the data after it starts at a multiple of a in the file */
static void align_fill(Buf *b, size_t a) { size_t k = (a - b->n % a) % a; putfill(b, k); }
static size_t skip_fill(const uint8_t *p, size_t n) { size_t i = 0; while (i < n && p[i] == 0x11) i++; return i & ~(size_t)3; }

uint32_t cc_hash(const char *s)
{
    uint32_t h = 0xffffffffu;
    while (*s) h = h * 33 + (uint8_t)*s++;
    return h;
}

/* JDLZ (EA): as nfsu2.h n2_jdlz */
static size_t jdlz(const uint8_t *s, size_t slen, uint8_t *out, size_t cap)
{
    if (slen < 16 || memcmp(s, "JDLZ", 4)) return 0;
    size_t us = rd32(s + 8); if (us > cap) us = cap;
    size_t op = 0, ip = 16; int f1 = 1, f2 = 1;
    while (ip < slen && op < us) {
        if (f1 == 1) f1 = s[ip++] | 0x100;
        if (f2 == 1) { if (ip >= slen) break; f2 = s[ip++] | 0x100; }
        if (f1 & 1) {
            size_t len, dist;
            if (ip + 2 > slen) break;
            if (f2 & 1) { len = (size_t)(s[ip+1] | ((s[ip] & 0xF0) << 4)) + 3; dist = (size_t)(s[ip] & 0x0F) + 1; }
            else        { dist = (size_t)(s[ip+1] | ((s[ip] & 0xE0) << 3)) + 17; len = (size_t)(s[ip] & 0x1F) + 3; }
            ip += 2;
            if (dist > op) break;
            for (size_t k = 0; k < len && op < us; k++) { out[op] = out[op - dist]; op++; }
            f2 >>= 1;
        } else out[op++] = s[ip++];
        f1 >>= 1;
    }
    return op;
}

static CcStats g_st;
static int g_game;
static const char *g_src, *g_dst;
/* the collision hull (MW/Carbon cars have none in GEOMETRY.BIN; UG2's carcoll reads <CAR>_CV
   from chunk 0x80034020): the stock LOD A body's box (KIT00 body, bumpers, skirts) for the
   lower part, the highest stock part (not wheels, spoilers, driver) for the roof */
static const char *g_cur;               /* the object being converted */
static float g_blo[3], g_bhi[3], g_top;
static int g_hull_kind(void)
{
    const char *n = g_cur; size_t l = n ? strlen(n) : 0;
    if (l < 3 || n[l - 2] != '_' || n[l - 1] != 'A' || !strstr(n, "_KIT00_")) return 0;
    if (strstr(n, "_BODY") || strstr(n, "_BUMPER") || strstr(n, "_SKIRT")) return 2;
    if (strstr(n, "WHEEL") || strstr(n, "SPOILER") || strstr(n, "DRIVER") || strstr(n, "BRAKE_") ||
        strstr(n, "ANTENNA") || strstr(n, "EXHAUST")) return 0;
    return 1;
}

/* the object's name (0x134011 +0xa0 MW / +0xa4 UG2), "" if none */
static void obj_name(const uint8_t *p, size_t n, char out[96])
{
    out[0] = 0;
    for (size_t q = 0; q + 8 <= n; ) {
        uint32_t id = rd32(p + q), sz = rd32(p + q + 4);
        if (q + 8 + sz > n) return;
        if (id == 0x134011) {
            size_t f = skip_fill(p + q + 8, sz);
            const uint8_t *h = p + q + 8 + f; size_t hn = sz - f;
            if (hn <= 0xa0) return;
            size_t k = 0;
            while (k < 95 && 0xa0 + k < hn && h[0xa0 + k]) { out[k] = (char)h[0xa0 + k]; k++; }
            out[k] = 0;
            return;
        }
        q += 8 + sz;
    }
}

/* parts the port never draws */
static int drop_object(const char *nm)
{
    size_t l = strlen(nm);
    if (strstr(nm, "_DAMAGE")) { g_st.dropped_damage++; return 1; }
    /* a cabin steering wheel: UG2 cars have none, and its name ("WHEEL") would class it as
       the road wheel (n2_car_category) */
    if (strstr(nm, "STEERINGWHEEL") || strstr(nm, "STEERING_WHEEL")) { g_st.dropped_lod++; return 1; }
    if (l > 2 && nm[l - 2] == '_' && (nm[l - 1] == 'D' || nm[l - 1] == 'E')) { g_st.dropped_lod++; return 1; }
    for (const char *t = strstr(nm, "_T"); t; t = strstr(t + 1, "_T"))
        if (t[2] >= '0' && t[2] <= '9') { g_st.dropped_morph++; return 1; }
    return 0;
}

/* A part whose bounding box (0x134011 +0x20 min, +0x30 max, the same in MW and Carbon) reaches
   outside any car: EA's own data has a few (the Cayman S's rear quarter windows sit 9 m to the
   side and 5.5 m down; the source games never draw them). They would stretch the model's
   bounds, which the chase camera and the stance code read. */
static int stray_object(const uint8_t *p, size_t n)
{
    for (size_t q = 0; q + 8 <= n; ) {
        uint32_t id = rd32(p + q), sz = rd32(p + q + 4);
        if (q + 8 + sz > n) return 0;
        if (id == 0x134011) {
            const uint8_t *d = p + q + 8; size_t f = skip_fill(d, sz);
            if (sz - f < 0x40) return 0;
            float b[8]; memcpy(b, d + f + 0x20, sizeof b);
            for (int k = 0; k < 8; k += 4)
                if (fabsf(b[k]) > 4.0f || fabsf(b[k + 1]) > 2.0f || b[k + 2] < -1.0f || b[k + 2] > 3.0f) return 1;
            return 0;
        }
        q += 8 + sz;
    }
    return 0;
}

/* ---- one mesh (0x80134100) -> UG2 ---- */
#define MAXG 256
#define MAXS 16
static void conv_mesh(Buf *o, const uint8_t *p, size_t n)
{
    size_t grec = g_game == CC_GAME_CARBON ? 0x90 : 0x68;
    size_t gvo = g_game == CC_GAME_CARBON ? 0x40 : 0x3c, gto = g_game == CC_GAME_CARBON ? 0x60 : 0x40;
    const uint8_t *vb[MAXS]; size_t vbn[MAXS]; int nvb = 0;
    const uint8_t *grp = NULL, *idx = NULL, *desc = NULL; size_t ngrp = 0, nidx = 0;
    for (size_t q = 0; q + 8 <= n; ) {
        uint32_t id = rd32(p + q), sz = rd32(p + q + 4);
        const uint8_t *d = p + q + 8;
        if (q + 8 + sz > n) { g_st.bad++; return; }
        size_t f = skip_fill(d, sz);
        if (id == 0x134b01 && nvb < MAXS) { vb[nvb] = d + f; vbn[nvb] = sz - f; nvb++; }
        else if (id == 0x134b02) { grp = d + f; ngrp = (sz - f) / grec; }
        else if (id == 0x134b03) { idx = d + f; nidx = (sz - f) / 2; }
        else if (id == 0x134900) desc = d + f;
        q += 8 + sz;
    }
    if (!grp || !ngrp || ngrp > MAXG || !nvb || !desc) { g_st.bad++; return; }
    int gs[MAXG]; uint32_t gv[MAXG], gt[MAXG], eff[MAXG], seff[MAXS], svert[MAXS] = {0};
    int s = 0;
    for (size_t g = 0; g < ngrp; g++) {   /* a new stream at each change of effect (+0x30) */
        const uint8_t *r = grp + g * grec;
        eff[g] = rd32(r + 0x30);
        if (g > 0 && eff[g] != eff[g - 1]) s++;
        if (s >= nvb) { g_st.bad++; return; }
        seff[s] = eff[g];
        gs[g] = s; gv[g] = rd32(r + gvo); gt[g] = rd32(r + gto);
        svert[s] += gv[g];
    }
    if (s + 1 != nvb) { g_st.bad++; return; }
    uint32_t stride[MAXS], base[MAXS], total = 0;
    for (int k = 0; k < nvb; k++) {
        if (!svert[k]) { g_st.bad++; return; }
        stride[k] = (uint32_t)(vbn[k] / svert[k]);
        if (stride[k] < 36) { g_st.bad++; return; }
        if (!g_st.stride_min || (long)stride[k] < g_st.stride_min) g_st.stride_min = stride[k];
        if ((long)stride[k] > g_st.stride_max) g_st.stride_max = stride[k];
        base[k] = total; total += svert[k];
    }
    if (total > 65535) { g_st.bad++; return; }
    size_t tot_idx = 0; for (size_t g = 0; g < ngrp; g++) tot_idx += gt[g] * 3;
    if (tot_idx > nidx) { g_st.bad++; return; }

    size_t mesh = open_chunk(o, 0x80134100);
    {   /* descriptor (UG2): +8 version 0x10, +0xc flags, +0x10 groups, +0x24 tris, +0x34 vertices */
        size_t c = open_chunk(o, 0x134900);
        uint8_t d[68]; memset(d, 0, sizeof d);
        uint32_t v;
        v = 0x10; memcpy(d + 8, &v, 4);
        v = rd32(desc + 0xc) & 0xffff; memcpy(d + 0xc, &v, 4);
        v = (uint32_t)ngrp; memcpy(d + 0x10, &v, 4);
        v = (uint32_t)(tot_idx / 3); memcpy(d + 0x24, &v, 4);
        v = total; memcpy(d + 0x34, &v, 4);
        put(o, d, sizeof d); close_chunk(o, c);
    }
    {   /* vertices: the first 36 bytes of every source layout (pos, normal, colour, uv) */
        size_t c = open_chunk(o, 0x134b01); align_fill(o, 0x80);
        for (int k = 0; k < nvb; k++)
            for (uint32_t i = 0; i < svert[k]; i++) {
                const uint8_t *sv = vb[k] + (size_t)i * stride[k];
                uint8_t vx[36]; memcpy(vx, sv, 36);
                /* Carbon's other orders (as xpconv; checked on CCX 11-28: effect 4 =
                   pos/normal/colour/uv + tangent, effect 5 = pos, uv, colour, normal) */
                if (g_game == CC_GAME_CARBON && (seff[k] == 5 || seff[k] == 25)) {
                    memcpy(vx + 12, sv + 24, 12); memcpy(vx + 24, sv + 20, 4); memcpy(vx + 28, sv + 12, 8);
                } else if (g_game == CC_GAME_CARBON && seff[k] == 26) {
                    memcpy(vx + 12, sv + 24, 12); memcpy(vx + 24, sv + 12, 4); memcpy(vx + 28, sv + 16, 8);
                }
                float nm[3]; memcpy(nm, vx + 12, 12);
                float l2 = nm[0] * nm[0] + nm[1] * nm[1] + nm[2] * nm[2];
                if (!(l2 > 0.8f && l2 < 1.2f)) g_st.bad_normals++;
                put(o, vx, 36);
            }
        close_chunk(o, c);
    }
    {   /* UG2 groups */
        size_t c = open_chunk(o, 0x134b02); align_fill(o, 0x10);
        uint32_t start = 0;
        for (size_t g = 0; g < ngrp; g++) {
            const uint8_t *r = grp + g * grec;
            uint8_t u[60]; memset(u, 0, sizeof u);
            uint32_t cnt = gt[g] * 3, tex = r[0x18], mat = r[0x1d], fl = rd32(r + 0x38);
            int hk = g_hull_kind();
            if (hk) {
                float lo[3], hi[3]; memcpy(lo, r, 12); memcpy(hi, r + 12, 12);
                if (hi[2] > g_top && hi[2] < 3.0f) g_top = hi[2];
                if (hk == 2) for (int k = 0; k < 3; k++) {
                    if (lo[k] < g_blo[k]) g_blo[k] = lo[k];
                    if (hi[k] > g_bhi[k]) g_bhi[k] = hi[k];
                }
            }
            memcpy(u + 0, r + 0, 12); memcpy(u + 12, &cnt, 4); memcpy(u + 16, r + 12, 12);
            memcpy(u + 28, &tex, 4); memcpy(u + 32, &mat, 4); memcpy(u + 52, &start, 4);
            memcpy(u + 56, &fl, 4);
            start += cnt;
            put(o, u, 60);
        }
        close_chunk(o, c);
    }
    {   /* indices, rebased onto the one stream */
        size_t c = open_chunk(o, 0x134b03); align_fill(o, 0x10);
        size_t at = 0;
        for (size_t g = 0; g < ngrp; g++) {
            uint32_t b = base[gs[g]];
            for (uint32_t i = 0; i < gt[g] * 3; i++, at++) {
                uint16_t x; memcpy(&x, idx + at * 2, 2);
                uint32_t y = x + b; uint16_t z = (uint16_t)y;
                if (y >= total) { g_st.bad++; z = 0; }
                put(o, &z, 2);
            }
        }
        pad4(o, c); close_chunk(o, c);
    }
    close_chunk(o, mesh);
    g_st.meshes++; g_st.groups += (long)ngrp; g_st.verts += total; g_st.tris += (long)(tot_idx / 3);
}

/* ---- one object (0x80134010) ---- */
static void conv_object(Buf *o, const uint8_t *p, size_t n)
{
    char nm[96]; obj_name(p, n, nm);
    g_st.objects_in++;
    if (!nm[0] || drop_object(nm)) return;
    if (stray_object(p, n)) { g_st.dropped_stray++; return; }
    char out_nm[128];
    size_t sl = strlen(g_src);
    if (strcmp(g_src, g_dst) && !strncmp(nm, g_src, sl)) {
        snprintf(out_nm, sizeof out_nm, "%s%s", g_dst, nm + sl); g_st.renamed++;
    } else snprintf(out_nm, sizeof out_nm, "%s", nm);
    {   /* a whole-body kit <CAR>_KITnn_BODY (nn >= 1; MW keeps its bumpers and skirts in the body) is what
           UG2 calls a wide body: <CAR>_KITWnn_BODY replaces body, doors, bumpers and skirts (n2_wide_replaces) */
        char *k = strstr(out_nm, "_KIT");
        if (k && k[4] >= '0' && k[4] <= '9' && k[5] >= '0' && k[5] <= '9' && (k[4] != '0' || k[5] != '0') &&
            !strncmp(k + 6, "_BODY", 5) && (k[11] == 0 || (k[11] == '_' && k[12] >= 'A' && k[12] <= 'E' && !k[13])) &&
            strlen(out_nm) + 1 < sizeof out_nm) {
            memmove(k + 5, k + 4, strlen(k + 4) + 1); k[4] = 'W'; g_st.renamed++;
        }
    }
    g_st.objects_out++;
    g_cur = nm;
    size_t obj = open_chunk(o, 0x80134010);
    for (size_t q = 0; q + 8 <= n; ) {
        uint32_t id = rd32(p + q), sz = rd32(p + q + 4);
        const uint8_t *d = p + q + 8;
        if (q + 8 + sz > n) { g_st.bad++; break; }
        if (id == 0x134011) {
            size_t f = skip_fill(d, sz);
            const uint8_t *h = d + f; size_t hn = sz - f;
            if (hn < 0xa0) { g_st.bad++; }
            else {
                size_t c = open_chunk(o, 0x134011); align_fill(o, 0x10);
                uint8_t u[0xa4]; memset(u, 0, sizeof u);
                memcpy(u, h, 0x94); memcpy(u + 0x94, h + 0x98, 8);
                uint32_t hh = cc_hash(out_nm); memcpy(u + 0x10, &hh, 4);
                put(o, u, sizeof u);
                size_t l = strlen(out_nm) + 1;
                put(o, out_nm, l);
                putz(o, (16 - (0xa4 + l) % 16) % 16);
                pad4(o, c); close_chunk(o, c);
            }
        } else if (id == 0x80134100) conv_mesh(o, d, sz);
        else if (id == 0x134c02 || id == 0x134017 || id == 0x134018 || id == 0x134019) { /* not in UG2's reader */ }
        else put(o, p + q, 8 + sz);
        q += 8 + sz;
    }
    close_chunk(o, obj);
    g_cur = NULL;
}

/* 0x80034020 with one hull: 0x39200 (name at +0x1c of its 16-aligned body) + 0x39201 (48 B
   vertices, position at +0x10), as carcoll.c hull_scan reads them; no 0x39202 neighbour lists */
static void put_hull(Buf *o)
{
    if (!(g_bhi[0] > g_blo[0]) || !(g_top > g_bhi[2] * 0.5f)) return;
    float x0 = g_blo[0], x1 = g_bhi[0], y = g_bhi[1] > -g_blo[1] ? g_bhi[1] : -g_blo[1];
    float zb = g_blo[2] + 0.2f, zm = g_bhi[2], zt = g_top;
    if (zm > zt - 0.1f) zm = zt - 0.1f;
    if (zb > zm - 0.1f) zb = zm - 0.1f;
    float cx0 = x0 + (x1 - x0) * 0.2f, cx1 = x1 - (x1 - x0) * 0.25f, cy = y * 0.85f;
    float v[12][3] = {
        { x0, -y, zb }, { x1, -y, zb }, { x0, y, zb }, { x1, y, zb },
        { x0, -y, zm }, { x1, -y, zm }, { x0, y, zm }, { x1, y, zm },
        { cx0, -cy, zt }, { cx1, -cy, zt }, { cx0, cy, zt }, { cx1, cy, zt } };
    size_t top = open_chunk(o, 0x80034020);       /* top level, after the solid list */
    size_t c = open_chunk(o, 0x39200);
    size_t pad = (16 - (o->n % 16)) % 16;               /* body rounded up to 16 (hull_scan) */
    putz(o, pad);
    uint8_t h[0x3c]; memset(h, 0, sizeof h);
    snprintf((char *)h + 0x1c, 32, "%s_CV", g_dst);
    uint32_t nv = 12; memcpy(h + 0x14, &nv, 4);
    put(o, h, sizeof h); close_chunk(o, c);
    c = open_chunk(o, 0x39201);
    putz(o, (16 - (o->n % 16)) % 16);                   /* vertices from the next 16 */
    for (int i = 0; i < 12; i++) { uint8_t r[48]; memset(r, 0, sizeof r); memcpy(r + 0x10, v[i], 12); put(o, r, 48); }
    close_chunk(o, c);
    close_chunk(o, top);
}

/* a Carbon object out of its packed blocks; malloc'd, NULL on error */
static uint8_t *unpack_object(const uint8_t *in, size_t n, uint32_t off, uint32_t cs, uint32_t us)
{
    if ((size_t)off + cs > n || us < 8) return NULL;
    uint8_t *raw = calloc(1, us);
    if (!raw) return NULL;
    const uint8_t *blk = in + off;
    for (size_t x = 0; x + 24 <= cs; ) {
        uint32_t mg = rd32(blk + x), u = rd32(blk + x + 4), c = rd32(blk + x + 8), oo = rd32(blk + x + 12);
        if (mg != 0x55441122 || c < 24 || x + c > cs || (size_t)oo + u > us) break;
        const uint8_t *b = blk + x + 24;
        if (c - 24 >= 4 && !memcmp(b, "JDLZ", 4)) jdlz(b, c - 24, raw + oo, u);
        else memcpy(raw + oo, b, u <= c - 24 ? u : c - 24);
        x += c;
    }
    return raw;
}

int cc_geometry(const unsigned char *in, size_t n, int game, const char *src_name,
                const char *dst_name, unsigned char **out, size_t *outn, CcStats *st)
{
    memset(&g_st, 0, sizeof g_st);
    for (int k = 0; k < 3; k++) { g_blo[k] = 1e9f; g_bhi[k] = -1e9f; }
    g_top = -1e9f;
    g_game = game; g_src = src_name; g_dst = dst_name ? dst_name : src_name;
    *out = NULL; *outn = 0;
    Buf o = {0};
    for (size_t q = 0; q + 8 <= n; ) {
        uint32_t id = rd32(in + q), sz = rd32(in + q + 4);
        if (q + 8 + sz > n) break;
        if (id != 0x80134000) { q += 8 + sz; continue; }
        size_t top = open_chunk(&o, 0x80134000);
        const uint8_t *p = in + q + 8;
        for (size_t r = 0; r + 8 <= sz; ) {
            uint32_t cid = rd32(p + r), csz = rd32(p + r + 4);
            if (r + 8 + csz > sz) break;
            if (cid == 0x80134001) {   /* list header: the info only (the object tables would go stale) */
                size_t h = open_chunk(&o, 0x80134001);
                for (size_t t = 0; t + 8 <= csz; ) {
                    uint32_t tid = rd32(p + r + 8 + t), tsz = rd32(p + r + 8 + t + 4);
                    if (t + 8 + tsz > csz) break;
                    if (tid == 0x134002) put(&o, p + r + 8 + t, 8 + tsz);
                    t += 8 + tsz;
                }
                close_chunk(&o, h);
                if (game == CC_GAME_CARBON) {   /* Carbon: the objects live packed in the 0x134004 rows */
                    for (size_t t = 0; t + 8 <= csz; ) {
                        uint32_t tid = rd32(p + r + 8 + t), tsz = rd32(p + r + 8 + t + 4);
                        if (t + 8 + tsz > csz) break;
                        if (tid == 0x134004) {
                            const uint8_t *e = p + r + 8 + t + 8;
                            for (size_t k = skip_fill(e, tsz); k + 24 <= tsz; k += 24) {
                                if (rd32(e + k + 16) != 0x200) continue;
                                uint32_t us = rd32(e + k + 12);
                                uint8_t *raw = unpack_object(in, n, rd32(e + k + 4), rd32(e + k + 8), us);
                                if (!raw) { g_st.bad++; continue; }
                                if (rd32(raw) == 0x80134010 && rd32(raw + 4) + 8u <= us)
                                    conv_object(&o, raw + 8, rd32(raw + 4));
                                free(raw);
                            }
                        }
                        t += 8 + tsz;
                    }
                }
            } else if (cid == 0x80134010) conv_object(&o, p + r + 8, csz);
            r += 8 + csz;
        }
        close_chunk(&o, top);
        q += 8 + sz;
    }
    put_hull(&o);
    if (st) *st = g_st;
    if (o.oom || !g_st.objects_out) { free(o.p); return 1; }
    *out = o.p; *outn = o.n;
    return 0;
}

#ifdef CARCONV_MAIN
/* carconv mw|carbon IN_GEOMETRY.BIN OUT_GEOMETRY.BIN SRC_NAME [DST_NAME] */
int main(int argc, char **argv)
{
    if (argc < 5) { fprintf(stderr, "usage: carconv mw|carbon in out src_name [dst_name]\n"); return 2; }
    int game = !strcmp(argv[1], "carbon") ? CC_GAME_CARBON : CC_GAME_MW;
    FILE *f = fopen(argv[2], "rb"); if (!f) { perror(argv[2]); return 1; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *d = malloc((size_t)n);
    if (!d || fread(d, 1, (size_t)n, f) != (size_t)n) { fclose(f); return 1; }
    fclose(f);
    unsigned char *o; size_t on; CcStats st;
    int r = cc_geometry(d, (size_t)n, game, argv[4], argc > 5 ? argv[5] : argv[4], &o, &on, &st);
    printf("objects %ld -> %ld (damage %ld, lod D/E %ld, morph %ld, stray %ld, renamed %ld); meshes %ld groups %ld verts %ld tris %ld; "
           "stride %ld..%ld, bad normals %ld, bad %ld; %ld -> %zu bytes\n",
           st.objects_in, st.objects_out, st.dropped_damage, st.dropped_lod, st.dropped_morph, st.dropped_stray, st.renamed,
           st.meshes, st.groups, st.verts, st.tris, st.stride_min, st.stride_max, st.bad_normals, st.bad, n, on);
    if (r) return 1;
    f = fopen(argv[3], "wb"); if (!f) { perror(argv[3]); return 1; }
    fwrite(o, 1, on, f); fclose(f);
    return 0;
}
#endif
