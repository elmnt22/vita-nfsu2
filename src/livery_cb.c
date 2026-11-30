/* livery_cb.c -- Carbon add-on car liveries: the vinyl layer stack rendered into the car's 512x512
   skin, 1:1 with NFSC.exe (E:/re-tools/out/LIVERY_RE_CB.md; bit-exact reference: the Python port
   E:/re-tools/livery/cb raster.py, fx.py, livery.py, checked against this file by cbtest).

   A preset whose PRECOMPVINYLS texture ships (CARS/PRECOMPVINYLS/PRECOMPVINYLS.BIN, DXT5 with
   the coverage in alpha) is that texture, read and unpacked alone. Everything else (custom stacks,
   presets with layers but no texture, the DXT1 precomps: they carry no coverage, only colour over
   white) is rasterised from CARS/VINYLS/VINYLS.BIN, layer by layer (0x7d09d0 + 0x7c7c00):
     vinyl = the car's own variant (SPECIFICCARNAME family), M = compose(xf 0x7b0de0 [x1.2/0.8 for
     logos], catalogue anchors 0x7c68a0, pivot), colour slots remapped (0x7d09d0, HSV 0x46e440 /
     0x46e580), then per path layer (state machine 0x7c7590): scan 0x7c6d80 (forward-difference
     Bezier at 2x2 subsamples, edge XOR, prefix-XOR fill, outline), drop shadow (YvV gaussian),
     fill (hard blit with a stroke, else AA), gradient, glows (vector distance transform), stroke.
   Float maths as the reference: float32 per operation where the exe's x87 runs at 24-bit
   precision, double where the reference uses double; no contraction (fused multiply-add would
   change pixels). Target bytes R, G, B, A (the exe's colour u32 0xAABBGGRR), cleared to
   255,255,255,0; A is the vinyl's coverage.

   Cost: one bake per livery change, never per frame; cached by the exe's own key (0x7b0b00) for
   the car; every pass limited to its layer's box / window and only those rectangles are cleared;
   the scratch planes (3 x 1 MB subsample planes, 1 MB float, 2 x 0.5 MB distance) are freed
   before returning. */
#pragma STDC FP_CONTRACT OFF
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("fp-contract=off")
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "livery.h"
#include "livery_cb.h"
#include "nfsu2.h"

#define CB_VINYLS CB_ROOT "/CARS/VINYLS/VINYLS.BIN"
#define CB_PRECOMP CB_ROOT "/CARS/PRECOMPVINYLS/PRECOMPVINYLS.BIN"
#define TW LIVERY_SIZE
#define TH LIVERY_SIZE
#define W2 (2 * TW)
#define H2 (2 * TH)

int livery_cb_force_raster;   /* cbtest: draw presets from their layers even with a precomp */

static uint32_t rd32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static unsigned rd16(const unsigned char *p) { return p[0] | p[1] << 8; }
static float rdf(const unsigned char *p) { uint32_t u = rd32(p); float f; memcpy(&f, &u, 4); return f; }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* ------------------------------------------------------------ VINYLS.BIN */
/* top-level 0x8003ce00 chunks, one per vinyl: 0x3ce01 header (+16 hash, +0x14/+0x18 pivot),
   0x8003ce03 path layers of 0x3ce04..0x3ce0c records */
typedef struct { uint32_t hash; long off; uint32_t len; } VIdx;
static VIdx *g_vx; static int g_nvx, g_vx_state;

static int vindex(void)
{
    if (g_vx_state) return g_vx_state > 0;
    g_vx_state = -1;
    unsigned t0 = livery_now();
    FILE *f = fopen(CB_VINYLS, "rb");
    if (!f) { printf("livery: carbon: no %s: vinyl layers are not drawn (presets with their own texture and paints still are)\n", CB_VINYLS); return 0; }
    int cap = 1024;
    g_vx = (VIdx *)malloc(sizeof *g_vx * (size_t)cap);
    unsigned char h[8 + 8 + 0x20];
    long o = 0;
    while (g_vx && fseek(f, o, SEEK_SET) == 0 && fread(h, 1, 8, f) == 8) {
        uint32_t c = rd32(h), z = rd32(h + 4);
        if (c == 0x8003ce00u && z >= 8 + 0x1c) {
            uint32_t hash = 0; int got = 0;
            if (fread(h + 8, 1, 8 + 0x14, f) == 8 + 0x14 && rd32(h + 8) == 0x3ce01u) { hash = rd32(h + 16 + 16); got = 1; }
            else {   /* the header is not the first record: read the chunk */
                unsigned char *b = (unsigned char *)malloc(z);
                if (b && fseek(f, o + 8, SEEK_SET) == 0 && fread(b, 1, z, f) == z)
                    for (uint32_t q = 0; q + 8 <= z; ) {
                        uint32_t c2 = rd32(b + q), z2 = rd32(b + q + 4);
                        if (c2 == 0x3ce01u && z2 >= 20) { hash = rd32(b + q + 8 + 16); got = 1; break; }
                        if (z2 > z - q - 8) break;
                        q += 8 + z2;
                    }
                free(b);
            }
            if (got) {
                int k = 0;
                while (k < g_nvx && g_vx[k].hash != hash) k++;   /* dict: the last one wins */
                if (k == g_nvx && g_nvx < cap) g_nvx++;
                if (k < cap) { g_vx[k].hash = hash; g_vx[k].off = o + 8; g_vx[k].len = z; }
            }
        }
        o += 8 + (long)z;
    }
    fclose(f);
    if (!g_vx || !g_nvx) { printf("livery: carbon: %s: no vinyls in it\n", CB_VINYLS); return 0; }
    g_vx_state = 1;
    printf("livery: carbon: VINYLS.BIN: %d vinyls indexed (%u ms)\n", g_nvx, livery_now() - t0);
    return 1;
}

typedef struct { const unsigned char *p[16]; uint32_t n[16]; } PathL;
typedef struct { uint32_t hash; unsigned char *buf; float px, py; int nl; PathL *L; } Vin;

static void vin_free(Vin *v) { free(v->buf); free(v->L); memset(v, 0, sizeof *v); }
static int vin_load(FILE *f, uint32_t hash, Vin *v)
{
    memset(v, 0, sizeof *v);
    const VIdx *x = NULL;
    for (int i = 0; i < g_nvx; i++) if (g_vx[i].hash == hash) { x = &g_vx[i]; break; }
    if (!x || !f) return 0;
    v->buf = (unsigned char *)malloc(x->len);
    if (!v->buf || fseek(f, x->off, SEEK_SET) || fread(v->buf, 1, x->len, f) != x->len) { vin_free(v); return 0; }
    const unsigned char *b = v->buf; uint32_t n = x->len;
    int cap = 0;
    for (uint32_t o = 0; o + 8 <= n; ) { uint32_t c = rd32(b + o), z = rd32(b + o + 4); if (z > n - o - 8) break; if (c == 0x8003ce03u) cap++; o += 8 + z; }
    v->L = (PathL *)calloc((size_t)(cap ? cap : 1), sizeof *v->L);
    if (!v->L) { vin_free(v); return 0; }
    for (uint32_t o = 0; o + 8 <= n; ) {
        uint32_t c = rd32(b + o), z = rd32(b + o + 4);
        if (z > n - o - 8) break;
        if (c == 0x3ce01u && z >= 0x1c) { v->px = rdf(b + o + 8 + 0x14); v->py = rdf(b + o + 8 + 0x18); }
        else if (c == 0x8003ce03u && v->nl < cap) {
            PathL *L = &v->L[v->nl++];
            for (uint32_t q = o + 8; q + 8 <= o + 8 + z; ) {
                uint32_t c3 = rd32(b + q), z3 = rd32(b + q + 4);
                if (z3 > o + 8 + z - q - 8) break;
                L->p[c3 & 0xf] = b + q + 8; L->n[c3 & 0xf] = z3;   /* low byte 4..0xc */
                q += 8 + z3;
            }
        }
        o += 8 + z;
    }
    v->hash = hash;
    return 1;
}

