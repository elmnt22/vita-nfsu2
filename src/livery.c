/* livery.c -- add-on car liveries, the game-neutral side (livery.h): which backend a car uses,
   the livery.txt test switch and the overlay the renderer takes. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "livery.h"
#include "livery_cb.h"
#include "addcar.h"

#define LIVERY_TXT "ux0:data/NFSU2/livery.txt"

static unsigned (*g_clock)(void);
void livery_set_clock(unsigned (*ms)(void)) { g_clock = ms; }
unsigned livery_now(void) { return g_clock ? g_clock() : 0; }

/* the add-on car's source folder (its game's CARS/<src>) */
static const char *src_of(const char *car, int *game)
{
    int i = addcar_index(car);
    *game = i >= 0 ? addcar_game(i) : 0;
    return i >= 0 ? addcar_src(i) : NULL;
}

int livery_game(const char *car)
{
    int g; const char *s = src_of(car, &g);
    return s && (g == LIVERY_GAME_MW || g == LIVERY_GAME_CARBON) ? g : LIVERY_GAME_NONE;
}

int livery_available(const char *car)
{
    static char logged[ADDCAR_MAX][24]; static int nlogged;
    int g; const char *s = src_of(car, &g);
    if (!s || (g != LIVERY_GAME_MW && g != LIVERY_GAME_CARBON)) return 0;
    if (g == LIVERY_GAME_MW ? livery_mw_available(s) : livery_cb_available(s)) return 1;
    for (int i = 0; i < nlogged; i++) if (!strcmp(logged[i], car)) return 0;
    if (nlogged < ADDCAR_MAX) snprintf(logged[nlogged++], sizeof logged[0], "%s", car);
    if (g == LIVERY_GAME_CARBON)
        printf("livery: %s: no expansion/carbon/GLOBAL/GLOBALB.BUN livery tables: no liveries for it (looks as before)\n", car);
    else printf("livery: %s: no expansion/mw/CARS/%s/VINYLS.BIN: no liveries for it (looks as before)\n", car, s);
    return 0;
}

int livery_build(const char *car, const LiverySpec *spec, unsigned char *rgba, unsigned char *cover)
{
    int g; const char *s = src_of(car, &g);
    if (!s || !spec || g != spec->game) return 0;
    if (g == LIVERY_GAME_MW) return livery_mw_build(s, spec, rgba, cover);
    if (g == LIVERY_GAME_CARBON) return livery_cb_build(s, spec, rgba, cover);
    return 0;
}

int livery_base_colour(const LiverySpec *spec, unsigned char rgba[4])
{
    if (spec && spec->game == LIVERY_GAME_MW) return livery_mw_base_colour(spec, rgba);
    if (spec && spec->game == LIVERY_GAME_CARBON) return livery_cb_base_colour(spec, rgba);
    return 0;
}

int livery_presets(const char *car, LiveryPreset *out, int cap)
{
    int g; const char *s = src_of(car, &g);
    if (s && g == LIVERY_GAME_CARBON) return livery_cbdb_presets(s, out, cap);
    if (!s || g != LIVERY_GAME_MW) return 0;
    return livery_mwdb_presets(s, out, cap);
}
int livery_preset_find(int game, const char *name, LiveryPreset *out)
{
    if (game == LIVERY_GAME_CARBON) return livery_cbdb_preset_find(name, out);
    return game == LIVERY_GAME_MW ? livery_mwdb_preset_find(name, out) : 0;
}
uint32_t livery_part_by_name(int game, int kind, const char *name)
{
    if (game == LIVERY_GAME_CARBON) return livery_cbdb_part_by_name(kind, name);
    return game == LIVERY_GAME_MW ? livery_mwdb_part_by_name(kind, name) : 0;
}
const char *livery_part_name(int game, uint32_t hash)
{
    if (game == LIVERY_GAME_CARBON) return livery_cbdb_part_name(hash);
    return game == LIVERY_GAME_MW ? livery_mwdb_part_name(hash) : "-";
}
uint32_t livery_spec_key(const LiverySpec *spec)
{
    return spec && spec->game == LIVERY_GAME_CARBON ? livery_cb_key(spec) : 0;
}
int livery_pending(const char *car, const LiverySpec *spec)
{
    int g; const char *s = src_of(car, &g);
    return s && spec && g == LIVERY_GAME_CARBON && spec->game == g ? livery_cb_pending(s, spec) : 0;
}

static int eqi(const char *a, const char *b) {
    for (; *a && *b; a++, b++) if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return 0;
    return !*a && !*b;
}

