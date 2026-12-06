/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Parts derived from DirectXTex (BC.cpp; Copyright (c) Microsoft Corporation, MIT licence): THIRD_PARTY_NOTICES.md. */
/* The body of d3dxdxt.c's encoder, compiled twice (no include guard): ENC(name) names a function of this copy; zadd,
   zsub, zmul, zdiv and zq are the operations of the loops that convert (rounding toward zero), RZ_ON / RZ_OFF bracket
   those loops; nadd, nsub, nmul, ndiv round to nearest. One copy rounds toward zero in software, the other with the
   machine's rounding mode (d3dxdxt.c, checked before use). */

/* ---- colour ---- */

static void ENC(rgb_ends)(C3 *px, C3 *py, const C3 *pts, int steps) {
    const float eps = (0.25f / 64.0f) * (0.25f / 64.0f);
    static const float c3[] = {1.0f, 0.5f, 0.0f}, d3[] = {0.0f, 0.5f, 1.0f};
    static const float c4[] = {1.0f, 2.0f / 3.0f, 1.0f / 3.0f, 0.0f}, d4[] = {0.0f, 1.0f / 3.0f, 2.0f / 3.0f, 1.0f};
    const float *pc = steps == 3 ? c3 : c4, *pd = steps == 3 ? d3 : d4;
    C3 x = LUM, y = {0, 0, 0}, ab, dir, mid;
    float fab, fdir[4] = {0, 0, 0, 0}, fsteps;
    int i, it, best = 0;
    /* The box of the points and the best of its four diagonals (rounding to nearest). */
    for (i = 0; i < 16; i++) {
        if (pts[i].r < x.r) x.r = pts[i].r;
        if (pts[i].g < x.g) x.g = pts[i].g;
        if (pts[i].b < x.b) x.b = pts[i].b;
        if (pts[i].r > y.r) y.r = pts[i].r;
        if (pts[i].g > y.g) y.g = pts[i].g;
        if (pts[i].b > y.b) y.b = pts[i].b;
    }
    ab.r = nsub(y.r, x.r), ab.g = nsub(y.g, x.g), ab.b = nsub(y.b, x.b);
    fab = nadd(nadd(nmul(ab.r, ab.r), nmul(ab.g, ab.g)), nmul(ab.b, ab.b));
    if (fab < FLT_MIN) {
        *px = x, *py = y;
        return;
    }
    {
        float inv = ndiv(1.0f, fab);
        dir.r = nmul(ab.r, inv), dir.g = nmul(ab.g, inv), dir.b = nmul(ab.b, inv);
    }
    mid.r = nmul(nadd(x.r, y.r), 0.5f), mid.g = nmul(nadd(x.g, y.g), 0.5f), mid.b = nmul(nadd(x.b, y.b), 0.5f);
    for (i = 0; i < 16; i++) {
        float pr = nmul(nsub(pts[i].r, mid.r), dir.r), pg = nmul(nsub(pts[i].g, mid.g), dir.g), pb = nmul(nsub(pts[i].b, mid.b), dir.b), f;
        f = nadd(pr, nadd(pg, pb)), fdir[0] = nadd(fdir[0], nmul(f, f));
        f = nsub(nadd(pr, pg), pb), fdir[1] = nadd(fdir[1], nmul(f, f));
        f = nadd(nsub(pr, pg), pb), fdir[2] = nadd(fdir[2], nmul(f, f));
        f = nsub(nsub(pr, pg), pb), fdir[3] = nadd(fdir[3], nmul(f, f));
    }
    for (i = 1; i < 4; i++) {
        if (fdir[i] > fdir[best]) best = i;
    }
    if (best & 2) {
        float f = x.g;
        x.g = y.g, y.g = f;
    }
    if (best & 1) {
        float f = x.b;
        x.b = y.b, y.b = f;
    }
    if (fab < 1.0f / 4096.0f) {
        *px = x, *py = y;
        return;
    }
    /* Newton's method (the loop converts: toward zero). */
    fsteps = (float)(steps - 1);
    RZ_ON;
    for (it = 0; it < 8; it++) {
        C3 st[4], dx = {0, 0, 0}, dy = {0, 0, 0};
        float flen, fscale, d2x = 0, d2y = 0;
        for (i = 0; i < steps; i++) {
            st[i].r = zadd(zmul(x.r, pc[i]), zmul(y.r, pd[i]));
            st[i].g = zadd(zmul(x.g, pc[i]), zmul(y.g, pd[i]));
            st[i].b = zadd(zmul(x.b, pc[i]), zmul(y.b, pd[i]));
        }
        dir.r = zsub(y.r, x.r), dir.g = zsub(y.g, x.g), dir.b = zsub(y.b, x.b);
        flen = zadd(zadd(zmul(dir.r, dir.r), zmul(dir.g, dir.g)), zmul(dir.b, dir.b));
        if (flen < 1.0f / 4096.0f) break;
        fscale = zdiv(fsteps, flen);
        dir.r = zmul(dir.r, fscale), dir.g = zmul(dir.g, fscale), dir.b = zmul(dir.b, fscale);
        for (i = 0; i < 16; i++) {
            float dot = zadd(zadd(zmul(zsub(pts[i].r, x.r), dir.r), zmul(zsub(pts[i].g, x.g), dir.g)), zmul(zsub(pts[i].b, x.b), dir.b)), fc, fd;
            int s;
            C3 diff;
            if (dot <= 0.0f) s = 0;
            else if (dot >= fsteps) s = steps - 1;
            else s = (int)zadd(dot, 0.5f);
            diff.r = zsub(st[s].r, pts[i].r), diff.g = zsub(st[s].g, pts[i].g), diff.b = zsub(st[s].b, pts[i].b);
            fc = zmul(pc[s], 1.0f / 8.0f), fd = zmul(pd[s], 1.0f / 8.0f);
            d2x = zadd(d2x, zmul(fc, pc[s]));
            dx.r = zadd(dx.r, zmul(fc, diff.r)), dx.g = zadd(dx.g, zmul(fc, diff.g)), dx.b = zadd(dx.b, zmul(fc, diff.b));
            d2y = zadd(d2y, zmul(fd, pd[s]));
            dy.r = zadd(dy.r, zmul(fd, diff.r)), dy.g = zadd(dy.g, zmul(fd, diff.g)), dy.b = zadd(dy.b, zmul(fd, diff.b));
        }
        if (d2x > 0.0f) {
            float f = zdiv(-1.0f, d2x);
            x.r = zadd(x.r, zmul(dx.r, f)), x.g = zadd(x.g, zmul(dx.g, f)), x.b = zadd(x.b, zmul(dx.b, f));
        }
        if (d2y > 0.0f) {
            float f = zdiv(-1.0f, d2y);
            y.r = zadd(y.r, zmul(dy.r, f)), y.g = zadd(y.g, zmul(dy.g, f)), y.b = zadd(y.b, zmul(dy.b, f));
        }
        if (zmul(dx.r, dx.r) < eps && zmul(dx.g, dx.g) < eps && zmul(dx.b, dx.b) < eps && zmul(dy.r, dy.r) < eps && zmul(dy.g, dy.g) < eps &&
            zmul(dy.b, dy.b) < eps)
            break;
    }
    RZ_OFF;
    *px = x, *py = y;
}