/* ------------------------------------------------------------ raster (raster.py) */
#define EPS 9.999999747378752e-05f
#define K16 1.5259254723787308e-05f
static const float M_B2FD[4][4] = { { -6, 18, -18, 6 }, { 0, 6, -12, 6 }, { -1, 0, 0, 1 }, { 1, 0, 0, 0 } };
static const float M_HALF[4][4] = { { 0.125f, 0, 0, 0 }, { -0.125f, 0.25f, 0, 0 }, { 0.0625f, -0.125f, 0.5f, 0 }, { 0, 0, 0, 1 } };
static const float M_DBL[4][4] = { { 8, 0, 0, 0 }, { 4, 4, 0, 0 }, { 0, 1, 2, 0 }, { 0, 0, 0, 1 } };

typedef struct { int x0, y0, x1, y1; } Rect;   /* inclusive; empty when x0 > x1 */
static void r_empty(Rect *r) { r->x0 = r->y0 = 0x7fffffff; r->x1 = r->y1 = -1; }
static void r_add(Rect *r, int x, int y) { if (x < r->x0) r->x0 = x; if (x > r->x1) r->x1 = x; if (y < r->y0) r->y0 = y; if (y > r->y1) r->y1 = y; }

typedef struct {
    unsigned char *tgt;          /* TW x TH x 4 */
    unsigned char *eb, *ob, *sb; /* W2 x H2 subsample planes: edges -> fill, outline, stroke */
    Rect ebr, obr, sbr;
    float *fb;                   /* TW x TH: shadow mask / glow distance */
    short *dx, *dy;              /* TW x TH: distance transform */
    float m[6];
    int bb[4];                   /* 2x subsample bbox of the curve points (raster.py bbox2) */
    int box[4];                  /* target box x0, y0, x1, y1 (exclusive ends) */
    unsigned npath;
} Ctx;

static void plane_clear(unsigned char *p, Rect *r)
{
    if (r->x0 <= r->x1)
        for (int y = r->y0; y <= r->y1; y++) memset(p + (long)y * W2 + r->x0, 0, (size_t)(r->x1 - r->x0 + 1));
    r_empty(r);
}
static void fb_clear(float *fb, int x0, int y0, int x1, int y1)   /* inclusive */
{
    if (x0 > x1) return;
    for (int y = y0; y <= y1; y++) memset(fb + (long)y * TW + x0, 0, sizeof(float) * (size_t)(x1 - x0 + 1));
}

