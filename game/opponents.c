/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "opponents.h"

#include "common.h"
#include "gamerand.h"
#include "particles.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The game's merge sort on a list (sub_4703F0 and the vehicles' list sort): the first half is n / 2 elements, and on a
   tie the element of the right half goes first. */
typedef int (*Cmp)(int a, int b, const void *ctx);

static void merge_sort(int *a, int *tmp, int n, Cmp cmp, const void *ctx) {
    int h, i, j, k;
    if (n < 2) return;
    h = n / 2;
    merge_sort(a, tmp, h, cmp, ctx);
    merge_sort(a + h, tmp, n - h, cmp, ctx);
    for (i = 0, j = h, k = 0; i < h && j < n;) tmp[k++] = cmp(a[i], a[j], ctx) < 0 ? a[i++] : a[j++];
    while (i < h) tmp[k++] = a[i++];
    while (j < n) tmp[k++] = a[j++];
    memcpy(a, tmp, (size_t)n * sizeof(int));
}

static int cmp_description(int a, int b, const void *ctx) {
    const OppCandidate *c = ctx;
    return strcasecmp(c[a].description ? c[a].description : "", c[b].description ? c[b].description : "");
}

static int cmp_key(int a, int b, const void *ctx) {
    const float *key = ctx;
    return key[a] < key[b] ? -1 : (key[a] > key[b] ? 1 : 0);
}

/* A class is a whole word of Classes, without case. */
static int has_class(const char *classes, const char *cls) {
    size_t n = strlen(cls);
    const char *p = classes ? classes : "";
    if (!n) return 0;
    while (*p) {
        const char *s;
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        s = p;
        while (*p && *p != ' ' && *p != '\t' && *p != ',') p++;
        if ((size_t)(p - s) == n && strncasecmp(s, cls, n) == 0) return 1;
    }
    return 0;
}

int opponents_draw(const OppCandidate *cands, int nc, int n, const char *const *taken, int nt, const char *plr_vehicle,
                   const OppCap *caps, int ncaps, OppTalent talent, void *ctx, int *out) {
    int *order, *tmp, *weight, *count, *drawn, d, i, k;
    float *key;
    if (nc <= 0 || n <= 0) return 0;
    order = xmalloc((size_t)nc * sizeof(int));
    tmp = xmalloc((size_t)(nc > n ? nc : n) * sizeof(int));
    weight = xmalloc((size_t)nc * sizeof(int));
    count = xmalloc((size_t)(ncaps > 0 ? ncaps : 1) * sizeof(int));
    drawn = xmalloc((size_t)n * sizeof(int));
    key = xmalloc((size_t)n * sizeof(float));
    /* The candidates by Description, without case (sub_47C580). */
    for (i = 0; i < nc; i++) order[i] = i;
    merge_sort(order, tmp, nc, cmp_description, cands);
    /* Starting weights: + 2 for each vehicle already taken, + 1 more when it is also the player file's. */
    for (i = 0; i < nc; i++) {
        weight[i] = 0;
        for (k = 0; k < nt; k++) {
            if (taken[k] && strcasecmp(taken[k], cands[i].path) == 0) {
                weight[i] += 2;
                if (plr_vehicle && strcasecmp(taken[k], plr_vehicle) == 0) weight[i] += 1;
            }
        }
    }
    /* The classes' counters start with the vehicles already taken. */
    for (k = 0; k < ncaps; k++) {
        count[k] = 0;
        for (i = 0; i < nt; i++) {
            int c;
            for (c = 0; c < nc; c++) {
                if (taken[i] && strcasecmp(taken[i], cands[c].path) == 0) {
                    if (has_class(cands[c].classes, caps[k].cls)) count[k]++;
                    break;
                }
            }
        }
    }
    for (d = 0; d < n; d++) {
        int m, c, pick = -1, at;
        /* A class over its most raises its candidates by 1024 per car too many. */
        for (k = 0; k < ncaps; k++) {
            int e = count[k] - caps[k].most;
            if (e <= 0) continue;
            for (i = 0; i < nc; i++) {
                if (!has_class(cands[i].classes, caps[k].cls)) continue;
                while (weight[i] < e * 1024) weight[i] += 1024;
            }
        }
        m = weight[order[0]];
        for (i = 1; i < nc; i++) {
            if (weight[order[i]] < m) m = weight[order[i]];
        }
        for (i = 0, c = 0; i < nc; i++) c += weight[order[i]] == m;
        at = game_rand() % c;
        for (i = 0; i < nc; i++) {
            if (weight[order[i]] != m) continue;
            if (at-- == 0) {
                pick = order[i];
                break;
            }
        }
        weight[pick] += 2;
        for (k = 0; k < ncaps; k++) {
            if (has_class(cands[pick].classes, caps[k].cls)) count[k]++;
        }
        drawn[d] = pick;
        /* Its key (sub_46CD80): QualifyingAbility + u x 0.4 - 0.2 with the shared table's next u; 1.0 without a talent. */
        {
            float q = 0;
            if (cands[pick].driver && cands[pick].driver[0] && talent && talent(cands[pick].driver, &q, ctx)) {
                key[d] = q + particles_u() * 0.4f - 0.2f;
            } else {
                key[d] = 1.0f;
            }
        }
    }
    /* The final order: the keys ascending, ties the right first (sub_471480). */
    for (d = 0; d < n; d++) tmp[d] = d;
    {
        int *idx = xmalloc((size_t)n * sizeof(int)), *t2 = xmalloc((size_t)n * sizeof(int));
        for (d = 0; d < n; d++) idx[d] = d;
        merge_sort(idx, t2, n, cmp_key, key);
        for (d = 0; d < n; d++) out[d] = drawn[idx[d]];
        free(idx);
        free(t2);
    }
    free(order);
    free(tmp);
    free(weight);
    free(count);
    free(drawn);
    free(key);
    return n;
}
