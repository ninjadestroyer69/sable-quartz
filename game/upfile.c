/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "upfile.h"

#include "common.h"
#include "fsutil.h"

#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* A line of the file up to its end ("\n", "\r\n" or "\r"), cut at cap - 1 characters. */
static const char *up_next_line(const char *p, char *out, size_t cap) {
    size_t n = 0;
    while (*p && *p != '\n' && *p != '\r') {
        if (n + 1 < cap) out[n++] = *p;
        p++;
    }
    if (*p == '\r') p++;
    if (*p == '\n') p++;
    out[n] = 0;
    return p;
}

/* A line as the game's reader of the upgrade file leaves it before comparing it (sub_60AE60): its leading blanks off;
   outside quotes the line's end characters are dropped, a "//" ends it, a blank between parentheses is dropped and
   every other character is upper-cased; its trailing blanks off. Returns what the reader answers: 0 a line to read, 1
   an empty one, 2 one that ends with '}', 3 a comment alone (a comment after some text: 0). */
static int up_game_line(const char *raw, char *out, size_t cap) {
    const char *p = raw;
    size_t n = 0;
    int quoted = 0, paren = 0, slash = 0, comment = 0;
    while (isspace((unsigned char)*p)) p++;
    for (; *p && n + 1 < cap; p++) {
        char c = *p;
        if (c == '"') quoted = !quoted;
        if (!quoted) {
            if (c != '/') slash = 0;
            if (c == '\n' || c == '\r') continue;
            if (c == '(') {
                paren++;
            } else if (c == ')') {
                paren--;
            } else if (c == '/') {
                if (slash) {
                    n--; /* the first '/' goes, the comment starts */
                    comment = 1;
                    break;
                }
                slash = 1;
            } else {
                if (paren && isspace((unsigned char)c)) continue;
                c = (char)toupper((unsigned char)c);
            }
        }
        out[n++] = c;
    }
    while (n > 1 && isspace((unsigned char)out[n - 1])) n--;
    out[n] = 0;
    if (comment) return n ? 0 : 3;
    if (!n || out[n - 1] == ' ') return 1;
    return out[n - 1] == '}' ? 2 : 0;
}

/* The key of a normalised line: its text before its first '=' (leading '=' passed over), compared without case. */
static const char *up_game_key(const char *norm, const char *key) {
    const char *eq;
    size_t k = strlen(key);
    while (*norm == '=') norm++;
    eq = strchr(norm, '=');
    if (!eq || (size_t)(eq - norm) != k || strncasecmp(norm, key, k) != 0) return 0;
    return eq + 1;
}

/* "Key=value" as the game's reader matches it (sub_60B1B0): the value the first run after the '=' with no quote. 0 when
   the key is another or there is no value. */
static int up_game_pair(const char *norm, const char *key, char *value, size_t cap) {
    const char *v = up_game_key(norm, key);
    size_t n = 0;
    if (!v) return 0;
    while (*v == '"') v++;
    while (v[n] && v[n] != '"') n++;
    if (!n) return 0;
    if (n >= cap) n = cap - 1;
    memcpy(value, v, n);
    value[n] = 0;
    return 1;
}

/* A number of the key (sub_60B3B0, sub_60B4C0, sub_60B240): its value read as a number; 0 when the key is another. */
static int up_game_num(const char *norm, const char *key, double *out) {
    const char *v = up_game_key(norm, key);
    if (!v) return 0;
    while (*v == '"' || *v == ' ' || *v == '\t') v++;
    *out = strtod(v, 0);
    return 1;
}

/* A type or class name as an AIList or TrackConfig line writes it: trimmed, without its quotes. */
static void up_name(char *dst, size_t cap, const char *src) {
    char buf[128], *s;
    str_copy(buf, sizeof(buf), src);
    s = str_trim(buf);
    if (*s == '"') {
        char *q;
        s++;
        q = strchr(s, '"');
        if (q) *q = 0;
    }
    str_copy(dst, cap, str_trim(s));
}