/* 5:6:5 of a colour (its conversions: toward zero). */
static uint16_t ENC(enc565)(C3 c) {
    float r = c.r < 0 ? 0 : c.r > 1 ? 1 : c.r, g = c.g < 0 ? 0 : c.g > 1 ? 1 : c.g, b = c.b < 0 ? 0 : c.b > 1 ? 1 : c.b;
    uint16_t w;
    RZ_ON;
    w = (uint16_t)((zq(r, 31.0f) << 11) | (zq(g, 63.0f) << 5) | zq(b, 31.0f));
    RZ_OFF;
    return w;
}

static C3 ENC(dec565)(uint16_t w) {
    C3 c;
    c.r = nmul((float)((w >> 11) & 31), K1_31);
    c.g = nmul((float)((w >> 5) & 63), K1_63);
    c.b = nmul((float)(w & 31), K1_31);
    return c;
}

static C3 ENC(lerp)(C3 a, C3 b, float s) {
    C3 o;
    o.r = nadd(a.r, nmul(s, nsub(b.r, a.r))), o.g = nadd(a.g, nmul(s, nsub(b.g, a.g))), o.b = nadd(a.b, nmul(s, nsub(b.b, a.b)));
    return o;
}

static void ENC(put16)(uint8_t *o, unsigned v) { o[0] = (uint8_t)v, o[1] = (uint8_t)(v >> 8); }

