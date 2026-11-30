/* the once-a-second [xmix] value lines: simulator only (no card writes on the Vita) */
#ifdef OPENUG2_SIM_PRE_H
#define XM_TRACE 1
#else
#define XM_TRACE 0
#endif
/* xmix.inc (included from carsfx.c): the EA NFSMixMap runtime of MW / Carbon, for the add-on cars.
   The .mxb layout and every step below are the MW decomp's Dynamic_Mixer (E:/re-tools/ext/nfsmw,
   NFSMixMap.cpp ProcessMixMap / Update3DMixCtls / UpdateEvtMixCtls / UpdateSubChannels /
   UpdateMasterChannels / MixMasterChannels, NFSMixMapState.cpp Create* / Initialize*, NFSMixShape.cpp);
   NFSC.exe runs the same code (SOUND_1TO1.md). Per frame, as NFSMixMap::ProcessMixMap(dt, camstate):
   the curves, the mixctls' dB, the 3D ctls, the events, the sub channels, the masters, then each
   master's presets into its SFX object's 16-word DMix output block (GetDMixOutput reads them).
   Inputs another map state owns (MAIN: the volume sliders, the pause / speech ducks; MUSIC, COLLISION,
   HELICOPTER ...) read as their idle values (dB 0, Q15 0x7fff, events idle); every SFX object is
   attached. The files: MW SOUND/MIXMAPS/MAPOUTPUT.mxb (MAPOUTPUTDRG in a drag race), Carbon
   mapoutputcircuit.mxb (mapoutputdrift in a drift event); state 2 = the player's car (eMM_PLAYERCAR),
   3 = an AI racer (eMM_AIRACECAR). Missing file: the add-on cars keep the neutral DMix values. */
#include "xmix_tab.inc"
#include "addcar_mixattr.h"

#ifdef OPENUG2_SIM_PRE_H
/* sim A/B (OPENUG2_SND_AB): the name caches checked against the table scans on every hit */
static long g_lk_n, g_lk_bad; static int g_lk_ab = -1;
static void xm_ab_check(int same) { if (g_lk_ab < 0) g_lk_ab = getenv("OPENUG2_SND_AB") != NULL; if (g_lk_ab) { g_lk_n++; g_lk_bad += !same; } }
#endif
/* ---- NFSMixShape ---- */
static int xm_q15_db(int ndB)              /* GetQ15FromHundredthsdB */
{
    if (ndB == 0) return 0x7fff;
    int sh = ndB / -0x25a, rem = -(ndB % 0x25a);
    if (sh > 15) return 0;
    int r = xm_db2q[0x259 - rem] >> sh;
    return r < 0x32 ? 0 : r;
}
static int xm_db_q15(int q)                /* GetdBFromQ15 */
{
    static const int fill[12] = { 0x0, 0x1, 0x3, 0x7, 0xf, 0x1f, 0x3f, 0x7f, 0xff, 0x1ff, 0x3ff, 0x7ff };
    if (q == 0) return -10000;
    int n = 0;
    if (!(q & 0x4000)) {
        do { n++; if ((0x4000 >> n) & q) break; } while (n != 0x10);
        if (n == 0x10) return -10000;
    }
    int rem = q - (0x4000 >> n), db = (n + 1) * -0x25a;
    if (n > 4) rem = (rem << (n - 5)) | fill[n - 5]; else rem >>= 5 - n;
    if (rem < 0) rem = 0; if (rem > 511) rem = 511;
    db += xm_q2db[rem];
    return db < -10000 ? -10000 : db;
}
static int xm_curve(int t, int x)          /* GetCurveOutput(etable, x, false) */
{
    switch (t) {
    case 8: return 0x7fff - x;
    case 9: return xm_curve(8, 0x7fff - x);
    case 0: {
        int i = x >> 6, rem = ((x & 0x1f) << 9) | 0x3ff;
        if (i < 0) i = 0; if (i > 511) i = 511;
        int m = xm_cos[i], d = ((xm_cos[i + 1] - m) * rem) >> 15;
        return m ? m + d : m;
    }
    case 1: return xm_curve(0, 0x7fff - x);
    case 2: { int m = xm_curve(0, x); return (m * m) >> 15; }
    case 3: return xm_curve(2, 0x7fff - x);
    case 4: {
        int i = 0x1ff - (x >> 6), rem = ((x & 0x1f) << 9) | 0x3ff;
        if (i < 0) i = 0; if (i > 511) i = 511;
        return 0x7fff - xm_cos[i] + (((xm_cos[i] - xm_cos[i + 1]) * rem) >> 15);
    }
    case 5: return xm_curve(4, 0x7fff - x);
    case 6: { int m = xm_curve(4, x); return (m * m) >> 15; }
    case 7: return xm_curve(6, 0x7fff - x);
    default: return 0;
    }
}
static float xm_pmul(int cents)            /* GetPitchMultFromCents */
{
    float oct = 1.0f;
    int neg = cents < 0;
    while (cents > 0x4af) { cents -= 0x4b0; oct += oct; }
    for (; cents <= -0x4b0; cents += 0x4b0) oct += oct;
    if (!neg) return xm_semi[cents / 100] * xm_cent[cents % 100] * oct;
    cents = -cents;
    return (1.0f / xm_semi[cents / 100]) * (1.0f / xm_cent[cents % 100]) / oct;
}
static int xm_ipmul(int c16)               /* GetIntPitchMultFromCents: the slot's 16 bits */
{
    if (c16 & 0x8000) c16 |= (int)0xffff0000u;
    return (int)(xm_pmul(c16) * 4096.0f);
}
static int xm_cents(float r)               /* GetCentsFromPitchMult */
{
    if (r > 1.0f) return (int)((float)xm_db_q15((int)(32767.0f / r)) * -1.9931569f);
    return (int)((float)xm_db_q15((int)(r * 32767.0f)) * 1.9931569f);
}

/* ---- the parsed map state ---- */
#define XM_MC 48
#define XM_3D 16
#define XM_3DC 4
#define XM_EV 32
#define XM_SB 24
#define XM_MS 48
#define XM_IN 16
#define XM_PR 20
#define XM_NCTL 20
#define XM_NOBJ 24
typedef struct { unsigned id, w, sc[2]; int nsc, off, ratio; } XmMc;
typedef struct { unsigned id; int nc; unsigned s[XM_3DC][6]; } Xm3;
typedef struct { unsigned f[6], sc[2]; int nsc; } XmEv;
typedef struct { unsigned id, sw, in[XM_IN]; int nin; } XmSb;
typedef struct { unsigned id, md, obj, ph, in[XM_IN], pre[XM_PR]; int nin, n3, npre; } XmMs;
typedef struct {
    int ok, st, nmc, n3, nev, nsb, nms;
    XmMc mc[XM_MC]; Xm3 x3[XM_3D]; XmEv ev[XM_EV]; XmSb sb[XM_SB]; XmMs ms[XM_MS];
    unsigned char corder[XM_MC];   /* the curves' order (grouped by curve type, as m_pCurveDataArray) */
} XmState;
static XmState g_xms[2][2];        /* [MW, Carbon][player state 2, AI state 3] */
static int g_xm_alt[2] = { -1, -1 };   /* the file loaded: 0 the default, 1 drag / drift */

