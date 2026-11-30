/* livery_mw.c -- Most Wanted add-on car liveries: the vinyl art from the car's own
   CARS/<CAR>/VINYLS.BIN and the skin composite (livery.h; E:/re-tools/out/LIVERY_RE_MW.md
   sections 1-2; bit-exact reference E:/re-tools/livery/mw/composite.py).

   VINYLS.BIN is one TPK (0xB3300000): header 0xB3310000 with 0x33310003 compressed slots
   {u32 hash, u32 file offset, u32 packed, u32 unpacked, u32 flags, 0}. A slot is HUFF (EAC
   Huffman behind a 16-byte wrapper) or JDLZ; unpacked it is image | palette | 0x9C tail, the
   tail's TextureInfo: +0x24 hash, +0x38 ImageSize, +0x3C PaletteSize, +0x44/+0x46 w/h,
   +0x4A comp. Every vinyl is 512x512 P8 with 256 B,G,R,A palette entries (PC expands it to
   A8R8G8B8 at load, TextureInfoPlatInterface::Init 0x6ddd90, a pure palette lookup: done here
   per palette entry instead). Only the two slots a livery needs are read and unpacked.

   The composite (CompositeSkin 0x749520 -> CompositeSkin32 0x73b010 -> GetBlendColour
   0x73ae60), one layer (VINYL_LAYER0):
     dest = base paint (R, G, B, gloss) everywhere;
     m = the mask texel's green; src = the vinyl texel;
     REMAP and m: src = Blend(colours 0..3, weights R/255, G/255, B/255, 0 of src, alpha max);
     m >= 0x80: dest = src; 0 < m < 0x80: dest = Blend(src, dest; m/128, 1 - m/128, alpha sum);
     then DUMMY_SKIN's swatch texels (0xBF0000FF, 0xBF00FF00, 0xBFFF0000, 0xBFFF00FF in the
     CARS/TEXTURES.BIN template) = the base colour.
   Blend: per weight w > 1/255 (f32 0x3b808081): channel += trunc(byte * w) (x87 _ftol), clamp
   255. The mask weights are k/128, exact in integers; the remap weights are f32 products,
   taken per palette entry exactly as the x87 does them (single vs extended precision gives the
   same terms, LIVERY_RE_MW.md). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "livery.h"

#define MW_ROOT "ux0:data/NFSU2/expansion/mw"

int livery_mwdb_paint(uint32_t hash, uint32_t *packed);
int livery_mwdb_colour(uint32_t hash, uint32_t *packed);
int livery_mwdb_vinyl(uint32_t hash, const char **tex, int *numcolours, int *remap);

static uint32_t rd32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t bhash_from(const char *s, uint32_t h) { for (; *s; s++) h = h * 33u + (unsigned char)*s; return h; }

/* ------------------------------------------------------------ HUFF / JDLZ */
/* EA "HUFF" (EAC canonical Huffman 30FB..35FB), as nfsu2.h n2_huff / huff.py, decoded through
   a 16-bit lookup table (n2_huff walks the code bit by bit: ~8x slower on a 512^2 slot). The
   input carries 8 zero bytes past its end (the reads may run over, as huff.py's). */