static void buf_add(char **text, size_t *len, size_t *cap, const char *s, size_t n) {
    if (*len + n + 2 > *cap) {
        *cap = (*len + n + 2) * 2;
        *text = xrealloc(*text, *cap);
    }
    memcpy(*text + *len, s, n);
    *len += n;
    (*text)[*len] = 0;
}

/* The lines of one level's list, gathered in the file's order before the levels are numbered by type. */
enum { L_HDV, L_CPIT, L_SFX, L_GEN, L_DESC };
typedef struct GLine {
    int level;
    unsigned char list;
    size_t off, len;
} GLine;

typedef struct GLevel {
    char name[64];
    int type, price, class_score;
    size_t minc_off, minc_len;
} GLevel;

static void gline_add(GLine **gl, int *n, int *cap, int level, int list, size_t off, size_t len) {
    if (*n == *cap) {
        *cap = *cap ? 2 * *cap : 256;
        *gl = xrealloc(*gl, (size_t)*cap * sizeof(**gl));
    }
    (*gl)[*n].level = level;
    (*gl)[*n].list = (unsigned char)list;
    (*gl)[*n].off = off;
    (*gl)[*n].len = len;
    (*n)++;
}

/* UpgradeType= names the type (found again by its name, case ignored, else added); UpgradeLevel= a level of the current
   type (found again by its name, else added after the others); every line after it belongs to that level up to the next
   UpgradeLevel line, past the next UpgradeType line too. In a type: Incremental, ResaleValue. In a level: Picture,
   Description (each line appended), MinimumClass, Price, ClassScore, IconLevel, then the four lists: GEN=<TOKEN>=value
   (the token between '<' and '>', the value after the '=' that follows it, from its first quote when it has one, up to
   the next quote), SFX=, HDV=, CPIT= (its five characters). UpgradeClass= names a class; when it is new, the lines
   after it up to an empty one or one ending with '}' are its own: MaxScoreForClass, and an AILIST line with its
   "Type=level" lines up to the same end (sub_5863E0: the first number of the value). DisplayClassOverride,
   BaseVehiclePrice, UnlockExperience anywhere else. */