static void mv(const float m[4][4], float v[4])
{
    float o[4];
    for (int r = 0; r < 4; r++) o[r] = ((m[r][2] * v[2] + m[r][1] * v[1]) + m[r][3] * v[3]) + v[0] * m[r][0];
    memcpy(v, o, sizeof o);
}
static void bxor(Ctx *c, int col, int row)
{
    if (col < W2 && row >= 0 && row < H2) {
        if (col < 0) col = 0;
        c->eb[(long)row * W2 + col] ^= 1;
        r_add(&c->ebr, col, row);
    }
}
static void edge(Ctx *c, float x0, float y0, float x1, float y1)
{
    if (!(y0 <= y1)) { float t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
    float ys = (float)(int)(y0 + 1.0f), dy = y1 - y0, slope, x;
    if (dy >= EPS) { slope = (x1 - x0) / dy; x = (ys - y0) * slope + x0; }
    else { slope = 0.0f; x = (x1 + x0) * 0.5f; }
    int iy1 = (int)(y1 + 1.0f) - 1;
    int n = (int)((float)iy1 - ys) + 1;
    if (n > (1 << 22)) n = 1 << 22;
    for (int k = 0; k < n; k++) {
        bxor(c, (int)(1.0f + x), (int)ys);
        ys = ys + 1.0f; x = x + slope;
    }
}
static void oplot(Ctx *c, int x, int y)
{
    if (x < W2 && y >= 0 && y < H2) {
        if (x < 0) x = 0;
        c->ob[(long)y * W2 + x] = 1;
        r_add(&c->obr, x, y);
    }
}
static void xf(const Ctx *c, float x, float y, float *X, float *Y)
{
    const float *m = c->m, sx = (float)W2, sy = (float)H2;
    *X = ((y * m[2] + x * m[0]) + m[4]) * sx;
    *Y = ((y * m[3] + x * m[1]) + m[5]) * sy;
}
static void pt(const PathL *L, uint32_t k, float *x, float *y)
{
    if ((k + 1) * 4 > L->n[6]) { *x = *y = 0.0f; return; }
    *x = (float)rd16(L->p[6] + k * 4) * K16;
    *y = (float)rd16(L->p[6] + k * 4 + 2) * K16;
}
static int lo2(int v, int lim) { v = v / 2; if (v <= 0) v = 0; return v < lim ? v : lim; }
static int hi2(int v, int lim) { v = v / 2 + 1; if (v <= 0) v = 0; return v < lim ? v : lim; }

/* 0x7c6d80: edges + outline of one path layer, then the parity fill; c->box / c->bb */
static void scan(Ctx *c, const PathL *L)
{
    int *bb = c->bb;
    bb[0] = bb[1] = 0xffff; bb[2] = bb[3] = 0;
    uint32_t nC = L->p[4] && L->n[4] >= 4 ? rd32(L->p[4]) : 0;
    for (uint32_t ci = 0; ci < nC && L->p[5] && (ci + 1) * 4 <= L->n[5]; ci++) {
        uint32_t v = rd32(L->p[5] + ci * 4), st = v & 0xffff, ns = v >> 16;
        for (uint32_t si = 0; si < ns; si++) {
            float X[4], Y[4];
            for (int k = 0; k < 4; k++) { float ux, uy; pt(L, st + si * 3 + (uint32_t)k, &ux, &uy); xf(c, ux, uy, &X[k], &Y[k]); }
            float fx[4] = { X[0], X[1], X[2], X[3] }, fy[4] = { Y[0], Y[1], Y[2], Y[3] };
            mv(M_B2FD, fx); mv(M_B2FD, fy);
            float A = X[2] - X[1], B = Y[2] - Y[1], C = X[3] - X[2], D = Y[3] - Y[2];
            float l3 = sqrtf(C * C + D * D), l2 = sqrtf(A * A + B * B);
            float e0x = X[1] - X[0], e0y = Y[1] - Y[0];
            float l1 = sqrtf(e0x * e0x + e0y * e0y);
            float Lc = ((l3 + l2) + l1) * 0.75f;
            if (!(Lc > EPS)) Lc = EPS;
            float dt = 1.0f / Lc, h = 1.0f;
            while (dt < 1.0f) { dt = dt + dt; h = h * 0.5f; mv(M_HALF, fx); mv(M_HALF, fy); }
            float t = 0.0f, cx = fx[3], cy = fy[3];
            int cl = 1, cur[2] = { -1, -1 }, prev[2] = { -1, -1 };
            long guard = 0;
            while (t < 1.0f && guard++ < (1L << 24)) {
                float nx = fx[2] + fx[3], ny = fy[2] + fy[3];
                float ddx = nx - cx, ddy = ny - cy;
                float d2 = ddx * ddx + ddy * ddy, th = t + h;
                if (d2 < 1.0f && !(th > 1.0f)) {
                    if (!(d2 >= 0.25f) && !(t + (h + h) > 1.0f) && cl) {
                        mv(M_DBL, fx); mv(M_DBL, fy); h = h + h; cl = 0;
                        continue;
                    }
                    edge(c, cx, cy, nx, ny);
                    int ix = (int)cx, iy = (int)cy;
                    if (ix < bb[0]) bb[0] = ix;
                    if (iy < bb[1]) bb[1] = iy;
                    if (ix > bb[2]) bb[2] = ix;
                    if (iy > bb[3]) bb[3] = iy;
                    if (ix != cur[0] || iy != cur[1]) {
                        if (abs(ix - prev[0]) == 1 && abs(iy - prev[1]) == 1) { cur[0] = ix; cur[1] = iy; }
                        else { oplot(c, prev[0], prev[1]); prev[0] = cur[0]; prev[1] = cur[1]; cur[0] = ix; cur[1] = iy; }
                    }
                    float a0 = fx[0] + 0.0f, a1 = fx[0] + fx[1], a2 = fx[1] + fx[2];
                    fx[0] = a0; fx[1] = a1; fx[2] = a2; fx[3] = nx;
                    a0 = fy[0] + 0.0f; a1 = fy[0] + fy[1]; a2 = fy[1] + fy[2];
                    fy[0] = a0; fy[1] = a1; fy[2] = a2; fy[3] = ny;
                    cx = nx; cy = ny; t = th; cl = 1;
                } else { mv(M_HALF, fx); mv(M_HALF, fy); h = h * 0.5f; cl = 0; }
            }
            oplot(c, cur[0], cur[1]); oplot(c, prev[0], prev[1]);
            float ux, uy, ex, ey;
            pt(L, si + 1 < ns ? st + (si + 1) * 3 : st, &ux, &uy);
            xf(c, ux, uy, &ex, &ey);
            edge(c, cx, cy, ex, ey);
        }
    }
    /* 0x7b40a0: inclusive prefix XOR per row (an edge dropped past the right side leaves the
       row's parity set to its end) */
    if (c->ebr.x0 <= c->ebr.x1) {
        for (int y = c->ebr.y0; y <= c->ebr.y1; y++) {
            unsigned char *r = c->eb + (long)y * W2, p = 0;
            for (int x = c->ebr.x0; x < W2; x++) { p ^= r[x]; r[x] = p; }
        }
        c->ebr.x1 = W2 - 1;
    }
    c->box[0] = lo2(bb[0], TW - 1); c->box[1] = lo2(bb[1], TH - 1);
    c->box[2] = hi2(bb[2], TW - 1); c->box[3] = hi2(bb[3], TH - 1);
}

static int cover4(const unsigned char *p, int x, int y)
{
    const unsigned char *a = p + (long)(2 * y) * W2 + 2 * x;
    return a[0] + a[1] + a[W2] + a[W2 + 1];
}
static void col4(uint32_t c, double o[4]) { for (int k = 0; k < 4; k++) o[k] = (double)((c >> (8 * k)) & 255); }

/* 0x7b4b50 */
static void blit_aa(Ctx *c, const unsigned char *pl, const int *box, uint32_t argb, int mirror)
{
    int x0 = box[0], y0 = box[1], x1 = box[2], y1 = box[3];
    if (x0 >= x1 || y0 >= y1) return;
    double col[4]; col4(argb, col);
    for (int pass = 0; pass < (mirror ? 2 : 1); pass++)
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++) {
                int n = cover4(pl, x, y);
                if (!n) continue;
                double cv = n * 0.25;
                unsigned char *d = c->tgt + ((long)y * TW + (pass ? TW - 1 - x : x)) * 4;
                for (int k = 0; k < 4; k++) d[k] = (unsigned char)(int)(d[k] * (1 - cv) + col[k] * cv);
            }
}
/* 0x7b4d80 */
static void blit_hard(Ctx *c, const int *box, uint32_t argb, int mirror)
{
    int x0 = box[0], y0 = box[1], x1 = box[2], y1 = box[3];
    if (x0 >= x1 || y0 >= y1) return;
    for (int pass = 0; pass < (mirror ? 2 : 1); pass++)
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++)
                if (cover4(c->eb, x, y) == 4) {
                    unsigned char *d = c->tgt + ((long)y * TW + (pass ? TW - 1 - x : x)) * 4;
                    for (int k = 0; k < 4; k++) d[k] = (unsigned char)(argb >> (8 * k));
                }
}

/* ------------------------------------------------------------ effects (fx.py) */
static double bsin(double x)   /* 0x46dcd0 */
{
    int i = (int)((float)x * 10430.3779296875f) & 0xffff;
    double a = i * 9.58738019107841e-05, s = 1.0;
    if (a < 4.71238899230957) { if (1.5707963705062866 <= a) { a -= 3.1415927410125732; s = -1.0; } }
    else a -= 6.2831854820251465;
    double a2 = a * a, a5 = a2 * a * a2, a7 = a5 * a2;
    return (a7 * a2 * 2.7557318844628753e-06 + ((a5 * 0.008333333767950535 + (a - a2 * a * 0.1666666716337204))
                                                 - a7 * 0.00019841270113829523)) * s;
}

/* 0x7b6a40: Young-van Vliet recursive gaussian over win (float32 per operation) */
static void gauss(float *buf, double sigma, const int *win)
{
    double q;
    if (sigma < 2.5) q = 3.97156 - sqrt(1 - sigma * 0.26891) * 4.14554;
    else q = sigma * 0.98711 - 0.96330;
    double q2 = q * q, q3 = q2 * q;
    double b1 = q2 * 2.85619 + 1.26661 * q3 + q * 2.44413;
    double b2 = (q2 * -1.4281 - q3 * 1.26661);
    double b3 = q3 * 0.422205;
    double inv = 1.0 / (q2 * 1.4281 + q3 * 0.422205 + q * 2.44413 + 1.57825);
    double B = 1.0 - (b3 + b2 + b1) * inv;
    const float Bf = (float)B, b1f = (float)b1, b2f = (float)b2, b3f = (float)b3, invf = (float)inv;
    int x0 = win[0] >= 5 ? win[0] : 4, x1 = win[2] < TW - 4 ? win[2] : TW - 4;
    int y0 = win[1] >= 5 ? win[1] : 4, y1 = win[3] < TH - 4 ? win[3] : TH - 4;
    if (x0 >= x1 || y0 >= y1) return;
    for (int y = y0; y < y1; y++) {
        float *r = buf + (long)y * TW;
        float p1 = r[x0 - 1], p2 = r[x0 - 2], p3 = r[x0 - 3];
        for (int x = x0; x < x1; x++) { float v = Bf * r[x] + ((p1 * b1f + p2 * b2f) + p3 * b3f) * invf; r[x] = v; p3 = p2; p2 = p1; p1 = v; }
        p1 = r[x1]; p2 = r[x1 + 1]; p3 = r[x1 + 2];
        for (int x = x1 - 1; x >= x0; x--) { float v = Bf * r[x] + ((p1 * b1f + p2 * b2f) + p3 * b3f) * invf; r[x] = v; p3 = p2; p2 = p1; p1 = v; }
    }
    for (int x = x0; x < x1; x++) {
        float *col = buf + x;
#define AT(yy) col[(long)(yy) * TW]
        float p1 = AT(y0 - 1), p2 = AT(y0 - 2), p3 = AT(y0 - 3);
        for (int y = y0; y < y1; y++) { float v = Bf * AT(y) + ((p1 * b1f + p2 * b2f) + p3 * b3f) * invf; AT(y) = v; p3 = p2; p2 = p1; p1 = v; }
        p1 = AT(y1); p2 = AT(y1 + 1); p3 = AT(y1 + 2);
        for (int y = y1 - 1; y >= y0; y--) { float v = Bf * AT(y) + ((p1 * b1f + p2 * b2f) + p3 * b3f) * invf; AT(y) = v; p3 = p2; p2 = p1; p1 = v; }
#undef AT
    }
}