typedef struct { const unsigned char *b; unsigned long pos; } Bits;
static uint32_t bits_get(Bits *s, int n)
{
    if (!n) return 0;
    const unsigned char *q = s->b + (s->pos >> 3);
    uint64_t v = (uint64_t)q[0] << 32 | (uint64_t)q[1] << 24 | (uint64_t)q[2] << 16 | (uint64_t)q[3] << 8 | q[4];
    v = (v >> (40 - (int)(s->pos & 7) - n)) & ((1ull << n) - 1);
    s->pos += (unsigned long)n;
    return (uint32_t)v;
}
static uint32_t bits_peek16(const Bits *s)
{
    const unsigned char *q = s->b + (s->pos >> 3);
    uint32_t v = (uint32_t)q[0] << 16 | (uint32_t)q[1] << 8 | q[2];
    return (v >> (8 - (int)(s->pos & 7))) & 0xffffu;
}
static uint32_t huff_varlen(Bits *s)
{
    int num = 2;
    while (bits_get(s, 1) == 0 && num < 24) num++;
    return bits_get(s, num) + (1u << num) - 4;
}
/* src: the EAC stream (after the 16-byte wrapper), slen bytes + 8 zero pad. 0 = failed. */
static long huff_decode(const unsigned char *src, long slen, unsigned char *out, long cap)
{
    Bits s = { src, 0 };
    unsigned long nbits = (unsigned long)slen * 8;
    uint32_t method = bits_get(&s, 16);
    if ((method & 0xF0FF) != 0x30FB) return 0;
    if (method & 0x100) bits_get(&s, 24);
    long dsize = (long)bits_get(&s, 24);
    if (dsize <= 0 || dsize > cap) return 0;
    int esc = (int)bits_get(&s, 8);
    int numcodes[17] = { 0 }, width = 0, total = 0;
    uint32_t code = 0;
    while (width < 16 && (code << (16 - width)) < 0x10000u) {
        uint32_t n = huff_varlen(&s);
        if (n > 256) return 0;
        width++; numcodes[width] = (int)n; total += (int)n;
        code = code * 2 + n;
    }
    if (total < 1 || total > 256) return 0;
    unsigned char vals[256], defined[256];
    memset(defined, 0, sizeof defined);
    int dat = 0xFF;
    for (int i = 0; i < total; i++) {
        long n = (long)huff_varlen(&s) + 1;
        if (n > 256) return 0;
        while (n > 0) { dat = (dat + 1) & 0xFF; if (!defined[dat]) n--; }
        defined[dat] = 1; vals[i] = (unsigned char)dat;
    }
    uint16_t *lut = (uint16_t *)calloc(65536, sizeof *lut);   /* len << 8 | symbol; 0 = no code */
    if (!lut) return 0;
    uint32_t c = 0; int idx = 0;
    for (int w = 1; w <= width; w++) {
        for (int k = 0; k < numcodes[w]; k++) {
            uint32_t lo = (c + (uint32_t)k) << (16 - w), hi = (c + (uint32_t)k + 1) << (16 - w);
            if (hi > 65536u) hi = 65536u;
            uint16_t e = (uint16_t)(w << 8 | vals[idx + k]);
            for (uint32_t x = lo; x < hi; x++) lut[x] = e;
        }
        idx += numcodes[w];
        c = (c + (uint32_t)numcodes[w]) << 1;
    }
    long op = 0;
    while (op < dsize && s.pos < nbits) {
        uint16_t e = lut[bits_peek16(&s)];
        if (!e) { free(lut); return 0; }               /* corrupt stream */
        s.pos += e >> 8;
        int sym = e & 0xff;
        if (sym != esc) { out[op++] = (unsigned char)sym; continue; }
        uint32_t n = huff_varlen(&s);
        if (n == 0) {
            if (bits_get(&s, 1) == 1) break;            /* end of stream */
            out[op++] = (unsigned char)bits_get(&s, 8);
        } else {
            unsigned char prev = op ? out[op - 1] : 0;
            while (n-- > 0 && op < dsize) out[op++] = prev;
        }
    }
    free(lut);
    if (op != dsize) return 0;
    if ((method & 0xFEFF) == 0x32FB) {
        unsigned char x = 0;
        for (long i = 0; i < dsize; i++) { x = (unsigned char)(x + out[i]); out[i] = x; }
    } else if ((method & 0xFEFF) == 0x34FB) {
        unsigned char x = 0, y = 0;
        for (long i = 0; i < dsize; i++) { x = (unsigned char)(x + out[i]); y = (unsigned char)(y + x); out[i] = y; }
    }
    return op;
}
/* EA JDLZ, as nfsu2.h n2_jdlz / huff.py jdlz */
static long jdlz_decode(const unsigned char *s, long slen, unsigned char *out, long cap)
{
    if (slen < 16 || memcmp(s, "JDLZ", 4)) return 0;
    long usize = (long)rd32(s + 8);
    if (usize > cap) return 0;
    long op = 0, ip = 16; int f1 = 1, f2 = 1;
    while (ip < slen && op < usize) {
        if (f1 == 1) f1 = s[ip++] | 0x100;
        if (f2 == 1) { if (ip >= slen) break; f2 = s[ip++] | 0x100; }
        if (f1 & 1) {
            long len, dist;
            if (ip + 2 > slen) break;
            if (f2 & 1) { len = (s[ip + 1] | ((s[ip] & 0xF0) << 4)) + 3; dist = (s[ip] & 0x0F) + 1; }
            else        { dist = (s[ip + 1] | ((s[ip] & 0xE0) << 3)) + 17; len = (s[ip] & 0x1F) + 3; }
            ip += 2;
            if (dist > op) break;
            for (long k = 0; k < len && op < usize; k++) { out[op] = out[op - dist]; op++; }
            f2 >>= 1;
        } else { if (ip >= slen) break; out[op++] = s[ip++]; }
        f1 >>= 1;
    }
    return op;
}

