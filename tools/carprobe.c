/* carprobe -- load one car GEOMETRY.BIN through the port's own car parser
 * (n2_load_car, stock config) and list what it would draw. Used to check
 * carconv output (World Expansion: Cars) against a native UG2 car.
 * usage: carprobe GEOMETRY.BIN [TEXTURES.BIN] */
#include "../src/nfsu2.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s GEOMETRY.BIN [TEXTURES.BIN]\n", argv[0]); return 2; }
    long len = 0, tl = 0;
    unsigned char *d = n2_read_file(argv[1], &len);
    if (!d) { fprintf(stderr, "cannot read %s\n", argv[1]); return 1; }
    uint32_t keys[2048]; int nk = 0;
    if (argc > 2) {
        unsigned char *t = n2_read_file(argv[2], &tl);
        if (t) nk = n2_car_tex_keys(t, tl, keys, 2048);
    }
    if (getenv("CARPROBE_KEYS")) {
        unsigned char *t = n2_read_file(argv[2], &tl);
        for (int i = 0; i < nk; i++) {
            N2Tex tx; int ok = n2_load_car_tex_by_key(t, tl, keys[i], &tx);
            long sum = 0, cnt = 0;
            if (ok && tx.rgb) for (long k = 0; k < (long)tx.w * tx.h; k++) { sum += tx.rgb[k*3] + tx.rgb[k*3+1] + tx.rgb[k*3+2]; cnt += 3; }
            printf("  key %08x ok %d %dx%d dxt %d avg %ld%c", keys[i], ok, tx.w, tx.h, tx.dxtfmt, cnt ? sum / cnt : -1, 10);
        }
    }
    N2Scene s;
    n2_car_compact = getenv("CARPROBE_NATIVE") == NULL;
    int n = n2_load_car(d, len, &s, nk ? keys : NULL, nk, NULL);
    long tris = 0, verts = 0; int notex = 0;
    float bb[6] = { 1e9f, -1e9f, 1e9f, -1e9f, 1e9f, -1e9f };
    for (int i = 0; i < s.count; i++) {
        N2Mesh *m = s.meshes + i;
        tris += m->nidx / 3; verts += m->nverts;
        if (!m->texkey) notex++;
        float mb[6]; n2_mesh_bbox(m, mb);
        for (int k = 0; k < 6; k += 2) { if (mb[k] < bb[k]) bb[k] = mb[k]; if (mb[k+1] > bb[k+1]) bb[k+1] = mb[k+1]; }
        if (getenv("CARPROBE_ALL") || mb[0] < -2.6f || mb[1] > 2.6f)
            printf("  %3d %-28.28s tris %5d lod %d part %d mount %d mat %08x tex %08x\n", i, m->aname, m->nidx / 3,
                   m->lodtag, m->car_part, m->car_mount, m->car_material, m->texkey);
    }
    /* CARPROBE_RESOLVE="a.bin;b.bin;...": for each mesh texture key not in the car's pack, the first
       of these packs that has it (the add-on cars' shared textures check) */
    if (getenv("CARPROBE_RESOLVE")) {
        char lst[2048]; snprintf(lst, sizeof lst, "%s", getenv("CARPROBE_RESOLVE"));
        unsigned char *pk[8]; long pl[8]; int np = 0;
        for (char *t = strtok(lst, ";"); t && np < 8; t = strtok(NULL, ";")) { pk[np] = n2_read_file(t, &pl[np]); np++; }
        unsigned char *ct = argc > 2 ? n2_read_file(argv[2], &tl) : NULL;
        uint32_t seen[1024]; int ns = 0, miss = 0;
        for (int i = 0; i < s.count; i++) {
            uint32_t k = s.meshes[i].texkey; int dup = 0;
            if (!k) continue;
            for (int j = 0; j < ns; j++) if (seen[j] == k) dup = 1;
            if (dup || ns >= 1024) continue;
            seen[ns++] = k;
            N2Tex tx; int where = -1;
            if (ct && n2_load_car_tex_by_key(ct, tl, k, &tx)) where = 0;
            for (int p = 0; where < 0 && p < np; p++) if (pk[p] && n2_load_car_tex_by_key(pk[p], pl[p], k, &tx)) where = p + 1;
            if (where != 0) printf("  tex %08x %-24.24s -> %s%d\n", k, s.meshes[i].aname, where < 0 ? "MISSING " : "pack ", where);
            if (where < 0) miss++;
        }
        printf("resolve: %d keys, %d missing\n", ns, miss);
    }
    printf("%s: %d meshes, %ld tris, %ld verts, %d without texture key, %d TPK keys; box x %.2f..%.2f y %.2f..%.2f z %.2f..%.2f\n",
           argv[1], n, tris, verts, notex, nk, bb[0], bb[1], bb[2], bb[3], bb[4], bb[5]);
    return 0;
}