void upfile_load(UpFile *u, const char *path) {
    uint8_t *data = 0;
    size_t size = 0, tlen = 0, tcap = 0;
    char *tmp = 0;
    GLine *gl = 0;
    GLevel *lev;
    int ngl = 0, cap_gl = 0, nlev = 0, cur_type = -1, cur_level = -1, in_class = 0, in_list = 0, cls = -1, t, k, i;
    int raw_types = 0;
    char raw_type[UP_TYPES][48];
    unsigned char raw_inc[UP_TYPES];
    float raw_resale[UP_TYPES];
    const char *cursor;
    u->types = u->levels = u->classes = u->picks = 0;
    u->len = u->clen = u->slen = u->glen = u->nlen = 0;
    u->base_price = u->unlock_exp = 0;
    u->display_class[0] = 0;
    u->packages = 0;
    if (!path || !path[0] || !read_file(path, &data, &size)) return;
    data = xrealloc(data, size + 1);
    data[size] = 0;
    lev = xmalloc(sizeof(GLevel) * UP_LEVELS);
    for (cursor = (const char *)data; *cursor;) {
        char line[768], norm[768], value[256];
        double num;
        int code, list;
        size_t before;
        cursor = up_next_line(cursor, line, sizeof(line));
        code = up_game_line(line, norm, sizeof(norm));
        if (in_list) {
            /* An AILIST's line: "Type=level" (sub_5863E0), up to an empty line or one ending with '}'. */
            char *eq;
            if (code == 1 || code == 2) {
                in_list = 0;
                continue;
            }
            if (code == 0 && (eq = strchr(norm, '=')) != 0 && cls >= 0 && u->picks < UP_PICKS) {
                *eq = 0;
                up_name(u->pick[u->picks].type, sizeof(u->pick[0].type), norm);
                u->pick[u->picks].level = atoi(eq + 1);
                u->picks++;
                u->cls_picks[cls]++;
            }
            continue;
        }
        if (in_class) {
            /* A new class's own lines, up to an empty line or one ending with '}'. */
            if (code == 1 || code == 2) in_class = 0;
            else if (code == 0 && strcasecmp(norm, "AILIST") == 0) in_list = 1;
            else if (code == 0 && cls >= 0 && up_game_num(norm, "MaxScoreForClass", &num)) u->cls_max[cls] = (int)num;
            continue;
        }
        if (code != 0) continue;
        if (up_game_pair(norm, "UpgradeType", value, sizeof(value))) {
            for (t = 0; t < raw_types && strcasecmp(raw_type[t], value) != 0; t++) {
            }
            if (t == raw_types) {
                if (t >= UP_TYPES) continue;
                str_copy(raw_type[t], sizeof(raw_type[t]), value);
                raw_inc[t] = 0;
                raw_resale[t] = 0.5f;
                raw_types++;
            }
            cur_type = t;
        } else if (up_game_pair(norm, "UpgradeClass", value, sizeof(value))) {
            for (k = 0; k < u->classes && strcasecmp(u->cls[k], value) != 0; k++) {
            }
            if (k == u->classes && k < UP_CLASSES) {
                str_copy(u->cls[k], sizeof(u->cls[k]), value);
                u->cls_first[k] = u->picks;
                u->cls_picks[k] = 0;
                u->cls_max[k] = -1;
                u->classes++;
                cls = k;
                in_class = 1;
            }
            continue;
        } else if (up_game_pair(norm, "DisplayClassOverride", value, sizeof(value))) {
            str_copy(u->display_class, sizeof(u->display_class), value);
        } else if (up_game_num(norm, "BaseVehiclePrice", &num)) {
            u->base_price = (int)num;
        } else if (up_game_num(norm, "UnlockExperience", &num)) {
            u->unlock_exp = (int)num;
        }
        if (cur_type < 0) continue;
        if (up_game_pair(norm, "UpgradeLevel", value, sizeof(value))) {
            for (k = 0; k < nlev && !(lev[k].type == cur_type && strcasecmp(lev[k].name, value) == 0); k++) {
            }
            if (k == nlev) {
                if (nlev >= UP_LEVELS) continue;
                memset(&lev[k], 0, sizeof(lev[k]));
                str_copy(lev[k].name, sizeof(lev[k].name), value);
                lev[k].type = cur_type;
                lev[k].class_score = -1;
                nlev++;
            }
            cur_level = k;
            continue;
        }
        if (up_game_key(norm, "Instance")) {
            /* The GEN's instance the type changes (the menus' showroom): not read here. */
        } else if (up_game_num(norm, "Incremental", &num)) {
            raw_inc[cur_type] = num != 0.0 || strncasecmp(up_game_key(norm, "Incremental"), "TRUE", 4) == 0;
        } else if (up_game_num(norm, "ResaleValue", &num)) {
            raw_resale[cur_type] = (float)num;
        }
        if (cur_level < 0) continue;
        list = -1;
        before = tlen;
        if (up_game_key(norm, "Picture")) {
        } else if (up_game_pair(norm, "Description", value, sizeof(value))) {
            buf_add(&tmp, &tlen, &tcap, value, strlen(value));
            list = L_DESC;
        } else if (up_game_pair(norm, "MinimumClass", value, sizeof(value))) {
            lev[cur_level].minc_off = tlen;
            lev[cur_level].minc_len = strlen(value);
            buf_add(&tmp, &tlen, &tcap, value, lev[cur_level].minc_len);
        } else if (up_game_num(norm, "Price", &num)) {
            lev[cur_level].price = (int)num;
        } else if (up_game_num(norm, "ClassScore", &num)) {
            lev[cur_level].class_score = (int)num;
        } else if (up_game_key(norm, "IconLevel")) {
        } else if (strncmp(norm, "GEN=", 4) == 0) {
            /* GEN=<TOKEN>=value: without a '<', a '>' and an '=' after it, no token. */
            char *lt = strchr(norm + 4, '<'), *gt = lt ? strchr(lt + 1, '>') : 0, *eq = gt ? strchr(gt, '=') : 0, *v, *q;
            size_t vn = 0;
            if (!eq) continue;
            v = eq + 1;
            if ((q = strchr(eq, '"')) != 0) v = q + 1;
            while (v[vn] && v[vn] != '"') vn++;
            buf_add(&tmp, &tlen, &tcap, lt + 1, (size_t)(gt - lt - 1));
            buf_add(&tmp, &tlen, &tcap, "\n", 1);
            buf_add(&tmp, &tlen, &tcap, v, vn);
            buf_add(&tmp, &tlen, &tcap, "\n", 1);
            list = L_GEN;
        } else {
            size_t skip = strncmp(norm, "SFX=", 4) == 0 || strncmp(norm, "HDV=", 4) == 0 ? 4 : strncmp(norm, "CPIT=", 5) == 0 ? 5 : 0;
            if (!skip) continue;
            list = norm[0] == 'S' ? L_SFX : norm[0] == 'H' ? L_HDV : L_CPIT;
            buf_add(&tmp, &tlen, &tcap, norm + skip, strlen(norm + skip));
            buf_add(&tmp, &tlen, &tcap, "\n", 1);
        }
        if (list >= 0) gline_add(&gl, &ngl, &cap_gl, cur_level, list, before, tlen - before);
    }
    free(data);
    /* The types that have a level (the game drops the others), their levels numbered in their order, each level's lines
       together in its lists. */
    for (t = 0; t < raw_types; t++) {
        int have = 0, nt;
        for (k = 0; k < nlev && !have; k++) have = lev[k].type == t;
        if (!have) continue;
        nt = u->types++;
        str_copy(u->type[nt], sizeof(u->type[nt]), raw_type[t]);
        u->incremental[nt] = raw_inc[t];
        u->resale[nt] = raw_resale[t];
        u->type_first[nt] = u->levels;
        u->type_levels[nt] = 0;
        for (k = 0; k < nlev; k++) {
            int lv;
            if (lev[k].type != t) continue;
            lv = u->levels++;
            u->type_levels[nt]++;
            u->price[lv] = lev[k].price;
            u->class_score[lv] = lev[k].class_score;
            u->name_off[lv] = u->nlen;
            buf_add(&u->ntext, &u->nlen, &u->ncap, lev[k].name, strlen(lev[k].name));
            u->nlen++;
            u->minc_off[lv] = u->nlen;
            buf_add(&u->ntext, &u->nlen, &u->ncap, lev[k].minc_len ? tmp + lev[k].minc_off : "", lev[k].minc_len);
            u->nlen++;
            u->desc_off[lv] = u->nlen;
            buf_add(&u->ntext, &u->nlen, &u->ncap, "", 0);
            u->lev_off[lv] = u->len;
            u->cp_off[lv] = u->clen;
            u->sf_off[lv] = u->slen;
            u->gn_off[lv] = u->glen;
            u->lev_len[lv] = u->cp_len[lv] = u->sf_len[lv] = u->gn_len[lv] = 0;
            for (i = 0; i < ngl; i++) {
                const char *src = tmp + gl[i].off;
                if (gl[i].level != k) continue;
                switch (gl[i].list) {
                case L_HDV:
                    buf_add(&u->text, &u->len, &u->cap, src, gl[i].len);
                    u->lev_len[lv] += gl[i].len;
                    break;
                case L_CPIT:
                    buf_add(&u->ctext, &u->clen, &u->ccap, src, gl[i].len);
                    u->cp_len[lv] += gl[i].len;
                    break;
                case L_SFX:
                    buf_add(&u->stext, &u->slen, &u->scap, src, gl[i].len);
                    u->sf_len[lv] += gl[i].len;
                    break;
                case L_GEN:
                    buf_add(&u->gtext, &u->glen, &u->gcap, src, gl[i].len);
                    u->gn_len[lv] += gl[i].len;
                    break;
                default:
                    /* Description: each line appended (sub_60D050). */
                    buf_add(&u->ntext, &u->nlen, &u->ncap, src, gl[i].len);
                    break;
                }
            }
            u->nlen++;
        }
    }
    /* The menus' class packages (the reader's flag at +16). */
    u->packages = u->types > 2 && u->classes > 1;
    free(lev);
    free(gl);
    free(tmp);
}