/* fx.blend: dst = trunc(dst * (1 - cov) + c * cov), cov float32 */
static void blend_px(unsigned char *d, float cov, const double col[4])
{
    double inv = (double)(float)(1.0f - cov), cv = (double)cov;
    for (int k = 0; k < 4; k++) {
        double r = trunc(d[k] * inv + (double)(float)(col[k] * cv));
        d[k] = (unsigned char)(r < 0 ? 0 : r > 255 ? 255 : r);
    }
}

typedef struct { uint32_t key[4], val[4]; int n; } Remap;
static uint32_t remap_get(const Remap *r, uint32_t c) { for (int i = 0; i < r->n; i++) if (r->key[i] == c) return r->val[i]; return c; }

/* states 4-6: drop shadow, before the fill */
static void shadow(Ctx *c, const PathL *L, int mirror, const Remap *rm)
{
    if (!L->p[9] || L->n[9] < 16) return;
    uint32_t scol = rd32(L->p[9]);
    float sdx = rdf(L->p[9] + 4), sdy = rdf(L->p[9] + 8), blur = rdf(L->p[9] + 12);
    int x0 = c->box[0], y0 = c->box[1], x1 = c->box[2], y1 = c->box[3];
    for (int y = y0; y < y1 && x0 < x1; y++)
        for (int x = x0; x < x1; x++) {
            const unsigned char *a = c->eb + (long)(2 * y) * W2 + 2 * x;
            c->fb[(long)y * TW + x] = (a[0] | a[1] | a[W2] | a[W2 + 1]) ? 1.0f : 0.0f;
        }
    float sig = (float)TW * blur;
    int r3 = 3 * (int)sig;
    int win[4] = { clampi(x0 - r3, 0, TW - 1), clampi(y0 - r3, 0, TH - 1), clampi(x1 + r3, 0, TW - 1), clampi(y1 + r3, 0, TH - 1) };
    if (sig != 0) gauss(c->fb, (double)sig, win);
    double col[4]; col4(remap_get(rm, scol), col);
    int dx = (int)((float)TW * sdx), dy = (int)((float)TW * sdy);
    int rx0 = clampi(win[0] - dx, 0, TW - 1), rx1 = clampi(win[2] - dx, 0, TW - 1);
    int ry0 = clampi(win[1] - dy, 0, TH - 1), ry1 = clampi(win[3] - dy, 0, TH - 1);
    if (rx0 < rx1 && ry0 < ry1)
        for (int pass = 0; pass < (mirror ? 2 : 1); pass++)
            for (int y = ry0; y < ry1; y++)
                for (int x = rx0; x < rx1; x++) {
                    int sx = x + dx, sy = y + dy;
                    float cov = sx >= 0 && sy >= 0 && sx < TW && sy < TH ? c->fb[(long)sy * TW + sx] : 0.0f;
                    if (cov == 0.0f) continue;   /* exact no-op */
                    blend_px(c->tgt + ((long)y * TW + (pass ? TW - 1 - x : x)) * 4, cov, col);
                }
    fb_clear(c->fb, win[0], win[1], win[2], win[3]);
}

/* 0x7c5e50 (float order: LIVERY_RE_CB.md, unconfirmed) */
static void gradient(Ctx *c, const PathL *L, int mirror, const Remap *rm)
{
    if (!L->p[0xc] || L->n[0xc] < 40) return;
    const unsigned char *p = L->p[0xc];
    double g0 = rdf(p), g4 = rdf(p + 16), g5 = rdf(p + 20), g6 = rdf(p + 24), g7 = rdf(p + 28), g8 = rdf(p + 32), g9 = rdf(p + 36);
    uint32_t c0 = remap_get(rm, rd32(p + 8)), c1 = remap_get(rm, rd32(p + 12));
    int x0 = c->box[0], y0 = c->box[1], x1 = c->box[2], y1 = c->box[3];
    if (x0 >= x1 || y0 >= y1) return;
    double w = (double)(x1 - x0), h = (double)(y1 - y0);
    double ang = 360.0 - g0; int q;
    if (!(ang < 90)) {
        if (!(ang < 180)) {
            if (!(ang < 270)) { ang = 360.0 - ang; q = 3; }
            else { ang = ang - 180.0; q = 2; }
        } else { ang = 180.0 - ang; q = 1; }
    } else q = 0;
    double a = ang * 0.01745329238474369;
    double ca = bsin(a + 1.5707963705062866), sa = bsin(a), sx_, sy_, vx, vy, f;
    if (fabs(ca) >= 9.999999747378752e-05 && (w / ca) * sa <= h) {
        f = (h - (w / ca) * sa) * 0.5;
        const double T[4][4] = { { x0, y0 + f, w, h - 2 * f }, { x1, y0 + f, -w, h - 2 * f }, { x1, y1 - f, -w, 2 * f - h }, { x0, y1 - f, w, 2 * f - h } };
        sx_ = T[q][0]; sy_ = T[q][1]; vx = T[q][2]; vy = T[q][3];
    } else {
        f = (w - (ca * h) / sa) * 0.5;
        const double T[4][4] = { { x0 + f, y0, w - 2 * f, h }, { x1 - f, y0, 2 * f - w, h }, { x1 - f, y1, 2 * f - w, -h }, { x0 + f, y1, w - 2 * f, -h } };
        sx_ = T[q][0]; sy_ = T[q][1]; vx = T[q][2]; vy = T[q][3];
    }
    sx_ += w * g8; sy_ += h * g9;
    double ln = sqrt(vx * vx + vy * vy), ux = vx / ln, uy = vy / ln, l74 = 1.0 / ln;
    double k94 = 1.0 / (g5 - g4), k98 = 1.0 / (g7 - g6);
    double C0[4], C1[4]; col4(c0, C0); col4(c1, C1);
    for (int y = y0; y < y1; y++)
        for (int pass = 0; pass < (mirror ? 2 : 1); pass++)
            for (int x = x0; x < x1; x++) {
                int n = cover4(c->eb, x, y);
                if (!n) continue;   /* cov 0: exact no-op */
                double t = ((y - sy_) * uy + (x - sx_) * ux) * l74;
                double u = (t - g4) * k94, v = (t - g6) * k98;
                u = u < 0 ? 0 : u > 1 ? 1 : u; v = v < 0 ? 0 : v > 1 ? 1 : v;
                double cc[4];
                for (int k = 0; k < 3; k++) cc[k] = trunc(C1[k] * u + C0[k] * (1 - u));
                cc[3] = trunc(C1[3] * v + C0[3] * (1 - v));
                double cov = (double)(n * 64) * cc[3] * 1.5318628356908448e-05;
                unsigned char *d = c->tgt + ((long)y * TW + (pass ? TW - 1 - x : x)) * 4;
                for (int k = 0; k < 4; k++) {
                    double r = trunc(d[k] * (1 - cov) + cc[k] * cov);
                    d[k] = (unsigned char)(r < 0 ? 0 : r > 255 ? 255 : r);
                }
            }
}