/* The colour block (8 bytes); key: DXT1, texels with an alpha under 0.5 are transparent black (three colours). */
static void ENC(colour_block)(uint8_t *out, const float px[16][4], int key) {
    int steps = 4, i, nkey = 0;
    C3 c[16], a, b, cc, cd, st[4], dir;
    uint16_t wa, wb;
    uint32_t dw = 0;
    float fsteps, fscale;
    static const int p3[] = {0, 2, 1}, p4[] = {0, 2, 3, 1};
    if (key) {
        for (i = 0; i < 16; i++) nkey += px[i][3] < 0.5f;
        if (nkey == 16) {
            out[0] = 0, out[1] = 0, out[2] = 0xff, out[3] = 0xff;
            memset(out + 4, 0xff, 4);
            return;
        }
        steps = nkey ? 3 : 4;
    }
    /* Quantized to 5:6:5 and weighed by luminance (a converting loop: toward zero). */
    RZ_ON;
    for (i = 0; i < 16; i++) {
        c[i].r = zmul((float)zq(px[i][0], 31.0f), K1_31);
        c[i].g = zmul((float)zq(px[i][1], 63.0f), K1_63);
        c[i].b = zmul((float)zq(px[i][2], 31.0f), K1_31);
        c[i].r = zmul(c[i].r, LUM.r), c[i].g = zmul(c[i].g, LUM.g), c[i].b = zmul(c[i].b, LUM.b);
    }
    RZ_OFF;
    ENC(rgb_ends)(&a, &b, c, steps);
    cc.r = nmul(a.r, LUMINV.r), cc.g = nmul(a.g, LUMINV.g), cc.b = nmul(a.b, LUMINV.b);
    cd.r = nmul(b.r, LUMINV.r), cd.g = nmul(b.g, LUMINV.g), cd.b = nmul(b.b, LUMINV.b);
    wa = ENC(enc565)(cc), wb = ENC(enc565)(cd);
    if (steps == 4 && wa == wb) {
        ENC(put16)(out, wa), ENC(put16)(out + 2, wb);
        memset(out + 4, 0, 4);
        return;
    }
    cc = ENC(dec565)(wa), cd = ENC(dec565)(wb);
    a.r = nmul(cc.r, LUM.r), a.g = nmul(cc.g, LUM.g), a.b = nmul(cc.b, LUM.b);
    b.r = nmul(cd.r, LUM.r), b.g = nmul(cd.g, LUM.g), b.b = nmul(cd.b, LUM.b);
    if ((steps == 3) == (wa <= wb)) {
        ENC(put16)(out, wa), ENC(put16)(out + 2, wb);
        st[0] = a, st[1] = b;
    } else {
        ENC(put16)(out, wb), ENC(put16)(out + 2, wa);
        st[0] = b, st[1] = a;
    }
    if (steps == 3) {
        st[2] = ENC(lerp)(st[0], st[1], 0.5f);
    } else {
        st[2] = ENC(lerp)(st[0], st[1], K1_3);
        st[3] = ENC(lerp)(st[0], st[1], K2_3);
    }
    dir.r = nsub(st[1].r, st[0].r), dir.g = nsub(st[1].g, st[0].g), dir.b = nsub(st[1].b, st[0].b);
    fsteps = (float)(steps - 1);
    fscale = wa != wb ? ndiv(fsteps, nadd(nadd(nmul(dir.r, dir.r), nmul(dir.g, dir.g)), nmul(dir.b, dir.b))) : 0.0f;
    dir.r = nmul(dir.r, fscale), dir.g = nmul(dir.g, fscale), dir.b = nmul(dir.b, fscale);
    /* The indices (a converting loop: toward zero), from the texels as read. */
    RZ_ON;
    for (i = 0; i < 16; i++) {
        if (steps == 3 && px[i][3] < 0.5f) {
            dw = (3u << 30) | (dw >> 2);
        } else {
            float r = zmul(px[i][0], LUM.r), g = zmul(px[i][1], LUM.g), bb = zmul(px[i][2], LUM.b);
            float dot = zadd(zadd(zmul(zsub(r, st[0].r), dir.r), zmul(zsub(g, st[0].g), dir.g)), zmul(zsub(bb, st[0].b), dir.b));
            uint32_t s;
            if (dot <= 0.0f) s = 0;
            else if (dot >= fsteps) s = 1;
            else s = (uint32_t)(steps == 3 ? p3[(int)zadd(dot, 0.5f)] : p4[(int)zadd(dot, 0.5f)]);
            dw = (s << 30) | (dw >> 2);
        }
    }
    RZ_OFF;
    out[4] = (uint8_t)dw, out[5] = (uint8_t)(dw >> 8), out[6] = (uint8_t)(dw >> 16), out[7] = (uint8_t)(dw >> 24);
}