void upfile_free(UpFile *u) {
    free(u->text);
    free(u->ctext);
    free(u->stext);
    free(u->gtext);
    free(u->ntext);
    u->text = u->ctext = u->stext = u->gtext = u->ntext = 0;
    u->len = u->cap = u->clen = u->ccap = u->slen = u->scap = u->glen = u->gcap = u->nlen = u->ncap = 0;
    u->types = u->levels = u->classes = u->picks = 0;
}

int upfile_type(const UpFile *u, const char *name) {
    int t;
    for (t = 0; name && t < u->types; t++) {
        if (strcasecmp(u->type[t], name) == 0) return t;
    }
    return -1;
}

const char *upfile_level_name(const UpFile *u, int lv) {
    return lv >= 0 && lv < u->levels && u->ntext ? u->ntext + u->name_off[lv] : "";
}

const char *upfile_level_desc(const UpFile *u, int lv) {
    return lv >= 0 && lv < u->levels && u->ntext ? u->ntext + u->desc_off[lv] : "";
}

const char *upfile_level_min_class(const UpFile *u, int lv) {
    return lv >= 0 && lv < u->levels && u->ntext ? u->ntext + u->minc_off[lv] : "";
}

const char *upfile_gen_next(const char *p, const char *end, char *token, size_t tcap, char *value, size_t vcap) {
    const char *e;
    size_t n;
    if (!p || p >= end) return 0;
    e = memchr(p, '\n', (size_t)(end - p));
    if (!e) return 0;
    n = (size_t)(e - p) < tcap ? (size_t)(e - p) : tcap - 1;
    memcpy(token, p, n);
    token[n] = 0;
    p = e + 1;
    e = p < end ? memchr(p, '\n', (size_t)(end - p)) : 0;
    if (!e) return 0;
    n = (size_t)(e - p) < vcap ? (size_t)(e - p) : vcap - 1;
    memcpy(value, p, n);
    value[n] = 0;
    return e + 1;
}