static unsigned xm_u32(const unsigned char *d, long o) { return (unsigned)d[o] | (unsigned)d[o + 1] << 8 | (unsigned)d[o + 2] << 16 | (unsigned)d[o + 3] << 24; }
static int xm_parse(const unsigned char *d, long len, int sn, XmState *s)
{
    memset(s, 0, sizeof *s);
    s->st = sn;
#define XMQ(o) do { if ((o) < 0 || (o) + 4 > len) return 0; } while (0)
    XMQ(8);
    long nst = (long)xm_u32(d, 4), sto = (long)xm_u32(d, 8);
    if (sn >= nst) return 0;
    XMQ(sto + 4 * sn);
    long so = (long)(int)xm_u32(d, sto + 4 * sn);
    if (so < 0) return 0;
    XMQ(so + 28);
    int h[8];
    for (int k = 0; k < 8; k++) h[k] = (int)xm_u32(d, so + 4 * k);
    int cut = 0;
    if (h[1] != -1) {                          /* mixctls: { nINPUTID, nUScaleCntSwing, scales... } */
        long p = so + h[1]; XMQ(p); int num = (int)xm_u32(d, p); long q = p + 16;
        for (int k = 0; k < num; k++) {
            XMQ(q + 4);
            unsigned id = xm_u32(d, q), w = xm_u32(d, q + 4); int ns = (int)(w >> 16) & 0x1f;
            if (s->nmc < XM_MC) {
                XmMc *c = &s->mc[s->nmc++];
                c->id = id; c->w = w; c->nsc = ns < 2 ? ns : 2;
                for (int j = 0; j < c->nsc; j++) { XMQ(q + 8 + 4 * j); c->sc[j] = xm_u32(d, q + 8 + 4 * j); }
                int ntmp;
                if (!(w & 0x8000)) { c->off = (int)(w & 0x7fff); ntmp = -c->off; }
                else ntmp = (int)(w | 0xffff0000u);
                c->ratio = 0x7fff - xm_q15_db(ntmp);
            } else cut = 1;
            q += 8 + 4 * ns;
        }
    }
    if (h[2] != -1) {                          /* 3D ctls: { nINPUTID, per camera state { info, curves, Q0..Q3 } } */
        long p = so + h[2]; XMQ(p); int num = (int)xm_u32(d, p) & 0xff; long q = p + 16;
        for (int k = 0; k < num; k++) {
            XMQ(q);
            unsigned id = xm_u32(d, q); int nc = (int)(id >> 24) & 0xf;
            if (s->n3 < XM_3D) {
                Xm3 *c = &s->x3[s->n3++];
                c->id = id; c->nc = nc < XM_3DC ? nc : XM_3DC;
                for (int j = 0; j < c->nc; j++) for (int i = 0; i < 6; i++) { XMQ(q + 4 + 24 * j + 4 * i); c->s[j][i] = xm_u32(d, q + 4 + 24 * j + 4 * i); }
                if (nc > XM_3DC) cut = 1;
            } else cut = 1;
            q += 4 + 24 * nc;
        }
    }
    if (h[6] != -1) {                          /* events: { id, swing / scales, trigger, p0, p1, p2, scales... } */
        long p = so + h[6]; XMQ(p); int num = (int)xm_u32(d, p); long q = p + 16;
        for (int k = 0; k < num; k++) {
            XMQ(q + 20);
            unsigned f[6]; for (int i = 0; i < 6; i++) f[i] = xm_u32(d, q + 4 * i);
            int ns = (int)(f[1] >> 16) & 0xf;
            if (s->nev < XM_EV) {
                XmEv *c = &s->ev[s->nev++];
                memcpy(c->f, f, sizeof f);
                switch ((f[0] >> 24) & 0xf) {      /* CreateEvtMixCtls: a stage of 0 frames takes 1 */
                case 0: case 2: if (!(c->f[3] & 0xfff)) c->f[3] |= 1; if (!(c->f[5] & 0xfff)) c->f[5] |= 1; break;
                case 1: if (!(c->f[3] & 0xfff)) c->f[3] |= 1; if (!(c->f[4] & 0xfff)) c->f[4] |= 1; if (!(c->f[5] & 0xfff)) c->f[5] |= 1; break;
                }
                c->nsc = ns < 2 ? ns : 2;
                for (int j = 0; j < c->nsc; j++) { XMQ(q + 24 + 4 * j); c->sc[j] = xm_u32(d, q + 24 + 4 * j); }
            } else cut = 1;
            q += 24 + 4 * ns;
        }
    }
    if (h[3] != -1) {                          /* sub channels: { id (inputs << 16), swing, inputs... } */
        long p = so + h[3]; XMQ(p); int num = (int)xm_u32(d, p); long q = p + 16;
        for (int k = 0; k < num; k++) {
            XMQ(q + 4);
            unsigned id = xm_u32(d, q), sw = xm_u32(d, q + 4); int ni = (int)(id >> 16) & 0xff;
            if (s->nsb < XM_SB) {
                XmSb *c = &s->sb[s->nsb++];
                c->id = id; c->sw = sw; c->nin = ni < XM_IN ? ni : XM_IN;
                for (int j = 0; j < c->nin; j++) { XMQ(q + 8 + 4 * j); c->in[j] = xm_u32(d, q + 8 + 4 * j); }
                if (ni > XM_IN) cut = 1;
            } else cut = 1;
            q += 8 + 4 * ni;
        }
    }
    if (h[4] != -1 && h[5] != -1) {            /* masters: { id, MixData, SFXOBJID, inputs... } + the preset table */
        long p = so + h[4]; XMQ(p); int num = (int)xm_u32(d, p); long q = p + 16, pp = so + h[5];
        for (int k = 0; k < num; k++) {
            XMQ(q + 8); XMQ(pp);
            unsigned id = xm_u32(d, q); int ni = (int)(id >> 16) & 0xff;
            unsigned ph = xm_u32(d, pp); int np = (int)(ph & 0x1f);
            if (s->nms < XM_MS) {
                XmMs *c = &s->ms[s->nms++];
                c->id = id; c->md = xm_u32(d, q + 4); c->obj = xm_u32(d, q + 8); c->ph = ph;
                c->nin = ni < XM_IN ? ni : XM_IN;
                for (int j = 0; j < c->nin; j++) {
                    XMQ(q + 12 + 4 * j); c->in[j] = xm_u32(d, q + 12 + 4 * j);
                    if ((c->in[j] & 0xe0000000u) == 0x80000000u) c->n3++;   /* InitializeMasterChannels: the first n3 are the 3D ctls */
                }
                c->npre = np < XM_PR ? np : XM_PR;
                for (int j = 0; j < c->npre; j++) { XMQ(pp + 4 + 4 * j); c->pre[j] = xm_u32(d, pp + 4 + 4 * j); }
                if (ni > XM_IN || np > XM_PR) cut = 1;
            } else cut = 1;
            q += 12 + 4 * ni; pp += 4 * (np + 1);
        }
    }
#undef XMQ
    int n = 0;                                 /* m_pCurveDataArray: grouped by curve type, in creation order */
    for (int t = 0; t < 16; t++) for (int k = 0; k < s->nmc; k++) if ((int)((s->mc[k].id >> 24) & 0xf) == t) s->corder[n++] = (unsigned char)k;
    s->ok = 1;
    if (cut) printf("[xmix] state %d: more records than the port keeps (cut)\n", sn);
    return 1;
}