/* ------------------------------------------------------------ VINYLS.BIN */
typedef struct { FILE *f; unsigned char *slots; uint32_t nslot; } Pack;   /* nslot: bytes */

/* the first TPK's header chunk; 0 = not a compressed-slot TPK */
static int pack_open(const char *path, Pack *p)
{
    memset(p, 0, sizeof *p);
    p->f = fopen(path, "rb");
    if (!p->f) return 0;
    unsigned char h[8];
    long o = 0, tpk = -1, tend = 0;
    while (fseek(p->f, o, SEEK_SET) == 0 && fread(h, 1, 8, p->f) == 8) {
        if (rd32(h) == 0xB3300000u) { tpk = o + 8; tend = tpk + (long)rd32(h + 4); break; }
        o += 8 + (long)rd32(h + 4);
    }
    for (o = tpk; tpk >= 0 && o + 8 <= tend && fseek(p->f, o, SEEK_SET) == 0 && fread(h, 1, 8, p->f) == 8; ) {
        uint32_t id = rd32(h), sz = rd32(h + 4);
        if (id == 0xB3310000u) {
            if (sz > (8u << 20)) break;
            unsigned char *hd = (unsigned char *)malloc(sz ? sz : 1);
            if (!hd || fread(hd, 1, sz, p->f) != sz) { free(hd); break; }
            for (uint32_t q = 0; q + 8 <= sz; ) {
                uint32_t ci = rd32(hd + q), cs = rd32(hd + q + 4);
                if (q + 8 + cs > sz) break;
                if (ci == 0x33310003u) {
                    p->slots = (unsigned char *)malloc(cs ? cs : 1);
                    if (p->slots) { memcpy(p->slots, hd + q + 8, cs); p->nslot = cs; }
                    break;
                }
                q += 8 + cs;
            }
            free(hd);
            break;
        }
        o += 8 + (long)sz;
    }
    if (!p->slots) { fclose(p->f); p->f = NULL; return 0; }
    return 1;
}
static void pack_close(Pack *p) { if (p->f) fclose(p->f); free(p->slots); memset(p, 0, sizeof *p); }
static int pack_has(const Pack *p, uint32_t key)
{
    for (uint32_t i = 0; i + 0x18 <= p->nslot; i += 0x18) if (rd32(p->slots + i) == key) return 1;
    return 0;
}

/* one slot unpacked (malloc'd, *dec bytes: image | palette | 0x9C tail); NULL = not there / bad */
static unsigned char *slot_read(Pack *p, uint32_t key, long *dec_out)
{
    for (uint32_t i = 0; i + 0x18 <= p->nslot; i += 0x18) {
        const unsigned char *s = p->slots + i;
        if (rd32(s) != key) continue;
        long off = (long)rd32(s + 4), enc = (long)rd32(s + 8), dec = (long)rd32(s + 12);
        if (enc < 20 || dec <= 0x9C || dec > (8L << 20) || enc > (8L << 20)) return NULL;
        unsigned char *src = (unsigned char *)calloc((size_t)enc + 8, 1), *raw = (unsigned char *)malloc((size_t)dec);
        long got = 0;
        if (src && raw && fseek(p->f, off, SEEK_SET) == 0 && (long)fread(src, 1, (size_t)enc, p->f) == enc) {
            if (!memcmp(src, "HUFF", 4)) got = huff_decode(src + 16, enc - 16, raw, dec);
            else if (!memcmp(src, "JDLZ", 4)) got = jdlz_decode(src, enc, raw, dec);
        }
        free(src);
        if (got != dec || rd32(raw + dec - 0x9C + 0x24) != key) { free(raw); return NULL; }
        *dec_out = dec;
        return raw;
    }
    return NULL;
}