/* ---- alpha ---- */

/* The ends of the alpha on 6 or 8 steps (Newton's method; all of it toward zero). */
static void ENC(alpha_ends)(float *px, float *py, const float *pts, int steps) {
    static const float c6[] = {5 / 5.f, 4 / 5.f, 3 / 5.f, 2 / 5.f, 1 / 5.f, 0 / 5.f}, d6[] = {0 / 5.f, 1 / 5.f, 2 / 5.f, 3 / 5.f, 4 / 5.f, 5 / 5.f};
    static const float c8[] = {7 / 7.f, 6 / 7.f, 5 / 7.f, 4 / 7.f, 3 / 7.f, 2 / 7.f, 1 / 7.f, 0 / 7.f},
                       d8[] = {0 / 7.f, 1 / 7.f, 2 / 7.f, 3 / 7.f, 4 / 7.f, 5 / 7.f, 6 / 7.f, 8 / 7.f};
    const float *pc = steps == 6 ? c6 : c8, *pd = steps == 6 ? d6 : d8;
    float x = 1.0f, y = 0.0f, fsteps = (float)(steps - 1);
    int i, it;
    if (steps == 8) {
        for (i = 0; i < 16; i++) {
            if (pts[i] < x) x = pts[i];
            if (pts[i] > y) y = pts[i];
        }
    } else {
        for (i = 0; i < 16; i++) {
            if (pts[i] < x && pts[i] > 0.0f) x = pts[i];
            if (pts[i] > y && pts[i] < 1.0f) y = pts[i];
        }
        if (x == y) y = 1.0f;
    }
    RZ_ON;
    for (it = 0; it < 8; it++) {
        float st[8], dx = 0, dy = 0, d2x = 0, d2y = 0, scale;
        if (zsub(y, x) < 1.0f / 256.0f) break;
        scale = zdiv(fsteps, zsub(y, x));
        for (i = 0; i < steps; i++) st[i] = zadd(zmul(pc[i], x), zmul(pd[i], y));
        if (steps == 6) st[6] = 0.0f, st[7] = 1.0f;
        for (i = 0; i < 16; i++) {
            float dot = zmul(zsub(pts[i], x), scale);
            int s;
            if (dot <= 0.0f) s = (steps == 6 && pts[i] <= zmul(x, 0.5f)) ? 6 : 0;
            else if (dot >= fsteps) s = (steps == 6 && pts[i] >= zmul(zadd(y, 1.0f), 0.5f)) ? 7 : steps - 1;
            else s = (int)zadd(dot, 0.5f);
            if (s < steps) {
                float diff = zsub(pts[i], st[s]);
                dx = zadd(dx, zmul(pc[s], diff)), d2x = zadd(d2x, zmul(pc[s], pc[s]));
                dy = zadd(dy, zmul(pd[s], diff)), d2y = zadd(d2y, zmul(pd[s], pd[s]));
            }
        }
        if (d2x > 0.0f) x = zsub(x, zdiv(dx, d2x));
        if (d2y > 0.0f) y = zsub(y, zdiv(dy, d2y));
        if (x > y) {
            float f = x;
            x = y, y = f;
        }
        if (zmul(dx, dx) < 1.0f / 64.0f && zmul(dy, dy) < 1.0f / 64.0f) break;
    }
    RZ_OFF;
    *px = x < 0 ? 0 : x > 1 ? 1 : x;
    *py = y < 0 ? 0 : y > 1 ? 1 : y;
}