int livery_test_spec(const char *car, LiverySpec *out)
{
    int game = livery_game(car);
    if (!game) return 0;
    FILE *f = fopen(LIVERY_TXT, "rb");
    if (!f) return 0;
    char line[512]; int found = 0;
    while (!found && fgets(line, sizeof line, f)) {
        char tok[12][64]; int n = 0;
        for (char *p = strtok(line, " \t\r\n"); p && n < 12; p = strtok(NULL, " \t\r\n")) snprintf(tok[n++], sizeof tok[0], "%s", p);
        if (n < 3 || tok[0][0] == '#' || !eqi(tok[0], car)) continue;
        LiverySpec s; memset(&s, 0, sizeof s); s.game = game;
        if (eqi(tok[1], "preset")) {
            LiveryPreset pr;
            if (!livery_preset_find(game, tok[2], &pr)) { printf("livery: %s: livery.txt: no preset %s\n", car, tok[2]); continue; }
            s = pr.spec;
            int k = 3;
            if (k + 1 < n && eqi(tok[k], "paint")) s.paint = livery_part_by_name(game, 'p', tok[k + 1]);
        } else if (eqi(tok[1], "vinyl")) {
            s.vinyl = livery_part_by_name(game, 'v', tok[2]);
            if (!s.vinyl) { printf("livery: %s: livery.txt: no vinyl %s\n", car, tok[2]); continue; }
            int k = 3;
            for (int j = 0; j < 3 && k < n && !eqi(tok[k], "paint"); j++, k++) {
                if (strcmp(tok[k], "-") && !(s.colour[j] = livery_part_by_name(game, 'c', tok[k])))
                    printf("livery: %s: livery.txt: no vinyl colour %s (slot left empty)\n", car, tok[k]);
            }
            if (k + 1 < n && eqi(tok[k], "paint") && !(s.paint = livery_part_by_name(game, 'p', tok[k + 1])))
                printf("livery: %s: livery.txt: no paint %s (the car's own paint)\n", car, tok[k + 1]);
            snprintf(s.preset, sizeof s.preset, "custom");
        } else if (eqi(tok[1], "layers") && game == LIVERY_GAME_CARBON) {
            /* Carbon: one token per layer, bottom first: NAME[,tx,ty,rot,shear,sx,sy[,m]][@NN:S:V..]
               (livery_cbdb.c cbdb_parse_layer), then optionally "paint <SWATCH>" */
            int k = 2;
            for (; k < n && !eqi(tok[k], "paint") && s.cb_n < LIVERY_CB_LAYERS; k++) {
                int r = cbdb_parse_layer(tok[k], &s.cb[s.cb_n]);
                if (!r) { printf("livery: %s: livery.txt: no vinyl %s (layer skipped)\n", car, tok[k]); continue; }
                if (r & 2) s.cb_mirror |= 1u << s.cb_n;
                s.cb_n++;
            }
            if (k + 1 < n && eqi(tok[k], "paint") && !(s.paint = livery_part_by_name(game, 'p', tok[k + 1])))
                printf("livery: %s: livery.txt: no paint %s (the car's own paint)\n", car, tok[k + 1]);
            if (!s.cb_n) continue;
            s.vinyl = s.cb[0].vinyl;
            snprintf(s.preset, sizeof s.preset, "custom");
        } else continue;
        *out = s; found = 1;
    }
    fclose(f);
    return found;
}

/* ---- decals ---- */
int livery_decal_keys(const LiverySpec *spec, uint32_t key[LIVERY_DECAL_ZONES][LIVERY_DECAL_SLOTS])
{
    memset(key, 0, sizeof(uint32_t) * LIVERY_DECAL_ZONES * LIVERY_DECAL_SLOTS);
    return spec && spec->game == LIVERY_GAME_MW ? livery_mwdb_decal_keys(spec, key) : 0;
}
int livery_shared_tex(int game, uint32_t key, LiveryTex *out)
{
    memset(out, 0, sizeof *out);
    return game == LIVERY_GAME_MW ? livery_mw_shared_tex(key, out) : 0;
}
void livery_tex_free(LiveryTex *t) { if (t) { free(t->data); memset(t, 0, sizeof *t); } }

/* ---- the Car Shop's menus ---- */
int livery_vinyl_groups(int game, LiveryGroup *out, int cap)
{
    if (game == LIVERY_GAME_CARBON) return livery_cbdb_vinyl_groups(out, cap);
    return game == LIVERY_GAME_MW ? livery_mwdb_vinyl_groups(out, cap) : 0;
}
int livery_vinyls(const char *car, LiveryItem *out, int cap)
{
    int g; const char *s = src_of(car, &g);
    if (s && g == LIVERY_GAME_CARBON) return livery_cb_available(s) ? livery_cbdb_vinyls(s, out, cap) : 0;
    if (!s || g != LIVERY_GAME_MW || !livery_mw_available(s)) return 0;
    return livery_mwdb_vinyls(s, out, cap);
}
int livery_colour_list(int game, int kind, LiveryItem *out, int cap)
{
    if (game == LIVERY_GAME_CARBON) return livery_cbdb_colour_list(kind, out, cap);
    return game == LIVERY_GAME_MW ? livery_mwdb_colour_list(kind, out, cap) : 0;
}
int livery_vinyl_slots(int game, uint32_t vinyl, LiverySlot *out, int cap)
{
    return game == LIVERY_GAME_CARBON ? livery_cbdb_vinyl_slots(vinyl, out, cap) : 0;
}
const char *livery_decal_zone_label(int game, int zone)
{
    return game == LIVERY_GAME_MW ? livery_mwdb_zone_label(zone) : "";
}
int livery_decal_list(int game, int zone, int digits, LiveryItem *out, int cap)
{
    return game == LIVERY_GAME_MW ? livery_mwdb_decal_list(zone, digits, out, cap) : 0;
}
void livery_menu_free(void) { livery_mwdb_menu_free(); livery_cbdb_menu_free(); }
