/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "deform.h"

#include "simmath.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The game's constants of the operations (sub_58A830): a dent reaches |v| + 0.12 m from its point; the trim (type 1)
   leaves every vertex within 7.5 cm of its rest place (0.005625 its square, as the game compares). */
#define DENT_REACH_ADD 0.12f
#define TRIM_LEN 0.075f
#define TRIM_LEN2 0.0056250002f

/* ---- the settings (sub_58F0A0) ---- */

static const char *skip_space(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

/* "Key=(a, b, c, d)" or "Key=a" on one line (its comment after // left out): the values read, up to 4. */
static int line_values(const char *line, const char *key, float *v, int max) {
    size_t n = strlen(key);
    const char *p = skip_space(line);
    int got = 0;
    if (strncasecmp(p, key, n) != 0) return -1;
    p = skip_space(p + n);
    if (*p != '=') return -1;
    p++;
    while (got < max) {
        char *end;
        float x;
        while (*p == ' ' || *p == '\t' || *p == '(' || *p == ',') p++;
        if (!*p || *p == ')' || (p[0] == '/' && p[1] == '/')) break;
        x = strtof(p, &end);
        if (end == p) break;
        v[got++] = x;
        p = end;
    }
    return got;
}

static DeformSphere *sphere_push(DeformSphere **list, int *n) {
    DeformSphere *grown = realloc(*list, (size_t)(*n + 1) * sizeof(DeformSphere));
    if (!grown) return 0;
    *list = grown;
    memset(&grown[*n], 0, sizeof(DeformSphere));
    return &grown[(*n)++];
}

void deform_settings_read(DeformSettings *s, const char *text) {
    float restriction = 1.0f, def = 1.0f;
    memset(s, 0, sizeof(*s));
    while (text && *text) {
        char line[256];
        size_t len = 0;
        float v[4];
        while (*text && *text != '\n' && *text != '\r') {
            if (len + 1 < sizeof(line)) line[len++] = *text;
            text++;
        }
        while (*text == '\n' || *text == '\r') text++;
        line[len] = 0;
        /* The game reads these keys on any line of the file (sub_60B4C0 for each line, no section): DefaultLimit's last
           value, each RestrictionLimit for the spheres after it, each sphere in its order. */
        if (line_values(line, "DefaultLimit", v, 1) == 1) {
            def = v[0];
        } else if (line_values(line, "RestrictionLimit", v, 1) == 1) {
            restriction = v[0];
        } else if (line_values(line, "RestrictionSphere", v, 4) == 4) {
            DeformSphere *sp = sphere_push(&s->restrict_s, &s->nrestrict);
            if (sp) {
                memcpy(sp->c, v, sizeof(sp->c));
                sp->r2 = v[3] * v[3];
                sp->lim2 = restriction * restriction;
            }
        } else if (line_values(line, "ForceFieldSphere", v, 4) == 4) {
            DeformSphere *sp = sphere_push(&s->field, &s->nfield);
            if (sp) {
                memcpy(sp->c, v, sizeof(sp->c));
                sp->r2 = v[3] * v[3];
            }
        }
    }
    s->lim2 = def * def;
    s->lim_max = sqrtf(s->lim2);
}

void deform_settings_free(DeformSettings *s) {
    free(s->restrict_s);
    free(s->field);
    memset(s, 0, sizeof(*s));
}

float deform_limit2(const DeformSettings *s, const float rest[3]) {
    float l = s->lim2;
    int i;
    for (i = 0; i < s->nrestrict; i++) {
        const DeformSphere *sp = &s->restrict_s[i];
        float dx = sp->c[0] - rest[0], dy = sp->c[1] - rest[1], dz = sp->c[2] - rest[2];
        if (dx * dx + (dy * dy + dz * dz) < sp->r2 && sp->lim2 < l) l = sp->lim2;
    }
    return l;
}

/* ---- the list (sub_58CD40, sub_58A830) ---- */

static int op_same(const DeformOp *a, const DeformOp *b) {
    return a->type == b->type && a->time == b->time && a->p[0] == b->p[0] && a->p[1] == b->p[1] && a->p[2] == b->p[2] &&
           a->v[0] == b->v[0] && a->v[1] == b->v[1] && a->v[2] == b->v[2] && a->len == b->len;
}

void deform_list_clear(DeformList *l) {
    l->time = 0.0f;
    l->n = 0;
}

void deform_list_to(DeformList *l, float t, int from_hint, DeformPlan *plan) {
    int k = 0;
    plan->reset = 0;
    plan->t = t;
    if (t >= l->time) {
        k = from_hint;
        if (k < 0) {
            /* The first operation after the time the vertices are at. */
            for (k = 0; k < l->n && !(l->time < l->op[k].time); k++) {
            }
        }
    } else {
        /* Back in time: only when an operation done lies between t and the list's time, the vertices start again from
           their rest places and every operation up to t is done again. */
        for (k = 0; k < l->n && !(t < l->op[k].time && l->time >= l->op[k].time); k++) {
        }
        if (k == l->n) {
            l->time = t;
            plan->from = l->n;
            return;
        }
        plan->reset = 1;
        k = 0;
    }
    l->time = t;
    plan->from = k;
}

void deform_list_put(DeformList *l, const DeformOp *op, DeformPlan *plan) {
    int i, k;
    /* A repair of either kind (sub_58CFC0, sub_58D010) is put only in a list that holds an operation. */
    if (op->type != DEFORM_DENT && l->n == 0) {
        plan->reset = 0;
        plan->from = 0;
        plan->t = op->time;
        return;
    }
    for (i = 0; i < l->n; i++) {
        if (op_same(&l->op[i], op)) {
            deform_list_to(l, op->time, -1, plan);
            return;
        }
    }
    if (l->n == DEFORM_OPS) {
        /* The full list loses its least useful operation: a trim that follows a repair of either kind, a full repair at
           its head or after another full repair, else its smallest dent; the first of equals. */
        float best = 3.4028235e38f;
        int drop = 0;
        for (i = 0; i < DEFORM_OPS; i++) {
            const DeformOp *o = &l->op[i];
            float score = 1.7014117e38f;
            if (o->type == DEFORM_DENT) score = o->len;
            else if (o->type == DEFORM_TRIM && i > 0 && (l->op[i - 1].type == DEFORM_TRIM || l->op[i - 1].type == DEFORM_REPAIR)) score = -1.0f;
            else if (o->type == DEFORM_REPAIR && (i == 0 || l->op[i - 1].type == DEFORM_REPAIR)) score = -1.0f;
            if (score < best) {
                best = score;
                drop = i;
            }
        }
        memmove(&l->op[drop], &l->op[drop + 1], (size_t)(l->n - drop - 1) * sizeof(DeformOp));
        l->n--;
    }
    for (k = 0; k < l->n && !(l->op[k].time > op->time); k++) {
    }
    memmove(&l->op[k + 1], &l->op[k], (size_t)(l->n - k) * sizeof(DeformOp));
    l->op[k] = *op;
    l->n++;
    deform_list_to(l, op->time, k, plan);
}

int deform_plan_any(const DeformList *l, const DeformPlan *plan) {
    int k;
    if (plan->reset) return 1;
    for (k = plan->from; k < l->n; k++) {
        if (plan->t >= l->op[k].time) return 1;
    }
    return 0;
}

/* ---- the vertices (sub_58A010, sub_58A830) ---- */

int deform_field_lists(const DeformSettings *s, const float *rest, int rest_stride, const float *lim2, int n, int **field_at, int **field_v) {
    int f, i, total = 0, *at, *list = 0;
    *field_at = 0;
    *field_v = 0;
    if (s->nfield <= 0) return 0;
    at = malloc((size_t)(s->nfield + 1) * sizeof(int));
    if (!at) return -1;
    for (int pass = 0; pass < 2; pass++) {
        total = 0;
        for (f = 0; f < s->nfield; f++) {
            const DeformSphere *sp = &s->field[f];
            float r = sqrtf(sp->r2);
            at[f] = total;
            for (i = 0; i < n; i++) {
                const float *q = rest + (size_t)i * (size_t)rest_stride;
                float dx = q[0] - sp->c[0], dy = q[1] - sp->c[1], dz = q[2] - sp->c[2], reach = sqrtf(lim2[i]) + r;
                if (reach * reach > dx * dx + dy * dy + dz * dz) {
                    if (pass) list[total] = i;
                    total++;
                }
            }
        }
        at[s->nfield] = total;
        if (!pass) {
            if (total == 0) break;
            list = malloc((size_t)total * sizeof(int));
            if (!list) {
                free(at);
                return -1;
            }
        }
    }
    *field_at = at;
    *field_v = list;
    return total;
}

void deform_reset(DeformSet *set) {
    int i;
    for (i = 0; i < set->n; i++) {
        float *q = set->pos + (size_t)i * (size_t)set->stride;
        const float *r = set->rest + (size_t)i * (size_t)set->rest_stride;
        q[0] = r[0];
        q[1] = r[1];
        q[2] = r[2];
    }
}

float deform_reach(const DeformRule *rule, const DeformOp *op) {
    float rho = op->len + DENT_REACH_ADD;
    if (rule && rule->crush > 1.0f) rho *= rule->crush;
    return rho;
}

/* A moved vertex that entered a ForceFieldSphere goes back along its way from its rest place to the sphere's surface,
   the crossing nearer its rest place (one that started inside: its rest place). */
static void field_push(const DeformSphere *sp, float *q, const float *r) {
    float d[3], o[3], a, b, c2, reff2, disc, sq, k, t1, t2, t, d2;
    int j;
    if (q[0] == r[0] && q[1] == r[1] && q[2] == r[2]) return;
    d2 = (q[0] - sp->c[0]) * (q[0] - sp->c[0]) + ((q[1] - sp->c[1]) * (q[1] - sp->c[1]) + (q[2] - sp->c[2]) * (q[2] - sp->c[2]));
    if (!(d2 > 0.0f && d2 < sp->r2)) return;
    for (j = 0; j < 3; j++) {
        d[j] = q[j] - r[j];
        o[j] = r[j] - sp->c[j];
    }
    c2 = o[0] * o[0] + o[1] * o[1] + o[2] * o[2];
    reff2 = sp->r2 > c2 ? c2 : sp->r2;
    a = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    b = 2.0f * (d[0] * o[0] + d[1] * o[1] + d[2] * o[2]);
    if (a == 0.0f) return;
    disc = b * b - (c2 - reff2) * a * 4.0f;
    if (disc < 0.0f) return;
    sq = sqrtf(disc);
    k = -1.0f / (a + a);
    t1 = (sq + b) * k;
    t2 = (b - sq) * k;
    t = fabsf(t2) > fabsf(t1) ? t1 : t2;
    for (j = 0; j < 3; j++) q[j] = d[j] * t + r[j];
}

int deform_apply(const DeformSettings *s, const DeformRule *rule, DeformSet *set, const DeformOp *op) {
    int i, j, moved = 0;
    /* Type 2: every vertex at its rest place; type 1: every vertex within 7.5 cm of it (sub_58A830). */
    if (op->type == DEFORM_REPAIR) {
        deform_reset(set);
        return set->n;
    }
    if (op->type == DEFORM_TRIM) {
        for (i = 0; i < set->n; i++) {
            float *q = set->pos + (size_t)i * (size_t)set->stride;
            const float *r = set->rest + (size_t)i * (size_t)set->rest_stride;
            float o0 = q[0] - r[0], o1 = q[1] - r[1], o2 = q[2] - r[2], m2 = o2 * o2 + o1 * o1 + o0 * o0;
            if (m2 > TRIM_LEN2) {
                float f = TRIM_LEN / sqrtf(m2);
                q[0] = o0 * f + r[0];
                q[1] = o1 * f + r[1];
                q[2] = o2 * f + r[2];
                moved++;
            }
        }
        return moved;
    }
    if (op->type != DEFORM_DENT || !(op->len > 0.0f)) return 0;
    {
        float rho = op->len + DENT_REACH_ADD, rho2 = rho * rho, inv = 1.0f / rho, nh[3];
        float crush = rule && rule->crush > 1.0f ? rule->crush : 1.0f;
        int port = rule && (rule->bell || crush > 1.0f || rule->folds > 0.0f || rule->yield);
        for (j = 0; j < 3; j++) nh[j] = op->v[j] / op->len;
        for (i = 0; i < set->n; i++) {
            float *q = set->pos + (size_t)i * (size_t)set->stride;
            const float *r = set->rest + (size_t)i * (size_t)set->rest_stride;
            float e0 = q[0] - op->p[0], e1 = q[1] - op->p[1], e2 = q[2] - op->p[2], d2 = e0 * e0 + (e1 * e1 + e2 * e2), o0, o1, o2, m2;
            if (!port) {
                /* The game's: (1 - d / rho) v. */
                float f;
                if (!(rho2 > d2)) continue;
                f = 1.0f - sqrtf(d2) * inv;
                q[0] = op->v[0] * f + q[0];
                q[1] = op->v[1] * f + q[1];
                q[2] = op->v[2] * f + q[2];
            } else {
                /* The port's (DeformRule): the distance shortened along the push inwards, the weight's shape, the folds,
                   the depth a vertex already has. */
                float along = e0 * nh[0] + e1 * nh[1] + e2 * nh[2], dm2 = d2, sn, w;
                if (crush > 1.0f && along > 0.0f) {
                    float a2 = along / crush;
                    dm2 = d2 - along * along + a2 * a2;
                    if (dm2 < 0.0f) dm2 = 0.0f;
                }
                if (!(rho2 > dm2)) continue;
                sn = sqrtf(dm2) * inv;
                w = rule->bell ? (1.0f - sn * sn) * (1.0f - sn * sn) : 1.0f - sn;
                if (rule->folds > 0.0f && rule->fold_len > 0.0f) {
                    w *= 1.0f + rule->folds * sim_cosf(6.2831853f * along / rule->fold_len);
                    if (w < 0.0f) w = 0.0f;
                }
                if (rule->yield) {
                    float want = w * op->len, now = (q[0] - r[0]) * nh[0] + (q[1] - r[1]) * nh[1] + (q[2] - r[2]) * nh[2], step = want - now;
                    if (!(step > 0.0f)) continue;
                    for (j = 0; j < 3; j++) q[j] += nh[j] * step;
                } else {
                    for (j = 0; j < 3; j++) q[j] = op->v[j] * w + q[j];
                }
            }
            moved++;
            /* Held within its limit of its rest place. */
            o0 = q[0] - r[0];
            o1 = q[1] - r[1];
            o2 = q[2] - r[2];
            m2 = o2 * o2 + o1 * o1 + o0 * o0;
            if (m2 > set->lim2[i]) {
                float f = sqrtf(set->lim2[i] / m2);
                q[0] = o0 * f + r[0];
                q[1] = o1 * f + r[1];
                q[2] = f * o2 + r[2];
            }
        }
    }
    /* Then each ForceFieldSphere, in the file's order, over the vertices it can reach (every moved one of them). */
    if (set->field_at && set->field_v) {
        int f;
        for (f = 0; f < s->nfield; f++) {
            int k;
            for (k = set->field_at[f]; k < set->field_at[f + 1]; k++) {
                int v = set->field_v[k];
                field_push(&s->field[f], set->pos + (size_t)v * (size_t)set->stride, set->rest + (size_t)v * (size_t)set->rest_stride);
            }
        }
    }
    return moved;
}