/* game 0 MW, 1 Carbon; alt 1 = drag (MW) / drift (Carbon). Returns 1 when both states parsed. */
static int xm_load(int game, int alt)
{
    if (game < 0 || game > 1) return 0;
    if (g_xm_alt[game] == alt && g_xms[game][0].ok) return 1;
    static const char *const nm[2][2] = { { "mw/SOUND/MIXMAPS/MAPOUTPUT.mxb", "mw/SOUND/MIXMAPS/MAPOUTPUTDRG.mxb" },
                                           { "carbon/SOUND/MIXMAPS/mapoutputcircuit.mxb", "carbon/SOUND/MIXMAPS/mapoutputdrift.mxb" } };
    char path[256];
    snprintf(path, sizeof path, "ux0:data/NFSU2/expansion/%s", nm[game][alt ? 1 : 0]);
    g_xms[game][0].ok = g_xms[game][1].ok = 0;
    g_xm_alt[game] = alt;
    FILE *f = fopen(path, "rb");
    if (!f) { printf("[xmix] %s: missing, the add-on cars keep the neutral DMix\n", path); return 0; }
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *d = len > 16 && len < (1L << 20) ? (unsigned char *)malloc((size_t)len) : NULL;
    int ok = d && fread(d, 1, (size_t)len, f) == (size_t)len;
    fclose(f);
    ok = ok && xm_parse(d, len, 2, &g_xms[game][0]) && xm_parse(d, len, 3, &g_xms[game][1]);
    free(d);
    if (!ok) { g_xms[game][0].ok = g_xms[game][1].ok = 0; printf("[xmix] %s: unreadable\n", path); return 0; }
    printf("[xmix] %s: player %d ctls %d 3d %d events %d subs %d masters, AI %d / %d / %d / %d / %d (%lu bytes kept)\n", path,
           g_xms[game][0].nmc, g_xms[game][0].n3, g_xms[game][0].nev, g_xms[game][0].nsb, g_xms[game][0].nms,
           g_xms[game][1].nmc, g_xms[game][1].n3, g_xms[game][1].nev, g_xms[game][1].nsb, g_xms[game][1].nms,
           (unsigned long)sizeof g_xms[game]);
    return 1;
}

/* ---- one instance of a state (an NFSMixMapState copy: the player, or AI car k) ---- */
typedef struct {
    const XmState *s;
    int cam, pcam, sel3[XM_3D];
    int cq[XM_MC], cdb[XM_MC];
    int q3[XM_3D], db3[XM_3D], az3[XM_3D], dop3[XM_3D];
    int eo[XM_EV], eq[XM_EV], er[XM_EV], erl[XM_EV]; float et[XM_EV], ert[XM_EV];
    int sb[XM_SB], ms[XM_MS];
    int ctl[XM_NCTL][16], obj[XM_NOBJ][16];  /* the SFXCTL / SFX object DMix inputs this state reads */
    unsigned short out[XM_NOBJ][32];          /* each SFX object's DMix outputs (GetDMixOutput slot) */
    int run;
} XmInst;

static void xm_reset(XmInst *x, const XmState *s)
{
    memset(x, 0, sizeof *x);
    x->s = s && s->ok ? s : NULL;
    for (int k = 0; k < XM_MC; k++) x->cq[k] = 0x7fff;
    for (int k = 0; k < XM_3D; k++) { x->db3[k] = -10000; }
    for (int k = 0; k < XM_EV; k++) { x->eq[k] = 0x7fff; x->erl[k] = -10000; }
    for (int k = 0; k < XM_MS; k++) x->ms[k] = -10000;
}
static int xm_get(const XmInst *x, unsigned id, int db)   /* GetObjectPtr(id, busedB) */
{
    unsigned t = id & 0xe0000000u; int i = (int)(id & 0xff);
    if ((int)((id >> 16) & 0xff) != x->s->st) {             /* another state's: its idle value */
        if (t == 0 || t == 0x80000000u || t == 0xa0000000u) return db ? 0 : 0x7fff;
        return 0;
    }
    switch (t) {
    case 0: return i < x->s->nmc ? (db ? x->cdb[i] : x->cq[i]) : 0;
    case 0x20000000u: return id & 0x10000000u ? (i < x->s->nsb ? x->sb[i] : 0) : (i < x->s->nms ? x->ms[i] : 0);
    case 0x40000000u: { int o = (int)(id >> 4) & 0x7f; return o < XM_NOBJ ? x->obj[o][id & 0xf] : 0; }
    case 0x60000000u: { int o = (int)(id >> 4) & 0x7f; return o < XM_NCTL ? x->ctl[o][id & 0xf] : 0; }
    case 0x80000000u: return i < x->s->n3 ? (db ? x->db3[i] : x->q3[i]) : 0;
    case 0xa0000000u: return i < x->s->nev ? (db ? x->eo[i] : x->eq[i]) : 0;
    }
    return 0;
}
static int xm_env_q(int t, int ndt, int swing) { int c = xm_curve(t, ndt); return swing < 0 ? c : 0x7fff - c; }