int upfile_code_bits(int levels) {
    if (levels < 3) return 1;
    if (levels < 5) return 2;
    if (levels < 9) return 3;
    if (levels < 17) return 4;
    if (levels < 33) return 5;
    return 6;
}

void upfile_code_pack(const UpFile *u, const int *levels, unsigned char *code, int bytes) {
    int t, bit = 0, b;
    memset(code, 0, (size_t)bytes);
    for (t = 0; t < u->types; t++) {
        int nb = upfile_code_bits(u->type_levels[t]), v = levels ? levels[t] : 0;
        if (bit + nb > 8 * bytes) break;
        for (b = 0; b < nb; b++, bit++) code[bit / 8] |= (unsigned char)(((v >> b) & 1) << (bit % 8));
    }
}

int upfile_code_unpack(const UpFile *u, const unsigned char *code, int bytes, int *levels) {
    int t, bit = 0, b;
    for (t = 0; t < u->types; t++) {
        int nb = upfile_code_bits(u->type_levels[t]), v = 0, top = u->type_levels[t] - 1 > 0 ? u->type_levels[t] - 1 : 0;
        if (bit + nb > 8 * bytes) break;
        for (b = 0; b < nb; b++, bit++) v += ((code[bit / 8] >> (bit % 8)) & 1) << b;
        levels[t] = v > top ? top : v;
    }
    return t;
}
