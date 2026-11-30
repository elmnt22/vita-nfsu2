/* cbai_gin.inc (included from audio.c): a Carbon add-on opponent's engine as NFSC.exe plays it.
   Carbon's AI racers run the player's engine object (CARSFX_DualGinsuEng on SFXCTL_HybridNGEngine /
   SFXCTL_HybridMotor fed by SFXCTL_AIPhysics, AIShifting and 3DCarPos): the car's own en_ + ex_ Gnsu20
   sweeps, accel and decel each, four voices in the same hyb_tick mix the player's car takes, the rpm
   through SFXCTL_Engine's redline dip and Average(3), the levels / pan / pitch / low pass from the
   circuit mixmap's AI state (xmix.inc, carsfx.c: OBJ2 slots 2 / 5 vol, 0 / 1 azimuth, 7 pitch, 8 / 9
   low pass). Behind one switch for A/B: 0 = the old loops cut from the same sweeps (sweep_bank). */
#ifndef OPENUG2_CB_AI_GINSU
#define OPENUG2_CB_AI_GINSU 1
#endif
typedef struct { GinsuSweep sw[2][2]; const AcHyb *h; int ok; unsigned long bytes; } CbgBank;   /* [layer][accel, decel] */
typedef struct { EngineSynthState *e; int bank; float trr, gs[2], lz[2]; } CbgVoice;
static CbgBank g_cbgb[AUDIO_ADDON_AIBANKS];
static CbgVoice g_cbgv[8];                      /* the AI car voices (g_carvoice 0..CARSFX_AI_MAX-1) */
int audio_cbai_gin(int b) { b -= 3; return b >= 0 && b < AUDIO_ADDON_AIBANKS && g_cbgb[b].ok; }
static unsigned long cbg_sweep_bytes(const GinsuSweep *s) {
    return (unsigned long)s->total_samples * 2ul + (unsigned long)(s->n_rpm + 1) * 4ul + (unsigned long)(s->n_grain + 1) * 4ul;
}
static void cbg_free_bank(int b) {   /* inside audio_hold */
    CbgBank *k = &g_cbgb[b];
    for (int v = 0; v < 8; v++) if (g_cbgv[v].bank == 3 + b) g_cbgv[v].bank = -1;
    for (int L = 0; L < 2; L++) for (int a = 0; a < 2; a++) free_sweep(&k->sw[L][a]);
    memset(k, 0, sizeof *k);
}
/* bank b: the car's four sweeps; the per-voice state (malloc'd once, the first time a Carbon bank loads) */
static int cbg_load_bank(int b, const char *car) {
    cbg_free_bank(b);
#if OPENUG2_CB_AI_GINSU
    CbgBank *k = &g_cbgb[b];
    const AcHyb *h = car ? addcar_hyb(car) : NULL;
    if (!h) return 0;
    char acl[512], dcl[512];
    for (int L = 0; L < 2; L++)
        if (!addcar_engine_gin(car, L, acl, dcl, sizeof acl) || !gin_load(acl, &k->sw[L][0]) || !gin_load(dcl, &k->sw[L][1])) {
            printf("car sounds: AI bank %d (%s): Carbon Ginsu layer %d missing, the loops play\n", 3 + b, car, L);
            cbg_free_bank(b);
            return 0;
        }
    int nv = 0;
    for (int v = 0; v < 8; v++) {
        if (!g_cbgv[v].e) { g_cbgv[v].e = (EngineSynthState *)calloc(1, sizeof(EngineSynthState)); g_cbgv[v].bank = -1; }
        nv += g_cbgv[v].e != NULL;
    }
    if (nv < 8) { cbg_free_bank(b); return 0; }
    k->h = h; k->ok = 1;
    for (int L = 0; L < 2; L++) for (int a = 0; a < 2; a++) k->bytes += cbg_sweep_bytes(&k->sw[L][a]);
    printf("car sounds: AI bank %d = add-on %s: Carbon 4-voice Ginsu, sweeps %lu KB + %lu KB per voice playing it "
           "(%lu KB for the 8 voices, once)\n", 3 + b, car, k->bytes / 1024ul, (unsigned long)sizeof(EngineSynthState) / 1024ul,
           (unsigned long)sizeof(EngineSynthState) * 8ul / 1024ul);
    return 1;
#else
    (void)car;
    return 0;
#endif
}
/* a voice taking bank `bank`: its own Ginsu states on the bank's sweeps (the sweeps are shared, read only) */
static void cbg_bind(CbgVoice *cv, int bank) {
    const CbgBank *k = &g_cbgb[bank - 3];
    EngineSynthState *e = cv->e;
    memset(e, 0, sizeof *e);
    e->gin.accel_sweep = k->sw[0][0]; e->gin.decel_sweep = k->sw[0][1];
    e->gin2.accel_sweep = k->sw[1][0]; e->gin2.decel_sweep = k->sw[1][1];
    gin_ready(&e->gin); gin_ready(&e->gin2);
    e->hyb = k->h;
    cv->bank = bank; cv->trr = -1.0f; cv->gs[0] = cv->gs[1] = 0.0f; cv->lz[0] = cv->lz[1] = 0.0f;
}
/* audio thread: voice v's buffer when it plays a Carbon Ginsu bank; 0 = not one (the loop mixer plays) */
static int cbg_mix(int v, float *acc, float *side, int n) {
    AudioCarVoice *av = &g_carvoice[v];
    int bank = av->bank;
    if (v < 0 || v >= 8 || bank < 3 || bank >= 3 + AUDIO_ADDON_AIBANKS || !g_cbgb[bank - 3].ok) return 0;
    CbgVoice *cv = &g_cbgv[v];
    if (!cv->e) return 0;
    float g1[2] = { av->on ? av->xg[0] : 0.0f, av->on ? av->xg[1] : 0.0f };
    if (g1[0] < 1e-4f && g1[1] < 1e-4f && cv->gs[0] < 1e-4f && cv->gs[1] < 1e-4f) { cv->gs[0] = cv->gs[1] = 0.0f; cv->bank = -1; return 1; }
    if (cv->bank != bank) cbg_bind(cv, bank);
    EngineSynthState *e = cv->e;
    Ginsu20State *g = &e->gin;
    const float rs_in = av->rs < 1000.0f ? 1000.0f : av->rs > 10000.0f ? 10000.0f : av->rs, thr = av->thr;
    const int ns = av->ns;
    float pm = av->xpm; if (!(pm > 0.25f && pm < 4.0f)) pm = 1.0f;
    float al[2], km[2], ks[2];
    for (int L = 0; L < 2; L++) {
        float fc = av->xlpf[L];
        al[L] = fc >= 20000.0f ? 1.0f : 1.0f - expf(-6.2831853f * (fc > 50.0f ? fc : 50.0f) / 44100.0f);
        float p = av->xpan[L]; km[L] = 1.0f; ks[L] = 0.0f;
        if (p > 1e-3f || p < -1e-3f) {
            if (p > 1.0f) p = 1.0f; if (p < -1.0f) p = -1.0f;
            float a = (p + 1.0f) * 0.785398f, gl = cosf(a) * 1.414214f, gr = sinf(a) * 1.414214f;
            km[L] = 0.5f * (gl + gr); ks[L] = 0.5f * (gr - gl);
        }
        if (g1[L] > 4.0f) g1[L] = 4.0f;
    }
    float dg[2] = { (g1[0] - cv->gs[0]) / (float)n, (g1[1] - cv->gs[1]) / (float)n };
    const float lvl = 0.55f * 0.6f;   /* the player's Gnsu20 scale (0.55) at a mid master volume, as the loops' 0.6 */
    for (int i = 0; i < n; i++) {
        float trr = -1.0f;
        if (g->navg == 0 || ++g->tick >= 735) {     /* the 60 Hz sound update, as the player's car */
            g->tick = 0;
            float rs = rs_in, rec = rs;
            if (!g->redline) { if (rs > 9800.0f) { g->redline = 1; g->saw_up = 1; g->saw = 0.0f; } }
            else if (rs < 9800.0f) g->redline = 0;
            if (g->redline) {
                float tg = g->saw_up ? 200.0f : 0.0f;
                g->saw = g->saw + 50.0f < tg ? g->saw + 50.0f : g->saw - 50.0f > tg ? g->saw - 50.0f : tg;
                if (g->saw == tg) g->saw_up = !g->saw_up;
                rec = rs - g->saw;
            }
            if (!g->navg) { g->avg[0] = g->avg[1] = g->avg[2] = rec; g->navg = 1; }
            else { g->avg[0] = g->avg[1]; g->avg[1] = g->avg[2]; g->avg[2] = rec; }
            trr = hyb_clamp01(((g->avg[0] + g->avg[1] + g->avg[2]) / 3.0f - 1000.0f) / 9000.0f);
            hyb_tick(e, rs, thr, ns);
        }
        float hw0[2] = { e->hl[0].o38 / 32767.0f, e->hl[0].o3c / 32767.0f }, hw1[2] = { e->hl[1].o38 / 32767.0f, e->hl[1].o3c / 32767.0f };
        g_gin_pmul = pm;
        float s0 = gin_layer(g, trr, 0.0f, hw0), s1 = gin_layer(&e->gin2, trr, 0.0f, hw1);
        g_gin_pmul = 1.0f;
        cv->lz[0] += (s0 - cv->lz[0]) * al[0]; cv->lz[1] += (s1 - cv->lz[1]) * al[1];
        cv->gs[0] += dg[0]; cv->gs[1] += dg[1];
        float a = cv->lz[0] * cv->gs[0] * lvl, b = cv->lz[1] * cv->gs[1] * lvl;
        acc[i] += a * km[0] + b * km[1];
        side[i] += a * ks[0] + b * ks[1];
    }
    cv->gs[0] = g1[0]; cv->gs[1] = g1[1];
    return 1;
}