/* 0x7b71a0: two-pass vector distance transform seeded by the outline (any of 4), sqrt -> fb */
static void dist_transform(Ctx *c, const int *win)
{
    int x0 = win[0], y0 = win[1], x1 = win[2], y1 = win[3];
    short *DX = c->dx, *DY = c->dy;
    for (int y = y0 - 1 < 0 ? 0 : y0 - 1; y <= y1 && y < TH; y++)
        for (int x = x0 - 1 < 0 ? 0 : x0 - 1; x <= x1 && x < TW; x++) {
            long i = (long)y * TW + x;
            DX[i] = TW & 0xffff; DY[i] = TH & 0xffff;
            if (y >= y0 && y < y1 && x >= x0 && x < x1) {
                const unsigned char *a = c->ob + (long)(2 * y) * W2 + 2 * x;
                if (a[0] | a[1] | a[W2] | a[W2 + 1]) DX[i] = DY[i] = 0;
            }
        }
#define D2(i) ((int)DX[i] * DX[i] + (int)DY[i] * DY[i])
    for (int y = y0; y < y1; y++) {
        long r = (long)y * TW;
        if (y > 0)
            for (int x = x0; x < x1; x++) {
                long u = r - TW + x; int ny = (short)(DY[u] + 1);
                if ((int)DX[u] * DX[u] + ny * ny < D2(r + x)) { DX[r + x] = DX[u]; DY[r + x] = (short)ny; }
            }
        for (int x = x0; x < x1; x++)
            if (x > 0) {
                int nx = (short)(DX[r + x - 1] + 1);
                if (nx * nx + (int)DY[r + x - 1] * DY[r + x - 1] < D2(r + x)) { DX[r + x] = (short)nx; DY[r + x] = DY[r + x - 1]; }
            }
        for (int x = x1 - 2; x >= x0; x--) {
            int nx = (short)(DX[r + x + 1] - 1);
            if (nx * nx + (int)DY[r + x + 1] * DY[r + x + 1] < D2(r + x)) { DX[r + x] = (short)nx; DY[r + x] = DY[r + x + 1]; }
        }
    }
    for (int y = y1 - 1; y >= y0; y--) {
        long r = (long)y * TW;
        for (int x = x1 - 1; x >= x0; x--) {
            if (y < TH - 1) {
                long b = r + TW + x; int Bx = DX[b], By = (short)(DY[b] - 1);
                if (Bx * Bx + By * By < D2(r + x)) { DX[r + x] = (short)Bx; DY[r + x] = (short)By; }
            }
            if (x < TW - 1) {
                int nx = (short)(DX[r + x + 1] - 1);
                if (nx * nx + (int)DY[r + x + 1] * DY[r + x + 1] < D2(r + x)) { DX[r + x] = (short)nx; DY[r + x] = DY[r + x + 1]; }
            }
        }
        for (int x = x0 + 1; x < x1; x++) {
            int nx = (short)(DX[r + x - 1] + 1);
            if (nx * nx + (int)DY[r + x - 1] * DY[r + x - 1] < D2(r + x)) { DX[r + x] = (short)nx; DY[r + x] = DY[r + x - 1]; }
        }
    }
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            long i = (long)y * TW + x;
            c->fb[i] = (float)sqrt((double)(float)D2(i));
        }
#undef D2
}

/* 0x7b5100: only texels whose 4 subsamples are all inside */
static void glow(Ctx *c, int dx, int dy, float d1, float d2, int inside, uint32_t col, int mirror)
{
    int x0 = c->box[0], y0 = c->box[1], x1 = c->box[2], y1 = c->box[3];
    if (x0 >= x1 || y0 >= y1) return;
    float aa = (float)(col >> 24) * 0.003921568859368563f;
    float sp = d1 - d2;
    float k = fabsf(sp) < 9.999999747378752e-05f ? 999999995904.0f : 1.0f / (sp * sp);
    double cl[4]; col4(col, cl);
    for (int pass = 0; pass < (mirror ? 2 : 1); pass++)
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++) {
                if (cover4(c->eb, x, y) != 4) continue;
                int sx = x + dx, sy = y + dy;
                float d = sx >= 0 && sy >= 0 && sx < TW && sy < TH ? c->fb[(long)sy * TW + sx] : 0.0f;
                float v = d - d1;
                float val = (fabsf(v) * v + sp * v) * k;
                val = val <= 0 ? 0.0f : val < 1.0f ? val : 1.0f;
                if (inside) val = 1.0f - val;
                float cov = val * aa;
                if (cov == 0.0f) continue;
                blend_px(c->tgt + ((long)y * TW + (pass ? TW - 1 - x : x)) * 4, cov, cl);
            }
}

/* 0x7b64d0 disc + 0x7b41d0 dilate & AND + 0x7b4b50 blit */
static void stroke(Ctx *c, const PathL *L, int mirror, const Remap *rm)
{
    if (!L->p[8] || L->n[8] < 8) return;
    uint32_t scol = rd32(L->p[8]);
    float r = ((float)TW * rdf(L->p[8] + 4)) * 4.0f;
    int n = (int)r + 1, nd = (int)r;
    int rect[4] = { clampi(c->bb[0] - n, 0, W2 - 1), clampi(c->bb[1] - n, 0, H2 - 1), clampi(c->bb[2] + n, 0, W2 - 1), clampi(c->bb[3] + n, 0, H2 - 1) };
    int *off = nd > 0 && nd < 4096 ? (int *)malloc(sizeof(int) * 2 * (size_t)nd * (size_t)nd) : NULL;
    int no = 0;
    if (off) {
        float r2 = (r * r) * 0.25f, o = (1.0f - r) * 0.5f;
        for (int j = 0; j < nd; j++) {
            float Y = (float)j + o;
            for (int i = 0; i < nd; i++) {
                float X = (float)i + o;
                if (X * X + Y * Y <= r2) { off[no * 2] = (int)ceilf(Y); off[no * 2 + 1] = (int)ceilf(X); no++; }
            }
        }
    }
    for (int y = rect[1]; y < rect[3]; y++)
        for (int x = rect[0]; x < rect[2]; x++) {
            if (!c->ob[(long)y * W2 + x]) continue;
            for (int k = 0; k < no; k++) {
                int yy = y + off[k * 2 + 1], xx = x + off[k * 2];   /* (ox, oy) = (ceil Y, ceil X) */
                if (yy >= 0 && yy < H2 && xx < W2) {
                    if (xx < 0) xx = 0;
                    c->sb[(long)yy * W2 + xx] = 1; r_add(&c->sbr, xx, yy);
                }
            }
        }
    free(off);
    if (c->sbr.x0 <= c->sbr.x1)
        for (int y = c->sbr.y0; y <= c->sbr.y1; y++)
            for (int x = c->sbr.x0; x <= c->sbr.x1; x++) c->sb[(long)y * W2 + x] &= c->eb[(long)y * W2 + x];
    int tb[4] = { clampi(c->box[0] - n, 0, TW - 1), clampi(c->box[1] - n, 0, TH - 1), clampi(c->box[2] + n, 0, TW - 1), clampi(c->box[3] + n, 0, TH - 1) };
    blit_aa(c, c->sb, tb, remap_get(rm, scol), mirror);
    plane_clear(c->sb, &c->sbr);
}