/* one P8 slot: idx (w*h; the unpacked payload, the indices lead it) + palette */
typedef struct { int w, h; unsigned char *raw; const unsigned char *idx; unsigned char pal[256][4]; } P8;
static int p8_read(Pack *p, uint32_t key, P8 *out)
{
    memset(out, 0, sizeof *out);
    long dec = 0;
    unsigned char *raw = slot_read(p, key, &dec);
    if (!raw) return 0;
    const unsigned char *t = raw + dec - 0x9C;     /* TextureInfo */
    long isz = (long)rd32(t + 0x38), psz = (long)rd32(t + 0x3C);
    int w = t[0x44] | t[0x45] << 8, h = t[0x46] | t[0x47] << 8, comp = t[0x4A];
    const unsigned char *plat = t + 0x7C;
    int p8 = comp == 0x08 || comp == 0x80 || plat[0x14] == 0x29;   /* tpk.py: P8 or D3DFMT_P8 */
    if (!p8 || w != LIVERY_SIZE || h != LIVERY_SIZE || isz < (long)w * h || psz < 1024 || isz + psz > dec - 0x9C) {
        free(raw); return 0;
    }
    out->w = w; out->h = h; out->raw = raw; out->idx = raw;
    memcpy(out->pal, raw + isz, 1024);
    return 1;
}

/* ------------------------------------------------------------ DUMMY_SKIN1 swatches */
/* The template's swatch texels, from the shared CARS/TEXTURES.BIN (a compressed-slot TPK like
   VINYLS.BIN; DUMMY_SKIN1 512x512 comp 0x20, A8R8G8B8). Read once per session. */
#define SW_MAX 64
static int g_sw_state, g_nsw; static uint32_t g_sw[SW_MAX];
static void swatches_load(void)
{
    if (g_sw_state) return;
    g_sw_state = -1;
    Pack pk; long dec = 0;
    unsigned char *raw = pack_open(MW_ROOT "/CARS/TEXTURES.BIN", &pk) ? slot_read(&pk, bhash_from("DUMMY_SKIN1", 0xffffffffu), &dec) : NULL;
    pack_close(&pk);
    const unsigned char *t = raw ? raw + dec - 0x9C : NULL;
    if (t && t[0x4A] == 0x20 && (t[0x44] | t[0x45] << 8) == LIVERY_SIZE && (t[0x46] | t[0x47] << 8) == LIVERY_SIZE &&
        (long)rd32(t + 0x38) >= (long)LIVERY_SIZE * LIVERY_SIZE * 4) {
        static const uint32_t sw[4] = { 0xBF0000FFu, 0xBF00FF00u, 0xBFFF0000u, 0xBFFF00FFu };
        for (long i = 0; i < (long)LIVERY_SIZE * LIVERY_SIZE; i++) {
            uint32_t v = rd32(raw + i * 4);
            if ((v == sw[0] || v == sw[1] || v == sw[2] || v == sw[3]) && g_nsw < SW_MAX) g_sw[g_nsw++] = (uint32_t)i;
        }
        g_sw_state = 1;
        printf("livery: MW DUMMY_SKIN1: %d swatch texels\n", g_nsw);
    } else printf("livery: MW DUMMY_SKIN1 not read from CARS/TEXTURES.BIN: no swatch texels\n");
    free(raw);
}

/* ------------------------------------------------------------ composite */
static float k_inv255;   /* f32 0x3b808081 (0x899dd0): set from its bits in livery_mw_build */

/* GetBlendColour over the four remap colours (RGBA), weights = the vinyl texel's R, G, B / 255
   and 0, alpha = max */
static void remap_px(const unsigned char col[4][4], const unsigned char src[4] /* RGBA */, unsigned char out[4])
{
    volatile float w[3];
    w[0] = (float)src[0] * k_inv255; w[1] = (float)src[1] * k_inv255; w[2] = (float)src[2] * k_inv255;
    int acc[3] = { 0, 0, 0 }, a = 0;
    for (int j = 0; j < 3; j++) {
        float wj = w[j];
        if (!(wj > k_inv255)) continue;
        for (int c = 0; c < 3; c++) acc[c] += (int)((double)col[j][c] * (double)wj);
        int t = (int)((double)col[j][3] * (double)wj) & 0xff;
        if (t > a) a = t;
    }
    for (int c = 0; c < 3; c++) out[c] = (unsigned char)(acc[c] > 255 ? 255 : acc[c]);
    out[3] = (unsigned char)(a > 255 ? 255 : a);
}
static void unpack_rgba(uint32_t packed, unsigned char o[4])   /* GLOSS<<24|B<<16|G<<8|R */
{
    o[0] = (unsigned char)packed; o[1] = (unsigned char)(packed >> 8); o[2] = (unsigned char)(packed >> 16); o[3] = (unsigned char)(packed >> 24);
}
int livery_mw_base_colour(const LiverySpec *spec, unsigned char rgba[4])
{
    uint32_t p;
    if (!spec->paint || !livery_mwdb_paint(spec->paint, &p)) return 0;
    unpack_rgba(p, rgba);
    return 1;
}