/* NFSMixMap::ProcessMixMap(dt, camstate) for one instance */
static void xm_eval(XmInst *x, float dt, int cam)
{
    const XmState *s = x->s;
    if (!s) return;
    float ms = dt * 1000.0f;
    x->pcam = x->run ? x->cam : cam; x->cam = cam; x->run = 1;
    for (int n = 0; n < s->nmc; n++) {                       /* the curves */
        int k = s->corder[n];
        x->cq[k] = xm_curve((int)(s->mc[k].id >> 24) & 0xf, xm_get(x, s->mc[k].id & 0xf0ffffffu, 0));
    }
    for (int k = 0; k < s->nmc; k++) {                       /* the mixctls' dB */
        const XmMc *c = &s->mc[k];
        int nout = xm_db_q15(0x7fff - (((0x7fff - x->cq[k]) * c->ratio) >> 15)) + c->off;
        int sc = 0x7fff;
        for (int j = 0; j < c->nsc; j++) sc = (xm_get(x, c->sc[j], 0) * sc) >> 15;
        x->cdb[k] = (sc * nout) >> 15;
    }
    for (int k = 0; k < s->n3; k++) {                        /* Update3DMixCtls */
        const Xm3 *c = &s->x3[k];
        if (x->cam != x->pcam) {
            int sel = -1;
            for (int j = 0; j < c->nc && sel < 0; j++) if ((int)((c->s[j][0] >> 24) & 0xf) == x->cam) sel = j;
            for (int j = 0; j < c->nc && sel < 0; j++) if (((c->s[j][0] >> 24) & 0xf) == 0) sel = j;
            if (sel >= 0) x->sel3[k] = sel;
        }
        int ci = (int)(c->id >> 4) & 0x7f;
        int *in = ci < XM_NCTL ? x->ctl[ci] : NULL;
        if (!in || !(in[15] & 1) || !c->nc) { x->db3[k] = -10000; x->q3[k] = 0; x->az3[k] = 0; x->dop3[k] = 0; continue; }
        const unsigned *p = c->s[x->sel3[k]];
        int dt_ = (int)(p[0] >> 12) & 0xf, at = (int)(p[0] >> 8) & 0xf; unsigned tb = p[1];
        float fd = dt_ == 0 ? (float)in[1] * 0.01f : dt_ == 1 ? (float)in[0] * 0.01f : -1.00000006f, fd1 = fd;
        int az = at == 0 ? in[3] : at == 1 ? in[2] : 0;
        x->az3[k] = az;
        int quad = (int)((unsigned)az >> 14) & 3, t1, t2, avg; unsigned qa, qb;
        switch (quad) {
        default: t1 = (int)(tb >> 28) & 0xf; t2 = (int)(tb >> 16) & 0xf; qa = p[2]; qb = p[3]; avg = az; break;
        case 1:  t1 = (int)(tb >> 16) & 0xf; t2 = (int)(tb >> 24) & 0xf; qa = p[3]; qb = p[4]; avg = az - 0x4000; break;
        case 2:  t1 = (int)(tb >> 24) & 0xf; t2 = (int)(tb >> 20) & 0xf; qa = p[4]; qb = p[5]; avg = az - 0x8000; break;
        case 3:  t1 = (int)(tb >> 20) & 0xf; t2 = (int)(tb >> 28) & 0xf; qa = p[5]; qb = p[2]; avg = az - 0xc000; break;
        }
        (void)t2;
        float mn0 = (float)(qa & 0x7fff), mx0 = (float)((qa >> 16) & 0x7fff), mn1 = (float)(qb & 0x7fff), mx1 = (float)((qb >> 16) & 0x7fff);
        if (fd > mx0 && fd > mx1) { x->db3[k] = -10000; x->q3[k] = 0; x->dop3[k] = 0; continue; }
        if (fd < mn0) fd = mn0; if (fd1 < mn1) fd1 = mn1; if (fd > mx0) fd = mx0; if (fd1 > mx1) fd1 = mx1;
        fd = mx0 > mn0 ? (fd - mn0) / (mx0 - mn0) : 0.0f; fd1 = mx1 > mn1 ? (fd1 - mn1) / (mx1 - mn1) : 0.0f;
        int qd0 = (int)(fd * 32767.0f), qd1 = (int)(fd1 * 32767.0f);
        /* GetAzimShapeOutput(etable1, etable2, ...): both distances through etable1 (as the game) */
        int o0 = xm_curve(t1, qd0), o1 = avg ? xm_curve(t1, qd1) : 0x7fff;
        x->q3[k] = ((o0 * (0x7fff - (avg << 1))) >> 15) + ((o1 * (avg << 1)) >> 15);
        x->db3[k] = xm_db_q15(x->q3[k]);
        if (tb & 0xffff) {                                   /* the Doppler */
            float vs = (float)(tb & 0xffff), fv, cents = 0.0f;
            if (x->cam < 3 || x->cam == 4) {
                fv = (float)in[13] * 0.01f;
                if (in[15] < 0) in[15] &= 0x7fffffff;
                else { float dv = vs + fv; if (dv <= 0.0f) dv = vs; cents = (float)xm_cents(vs / dv); }
            } else {
                fv = (float)in[14] * 0.01f;
                if (!(in[15] & 0x40000000)) { float dv = vs + fv; if (dv <= 0.0f) dv = vs; cents = (float)xm_cents(vs / dv); }
                else in[15] &= (int)0xbfffffffu;
            }
            x->dop3[k] += (int)((cents - (float)x->dop3[k]) * 0.2f);
        }
    }
    for (int k = 0; k < s->nev; k++) {                       /* UpdateEvtMixCtls */
        const XmEv *c = &s->ev[k];
        int trig = xm_get(x, c->f[2], 0);
        if (x->et[k] == 0.0f && trig == 0) { x->eo[k] = 0; x->eq[k] = 0x7fff; x->er[k] = 0; x->erl[k] = -10000; continue; }
        x->et[k] += ms;
        int typ = (int)(c->f[0] >> 24) & 0xf, sw = (int)(c->f[1] & 0xffff);
        if (sw & 0x8000) sw |= (int)0xffff0000u;
        float s0 = (float)(c->f[3] & 0xfff) * 16.66667f, s1 = (float)(c->f[4] & 0xfff) * 16.66667f, s2 = (float)(c->f[5] & 0xfff) * 16.66667f;
        int c0 = (int)(c->f[3] >> 12) & 0xf, c2 = (int)(c->f[5] >> 12) & 0xf, done = 0;
        float *t = &x->et[k];
        if (typ == 0) {                                      /* AR */
            if (*t < s0) x->eq[k] = xm_env_q(c0, (int)(*t * 32767.0f / s0), sw);
            else if (*t - s0 < s2) x->eq[k] = xm_env_q(c2, (int)(32767.0f - (*t - s0) * 32767.0f / s2), sw);
            else { *t = 0.0f; x->eq[k] = 0x7fff; }
        } else if (typ == 1) {                               /* ASR */
            if (*t < s0) x->eq[k] = xm_env_q(c0, (int)(*t * 32767.0f / s0), sw);
            else if (*t - s0 > s1) {
                if (*t - (s0 + s1) < s2) x->eq[k] = xm_env_q(c2, (int)(32767.0f - (*t - (s0 + s1)) * 32767.0f / s2), sw);
                else { *t = 0.0f; x->eq[k] = 0x7fff; }
            } else x->eq[k] = 0;
        } else if (typ == 2) {                               /* ATR (held by the trigger) */
            float *rt = &x->ert[k];
            if (*t < s0) {
                if (trig == 0) { x->er[k] = 1; x->erl[k] = x->eo[k]; *t = s0; done = 1; }
                else x->eq[k] = xm_env_q(c0, (int)(*t * 32767.0f / s0), sw);
            } else if (trig == 0) {
                if (*rt == 0.0f) *rt = *t;
                if (*t - *rt > s2) { x->er[k] = 0; x->erl[k] = 0; *t = 0.0f; *rt = 0.0f; x->eq[k] = 0x7fff; done = 1; }
                else x->eq[k] = xm_env_q(c2, (int)(32767.0f - (*t - *rt) * 32767.0f / s2), sw);
            } else if (trig == 1 && *rt != 0.0f) {
                x->er[k] = 1; *t = 0.0f; x->erl[k] = x->eo[k]; x->eq[k] = 0x7fff; *rt = 0.0f; done = 1;
            } else { x->er[k] = 0; x->erl[k] = 0; *rt = 0.0f; *t = s0; x->eq[k] = 0; }
            if (!done) {
                float r = (32767.0f - (float)x->eq[k]) / 32767.0f;
                if (x->er[k]) x->eo[k] = trig == 0 ? (int)(r * (float)x->erl[k]) : (int)(r * (float)(sw - x->erl[k])) + x->erl[k];
                else x->eo[k] = (int)(r * (float)sw);
            }
            done = 1;
        } else done = 1;                                     /* LFO: stripped (a no-op) */
        if (!done) x->eo[k] = (int)((32767.0f - (float)x->eq[k]) / 32767.0f * (float)sw);
        if (typ <= 2) for (int j = 0; j < c->nsc; j++) x->eo[k] = (x->eo[k] * xm_get(x, c->sc[j], 0)) >> 15;
    }
    for (int k = 0; k < s->nsb; k++) {                       /* UpdateSubChannels */
        const XmSb *c = &s->sb[k];
        int o = 0;
        for (int j = 0; j < c->nin; j++) o += xm_get(x, c->in[j], 1);
        int up = (int)(c->sw >> 16) & 0x7fff, dn = (int)(c->sw | 0xffff0000u);
        x->sb[k] = o > up ? up : o < dn ? dn : o;
    }
    for (int k = 0; k < s->nms; k++) {                       /* UpdateMasterChannels: the base (MixData's high half) + the inputs */
        const XmMs *c = &s->ms[k];
        int o = (int)(short)(c->md >> 16);
        for (int j = c->n3; j < c->nin; j++) o += xm_get(x, c->in[j], 1);
        x->ms[k] = o;
    }
    for (int k = 0; k < s->nms; k++) {                       /* MixMasterChannels */
        const XmMs *c = &s->ms[k];
        int ob = (int)(c->obj >> 4) & 0x7f, type = (int)(c->ph >> 24) & 0xf, np = (int)(c->ph & 0xf);
        if (ob >= XM_NOBJ) continue;
        if (np > c->npre) np = c->npre;
        for (int j = 0; j < np; j++) {
            unsigned e = c->pre[j]; int slot = (int)(e >> 26) & 0x1f, i3 = (int)(e >> 21) & 0x1f, vol = (int)(short)(e & 0xffff), out;
            if (c->n3 > 0 && i3 < c->n3) {
                int m = (int)(c->in[i3] & 0xff);
                int sel = (int)((c->in[i3] >> 16) & 0xff) == s->st && m < s->n3;
                if (e & 0x80000000u) out = sel ? x->az3[m] & 0xffff : 0;
                else switch (type) {
                case 0: case 4:
                    out = (sel ? x->db3[m] : 0) + x->ms[k] + vol;
                    out = xm_q15_db(out < -10000 ? -10000 : out > 0 ? 0 : out); break;
                case 1:
                    out = (sel ? x->dop3[m] : 0) + x->ms[k] + vol;
                    out = out > 0x960 ? 0x960 : out < -0x12c0 ? 0 : out; break;
                case 2: out = x->ms[k] + vol; out = out < -10000 ? -10000 : out > 0 ? 0 : out; break;
                default: out = x->ms[k]; break;
                }
            } else {
                out = x->ms[k] + vol;
                switch (type) {
                case 0: case 4: out = xm_q15_db(out < -10000 ? -10000 : out > 0 ? 0 : out); break;
                case 1: out = out > 0x960 ? 0x960 : out < -0x12c0 ? -0x12c0 : out; break;
                case 2: out = out < -10000 ? -10000 : out > 0 ? 0 : out; out = (int)(xm_pmul(out) * 25000.0f); break;
                default: out = out < 0 ? 0 : out > 25000 ? 25000 : out; break;
                }
            }
            x->out[ob][slot] = (unsigned short)(out & 0xffff);
        }
    }
}
/* GetDMixOutput(slot, type) of SFX object ob: 0 VOL / FREQ (& 0x7fff), 1 AZIM, 2 PITCH (x 4096) */
static int xm_vol(const XmInst *x, int ob, int slot) { return x->s ? x->out[ob][slot] & 0x7fff : 0x7fff; }
static int xm_az(const XmInst *x, int ob, int slot) { return x->s ? x->out[ob][slot] : 0; }
static int xm_pitch(const XmInst *x, int ob, int slot) { return x->s ? xm_ipmul(x->out[ob][slot]) : 4096; }
/* the port's level convention for the player's own car (SOUND_1TO1.md): its voices are already set at the
   UG2 player engine's level, which (g_eng_dyn_mb) takes only the mixmap inputs, not the master's base; an
   add-on player slot is applied relative to the Q15 of its base + preset (1.0 = the master's static level) */