/* states 8-14 */
static void post_fill(Ctx *c, const PathL *L, int mirror, const Remap *rm)
{
    int x0 = c->box[0], y0 = c->box[1], x1 = c->box[2], y1 = c->box[3];
    if (L->p[0xc]) gradient(c, L, mirror, rm);
    int ga = L->p[0xa] && L->n[0xa] >= 16, gb = L->p[0xb] && L->n[0xb] >= 20;
    if (ga || gb) {
        int win[4] = { clampi(x0 - 9, 0, TW - 1), clampi(y0 - 9, 0, TH - 1), clampi(x1 + 9, 0, TW - 1), clampi(y1 + 9, 0, TH - 1) };
        dist_transform(c, win);
        gauss(c->fb, 3.0, win);
        const float Wf = (float)TW;
        if (ga) {
            const unsigned char *g = L->p[0xa];
            float p2 = rdf(g + 8), p3 = rdf(g + 12);
            glow(c, 0, 0, Wf * p2, (Wf * p2) * p3, g[4] != 0, remap_get(rm, rd32(g)), mirror);
        }
        if (gb) {
            const unsigned char *g = L->p[0xb];
            float g1 = rdf(g + 4), g2 = rdf(g + 8), g3 = rdf(g + 12), g4 = rdf(g + 16);
            glow(c, (int)(Wf * g1), (int)(Wf * g2), Wf * g3, (Wf * g3) * g4, 1, remap_get(rm, rd32(g)), mirror);
        }
        fb_clear(c->fb, win[0], win[1], win[2], win[3]);
    }
    if (L->p[8]) stroke(c, L, mirror, rm);
}

/* one vinyl, all its path layers (draw_vinyl) */
static void draw_vinyl(Ctx *c, const Vin *v, int mirror, const Remap *rm)
{
    for (int i = 0; i < v->nl; i++) {
        const PathL *L = &v->L[i];
        r_empty(&c->ebr); r_empty(&c->obr);
        scan(c, L);
        shadow(c, L, mirror, rm);
        if (L->p[7] && L->n[7] >= 4) {
            uint32_t col = remap_get(rm, rd32(L->p[7]));
            if (L->p[8]) blit_hard(c, c->box, col, mirror);
            else blit_aa(c, c->eb, c->box, col, mirror);
        }
        post_fill(c, L, mirror, rm);
        plane_clear(c->eb, &c->ebr); plane_clear(c->ob, &c->obr);
        c->npath++;
    }
}

/* ------------------------------------------------------------ layer matrix (livery.py) */
static void decode_xf(const unsigned char *b, float o[6])   /* 0x7b0de0 */
{
    const float ROT_K = (float)(2 * 3.141592653589793 / 256);
    short tx = (short)rd16(b), ty = (short)rd16(b + 2);
    float sx = (float)((b[6] + 16) & 255) * 0.0625f, sy = (float)((b[7] + 16) & 255) * 0.0625f;
    float a = (float)b[4] * ROT_K, a2 = a - (float)b[5] * ROT_K;
    o[0] = (float)bsin(a2 + 1.5708f) * sx;
    o[1] = (float)bsin(a2) * sy;
    o[2] = ((float)bsin(a) * sx) * -1.0f;
    o[3] = (float)bsin(a + 1.5708f) * sy;
    o[4] = (float)tx * 0.001953125f;
    o[5] = (float)ty * 0.001953125f;
}
static void compose(const float *L, const float *C, float cx, float cy, float *M)   /* 0x7ae420 + pivot */
{
    M[0] = L[0] * C[0] + C[1] * L[2];
    M[1] = L[1] * C[0] + L[3] * C[1];
    M[2] = L[0] * C[2] + L[2] * C[3];
    M[3] = L[1] * C[2] + L[3] * C[3];
    float m4 = (L[0] * C[4] + L[2] * C[5]) + L[4], m5 = (L[1] * C[4] + L[3] * C[5]) + L[5];
    float p90 = (cx * L[0] + cy * L[2]) + L[4], p8c = (cx * L[1] + cy * L[3]) + L[5];
    M[4] = L[4] + ((m4 + cx) - p90);
    M[5] = ((m5 + cy) - p8c) + L[5];
}
static void hsv(float r, float g, float b, float *h, float *s, float *v)   /* 0x46e440 */
{
    float mx = r, mn = r;
    if (g > mx) mx = g; if (b > mx) mx = b;
    if (g < mn) mn = g; if (b < mn) mn = b;
    float d = mx - mn;
    *s = mx > 0 ? d / mx : 0.0f; *v = mx;
    const float sixth = (float)(1 / 6.0);
    if (!(d > 0)) { *h = 0.0f; return; }
    if (mx == r) { float t = ((g - b) / d) * sixth; *h = t < 0 ? t + 1.0f : t; }
    else if (mx == g) *h = (((b - r) / d) + 2.0f) * sixth;
    else *h = (((r - g) / d) + 4.0f) * sixth;
}
static void rgb_of(float h, float s, float v, float o[3])   /* 0x46e580 (i == 6: 0) */
{
    float x = h * 6.0f; int i = (int)x; float f = x - (float)i;
    float p = (1.0f - s) * v, q = (1.0f - s * f) * v, t = (1.0f - (1.0f - f) * s) * v;
    float r = 0, g = 0, b = 0;
    switch (i) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    case 5: r = v; g = p; b = q; break;
    }
    o[0] = r; o[1] = g; o[2] = b;
}
static void colour_remap(const CbVinyl *vp, const LiveryCbLayer *Ly, Remap *rm)   /* 0x7d09d0 */
{
    rm->n = 0;
    if (!vp) return;
    const float k255 = 0.003921568859368563f;
    for (int n = 0; n < 4; n++) {
        uint32_t key = vp->colorid[n];
        unsigned char sw[3];
        if (!key || !Ly->swatch[n] || !cbdb_swatch(Ly->swatch[n], sw)) continue;
        float h, s0, v0, o[3];
        hsv((float)sw[0] * k255, (float)sw[1] * k255, (float)sw[2] * k255, &h, &s0, &v0);
        rgb_of(h, (float)Ly->sat[n] * k255, (float)Ly->val[n] * k255, o);
        uint32_t val = 0xff000000u;
        for (int c = 0; c < 3; c++) val |= (uint32_t)((int)(o[c] * 255.0f) & 255) << (8 * c);
        int i = 0;
        while (i < rm->n && rm->key[i] != key) i++;
        if (i == rm->n) rm->n++;
        rm->key[i] = key; rm->val[i] = val;
    }
}