int livery_mw_available(const char *src)
{
    char path[256]; snprintf(path, sizeof path, MW_ROOT "/CARS/%s/VINYLS.BIN", src);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

int livery_mw_build(const char *src, const LiverySpec *spec, unsigned char *rgba, unsigned char *cover)
{
    unsigned t0 = livery_now();
    { const uint32_t bits = 0x3b808081u; memcpy(&k_inv255, &bits, 4); }
    unsigned char base[4];
    uint32_t bp;
    if (spec->paint && livery_mwdb_paint(spec->paint, &bp)) unpack_rgba(bp, base);
    else unpack_rgba(spec->base_rgba, base);
    P8 vin, msk; memset(&vin, 0, sizeof vin); memset(&msk, 0, sizeof msk);
    int remap = 0, layer = 0;
    unsigned char col[4][4];
    if (spec->vinyl) {
        const char *tex = NULL; int ncol = 0;
        if (!livery_mwdb_vinyl(spec->vinyl, &tex, &ncol, &remap)) {
            printf("livery: %s: vinyl part %08x not in the MW part database\n", src, (unsigned)spec->vinyl);
            return 0;
        }
        if (ncol == 0) { printf("livery: %s: vinyl %s has NUMCOLOURS 0 (CompositeSkin returns 0)\n", src, tex); return 0; }
        char path[256]; snprintf(path, sizeof path, MW_ROOT "/CARS/%s/VINYLS.BIN", src);
        Pack pk;
        if (!pack_open(path, &pk)) { printf("livery: %s: no VINYLS.BIN (or not a texture pack): %s\n", src, path); return 0; }
        char nm[96]; snprintf(nm, sizeof nm, "%s_%s", src, tex);
        uint32_t h = bhash_from(nm, 0xffffffffu), hm = bhash_from("_MASK", h);
        if (pack_has(&pk, h) && pack_has(&pk, hm)) {   /* composite.py: the layer only with both */
            if (!p8_read(&pk, h, &vin) || !p8_read(&pk, hm, &msk)) {
                printf("livery: %s: %s: slot unreadable\n", src, nm);
                free(vin.raw); free(msk.raw); pack_close(&pk); return 0;
            }
            layer = 1;
        } else printf("livery: %s: %s not in its VINYLS.BIN: base paint only\n", src, nm);
        pack_close(&pk);
        for (int j = 0; j < LIVERY_COLOURS; j++) {   /* an empty / unknown slot: 0xFF << 8j */
            uint32_t c;
            if (!spec->colour[j] || !livery_mwdb_colour(spec->colour[j], &c)) c = 0xFFu << (8 * j);
            unpack_rgba(c, col[j]);
        }
    }
    unsigned t1 = livery_now();
    swatches_load();
    const long N = (long)LIVERY_SIZE * LIVERY_SIZE;
    if (!layer) {
        for (long i = 0; i < N; i++) memcpy(rgba + i * 4, base, 4);
        if (cover) memset(cover, 0, (size_t)N);
    } else {
        /* per palette entry: the texel as RGBA (palette B,G,R,A) and, for REMAP, recoloured */
        unsigned char sp[256][4], mg[256];
        for (int k = 0; k < 256; k++) {
            unsigned char s[4] = { vin.pal[k][2], vin.pal[k][1], vin.pal[k][0], vin.pal[k][3] };
            if (remap) remap_px((const unsigned char (*)[4])col, s, sp[k]); else memcpy(sp[k], s, 4);
            mg[k] = msk.pal[k][1];
        }
        /* a texel with m == 0 keeps dest and is not remapped; sp is only read when m != 0 */
        for (long i = 0; i < N; i++) {
            unsigned m = mg[msk.idx[i]];
            unsigned char *o = rgba + i * 4;
            if (!m) { memcpy(o, base, 4); if (cover) cover[i] = 0; continue; }
            const unsigned char *s = sp[vin.idx[i]];
            if (m >= 0x80) memcpy(o, s, 4);
            else {   /* weights m/128 and 1 - m/128: trunc(byte * k / 128) = (byte * k) >> 7 */
                unsigned k0 = m, k1 = 128 - m;
                for (int c = 0; c < 3; c++) { unsigned v = (s[c] * k0 >> 7) + (base[c] * k1 >> 7); o[c] = (unsigned char)(v > 255 ? 255 : v); }
                unsigned a = ((s[3] * k0 >> 7) & 0xff) + ((base[3] * k1 >> 7) & 0xff);
                o[3] = (unsigned char)(a > 255 ? 255 : a);
            }
            if (cover) cover[i] = 255;
        }
    }
    for (int k = 0; k < g_nsw; k++) {   /* all four swatch colours = the base colour */
        memcpy(rgba + (long)g_sw[k] * 4, base, 4);
        if (cover) cover[g_sw[k]] = 0;
    }
    free(vin.raw); free(msk.raw);
    printf("livery: %s: MW composite: vinyl %s%s, paint %08x, decode %u ms, blend %u ms\n", src,
           layer ? livery_mwdb_part_name(spec->vinyl) : "none", remap ? " (remap)" : "", (unsigned)spec->paint,
           t1 - t0, livery_now() - t1);
    return 1;
}

/* ------------------------------------------------------------ shared car textures (decal art) */
/* one texture of CARS/TEXTURES.BIN, base level (the slot's image leads its unpacked bytes):
   comp 0x22 DXT1, 0x24 DXT3, 0x20 A8R8G8B8 (tpk.py TEXCOMP) */
int livery_mw_shared_tex(uint32_t key, LiveryTex *out)
{
    memset(out, 0, sizeof *out);
    Pack pk; long dec = 0;
    unsigned char *raw = pack_open(MW_ROOT "/CARS/TEXTURES.BIN", &pk) ? slot_read(&pk, key, &dec) : NULL;
    pack_close(&pk);
    if (!raw) return 0;
    const unsigned char *t = raw + dec - 0x9C;
    int w = t[0x44] | t[0x45] << 8, h = t[0x46] | t[0x47] << 8, comp = t[0x4A];
    int fmt = comp == 0x22 ? LIVERY_TEX_DXT1 : comp == 0x24 ? LIVERY_TEX_DXT3 : comp == 0x20 ? LIVERY_TEX_ARGB32 : 0;
    long len = fmt == LIVERY_TEX_ARGB32 ? (long)w * h * 4 : (long)((w + 3) / 4) * ((h + 3) / 4) * (fmt == LIVERY_TEX_DXT1 ? 8 : 16);
    if (!fmt || w < 1 || h < 1 || w > 2048 || h > 2048 || len > dec - 0x9C) {
        printf("livery: MW CARS/TEXTURES.BIN %08x: format %02x %dx%d not read\n", (unsigned)key, comp, w, h);
        free(raw); return 0;
    }
    out->w = w; out->h = h; out->fmt = fmt; out->data = raw; out->len = len;
    return 1;
}
/* which of n keys the shared pack holds (has[i] = 1/0); 0 = no pack */
int livery_mw_shared_has(const uint32_t *keys, int n, unsigned char *has)
{
    Pack pk;
    if (!pack_open(MW_ROOT "/CARS/TEXTURES.BIN", &pk)) return 0;
    for (int i = 0; i < n; i++) has[i] = (unsigned char)pack_has(&pk, keys[i]);
    pack_close(&pk);
    return 1;
}
/* which of n vinyl TEXTUREs the car's VINYLS.BIN holds (the art and its _MASK, as the composite
   needs); 0 = no pack */
int livery_mw_vinyls_has(const char *src, const char *const *tex, int n, unsigned char *has)
{
    char path[256]; snprintf(path, sizeof path, MW_ROOT "/CARS/%s/VINYLS.BIN", src);
    Pack pk;
    if (!pack_open(path, &pk)) return 0;
    for (int i = 0; i < n; i++) {
        char nm[96]; snprintf(nm, sizeof nm, "%s_%s", src, tex[i]);
        uint32_t h = bhash_from(nm, 0xffffffffu);
        has[i] = (unsigned char)(pack_has(&pk, h) && pack_has(&pk, bhash_from("_MASK", h)));
    }
    pack_close(&pk);
    return 1;
}