static void ENC(alpha_block)(uint8_t *out, const float px[16][4], const float *al, float mn, float mx) {
    float fa, fb, st[8], fsteps, fscale;
    int i, steps, set;
    uint8_t ba, bb;
    static const int p6[] = {0, 2, 3, 4, 5, 1}, p8[] = {0, 2, 3, 4, 5, 6, 7, 1};
    const int *ps;
    if (mn == 1.0f) {
        out[0] = out[1] = 0xff;
        memset(out + 2, 0, 6);
        return;
    }
    steps = (mn == 0.0f || mx == 1.0f) ? 6 : 8;
    ENC(alpha_ends)(&fa, &fb, al, steps);
    RZ_ON;
    ba = (uint8_t)zq(fa, 255.0f), bb = (uint8_t)zq(fb, 255.0f);
    RZ_OFF;
    fa = nmul((float)ba, K1_255), fb = nmul((float)bb, K1_255);
    if (steps == 8 && ba == bb) {
        out[0] = ba, out[1] = bb;
        memset(out + 2, 0, 6);
        return;
    }
    if (steps == 6) {
        out[0] = ba, out[1] = bb;
        st[0] = fa, st[1] = fb;
        for (i = 1; i < 5; i++) st[i + 1] = nmul(nadd(nmul(st[0], (float)(5 - i)), nmul(st[1], (float)i)), K1_5);
        st[6] = 0.0f, st[7] = 1.0f;
        ps = p6;
    } else {
        out[0] = bb, out[1] = ba;
        st[0] = fb, st[1] = fa;
        for (i = 1; i < 7; i++) st[i + 1] = nmul(nadd(nmul(st[0], (float)(7 - i)), nmul(st[1], (float)i)), K1_7);
        ps = p8;
    }
    fsteps = (float)(steps - 1);
    fscale = st[0] != st[1] ? ndiv(fsteps, nsub(st[1], st[0])) : 0.0f;
    /* The indices (a converting loop: toward zero), from the alphas as read. */
    RZ_ON;
    for (set = 0; set < 2; set++) {
        uint32_t dw = 0;
        for (i = set * 8; i < set * 8 + 8; i++) {
            float a = px[i][3], dot = zmul(zsub(a, st[0]), fscale);
            uint32_t s;
            if (dot <= 0.0f) s = (steps == 6 && a <= zmul(st[0], 0.5f)) ? 6 : 0;
            else if (dot >= fsteps) s = (steps == 6 && a >= zmul(zadd(st[1], 1.0f), 0.5f)) ? 7 : 1;
            else s = (uint32_t)ps[(int)zadd(dot, 0.5f)];
            dw = (s << 21) | (dw >> 3);
        }
        out[2 + set * 3] = (uint8_t)dw, out[3 + set * 3] = (uint8_t)(dw >> 8), out[4 + set * 3] = (uint8_t)(dw >> 16);
    }
    RZ_OFF;
}

static void ENC(block)(const float px[16][4], int dxt5, uint8_t *out) {
    if (dxt5) {
        float al[16], mn = 1.0f, mx = 0.0f;
        int i;
        /* The alphas quantized to 8 bits (a converting loop: toward zero). */
        RZ_ON;
        for (i = 0; i < 16; i++) {
            al[i] = zmul((float)zq(px[i][3], 255.0f), K1_255);
            if (al[i] < mn) mn = al[i];
            if (al[i] > mx) mx = al[i];
        }
        RZ_OFF;
        ENC(colour_block)(out + 8, px, 0);
        ENC(alpha_block)(out, px, al, mn, mx);
    } else {
        ENC(colour_block)(out, px, 1);
    }
}