/* ------------------------------------------------------------ PRECOMPVINYLS */
/* the preset's texture, its slot alone: the pack's header chunk (the slot table) plus that
   slot's bytes, decoded by nfsu2.h's car texture loader (Carbon 0x55441122 block chain). Only a
   texture with coverage (DXT5 alpha) is used. 1 = tgt filled. */
static int precomp_load(uint32_t key, unsigned char *tgt)
{
    FILE *f = fopen(CB_PRECOMP, "rb");
    if (!f) { printf("livery: carbon: no %s: presets are drawn from their layers\n", CB_PRECOMP); return 0; }
    unsigned char h[16]; int ok = 0;
    long hend = 0;
    /* 0xb3300000 { [id-0 padding,] 0xb3310000 header { ..., 0x33310003 slots }, ... } */
    if (fread(h, 1, 8, f) == 8 && rd32(h) == 0xb3300000u) {
        long o = 8, end = 8 + (long)rd32(h + 4);
        for (int k = 0; k < 8 && o + 8 <= end && fseek(f, o, SEEK_SET) == 0 && fread(h, 1, 8, f) == 8; k++) {
            if (rd32(h) == 0xb3310000u) { hend = o + 8 + (long)rd32(h + 4); break; }
            o += 8 + (long)rd32(h + 4);
        }
    }
    unsigned char *buf = hend > 16 && hend < 0x100000 ? (unsigned char *)malloc((size_t)hend) : NULL;
    if (buf && fseek(f, 0, SEEK_SET) == 0 && fread(buf, 1, (size_t)hend, f) == (size_t)hend) {
        uint32_t sz; const unsigned char *p = n2_tpk_slots(buf, hend, &sz);
        for (uint32_t i = 0; p && i + 0x18 <= sz; i += 0x18) {
            if (rd32(p + i) != key) continue;
            long off = (long)rd32(p + i + 4), enc = (long)rd32(p + i + 8);
            unsigned char *b2 = enc > 0 && enc < 0x400000 ? (unsigned char *)realloc(buf, (size_t)(hend + enc + 16)) : NULL;
            if (!b2) break;
            buf = b2;
            if (fseek(f, off, SEEK_SET) || fread(buf + hend, 1, (size_t)enc, f) != (size_t)enc) break;
            memset(buf + hend + enc, 0, 16);
            uint32_t sz2; unsigned char *p2 = (unsigned char *)n2_tpk_slots(buf, hend, &sz2);
            if (!p2) break;
            unsigned char *e = p2 + i;   /* the slot points at the bytes just read */
            e[4] = (unsigned char)hend; e[5] = (unsigned char)(hend >> 8); e[6] = (unsigned char)(hend >> 16); e[7] = (unsigned char)(hend >> 24);
            N2Tex t; memset(&t, 0, sizeof t);
            if (n2_load_car_tex_by_key(buf, hend + enc, key, &t)) {
                if (t.w == TW && t.h == TH && t.rgb && t.alpha && t.dxtfmt == 5) {
                    for (long q = 0; q < (long)TW * TH; q++) {
                        tgt[q * 4] = t.rgb[q * 3]; tgt[q * 4 + 1] = t.rgb[q * 3 + 1]; tgt[q * 4 + 2] = t.rgb[q * 3 + 2];
                        tgt[q * 4 + 3] = t.alpha[q];
                    }
                    ok = 1;
                } else ok = -1;   /* DXT1: colour over white, no coverage */
            }
            if (ok != 1) printf("livery: carbon: precomp %08x: %s (%dx%d fmt %d): drawn from its layers\n", (unsigned)key,
                                ok ? "no coverage" : "not decoded", t.w, t.h, t.dxtfmt);
            free(t.rgb); free(t.alpha); free(t.dxt);
            break;
        }
    }
    free(buf); fclose(f);
    return ok;
}

/* ------------------------------------------------------------ the bake */
/* 0x7b0b00 over the customisation struct's layers (+0x484, 0xb dwords: vinyl, 4 x {swatch,
   S | V << 8}, xf[8]) and the mirror mask (+0x7f4) */
uint32_t livery_cb_key(const LiverySpec *s)
{
    uint32_t k = 0xffffffffu;
    int n = s->cb_n < 0 ? 0 : s->cb_n > LIVERY_CB_LAYERS ? LIVERY_CB_LAYERS : s->cb_n;
    for (int i = 0; i < n; i++) {
        const LiveryCbLayer *L = &s->cb[i];
        uint32_t dw[11];
        dw[0] = L->vinyl;
        for (int c = 0; c < 4; c++) { dw[1 + c * 2] = L->swatch[c]; dw[2 + c * 2] = L->sat[c] | (uint32_t)L->val[c] << 8; }
        dw[9] = rd32(L->xf); dw[10] = rd32(L->xf + 4);
        for (int d = 0; d < 11; d++) k += (dw[d] >> i) + dw[d];
    }
    return (((1u << n) - 1u) & s->cb_mirror) + k;
}

/* the whole livery into tgt (TW x TH x 4, R G B A); returns how many layers were drawn
   (-1: nothing to draw; tgt then stays clear). */
int livery_cb_render(const char *src, const LiverySpec *spec, unsigned char *tgt, unsigned *npath_out)
{
    for (long q = 0; q < (long)TW * TH; q++) { tgt[q * 4] = tgt[q * 4 + 1] = tgt[q * 4 + 2] = 255; tgt[q * 4 + 3] = 0; }
    if (npath_out) *npath_out = 0;
    if (spec->precomp && !livery_cb_force_raster && precomp_load(spec->precomp, tgt) == 1) return LIVERY_CB_LAYERS + 1;
    LiverySpec one;
    if (!spec->cb_n && spec->vinyl) {   /* a single "vinyl" (livery.txt vinyl line): identity layer */
        one = *spec; memset(one.cb, 0, sizeof one.cb);
        one.cb_n = 1; one.cb[0].vinyl = spec->vinyl; spec = &one;
    }
    if (spec->cb_n <= 0) return -1;
    if (!vindex()) return 0;
    Ctx c; memset(&c, 0, sizeof c);
    c.tgt = tgt;
    long np = (long)W2 * H2;
    c.eb = (unsigned char *)calloc((size_t)np, 1); c.ob = (unsigned char *)calloc((size_t)np, 1); c.sb = (unsigned char *)calloc((size_t)np, 1);
    c.fb = (float *)calloc((size_t)TW * TH, sizeof(float));
    c.dx = (short *)malloc(sizeof(short) * (size_t)TW * TH); c.dy = (short *)malloc(sizeof(short) * (size_t)TW * TH);
    FILE *f = fopen(CB_VINYLS, "rb");
    int drawn = 0;
    if (c.eb && c.ob && c.sb && c.fb && c.dx && c.dy && f) {
        r_empty(&c.ebr); r_empty(&c.obr); r_empty(&c.sbr);
        for (int li = 0; li < spec->cb_n && li < LIVERY_CB_LAYERS; li++) {
            const LiveryCbLayer *Ly = &spec->cb[li];
            if (!Ly->vinyl) continue;
            uint32_t vh = cbdb_resolve(Ly->vinyl, src);
            Vin v;
            if (!vin_load(f, vh, &v)) { printf("livery: carbon: %s: layer %d: vinyl %08x not in VINYLS.BIN (skipped)\n", src, li, (unsigned)vh); continue; }
            float C[6], Lm[6];
            if (!cbdb_catalogue(src, vh, C)) { vin_free(&v); continue; }   /* the exe draws nothing either */
            decode_xf(Ly->xf, Lm);
            const CbVinyl *vp = cbdb_vinyl(vh);
            int cat = vp ? (int)(vp->upg & 0x1f) : -1;
            if (cat == 12 || cat == 13) { Lm[0] = Lm[0] * 1.2f; Lm[1] = Lm[1] * 0.8f; Lm[2] = Lm[2] * 1.2f; Lm[3] = Lm[3] * 0.8f; }
            Remap rm; colour_remap(vp, Ly, &rm);
            compose(Lm, C, v.px, v.py, c.m);
            draw_vinyl(&c, &v, (int)(spec->cb_mirror >> li & 1), &rm);
            vin_free(&v);
            drawn++;
        }
    }
    if (f) fclose(f);
    free(c.eb); free(c.ob); free(c.sb); free(c.fb); free(c.dx); free(c.dy);
    if (npath_out) *npath_out = c.npath;
    return drawn;
}