static float xm_rel(const XmInst *x, int ob, int slot)
{
    if (!x->s) return 1.0f;
    const XmState *s = x->s;
    for (int k = 0; k < s->nms; k++) {
        const XmMs *c = &s->ms[k];
        if ((int)((c->obj >> 4) & 0x7f) != ob || ((c->ph >> 24) & 0xf) != 0) continue;
        for (int j = 0; j < c->npre; j++) {
            unsigned e = c->pre[j];
            if ((int)((e >> 26) & 0x1f) != slot || (e & 0x80000000u)) continue;
            int b = (int)(short)(c->md >> 16) + (int)(short)(e & 0xffff);
            int q = xm_q15_db(b < -10000 ? -10000 : b > 0 ? 0 : b);
            return q > 0 ? (float)xm_vol(x, ob, slot) / (float)q : 1.0f;
        }
    }
    return 1.0f;
}

/* ---- SFXCTL_Tunnel's reverb levels (MW decomp SFXCTL_Tunnel.cpp SetCurrentReverbType /
   UpdateReflectionParams; Carbon the same with its own g_REVERBFXMODULES, NFSC 0x65de88) ---- */
typedef struct { short gw, gd, aw, ad, fo, fi; } XmVerb;
static const XmVerb k_xm_verb[2][12] = {
    { { -300, 0, -300, 0, 120, 120 }, { -300, 0, -300, 0, 120, 120 }, { -300, 0, -300, 0, 120, 120 }, { -300, 0, -300, 0, 120, 120 },
      { -300, 0, -300, 0, 120, 120 }, { -100, 0, -300, 0, 300, 120 }, { -300, 0, -300, 0, 120, 120 }, { -1200, 0, -1200, 0, 120, 120 },
      { -1200, 0, -1200, 0, 120, 120 }, { -1200, 0, -1200, 0, 120, 120 }, { -1200, 0, -1200, 0, 120, 120 }, { -300, 0, -300, 0, 120, 120 } },
    { { -300, 0, -300, 0, 120, 120 }, { -300, 0, -300, 0, 120, 120 }, { -300, 0, -300, 0, 120, 120 }, { -300, 0, -300, 0, 120, 120 },
      { -300, 0, -300, 0, 120, 120 }, { 0, -200, 0, -200, 300, 120 }, { 0, -200, 0, -200, 120, 120 }, { -1300, 0, -1300, 0, 120, 120 },
      { -1600, 0, -1600, 0, 120, 120 }, { -1600, 0, -1600, 0, 120, 120 }, { -1300, 0, -1300, 0, 120, 120 }, { -300, 0, -300, 0, 120, 120 } },
};
typedef struct {
    int game, type, target, intun, fout, fin, tog, init;
    float rt, rlen;                             /* ReflRamp: linear 0..1 over FadeOut / FadeIn ms */
    float cw[2], cd[2], tw[2], td[2];           /* [Ginsu, AEMS] current / target wet and dry */
    int gw, gd, aw, ad;                         /* m_GinsuWetVol, m_GinsuDryVol, m_AEMSWetVol, m_AEMSDryVol (Q15) */
} XmTun;
static XmTun g_xtun;
static float xm_fdb(int db) { return (float)xm_q15_db(db) / 32767.0f; }   /* GetFloatFromHundredthsdB */
static void xt_set(XmTun *t, int type)       /* SetCurrentReverbType(type, 0) */
{
    t->fout = 1; t->target = type;
    t->rt = 0.0f; t->rlen = (float)k_xm_verb[t->game][t->type].fo * 0.001f;
    for (int i = 0; i < 2; i++) { t->tw[i] = 0.0f; t->td[i] = 1.0f; }
}
/* zone: the port's SFXCTL_Tunnel zone (g_tun_type: 0 none, 6/7 overpass, 20 garage, other = tunnel) */
static void xt_update(XmTun *t, int game, int zone, float dt)
{
    if (!t->init || t->game != game) {         /* InitSFX: RVRB_SIMPLE_TUNNEL, dry; then the city verb (RVRB_CITYOPEN) */
        memset(t, 0, sizeof *t);
        t->init = 1; t->game = game; t->type = t->target = 5;
        for (int i = 0; i < 2; i++) { t->cd[i] = t->td[i] = 1.0f; }
        xt_set(t, 9);
    }
    int in = zone != 0;
    if (in && !t->intun) xt_set(t, zone == 6 || zone == 7 ? 6 : zone == 20 ? 3 : 5);   /* overpass SML / garage / tunnel */
    else if (!in && t->intun) xt_set(t, 9);                                           /* EndTunnelVerb */
    t->intun = in;
    t->rt += dt;
    float rv = t->rlen > 0.0f ? (t->rt >= t->rlen ? 1.0f : t->rt / t->rlen) : 1.0f;
    int fin = t->rlen <= 0.0f || t->rt >= t->rlen;
    const XmVerb *v;
    if (t->fout) {
        if (fin) {
            t->fin = 1; t->type = t->target; t->fout = 0;
            t->rt = 0.0f; t->rlen = (float)k_xm_verb[game][t->type].fi * 0.001f; rv = 0.0f;
            for (int i = 0; i < 2; i++) { t->cw[i] = t->tw[i]; t->cd[i] = t->td[i]; }
            v = &k_xm_verb[game][t->type];
            int gw = v->gw < -10000 ? -10000 : v->gw > 0 ? 0 : v->gw, aw = v->aw < -10000 ? -10000 : v->aw > 0 ? 0 : v->aw;
            t->tw[0] = xm_fdb(gw); t->tw[1] = xm_fdb(aw); t->td[0] = xm_fdb(v->gd); t->td[1] = xm_fdb(v->ad);
        }
    } else if (t->fin && fin) {
        t->fin = 0;
        for (int i = 0; i < 2; i++) { t->cw[i] = t->tw[i]; t->cd[i] = t->td[i]; }
    }
    float w[2], d[2];
    for (int i = 0; i < 2; i++) {
        if (t->fout || t->fin) { w[i] = (t->tw[i] - t->cw[i]) * rv + t->cw[i]; d[i] = (t->td[i] - t->cd[i]) * rv + t->cd[i]; }
        else {
#define XSM(c, g) ((g) > (c) + 0.25f ? (c) + 0.25f : (g) < (c) - 0.25f ? (c) - 0.25f : (g))
            t->cw[i] = XSM(t->cw[i], t->tw[i]); t->cd[i] = XSM(t->cd[i], t->td[i]);
#undef XSM
            w[i] = t->cw[i]; d[i] = t->cd[i];
        }
    }
    t->gw = (int)(w[0] * 32767.0f); t->gd = (int)(d[0] * 32767.0f); t->aw = (int)(w[1] * 32767.0f); t->ad = (int)(d[1] * 32767.0f);
    if (t->tog) {                               /* bToggleOffset */
        t->aw = t->aw + 1 > 0x7fff ? 0x7fff : t->aw + 1; t->gw = t->gw + 1 > 0x7fff ? 0x7fff : t->gw + 1;
        t->tog = 0;
    } else t->tog = 1;
}
/* SFXCTL_Tunnel::UpdateMixerOutputs into an instance's CTL 6 */
static void xt_outputs(const XmTun *t, int *o, int zone, int player)
{
    for (int i = 0; i < 5; i++) o[i] = 0;
    if (player) { o[5] = t->ad; o[6] = t->aw; }
    if (!zone) return;
    if (zone == 20) o[2] = 0x7fff; else if (zone == 6 || zone == 7) o[1] = 0x7fff; else o[0] = 0x7fff;
    o[3] = 0x7fff;
}

