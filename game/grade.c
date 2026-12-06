/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The colour grading's laws (grade.h; docs/PORTING.md "The colour grading, bloom and glare"). Written from the
 * project's clean-room specification of the mod's picture chain (its behaviour in words: the laws, their numbers and
 * their order) and from the published formulas it names; no code of the mod or of any other project.
 *
 * The scene's light index. The mod drives its grading by its exposure X, the factor its camera needs (0.03 a clear
 * day, larger as the scene darkens: the overcast, the twilight, the night). The port's exposure is the game's law of
 * adaptation, bounded (~Auto Exposure): it does not say how dark the scene is. The index is read instead from the
 * light the scene is lit by, on the processor: X = 0.03 (L_day / L_A)^q, L_A the adapting luminance (a fifth of the
 * natural light's illuminance over pi, as ~Sky Grading takes it), L_day the clear full day's; q fixed once so that the
 * sun 10 degrees under the horizon (the end of the civil twilight under the port's sky) gives 0.25, the mod's own
 * value at that height (its exposure's start in the dark). The overcast and the rain raise it through L_A, as they
 * raise the mod's. Its seven weights are ramps of it between the specification's points.
 */
#include "grade.h"

#include "lights.h"

#include <math.h>
#include <string.h>

static float sat1(float x) {
    return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
}

/* A ramp through its points (x rising), held at its ends */
static float ramp(float x, const float (*pt)[2], int n) {
    int i;
    if (x <= pt[0][0]) return pt[0][1];
    for (i = 0; i + 1 < n; i++)
        if (x <= pt[i + 1][0]) return pt[i][1] + (pt[i + 1][1] - pt[i][1]) * (x - pt[i][0]) / (pt[i + 1][0] - pt[i][0]);
    return pt[n - 1][1];
}

/* The weights' points (the specification's 1.3: X, weight) */
static const float k_a[5][2] = {{0.05f, 0.0f}, {0.09f, 0.6f}, {0.15f, 1.0f}, {0.2f, 0.5f}, {0.5f, 0.0f}};
static const float k_n[2][2] = {{0.15f, 0.0f}, {0.5f, 1.0f}};
static const float k_j[2][2] = {{0.1f, 1.0f}, {0.3f, 0.0f}};
static const float k_v[3][2] = {{0.05f, 1.0f}, {0.07f, 0.5f}, {0.15f, 0.0f}};
static const float k_s[2][2] = {{0.09f, 0.0f}, {0.5f, 1.0f}};
static const float k_l[5][2] = {{0.06f, 1.0f}, {0.1f, 0.8f}, {0.2f, 0.4f}, {0.5f, 0.05f}, {1.0f, 0.0f}};
static const float k_t[3][2] = {{0.02f, 1.0f}, {0.045f, 0.5f}, {0.09f, 0.0f}};

#define GRADE_X_DAY 0.03f   /* the clear day's index (the mod's initial exposure) */
#define GRADE_X_DUSK 0.25f  /* its value with the sun 10 degrees under the horizon */

float grade_index_power(void) {
    static float q;
    if (!(q > 0.0f)) {
        float dusk = lights_clear_lux(-0.17364818f), day = lights_day_lux();
        q = dusk > 0.0f && day > dusk ? logf(GRADE_X_DUSK / GRADE_X_DAY) / logf(day / dusk) : 0.165f;
    }
    return q;
}

static void weights(GfxGradeIn *g, float x) {
    g->x = x;
    g->w[GRADE_A] = ramp(x, k_a, 5);
    g->w[GRADE_N] = ramp(x, k_n, 2);
    g->w[GRADE_J] = ramp(x, k_j, 2);
    g->w[GRADE_V] = ramp(x, k_v, 3);
    g->w[GRADE_S] = ramp(x, k_s, 2);
    g->w[GRADE_L] = ramp(x, k_l, 5);
    g->w[GRADE_T] = ramp(x, k_t, 3);
}

void grade_inputs(GfxGradeIn *g, float sun_sine, float lux, float cover, float rain, float sun_share, int inside) {
    float h = asinf(sun_sine < -1.0f ? -1.0f : sun_sine > 1.0f ? 1.0f : sun_sine) * 57.29578f, day = lights_day_lux();
    g->h = h;
    g->w_sun = sat1(h / 15.0f);
    g->w_day = sat1((h + 12.0f) / 9.0f);
    g->w_twi = sat1((h + 9.0f) / 18.0f);
    /* (the adapting luminances' ratio: the fifth and pi cancel) */
    weights(g, GRADE_X_DAY * powf(day / fmaxf(lux, 1e-3f), grade_index_power()));
    g->cover = sat1(cover);
    g->rain = sat1(rain);
    g->shade = h > 0.0f ? sat1(1.0f - sun_share) : 1.0f;
    g->inside = inside ? 1.0f : 0.0f;
}

/* ---- ~Grade Curve: the total curve and its change ---- */

/*
 * The mod's total curve on the neutral axis (the specification's 6 and 7), F(u) for its exposed, encoded value u:
 * u x 1.075 to the power 1.025; a branch through the minimal AgX (its log2 range -12.47393 to 4.026069, its
 * polynomial of degree 6: the published "Minimal AgX implementation" after Sobotka's AgX; its matrices leave the grey
 * axis grey) and the ASC CDL's slope and power (the power holding the display's 2.2); the value mixed toward that
 * branch by 0.85 x min(v, 1)^0.4 (the low saturation's dependence: none on the grey axis); its gain; Uchimura's curve
 * (Uchimura 2017: a toe of power c, a linear section from m of length l and slope a, an exponential shoulder to P; the
 * pedestal b left out: R keeps black black); its gamma. The laws of the parameters are the specification's 6.2 with
 * the mod's defaults (PR 0.5, DX = PR^1.5, the raise 0.5, the neutral style); Fs the facing of the sun.
 */
#define G_PR 0.5f
#define G_DX 0.35355339f
#define G_RAISE 0.5f
#define G_GREY 0.4614f      /* the screen's value of an 18 % grey (sRGB) */
#define G_U 256             /* the curve's table: u = 2^-14 to 2^4 */

typedef struct Curve {
    float P, a, m, l, c, gain, slope, power, gamma;
} Curve;

static float lerpf(float a, float b, float t) {
    return a + (b - a) * t;
}

static void curve_of(Curve *k, const GfxGradeIn *g, float fs) {
    float A = g->w[GRADE_A], J = g->w[GRADE_J], V = g->w[GRADE_V], L = g->w[GRADE_L], T = g->w[GRADE_T];
    float O = g->cover, dxj = V * G_DX, o = sat1(1.25f * O);
    k->P = 2.0f - 0.95f - 0.03f * G_PR;
    k->a = 1.0f + 0.6f - 0.2f * T + fs;
    k->m = 0.29f - 0.21f + 0.10f * G_PR * G_PR + 0.01f * fs;
    k->l = 0.40f + lerpf(0.3f, -0.3f * (1.0f - T), G_PR);
    k->c = 1.0f + sat1((1.0f + g->w_twi) * L) * (g->inside > 0.5f ? 0.4f : 0.8f);
    k->gain = 1.0f + lerpf(-0.375f, -0.300f + 0.1f * (1.0f - V), G_PR) * (0.7f + 0.3f * L) - lerpf(0.20f, 0.27f, G_PR) * dxj * (1.0f - g->shade) +
              0.15f * o * J;
    k->slope = 1.21f + 0.05f * (1.0f - L * L) + (0.05f * dxj + 0.15f * A * G_DX * (1.0f - 0.5f * O)) * (1.0f - 0.5f * G_PR * G_PR) -
               0.05f * G_RAISE * g->w_twi;
    k->power = 2.40f * (1.0f + 0.45f * G_PR) * (1.0f + 0.35f * o * J) * 2.2f;
    k->gamma = lerpf(1.75f, 1.30f, T) * (1.0f + G_DX * (0.3f * sqrtf(V) + 0.2f * A) * (1.0f - 1.25f * O));
    if (k->m < 0.01f) k->m = 0.01f;
    if (k->P < k->m + 0.01f) k->P = k->m + 0.01f;
    if (k->l > 1.0f - k->m) k->l = 1.0f - k->m;
}

static float curve_f(const Curve *k, float u) {
    float v = powf(fmaxf(1.075f * u, 0.0f), 1.025f), x, x2, x4, agx, y, l0, s0, s1, cp, w0, t;
    x = log2f(fmaxf(v, 1e-10f));
    x = (fminf(fmaxf(x, -12.47393f), 4.026069f) + 12.47393f) / (4.026069f + 12.47393f);
    x2 = x * x;
    x4 = x2 * x2;
    agx = 15.5f * x4 * x2 - 40.14f * x4 * x + 31.96f * x4 - 6.868f * x2 * x + 0.4298f * x2 + 0.1191f * x - 0.00232f;
    agx = powf(fmaxf(agx * k->slope, 0.0f), k->power);
    y = (v + (agx - v) * 0.85f * powf(fminf(v, 1.0f), 0.40f)) * k->gain;
    l0 = (k->P - k->m) * k->l / k->a;
    s0 = k->m + l0;
    s1 = k->m + k->a * l0;
    cp = -(k->a * k->P / (k->P - s1)) / k->P;
    if (y >= s0) {
        y = k->P - (k->P - s1) * expf(cp * (y - s0));
    } else {
        t = sat1(y / k->m);
        w0 = 1.0f - t * t * (3.0f - 2.0f * t);
        y = k->m * powf(fmaxf(y, 0.0f) / k->m, k->c) * w0 + (k->m + k->a * (y - k->m)) * (1.0f - w0);
    }
    return powf(fmaxf(y, 0.0f), 1.0f / k->gamma);
}

static float u_at(int i) {
    return exp2f(-14.0f + 18.0f * (float)i / (float)(G_U - 1));
}

/* The curve on its table, made monotone (its running maximum) */
static void curve_tab(const Curve *k, float *f) {
    int i;
    for (i = 0; i < G_U; i++) {
        f[i] = curve_f(k, u_at(i));
        if (i && f[i] < f[i - 1]) f[i] = f[i - 1];
    }
}

/* Its inverse: the u it shows as d (between the table's points in log2 u; under its first point in proportion) */
static float curve_inv(const float *f, float d) {
    int lo = 0, hi = G_U - 1;
    if (d <= f[0]) return f[0] > 0.0f ? u_at(0) * d / f[0] : 0.0f;
    if (d >= f[G_U - 1]) return u_at(G_U - 1);
    while (hi - lo > 1) {
        int mid = (lo + hi) / 2;
        if (f[mid] < d) lo = mid;
        else hi = mid;
    }
    return exp2f(-14.0f + 18.0f * ((float)lo + (d - f[lo]) / (f[hi] - f[lo])) / (float)(G_U - 1));
}

/* The clear full day the change is taken against: the index 0.03, the sun high, no cloud, the same camera */
static void reference(GfxGradeIn *r, const GfxGradeIn *g) {
    memset(r, 0, sizeof(*r));
    r->h = 90.0f;
    r->w_sun = r->w_day = r->w_twi = 1.0f;
    weights(r, GRADE_X_DAY);
    r->inside = g->inside;
}

/*
 * R = F_now o F_ref^-1 on the screen's values, after GT7's curve (the specification's 14.3): the identity on the clear
 * day of reference; 1 the shape only, F_now's input scaled so that the 18 % grey stays where it is; 2 the whole.
 */
static void curve_r(float *r, const GfxGradeIn *g, int mode) {
    static float fr[G_U], fn[G_U];
    GfxGradeIn ri;
    Curve now, ref;
    float s = 1.0f;
    int j;
    reference(&ri, g);
    curve_of(&ref, &ri, 0.0f);
    curve_of(&now, g, 0.0f);
    curve_tab(&ref, fr);
    if (mode == 1) {
        curve_tab(&now, fn);
        s = curve_inv(fn, G_GREY) / curve_inv(fr, G_GREY);
    }
    r[0] = 0.0f;
    for (j = 1; j < GFX_GRADE_RN; j++) {
        float d = (float)j / (float)(GFX_GRADE_RN - 1);
        r[j] = sat1(curve_f(&now, s * curve_inv(fr, d * d)));
    }
}

/* The mod's exposed value that the clear day's curve shows as the 18 % grey (the camera's: its toe), for the table's
   input (the screen's 18 % grey there) */
static float grey_u(int inside) {
    static float u[2];
    if (!(u[inside] > 0.0f)) {
        GfxGradeIn ri, z;
        Curve ref;
        float fr[G_U];
        memset(&z, 0, sizeof(z));
        z.inside = (float)inside;
        reference(&ri, &z);
        curve_of(&ref, &ri, 0.0f);
        curve_tab(&ref, fr);
        u[inside] = curve_inv(fr, G_GREY);
    }
    return u[inside];
}

/*
 * ~Grade Saturation (the specification's 4, 14.4 step 2): a texel's colourfulness by its brightness g = (10 kappa
 * Y')^3 held to 1 (Y' its value with the green and blue weights swapped, kappa the mod's exposed value of the table's
 * input: the 18 % grey shows where the clear day's curve shows it), the share s = sat(2 sqrt(Seuil) - g) of the factor
 * Sat: Sat = lerp(Hunt, 1 + 0.3 DXj^2, V), Seuil = lerp(0.10 + 0.10 J, 1 - 0.6 DXj, V) (the night's 0.5 of the mod
 * replaced by ~Sky Grading's Hunt factor: the dark tones take it, the lit ones are freed of it), against the same on the
 * clear day of reference (its global 0.95 - 0.025 PR cancels: a clear noon is unchanged). The facing of the sun is
 * ~Grade Sun's.
 */
static void saturation(float *p, const GfxGradeIn *g, float hunt) {
    float V = g->w[GRADE_V], J = g->w[GRADE_J], dxj = V * G_DX;
    p[0] = grey_u(g->inside > 0.5f) / G_GREY;
    p[1] = 2.0f * sqrtf(lerpf(0.10f + 0.10f * J, 1.0f - 0.6f * dxj, V));
    p[2] = lerpf(hunt, 1.0f + 0.3f * dxj * dxj, V);
    p[3] = 2.0f * sqrtf(1.0f - 0.6f * G_DX);
    p[4] = 1.0f + 0.3f * G_DX * G_DX;
}

/*
 * ~Grade Sun (the specification's 14.4 step 3): the mod's facing of the sun Fs (0 to 0.5: its dazzle's share times 0.5)
 * raises its curve's contrast a by Fs and its toe m by 0.01 Fs; on the screen's values that is a contrast about the
 * grey, a power on each side of it, of exponent 1 + (k_half - 1) Fs / 0.5, k_half the ratio of the curve's slopes in
 * logarithms at the grey with Fs 0.5 and without (?: the specification's own uncertainty, an equivalent slope). Its
 * brightness x (1 - 0.25 Fs^0.67 (1 - 1.25 PR^2)) on the mod's input shows on the screen as that factor to the power
 * of the curve's log slope at the grey: a power of the screen's value that moves the grey so. p: k_half - 1, that
 * slope, the sun's height's share (nothing under 2 degrees, all from 12).
 */
static void sun_terms(float *p, const GfxGradeIn *g) {
    Curve now, fs;
    float fn[G_U], u, s0, s1;
    const float e = 1.05f;
    curve_of(&now, g, 0.0f);
    curve_of(&fs, g, 0.5f);
    curve_tab(&now, fn);
    u = curve_inv(fn, G_GREY);
    s0 = logf(curve_f(&now, u * e) / curve_f(&now, u / e)) / (2.0f * logf(e));
    s1 = logf(curve_f(&fs, u * e) / curve_f(&fs, u / e)) / (2.0f * logf(e));
    p[0] = s0 > 1e-3f ? s1 / s0 - 1.0f : 0.0f;
    p[1] = s0;
}

/*
 * ~Bloom (the specification's 10.2, 14.6): the light of the exposed picture past a threshold, T = 3 - max(2 PR,
 * (1.75 + 0.5 PR)(1 - J)) (twice the game's white by day, once at night), spread by a pyramid of octaves (Jimenez 2014)
 * whose levels each add the same share: the veiling glare of CIE 146:2002 (Vos, van den Berg: the Stiles-Holladay
 * disability glare, age-adjusted, L_veil / E = 10 (1 + (A / 70)^4) / theta^2, theta in degrees, A 25 years) gives the
 * eye's scattered light per octave of angle as 2 pi k (pi / 180)^2 ln 2, k = 10 (1 + (25 / 70)^4): 1.348 % of the light,
 * whatever the octave; times the mod's day and night factor (3 + 7 sqrt(w_twi)) / 10. The pyramid's last level bounds
 * its reach (about an eighth of the picture's height): no uniform term, never a veil. A pixel's light held to 1600 times
 * the game's white before the exposure (the mod's 16 units of its buffer, its 100 to the white).
 */
static void bloom_terms(float *p, const GfxGradeIn *g) {
    float k = 10.0f * (1.0f + powf(25.0f / 70.0f, 4.0f));
    p[0] = 3.0f - fmaxf(2.0f * G_PR, (1.75f + 0.5f * G_PR) * (1.0f - g->w[GRADE_J]));
    p[1] = 2.0f * 3.14159265f * k * (3.14159265f / 180.0f) * (3.14159265f / 180.0f) * 0.69314718f * (3.0f + 7.0f * sqrtf(g->w_twi)) / 10.0f;
    p[2] = 1600.0f;
}

/*
 * ~Glare (the specification's 11.1, 14.6): the streaks of Kawase ("Frame Buffer Postprocessing Effects in DOUBLE-S.T.E.A.L
 * (Wreckless)", GDC 2003) about the light past four times the bloom's threshold only (the sun's disc, a glint, a lamp);
 * the mod's 7 branches (a 7-blade stop's diffraction, or the lashes': Spencer, Shirley, Zimmerman, Greenberg,
 * "Physically-Based Glare Effects for Digital Images", SIGGRAPH 1995), here 7 lines through the source (14 rays), of
 * lengths 0.084 and 0.138 (the mod's; taken as shares of the picture's width: ?). Its strength is a share of the glare's
 * light, as the mod's star is a part of its glare: the star's luminance 0.15 x its share 0.625 times the bloom's whole
 * light (its 6 levels at the mod's realism 0.5, each of the bloom's share a level, with its day and night factor): about
 * 0.76 % of that light by day (?). Taken as 0.094 of the light itself, the sun's star crossed half the picture.
 */
static void glare_terms(float *p, float threshold, float level_share) {
    p[0] = 4.0f * threshold;
    p[1] = 0.15f * 0.625f * 6.0f * level_share;
    p[2] = 0.084f;
    p[3] = 0.138f;
}

/*
 * ~Grade Light Colour (the specification's 5.3, 14.4 step 6): the mod's automatic white balance is partial: it takes out
 * at most an eighth of the light's colour (its share 0.75 PR w_sun x 0.325 x w_day x the open sky x (1 - the rain)),
 * none at night or under the rain, less as the sun is low; the sun's colour counts only by its light under 5 degrees
 * (whole from 20: the low sun's red is not a cast to take out), and an overcast sky is warmed (+0.2 red, -0.2 blue, x
 * sat(O w_twi)). The port keeps one balance, ~Sky Grading's CAT02: this law gives it its degree (in place of CIECAM02's
 * D and the mesopic share), the sun's share of colour in the scene's white and the warm shift of the white aimed at. The
 * open sky about the camera (the mod's 16 probes, 0 in a tunnel) is not measured by the port: taken as 1 (?).
 */
float grade_light(const GfxGradeIn *g, float *sun_colour, float *warm) {
    *sun_colour = sat1((g->h - 5.0f) / 15.0f);
    *warm = 0.2f * sat1(g->cover * g->w_twi);
    return 0.75f * G_PR * g->w_sun * 0.325f * g->w_day * (1.0f - g->rain);
}

void grade_frame(GfxGrade *out, const GfxGradeIn *g, int curve, int sat, int sun, int bloom, int glare, float hunt, float dt) {
    /* the last inputs: R and the sun's terms made again when they change (about 70 us), at most every 0.25 s while the
       clouds pass the sun or the camera goes under trees, at once for a new mode or camera */
    static GfxGradeIn last;
    static float r[GFX_GRADE_RN], st[2], since = 1e9f;
    static int last_mode = -1;
    int changed = fabsf(g->x - last.x) > 1e-4f * last.x || fabsf(g->w_twi - last.w_twi) > 1e-3f || fabsf(g->cover - last.cover) > 1e-3f ||
                  fabsf(g->shade - last.shade) > 1e-3f;
    since += dt > 0.0f ? dt : 0.0f;
    changed = (changed && since >= 0.25f) || g->inside != last.inside || last_mode < 0;
    memset(out, 0, sizeof(*out));
    if (curve > 0) {
        if (changed || curve != last_mode) curve_r(r, g, curve > 1 ? 2 : 1);
        out->curve = 1;
        memcpy(out->r, r, sizeof(r));
    }
    if (sat) {
        out->sat = 1;
        saturation(out->sat_p, g, hunt);
    }
    if (sun) {
        if (changed || curve != last_mode) sun_terms(st, g);
        out->sun = 1;
        out->sun_p[0] = st[0];
        out->sun_p[1] = st[1];
        out->sun_p[2] = sat1((g->h - 2.0f) / 10.0f);
    }
    if (bloom || glare) bloom_terms(out->bloom_p, g);
    out->bloom = bloom != 0;
    if (glare) {
        out->glare = 1;
        glare_terms(out->glare_p, out->bloom_p[0], out->bloom_p[1]);
    }
    if (changed || curve != last_mode) {
        last = *g;
        last_mode = curve;
        since = 0.0f;
    }
}