/* the last bake, by car, the exe's layer key and the preset texture (state 1 drawn, 2 nothing) */
static struct { int state, paint; uint32_t car, key, precomp; unsigned char *tgt; } g_cache;

int livery_cb_available(const char *src) { (void)src; return cbdb_load(); }

int livery_cb_base_colour(const LiverySpec *spec, unsigned char rgba[4])
{
    unsigned char rgb[3];
    if (!spec->paint || !cbdb_swatch(spec->paint, rgb)) return 0;
    rgba[0] = rgb[0]; rgba[1] = rgb[1]; rgba[2] = rgb[2]; rgba[3] = 0x80;
    return 1;
}

static int cache_hit(uint32_t car, uint32_t key, const LiverySpec *s)
{
    return g_cache.state && g_cache.car == car && g_cache.key == key && g_cache.precomp == s->precomp &&
           g_cache.paint == (s->paint != 0);
}
/* takes tgt (freed when there is nothing to draw) */
static void cache_put(const char *src, const LiverySpec *spec, uint32_t key, unsigned char *tgt, int drawn,
                      unsigned npath, unsigned ms, const char *where)
{
    free(g_cache.tgt);
    int none = drawn == 0 || (drawn < 0 && !spec->paint);
    if (none) { free(tgt); tgt = NULL; }
    g_cache.state = none ? 2 : 1; g_cache.tgt = tgt;
    g_cache.car = cbdb_hash(src); g_cache.key = key; g_cache.precomp = spec->precomp; g_cache.paint = spec->paint != 0;
    if (none) printf("livery: carbon: %s: %s: nothing to draw (looks as before)\n", src, spec->preset);
    else if (drawn > LIVERY_CB_LAYERS) printf("livery: carbon: %s: %s: precomp texture %08x in %u ms %s\n", src, spec->preset, (unsigned)spec->precomp, ms, where);
    else if (drawn < 0) printf("livery: carbon: %s: %s: paint only\n", src, spec->preset);
    else printf("livery: carbon: %s: %s: %d layer%s, %u path layers rasterised in %u ms %s (key %08x)\n", src, spec->preset,
                drawn, drawn == 1 ? "" : "s", npath, ms, where, (unsigned)key);
}

#ifndef CB_NO_THREAD
#include <SDL.h>
/* one bake at a time on a worker: livery_cb_pending starts it, the next call after it is done
   moves its result into the cache (the tables and the VINYLS.BIN index are read on the main
   thread first; the worker only reads them) */
static struct { SDL_Thread *th; SDL_atomic_t done; char src[32]; LiverySpec spec; uint32_t key;
                unsigned char *tgt; int drawn; unsigned npath, ms; } g_job;
static int job_run(void *u)
{
    (void)u;
    unsigned t0 = livery_now();
    g_job.drawn = livery_cb_render(g_job.src, &g_job.spec, g_job.tgt, &g_job.npath);
    g_job.ms = livery_now() - t0;
    SDL_AtomicSet(&g_job.done, 1);
    return 0;
}
static void job_collect(void)
{
    if (!g_job.th || !SDL_AtomicGet(&g_job.done)) return;
    SDL_WaitThread(g_job.th, NULL); g_job.th = NULL;
    cache_put(g_job.src, &g_job.spec, g_job.key, g_job.tgt, g_job.drawn, g_job.npath, g_job.ms, "on the worker");
    g_job.tgt = NULL;
}
#endif

int livery_cb_pending(const char *src, const LiverySpec *spec)
{
#ifdef CB_NO_THREAD
    (void)src; (void)spec;
    return 0;
#else
    if (!cbdb_load()) return 0;
    uint32_t key = livery_cb_key(spec);
    job_collect();
    if (cache_hit(cbdb_hash(src), key, spec)) return 0;
    if (g_job.th) return 1;                 /* busy: this spec starts once that one is in */
    if (spec->cb_n > 0 || spec->vinyl) vindex();
    g_job.tgt = (unsigned char *)malloc((size_t)TW * TH * 4);
    if (!g_job.tgt) return 0;
    snprintf(g_job.src, sizeof g_job.src, "%s", src);
    g_job.spec = *spec; g_job.key = key; g_job.drawn = 0; g_job.npath = 0;
    SDL_AtomicSet(&g_job.done, 0);
    g_job.th = SDL_CreateThread(job_run, "livery_cb", NULL);
    if (!g_job.th) { free(g_job.tgt); g_job.tgt = NULL; return 0; }   /* livery_cb_build bakes in place */
    return 1;
#endif
}

int livery_cb_build(const char *src, const LiverySpec *spec, unsigned char *rgba, unsigned char *cover)
{
    if (!cbdb_load()) return 0;
    uint32_t key = livery_cb_key(spec);
    const long N = (long)TW * TH;
#ifndef CB_NO_THREAD
    if (g_job.th) {   /* one render at a time: a bake still on the worker lands first */
        SDL_WaitThread(g_job.th, NULL); g_job.th = NULL;
        cache_put(g_job.src, &g_job.spec, g_job.key, g_job.tgt, g_job.drawn, g_job.npath, g_job.ms, "on the worker");
        g_job.tgt = NULL;
    }
#endif
    if (!cache_hit(cbdb_hash(src), key, spec)) {
        unsigned char *tgt = (unsigned char *)malloc((size_t)N * 4);
        if (!tgt) return 0;
        unsigned t0 = livery_now(), npath = 0;
        int drawn = livery_cb_render(src, spec, tgt, &npath);
        cache_put(src, spec, key, tgt, drawn, npath, livery_now() - t0, "in place");
    }
    if (g_cache.state != 1) return 0;
    memcpy(rgba, g_cache.tgt, (size_t)N * 4);
    if (cover) for (long q = 0; q < N; q++) cover[q] = rgba[q * 4 + 3];
    return 1;
}