/* ---- the add-on cars' instances and their inputs ---- */
static XmInst g_xpl;                          /* the player's car (state 2 of its game) */
static XmInst g_xai[CARSFX_AI_MAX];           /* AI car k (state 3) */
static int g_xpl_game = -1, g_xai_game[CARSFX_AI_MAX], g_xdrag, g_xdrift;
static const AcMixAttr *xm_attr_scan(const char *car)
{
    for (size_t k = 0; k < sizeof k_mixattr / sizeof *k_mixattr; k++) if (!strcmp(k_mixattr[k].name, car)) return &k_mixattr[k];
    return NULL;
}
/* the last 8 names looked up (main thread: carsfx only): one strcmp a call instead of a table scan */
static const AcMixAttr *xm_attr(const char *car)
{
    static char cn[8][32]; static const AcMixAttr *ca[8]; static int nc, rr;
    if (!car) return NULL;
    for (int i = 0; i < nc; i++) if (!strcmp(cn[i], car)) {
#ifdef OPENUG2_SIM_PRE_H
        xm_ab_check(ca[i] == xm_attr_scan(car));
#endif
        return ca[i];
    }
    const AcMixAttr *a = xm_attr_scan(car);
    if (strlen(car) < sizeof cn[0]) { int i = nc < 8 ? nc++ : (rr++ & 7); snprintf(cn[i], sizeof cn[i], "%s", car); ca[i] = a; }
    return a;
}
/* the race's map choice (carsfx_race_begin): a drag race takes MAPOUTPUTDRG, a drift event mapoutputdrift */
static void xm_race(int drag, int drift)
{
    g_xdrag = drag; g_xdrift = drift;
    g_xpl_game = -1;
    for (int k = 0; k < CARSFX_AI_MAX; k++) { g_xai_game[k] = -1; xm_reset(&g_xai[k], NULL); }
    xm_reset(&g_xpl, NULL);
}
static int xm_game_of(const char *car) { const AcMixAttr *a = xm_attr(car); return a ? a->carbon : -1; }
static XmInst *xm_inst(XmInst *x, int *have, int game)
{
    if (game < 0) return NULL;
    if (*have != game) {
        *have = game;
        xm_reset(x, xm_load(game, game ? g_xdrift : g_xdrag) ? &g_xms[game][x == &g_xpl ? 0 : 1] : NULL);
    }
    return x->s ? x : NULL;
}
/* SFXCTL_3DObjPos (GenerateSinglePlayerMix + UpdateDoppler) into CTL `ci`: pos / vel the object's */
typedef struct { float cd, kd; int have; float pcam[2]; } XmPosSt;
static void xm_pos(XmInst *x, int ci, XmPosSt *ps, const float pos[2], const float vel[2], const CarSfxListener *L, float dt)
{
    int *o = x->ctl[ci];
    o[3] = (int)azimuth(pos, L->cam, L->cam_fwd);
    float dcam = hypotf(pos[0] - L->cam[0], pos[1] - L->cam[1]), dcar = hypotf(pos[0] - L->car[0], pos[1] - L->car[1]);
    o[1] = (int)(dcam * 100.0f);
    o[2] = (int)azimuth(pos, L->car, L->car_fwd);
    o[0] = (int)(dcar * 100.0f);
    float cv[2] = { 0.0f, 0.0f };                 /* the camera's velocity (its position's change) */
    if (ps->have && dt > 0.0f) { cv[0] = (L->cam[0] - ps->pcam[0]) / dt; cv[1] = (L->cam[1] - ps->pcam[1]) / dt; }
    ps->pcam[0] = L->cam[0]; ps->pcam[1] = L->cam[1];
    float vk = hypotf(vel[0] - L->car_vel[0], vel[1] - L->car_vel[1]), vc = hypotf(vel[0] - cv[0], vel[1] - cv[1]);
    if (ps->have && ps->kd > dcar) vk = -vk;      /* closing in: negative */
    if (ps->have && ps->cd > dcam) vc = -vc;
    int f = (o[15] | 1);
    if ((o[13] < 0 && vk > 0.0f) || (o[13] > 0 && vk < 0.0f)) f |= (int)0x80000000u;
    if ((o[14] < 0 && vc > 0.0f) || (o[14] > 0 && vc < 0.0f)) f |= 0x40000000;
    o[15] = f;
    o[13] = (int)(vk * 100.0f); o[14] = (int)(vc * 100.0f);
    ps->kd = dcar; ps->cd = dcam; ps->have = 1;
}
/* SFXCTL_Physics::UpdateMixerOutputs (AIPhysics the same) into CTL 0 */
static void xm_phys(XmInst *x, float mph, float prpm, int acc, int wheels, int pov)
{
    int *o = x->ctl[0];
    mph = fabsf(mph);
#define XCL(v) ((v) < 0 ? 0 : (v) > 0x7fff ? 0x7fff : (v))
    o[0] = XCL((int)(mph * 1092.2334f)); o[1] = XCL((int)(mph * 546.1167f));
    o[2] = XCL((int)(mph * 327.66998f)); o[3] = XCL((int)(mph * 234.05f));
    o[4] = XCL((int)((10000.0f - prpm) * 3.6407778f));
#undef XCL
    o[10] = acc ? 0x7fff : 0;
    o[5] = (int)((float)wheels * 32767.0f);
    int tg = pov == 0 ? 0 : pov == 1 ? 4000 : 0x7fff;   /* GetPOV: 0 bumper, 1 hood, else the chase views */
    o[6] = tg > o[6] + 0x3fff ? o[6] + 0x3fff : tg < o[6] - 0x3fff ? o[6] - 0x3fff : tg;
    o[7] = o[8] = 0; o[11] = 0;
}
/* SFXCTL_Engine::UpdateParams' attribute volumes into CTL 4 */
static void xm_engattr(XmInst *x, const AcMixAttr *a)
{
    int *o = x->ctl[4];
    o[0] = 0; o[1] = 0; o[3] = 0;                 /* engine upgrade level 0, no compression, no Touge */
    o[2] = a ? (int)a->mvol : 0x7fff;
    o[4] = a ? (int)(a->carbon ? a->evol : 0) : 0;
    o[5] = a ? (int)(a->carbon ? a->xvol : 0) : 0;
}
static int xm_pov(int mode) { return mode == 1 ? 0 : mode == 2 ? 1 : 2; }   /* L->mode 1 bumper, 2 hood */
static int xm_cam(int mode) { return mode >= 0 && mode <= 4 ? mode : 0; }    /* eCamStates: 0 default, 1 bumper, 2 hood (incar), 3 jump, 4 NIS */

/* the player's add-on car, once a frame before player_ee: its state 2 instance from the listener */
static XmPosSt g_xpl_pos[2];
static void xm_player(const char *car, const CarSfxListener *L, float dt)
{
    XmInst *x = xm_inst(&g_xpl, &g_xpl_game, xm_game_of(car));
    int game = g_xpl_game < 0 ? 0 : g_xpl_game;
    xt_update(&g_xtun, game, g_tun_type, dt);
    if (!x) return;
    float prpm; int acc, updis, shift; float dlast, dthr;
    if (!audio_addon_ctl(&prpm, &acc, &updis, &shift, &dlast, &dthr)) { prpm = 1000.0f; acc = 0; updis = shift = 0; dlast = 0.0f; dthr = 0.0f; }
    int wheels = 0;
    for (int i = 0; i < 4; i++) wheels += L->pwheels && L->pcontact[i] ? 1 : 0;
    xm_phys(x, L->pspeed * 2.2369363f, prpm, acc, wheels, xm_pov(L->mode));
    xm_engattr(x, xm_attr(car));
    {   /* SFXCTL_HybridMotor::UpdateMixerOutputs o1: the last rpm change's share of AccelDeltaRPMThreshold */
        int *o = x->ctl[5];
        float pc = dthr > 0.0f ? 1.0f - (dthr - fabsf(dlast)) / dthr : 0.0f;
        pc = pc < 0.0f ? 0.0f : pc > 1.0f ? 1.0f : pc;
        int tg = (int)(pc * 32767.0f), v = tg > o[1] + 3000 ? o[1] + 3000 : tg < o[1] - 3000 ? o[1] - 3000 : tg;
        if (!shift && wheels > 0) o[1] = v;
    }
    x->obj[3][7] = updis ? 0x7fff : 0;           /* CARSFX_Shift o7: the up-shift's disengage */
    xt_outputs(&g_xtun, x->ctl[6], g_tun_type, 1);
    {   /* SFXCTL_3DCarPos (the car) and SFXCTL_3DRearPos (2 m behind it; in the chase views no closer than
           1 m to the camera) */
        xm_pos(x, 7, &g_xpl_pos[0], L->car, L->car_vel, L, dt);
        float fl = hypotf(L->car_fwd[0], L->car_fwd[1]), fx = fl > 0 ? L->car_fwd[0] / fl : 1.0f, fy = fl > 0 ? L->car_fwd[1] / fl : 0.0f;
        float off = 2.0f;
        if (xm_pov(L->mode) > 1) { float db = hypotf(L->car[0] - L->cam[0], L->car[1] - L->cam[1]) - 1.0f; if (db < off) off = db; }
        float rp[2] = { L->car[0] - fx * off, L->car[1] - fy * off };
        xm_pos(x, 8, &g_xpl_pos[1], rp, L->car_vel, L, dt);
    }
    xm_eval(x, dt, xm_cam(L->mode));
#ifdef OPENUG2_SIM_PRE_H
    {   static float lg; static int lm = -1;
        if (XM_TRACE && ((lg += dt) >= 1.0f || lm != L->mode)) {
            lg = 0.0f; lm = L->mode;
            if (!game) printf("[xmix] mw player view %d: Ginsu vol %d (x%.3f) EE vol %d (x%.3f) az %d pitch %d lpf %d tranny %d (x%.3f) "
                              "tunnel wet %d dry %d\n", L->mode, xm_vol(x, 2, 2), (double)xm_rel(x, 2, 2), xm_vol(x, 2, 1),
                              (double)xm_rel(x, 2, 1), xm_az(x, 2, 0), xm_pitch(x, 2, 4), xm_vol(x, 2, 5), xm_vol(x, 2, 3),
                              (double)xm_rel(x, 2, 3), g_xtun.aw, g_xtun.ad);
            else printf("[xmix] cb player view %d: eng vol %d/%d (x%.3f) exh vol %d/%d (x%.3f) az %d/%d pitch %d lpf %d/%d tranny %d "
                        "tunnel wet %d dry %d\n", L->mode, xm_vol(x, 2, 2), xm_vol(x, 2, 3), (double)xm_rel(x, 2, 2), xm_vol(x, 2, 5),
                        xm_vol(x, 2, 6), (double)xm_rel(x, 2, 5), xm_az(x, 2, 0), xm_az(x, 2, 1), xm_pitch(x, 2, 7), xm_vol(x, 2, 8),
                        xm_vol(x, 2, 9), xm_vol(x, 2, 4), g_xtun.aw, g_xtun.ad);
        }
    }
#endif
}
/* AI car k (an add-on car's state 3 instance): its own position and speed; NULL = not an add-on car */
static XmPosSt g_xai_pos[CARSFX_AI_MAX][2];
static XmInst *xm_ai(int k, const char *car, const CarSfxCar *c, float erpm, int acc, const CarSfxListener *L, float dt)
{
    XmInst *x = k >= 0 && k < CARSFX_AI_MAX ? xm_inst(&g_xai[k], &g_xai_game[k], xm_game_of(car)) : NULL;
#ifdef OPENUG2_SIM_PRE_H
    {   static int once[CARSFX_AI_MAX];
        if (k >= 0 && k < CARSFX_AI_MAX && !once[k]) { once[k] = 1; printf("[xmix] ai %d %s: game %d map %s\n", k, car, xm_game_of(car), x ? "yes" : "no"); }
    }
#endif
    if (!x) return NULL;
    int w = 0; for (int i = 0; i < 4; i++) w += c->contact[i] ? 1 : 0;
    xm_phys(x, c->speed * 2.2369363f, erpm, acc, w, 2);
    xm_engattr(x, xm_attr(car));
    xt_outputs(&g_xtun, x->ctl[6], 0, 0);        /* the AI car's own tunnel zone is not tracked: outside */
    xm_pos(x, 7, &g_xai_pos[k][0], c->pos, c->vel, L, dt);
    float fl = hypotf(c->fwd[0], c->fwd[1]), fx = fl > 0 ? c->fwd[0] / fl : 1.0f, fy = fl > 0 ? c->fwd[1] / fl : 0.0f;
    float rp[2] = { c->pos[0] - fx * 2.0f, c->pos[1] - fy * 2.0f };   /* SFXCTL_3DAIRearPos: 2 m behind */
    xm_pos(x, 8, &g_xai_pos[k][1], rp, c->vel, L, dt);
    xm_eval(x, dt, xm_cam(L->mode));
#ifdef OPENUG2_SIM_PRE_H
    {   static float lg[CARSFX_AI_MAX];
        if (XM_TRACE && (lg[k] += dt) >= 1.0f) {
            lg[k] = 0.0f;
            float d = hypotf(c->pos[0] - L->cam[0], c->pos[1] - L->cam[1]);
            if (g_xai_game[k] == 0) printf("[xmix] ai %d %s mw view %d dist %.0f: vol %d az %d pitch %d lpf %d\n", k, car, L->mode,
                                           (double)d, xm_vol(x, 0, 1), xm_az(x, 0, 0), xm_pitch(x, 0, 4), xm_vol(x, 0, 5));
            else printf("[xmix] ai %d %s cb view %d dist %.0f: eng %d exh %d az %d/%d pitch %d lpf %d/%d\n", k, car, L->mode, (double)d,
                        xm_vol(x, 2, 2), xm_vol(x, 2, 5), xm_az(x, 2, 0), xm_az(x, 2, 1), xm_pitch(x, 2, 7), xm_vol(x, 2, 8), xm_vol(x, 2, 9));
        }
    }
#endif
    return x;
}
