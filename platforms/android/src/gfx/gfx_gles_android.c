/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Minimal Android GLES diagnostic backend for MFactor (Task 011).
 * Goal: present a REAL frame on Android (no null renderer), using SDL3 + GLES2.
 * This is NOT the full Open-rFactor renderer; most draw calls are safe no-ops.
 */
#include "gfx_pc.h"
#include "plat_android.h"
#include "image.h"
#include "glview.h"
#include "settings.h"

#include <SDL3/SDL.h>
#include <GLES2/gl2.h>

#include <android/log.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <stdint.h>
#include <stdarg.h>
#include <unistd.h>

/* TASK035: GL diagnostics go both to logcat and to the mirrored log file
   (platforms/android/src/platform/plat_android.c android_log_line). */
#define MF_GL_LOGI(...) do { char _mfb[512]; snprintf(_mfb, sizeof(_mfb), __VA_ARGS__); __android_log_print(ANDROID_LOG_INFO, "MFactorGL", "%s", _mfb); android_log_line(_mfb); } while (0)
#define MF_GL_LOGE(...) do { char _mfb[512]; snprintf(_mfb, sizeof(_mfb), __VA_ARGS__); __android_log_print(ANDROID_LOG_ERROR, "MFactorGL", "%s", _mfb); android_log_line(_mfb); } while (0)

static SDL_Window *g_win = NULL;
static SDL_GLContext g_ctx = NULL;
static int g_w = 1280, g_h = 720;
static int g_rw = 1280, g_rh = 720;
static float g_render_scale = 1.0f;
static GLuint g_scale_fbo = 0;
static GLuint g_scale_tex = 0;
static GLuint g_scale_dep = 0;
static int g_scale_w = 0;
static int g_scale_h = 0;
static unsigned g_frame = 0;
static int g_inited = 0;
static GLuint g_prog = 0;
static int g_fbo_bound = 0;
static GLint g_a_pos = -1;

/* Forward declarations for shader programs and helpers (called before their definitions below) */
static int make_program(void);
static int make_prog2d(void);
static int make_prog3d(void);
static void ensure_white_tex(void);
static void dyn_vbo_frame_reset(void);
static int gles_read_pixels(int x, int y, int w, int h, uint8_t *rgba);
static void tex_dims_note(GLuint id, int w, int h);


/* Basic material state (used before full definitions are available) */
static int g_basic_lighting = 0;
static float g_basic_ambient[4] = {1.0f, 1.0f, 1.0f, 1.0f};
static float g_basic_lightcol[4] = {1.0f, 1.0f, 1.0f, 1.0f};
static float g_basic_color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
static int g_basic_tex_on = 0;
static unsigned g_basic_tex = 0;
static float g_basic_lightdir[3];
static int g_basic_pos = 0, g_basic_nrm = 0, g_basic_uv = 0, g_basic_col = 0;
static int g_basic_stride = 0, g_basic_pos_dims = 3;
static size_t g_basic_pos_off = 0, g_basic_nrm_off = 0, g_basic_uv_off = 0;
static const float *g_client_xyz = NULL;
static const float *g_client_uv = NULL;
static int g_client_mode = 0;
static GLint g_a_col = -1;
static GLint g_u_mvp = -1;

/* TASK034: program-path state (the 3D scene's GfxProg draws). */
static GfxLayout g_prog_layout;
static int g_prog_layout_ok = 0;
static int g_prog_active = 0;
/* the active program is a track mod's own HLSL shader: it has no GLES program here, see stub_draw() */
static int g_stub_active = 0;
static unsigned g_stub_made = 0, g_stub_draws = 0;
static unsigned g_prog_draws = 0;
static GLboolean g_depth_write_state = GL_TRUE; /* GL_TRUE = write depth, GL_FALSE = no write */

/* TASK035: compact diagnostics counters (no per-frame log spam). */
static unsigned g_tex_count = 0, g_buf_count = 0, g_shader_errors = 0, g_target_made = 0, g_target_failed = 0;
static unsigned long long g_tex_bytes = 0, g_buf_bytes = 0;
static uint64_t g_last_cam_log_ns = 0;
static float g_last_frustum[6];

/* the engine's sampler ranking (game/shaders.c) */
void shader_prog_units(const GfxProgDesc *k, int unit[RS_COUNT]);

static void log_gl(const char *where) {
    GLenum e = glGetError();
    if (e != GL_NO_ERROR) MF_GL_LOGE("%s: glGetError=0x%x", where, (unsigned)e);
}
/* TASK035: which operation raises the per-frame GL_INVALID_OPERATION.
   Ordered and uncapped for the first 300 errors, so the FIRST failing call is unambiguous. */
static void gl_check(const char *where) {
    static int total;
    GLenum e = glGetError();
    int n = 0;
    while (e != GL_NO_ERROR) {
        n++;
        if (total++ < 300) MF_GL_LOGE("%s: glGetError=0x%x", where, (unsigned)e);
        e = glGetError();
    }
}

void glview_log(const char *line);
static GLuint compile_shader(GLenum type, const char *src, const char *what) {
    GLuint s = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048]; GLsizei n=0; char line[2300];
        glGetShaderInfoLog(s, sizeof(log), &n, log);
        snprintf(line, sizeof(line), "shader compile failed (%s, %s): %s",
                 what ? what : "?", type == GL_VERTEX_SHADER ? "vs" : "fs", log);
        MF_GL_LOGE("%s", line);
        glview_log(line);
        g_shader_errors++;
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static int make_program(void) {
    const char *vs =
        "attribute vec3 a_pos;\n"
        "attribute vec4 a_col;\n"
        "varying vec4 v_col;\n"
        "uniform mat4 u_mvp;\n"
        "void main(){ v_col=a_col; gl_Position = u_mvp * vec4(a_pos,1.0); }\n";
    const char *fs =
        "precision mediump float;\n"
        "varying vec4 v_col;\n"
        "void main(){ gl_FragColor = v_col; }\n";
    GLuint v = compile_shader(GL_VERTEX_SHADER, vs, "?make_program");
    GLuint f = compile_shader(GL_FRAGMENT_SHADER, fs, "?make_program");
    GLint ok = 0;
    if (!v || !f) { if(v) glDeleteShader(v); if(f) glDeleteShader(f); return 0; }
    g_prog = glCreateProgram();
    glAttachShader(g_prog, v);
    glAttachShader(g_prog, f);
    glBindAttribLocation(g_prog, 0, "a_pos");
    glBindAttribLocation(g_prog, 1, "a_col");
    glLinkProgram(g_prog);
    glDeleteShader(v); glDeleteShader(f);
    glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512]; GLsizei n=0;
        glGetProgramInfoLog(g_prog, sizeof(log), &n, log);
        MF_GL_LOGE("program link failed: %s", log); g_shader_errors++;
        glDeleteProgram(g_prog); g_prog = 0; return 0;
    }
    g_a_pos = glGetAttribLocation(g_prog, "a_pos");
    g_a_col = glGetAttribLocation(g_prog, "a_col");
    g_u_mvp = glGetUniformLocation(g_prog, "u_mvp");
    return 1;
}

static void mat_identity(float *m) { memset(m,0,16*sizeof(float)); m[0]=m[5]=m[10]=m[15]=1.0f; }
static void mat_mul(float *o,const float*a,const float*b){
    float r[16]; int c,rw,k;
    for(c=0;c<4;c++) for(rw=0;rw<4;rw++){ r[c*4+rw]=0; for(k=0;k<4;k++) r[c*4+rw]+=a[k*4+rw]*b[c*4+k]; }
    memcpy(o,r,sizeof(r));
}
static void mat_perspective(float *m,float fovy,float aspect,float zn,float zf){
    float f = 1.0f / tanf(fovy*0.5f);
    memset(m,0,16*sizeof(float));
    m[0]=f/aspect; m[5]=f; m[10]=(zf+zn)/(zn-zf); m[11]=-1.0f; m[14]=(2.0f*zf*zn)/(zn-zf);
}
static void mat_translate(float *m,float x,float y,float z){ float t[16]; mat_identity(t); t[12]=x; t[13]=y; t[14]=z; mat_mul(m,m,t); }
static void mat_rotate_y(float *m,float a){ float r[16]; mat_identity(r); r[0]=cosf(a); r[2]=-sinf(a); r[8]=sinf(a); r[10]=cosf(a); mat_mul(m,m,r); }
static void mat_rotate_x(float *m,float a){ float r[16]; mat_identity(r); r[5]=cosf(a); r[6]=sinf(a); r[9]=-sinf(a); r[10]=cosf(a); mat_mul(m,m,r); }

static void draw_diagnostic_cube(void) __attribute__((unused));
static void draw_diagnostic_cube(void) {
    /* Simple colored cube to prove real 3D rendering. */
    static const float v[] = {
        /* pos */          /* col */
        -1,-1, 1, 1,0,0,1,  1,-1, 1, 0,1,0,1,  1, 1, 1, 0,0,1,1,  -1, 1, 1, 1,1,0,1,
        -1,-1,-1, 1,0,1,1,  1,-1,-1, 0,1,1,1,  1, 1,-1, 1,1,1,1,  -1, 1,-1, 0.2f,0.2f,0.2f,1,
    };
    static const unsigned short idx[] = {
        0,1,2, 0,2,3,  1,5,6, 1,6,2,  5,4,7, 5,7,6,
        4,0,3, 4,3,7,  3,2,6, 3,6,7,  4,5,1, 4,1,0
    };
    float proj[16], model[16], mvp[16];
    float aspect = (g_h>0) ? (float)g_w/(float)g_h : 1.0f;
    float t = (float)g_frame * 0.02f;
    mat_perspective(proj, 60.0f*(3.1415926f/180.0f), aspect, 0.1f, 100.0f);
    mat_identity(model);
    mat_translate(model, 0.0f, 0.0f, -5.0f);
    mat_rotate_y(model, t);
    mat_rotate_x(model, t*0.7f);
    memcpy(mvp, proj, sizeof(mvp));
    mat_mul(mvp, proj, model);
    glUseProgram(g_prog);
    glUniformMatrix4fv(g_u_mvp, 1, GL_FALSE, mvp);
    glEnableVertexAttribArray((GLuint)g_a_pos);
    glEnableVertexAttribArray((GLuint)g_a_col);
    glVertexAttribPointer((GLuint)g_a_pos, 3, GL_FLOAT, GL_FALSE, 7*sizeof(float), v);
    glVertexAttribPointer((GLuint)g_a_col, 4, GL_FLOAT, GL_FALSE, 7*sizeof(float), v+3);
    glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_SHORT, idx);
    glDisableVertexAttribArray((GLuint)g_a_pos);
    glDisableVertexAttribArray((GLuint)g_a_col);
}

static void draw_overlay_bars(void) {
    /* 2D overlay bars: title-like banner + frame counter bar (no font dependency). */
    glDisable(GL_DEPTH_TEST);
    glUseProgram(g_prog);
    float id[16]; mat_identity(id);
    glUniformMatrix4fv(g_u_mvp, 1, GL_FALSE, id);
    /* banner background */
    float banner[] = {
        -0.95f, 0.75f,0.0f, 0.08f,0.08f,0.12f,0.85f,
         0.95f, 0.75f,0.0f, 0.08f,0.08f,0.12f,0.85f,
         0.95f, 0.95f,0.0f, 0.10f,0.10f,0.18f,0.85f,
        -0.95f, 0.95f,0.0f, 0.10f,0.10f,0.18f,0.85f,
    };
    unsigned short bi[] = {0,1,2,0,2,3};
    glEnableVertexAttribArray((GLuint)g_a_pos);
    glEnableVertexAttribArray((GLuint)g_a_col);
    glVertexAttribPointer((GLuint)g_a_pos,3,GL_FLOAT,GL_FALSE,7*sizeof(float),banner);
    glVertexAttribPointer((GLuint)g_a_col,4,GL_FLOAT,GL_FALSE,7*sizeof(float),banner+3);
    glDrawElements(GL_TRIANGLES,6,GL_UNSIGNED_SHORT,bi);
    /* frame counter progress bar */
    float p = (float)((g_frame/2) % 100) / 100.0f;
    float x1 = -0.90f + 1.80f*p;
    float bar[] = {
        -0.90f,0.80f,0.0f, 0.2f,0.8f,0.3f,1.0f,
         x1,   0.80f,0.0f, 0.2f,0.8f,0.3f,1.0f,
         x1,   0.88f,0.0f, 0.2f,0.8f,0.3f,1.0f,
        -0.90f,0.88f,0.0f, 0.2f,0.8f,0.3f,1.0f,
    };
    glVertexAttribPointer((GLuint)g_a_pos,3,GL_FLOAT,GL_FALSE,7*sizeof(float),bar);
    glVertexAttribPointer((GLuint)g_a_col,4,GL_FLOAT,GL_FALSE,7*sizeof(float),bar+3);
    glDrawElements(GL_TRIANGLES,6,GL_UNSIGNED_SHORT,bi);
    glDisableVertexAttribArray((GLuint)g_a_pos);
    glDisableVertexAttribArray((GLuint)g_a_col);
    glEnable(GL_DEPTH_TEST);
}

static int gles_init(void) {
    const char *ver;
    MF_GL_LOGI("gles_init: starting (SDL3 GLES2 diagnostic backend)");
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "landscape");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        /* may already be initialized by plat_start; that's ok */
        MF_GL_LOGI("SDL_Init(video) note: %s (may already be init)", SDL_GetError());
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

    g_win = SDL_GL_GetCurrentWindow();
    if (!g_win) {
        g_win = SDL_CreateWindow("MFactor", g_w, g_h, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
        if (!g_win) {
            MF_GL_LOGE("SDL_CreateWindow failed: %s", SDL_GetError());
            return 0;
        }
        SDL_ShowWindow(g_win);
    } else {
        MF_GL_LOGI("using existing SDL window");
    }
    g_ctx = SDL_GL_CreateContext(g_win);
    if (!g_ctx) {
        MF_GL_LOGE("SDL_GL_CreateContext failed: %s", SDL_GetError());
        return 0;
    }
    SDL_GL_MakeCurrent(g_win, g_ctx);
    SDL_GL_SetSwapInterval(1); /* cap 60fps */
    SDL_SetWindowFullscreen(g_win, true); /* the game is laid out for the whole screen */
    SDL_GetWindowSizeInPixels(g_win, &g_w, &g_h);
    ver = (const char*)glGetString(GL_VERSION);
    MF_GL_LOGI("GL_VERSION=%s", ver ? ver : "(null)");
    MF_GL_LOGI("GL_RENDERER=%s", (const char*)glGetString(GL_RENDERER));
    MF_GL_LOGI("GL_VENDOR=%s", (const char*)glGetString(GL_VENDOR));
    MF_GL_LOGI("window pixels=%dx%d", g_w, g_h);
    if (!make_program()) {
        MF_GL_LOGE("failed to build diagnostic shader program");
        return 0;
    }
    if (!make_prog2d()) {
        MF_GL_LOGE("failed to build 2D shader program (continuing)");
    }
    if (!make_prog3d()) {
        MF_GL_LOGE("failed to build 3D basic shader program (continuing)");
    }
    ensure_white_tex();
    { GLint hr[2] = {0, 0}, hp = 0;
      glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_HIGH_FLOAT, hr, &hp);
      MF_GL_LOGI("fragment highp float: range=2^%d, %d mantissa bits (0 bits = unsupported, shaders stay mediump)", (int)hr[1], (int)hp); }
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    g_inited = 1;
    return 1;
}

static void gles_shutdown(void) {
    if (g_prog) { glDeleteProgram(g_prog); g_prog = 0; }
    if (g_ctx) { SDL_GL_DestroyContext(g_ctx); g_ctx = NULL; }
    if (g_win) { SDL_DestroyWindow(g_win); g_win = NULL; }
    g_inited = 0;
}

static const char *gles_report(void) { return "render: Android GLES2 diagnostic backend (Task 011)"; }
static float gles_render_scale(void) {
#ifdef __ANDROID__
    float s = settings_value("Render Scale", 100.0f);
    /* fallback: Android menu writes this file */
    {
        char p[1200];
        FILE *f;
        snprintf(p, sizeof(p), "%s/render_scale.txt", android_port_dir());
        f = fopen(p, "rb");
        if (f) {
            char buf[64]; size_t n = fread(buf, 1, sizeof(buf) - 1, f);
            buf[n] = 0;
            fclose(f);
            if (n > 0) {
                float v = (float)atof(buf);
                if (v >= 10.0f && v <= 100.0f) s = v;
            }
        }
    }
    if (s > 1.5f) s = s / 100.0f;
    if (s < 0.50f) s = 0.50f;
    if (s > 1.0f) s = 1.0f;
    return s;
#else
    return 1.0f;
#endif
}
static void gles_scale_ensure(int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (g_scale_fbo && g_scale_w == w && g_scale_h == h) return;
    if (g_scale_tex) { GLuint t=g_scale_tex; glDeleteTextures(1,&t); g_scale_tex=0; }
    if (g_scale_dep) { GLuint r=g_scale_dep; glDeleteRenderbuffers(1,&r); g_scale_dep=0; }
    if (g_scale_fbo) { GLuint f=g_scale_fbo; glDeleteFramebuffers(1,&f); g_scale_fbo=0; }
    glGenTextures(1, &g_scale_tex);
    glBindTexture(GL_TEXTURE_2D, g_scale_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glGenRenderbuffers(1, &g_scale_dep);
    glBindRenderbuffer(GL_RENDERBUFFER, g_scale_dep);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, w, h);
    glGenFramebuffers(1, &g_scale_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_scale_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_scale_tex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g_scale_dep);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        MF_GL_LOGE("render scale fbo incomplete (%dx%d), disabling", w, h);
        if (g_scale_tex) { GLuint t=g_scale_tex; glDeleteTextures(1,&t); g_scale_tex=0; }
        if (g_scale_dep) { GLuint r=g_scale_dep; glDeleteRenderbuffers(1,&r); g_scale_dep=0; }
        if (g_scale_fbo) { GLuint f=g_scale_fbo; glDeleteFramebuffers(1,&f); g_scale_fbo=0; }
        g_scale_w = 0; g_scale_h = 0;
        g_render_scale = 1.0f;
        g_w = g_rw; g_h = g_rh;
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return;
    }
    g_scale_w = w; g_scale_h = h;
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}
static GLuint gles_screen_fbo(void) {
    if (g_render_scale < 0.999f) { gles_scale_ensure(g_w, g_h); return g_scale_fbo; }
    return 0;
}
static void gles_screen_size(int *w, int *h) {
    int sw, sh;
    if (g_win) SDL_GetWindowSizeInPixels(g_win, &sw, &sh);
    else { sw = g_w; sh = g_h; }
    g_rw = sw; g_rh = sh;
    g_render_scale = gles_render_scale();
    g_w = (int)((float)sw * g_render_scale);
    g_h = (int)((float)sh * g_render_scale);
    /* keep even sizes to avoid shimmering from odd-size upscale */
    g_w -= (g_w & 1);
    g_h -= (g_h & 1);
    if (g_w < 320) g_w = 320;
    if (g_h < 240) g_h = 240;
    if (w) *w = g_w; if (h) *h = g_h;
}

static unsigned g_draw2d_count = 0;
static unsigned g_drawi_count = 0;
static unsigned g_sky_draws = 0;
static unsigned g_frame_draw2d = 0;
static unsigned g_frame_drawi = 0;

static void gles_frame_begin(void) {
    if (!g_inited) return;
    if (!SDL_GL_GetCurrentContext()) {
        if (g_ctx && g_win) SDL_GL_MakeCurrent(g_win, g_ctx);
    }
    {
        int sw=0, sh=0;
        if (g_win) SDL_GetWindowSizeInPixels(g_win, &sw, &sh);
        g_rw = sw; g_rh = sh;
        g_render_scale = gles_render_scale();
        g_w = (int)((float)sw * g_render_scale);
        g_h = (int)((float)sh * g_render_scale);
        g_w -= (g_w & 1);
        g_h -= (g_h & 1);
        if (g_w < 320) g_w = 320;
        if (g_h < 240) g_h = 240;
    }
    {
        static int logged = 0;
        if (!logged && g_rw > 0 && g_rh > 0) {
            logged = 1;
            MF_GL_LOGI("render scale: %.0f%% (%dx%d -> %dx%d)", g_render_scale * 100.0f, g_rw, g_rh, g_w, g_h);
        }
    }
    if (g_render_scale < 0.999f) {
        gles_scale_ensure(g_w, g_h);
        glBindFramebuffer(GL_FRAMEBUFFER, g_scale_fbo);
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    glViewport(0, 0, g_w > 0 ? g_w : 1, g_h > 0 ? g_h : 1);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    /* Diagnostic clear prevents black screen; engine may draw over it. */
    glClearColor(0.07f, 0.10f, 0.16f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    g_frame_draw2d = g_frame_drawi = 0;
    dyn_vbo_frame_reset();
}

static uint64_t g_last_swap_ns = 0;
static uint64_t g_fps_accum_ns = 0;
static unsigned g_fps_frames = 0;
static float g_last_fps = 0.0f;
float gfx_android_last_fps(void) { return g_last_fps; }

/* Wet state lasts only while frames keep setting it: the showroom and menus never call
   gles_sun_shadow_set, so without this the last race's rain stays on their car. */
static int g_wet_seen;
static void gles_wet_forget(void);
static void gles_present_scaled(void) {
    static GLuint prog = 0, vb = 0;
    static GLint a_pos = -1, a_uv = -1, u_tex = -1;
    if (g_render_scale >= 0.999f || !g_scale_tex) return;
    if (!prog) {
        const char *vs =
            "attribute vec2 aPos;\n"
            "attribute vec2 aUv;\n"
            "varying vec2 vUv;\n"
            "void main(){ vUv=aUv; gl_Position=vec4(aPos,0.0,1.0); }\n";
        const char *fs =
            "#ifdef GL_ES\nprecision mediump float;\n#endif\n"
            "varying vec2 vUv;\n"
            "uniform sampler2D uTex;\n"
            "void main(){ gl_FragColor=texture2D(uTex,vUv); }\n";
        GLuint v = glCreateShader(GL_VERTEX_SHADER);
        GLuint f = glCreateShader(GL_FRAGMENT_SHADER);
        GLint ok = 0; GLsizei len = 0;
        glShaderSource(v,1,&vs,NULL); glCompileShader(v);
        glGetShaderiv(v,GL_COMPILE_STATUS,&ok);
        if(!ok){ char log[512]; glGetShaderInfoLog(v,sizeof(log),&len,log); MF_GL_LOGE("scale vs: %s", log); glDeleteShader(v); glDeleteShader(f); return; }
        glShaderSource(f,1,&fs,NULL); glCompileShader(f);
        glGetShaderiv(f,GL_COMPILE_STATUS,&ok);
        if(!ok){ char log[512]; glGetShaderInfoLog(f,sizeof(log),&len,log); MF_GL_LOGE("scale fs: %s", log); glDeleteShader(v); glDeleteShader(f); return; }
        prog = glCreateProgram(); glAttachShader(prog,v); glAttachShader(prog,f); glLinkProgram(prog);
        glDeleteShader(v); glDeleteShader(f);
        glGetProgramiv(prog,GL_LINK_STATUS,&ok);
        if(!ok){ char log[512]; glGetProgramInfoLog(prog,sizeof(log),&len,log); MF_GL_LOGE("scale link: %s", log); glDeleteProgram(prog); prog=0; return; }
        a_pos = glGetAttribLocation(prog, "aPos");
        a_uv = glGetAttribLocation(prog, "aUv");
        u_tex = glGetUniformLocation(prog, "uTex");
    }
    if (!prog) return;
    if (!vb) glGenBuffers(1, &vb);
    {
        const GLfloat verts[] = {
            -1.f,-1.f, 0.f,0.f,
             1.f,-1.f, 1.f,0.f,
            -1.f, 1.f, 0.f,1.f,
             1.f, 1.f, 1.f,1.f
        };
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, g_rw > 0 ? g_rw : g_w, g_rh > 0 ? g_rh : g_h);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        glUseProgram(prog);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, g_scale_tex);
        glUniform1i(u_tex, 0);
        glBindBuffer(GL_ARRAY_BUFFER, vb);
        glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STREAM_DRAW);
        if (a_pos >= 0) { glEnableVertexAttribArray((GLuint)a_pos); glVertexAttribPointer((GLuint)a_pos,2,GL_FLOAT,GL_FALSE,4*sizeof(GLfloat),(const void*)0); }
        if (a_uv >= 0) { glEnableVertexAttribArray((GLuint)a_uv); glVertexAttribPointer((GLuint)a_uv,2,GL_FLOAT,GL_FALSE,4*sizeof(GLfloat),(const void*)(2*sizeof(GLfloat))); }
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        if (a_pos >= 0) glDisableVertexAttribArray((GLuint)a_pos);
        if (a_uv >= 0) glDisableVertexAttribArray((GLuint)a_uv);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
        glUseProgram(0);
    }
}

static void gles_frame_end(int system_dialog) {
    if (!g_wet_seen) gles_wet_forget();
    g_wet_seen = 0;
    (void)system_dialog;
    if (!g_inited) return;
    /* TASK035: no debug overlay: the game's own picture only.
       (the SHOT button writes a request file; capture the screen to Download/ as TGA) */
    if ((g_frame % 30) == 0) {
        char req[1200], out[1200];
        snprintf(req, sizeof(req), "%s/shot_request", android_port_dir());
        if (access(req, F_OK) == 0) {
            remove(req);
            {
                int w = g_w, h = g_h;
                uint8_t *px = (uint8_t*)malloc((size_t)w * (size_t)h * 4);
                if (px) {
                    snprintf(out, sizeof(out), "/storage/emulated/0/Download/MFactor-shot-%u.tga", g_frame);
                    if (gles_read_pixels(0, 0, w, h, px)) {
                        FILE *f = fopen(out, "wb");
                        if (f) {
                            uint8_t hdr[18];
                            memset(hdr, 0, sizeof(hdr));
                            hdr[2] = 2;
                            hdr[12] = (uint8_t)(w & 255); hdr[13] = (uint8_t)(w >> 8);
                            hdr[14] = (uint8_t)(h & 255); hdr[15] = (uint8_t)(h >> 8);
                            hdr[16] = 32; hdr[17] = 8; /* BGRA, bottom-left origin */
                            fwrite(hdr, 1, sizeof(hdr), f);
                            { int i; for (i = 0; i < w * h; i++) {
                                uint8_t r = px[i*4], g2 = px[i*4+1], b = px[i*4+2], a = px[i*4+3];
                                uint8_t o[4] = { b, g2, r, a };
                                fwrite(o, 1, 4, f);
                            } }
                            fclose(f);
                            MF_GL_LOGI("screenshot written: %s (%dx%d)", out, w, h);
                        } else MF_GL_LOGE("screenshot: cannot write %s", out);
                    }
                    free(px);
                }
            }
        }
    }
    if (g_render_scale < 0.999f) gles_present_scaled();
    g_frame++;
    SDL_GL_SwapWindow(g_win);
    log_gl("swap");
    /* TASK034: lightweight FPS / frame-time diagnostics. */
    {
        uint64_t now = SDL_GetTicksNS();
        if (g_last_swap_ns) { g_fps_accum_ns += now - g_last_swap_ns; g_fps_frames++; }
        g_last_swap_ns = now;
        if (g_fps_frames >= 120) {
            double ms = (double)g_fps_accum_ns / 1e6 / (double)g_fps_frames;
            double fps = g_fps_accum_ns ? 1e9 * (double)g_fps_frames / (double)g_fps_accum_ns : 0.0;
            g_last_fps = (float)fps;
            MF_GL_LOGI("perf: %.1f fps, %.2f ms/frame (frame=%u size=%dx%d draw2d=%u drawi=%u)",
                       fps, ms, g_frame, g_w, g_h, g_frame_draw2d, g_frame_drawi);
            g_fps_accum_ns = 0;
            g_fps_frames = 0;
        }
    }
}

static unsigned gles_frame_number(void) { return g_frame; }
static void gles_finish(void) { if(g_inited) glFinish(); }
static int g_target_mirror = 0;
static void gles_target_bind(const GlTarget *t) {
    static int last_w = -1, last_h = -1;
    if(!g_inited) return;
    if (t && t->fbo) {
        snprintf(g_last_op, sizeof(g_last_op), "target bind fbo=%u %dx%d", (unsigned)t->fbo, t->w, t->h);
        glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)t->fbo);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthMask(GL_TRUE);
        glClearColor(0.58f, 0.72f, 0.88f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glViewport(0, 0, t->w, t->h);
        g_target_mirror = (t->h > 0 && t->h <= 256) ? 1 : 0;
        gl_check("target_bind");
        if (t->w != last_w || t->h != last_h) { last_w = t->w; last_h = t->h;
            MF_GL_LOGI("target bind: fbo=%u %dx%d", (unsigned)t->fbo, t->w, t->h); }
    } else {
        GLuint sfbo = gles_screen_fbo();
        g_fbo_bound = 0;
        g_target_mirror = 0;
        glBindFramebuffer(GL_FRAMEBUFFER, sfbo);
        glViewport(0, 0, g_w, g_h);
        last_w = last_h = -1;
    }
}
/* TASK034: real GLES2 render targets (was: fake handles bound to the screen framebuffer). */
static GLuint g_diag_fbo, g_diag_tex, g_diag_dep;
static void diag_fbo(void) {
    if (g_diag_fbo) return;
    glGenTextures(1, &g_diag_tex);
    glBindTexture(GL_TEXTURE_2D, g_diag_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glGenFramebuffers(1, &g_diag_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_diag_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_diag_tex, 0);
    glGenRenderbuffers(1, &g_diag_dep);
    glBindRenderbuffer(GL_RENDERBUFFER, g_diag_dep);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, 16, 16);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g_diag_dep);
    MF_GL_LOGI("diag fbo: complete=%d", (int)(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE));
    g_fbo_bound = 0;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
}

static int gles_target_create(GlTarget *t, int w, int h, int with_depth) {
    GLuint tex = 0, fbo = 0, depth = 0;
    if (!t || !g_inited || w <= 0 || h <= 0) return 0;
    memset(t, 0, sizeof(*t));
    while (glGetError() != GL_NO_ERROR) {}

    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    {
        int pot = ((w & (w - 1)) == 0) && ((h & (h - 1)) == 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, pot ? GL_REPEAT : GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, pot ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    }
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);

    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);

    if (with_depth) {
        glGenRenderbuffers(1, &depth);
        glBindRenderbuffer(GL_RENDERBUFFER, depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            /* Driver rejected depth renderbuffer on this FBO size; detach and retry color-only */
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 0);
            glDeleteRenderbuffers(1, &depth);
            depth = 0;
        }
    }

    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        MF_GL_LOGE("target %dx%d incomplete (status=0x%x)", w, h, (unsigned)glCheckFramebufferStatus(GL_FRAMEBUFFER));
        g_target_failed++;
        g_fbo_bound = 0;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &tex);
        if (depth) glDeleteRenderbuffers(1, &depth);
        return 0;
    }

    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | (depth ? GL_DEPTH_BUFFER_BIT : 0));
    g_fbo_bound = 0;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);

    t->fbo = fbo;
    t->tex = tex;
    t->depth = depth;
    t->w = w;
    t->h = h;
    tex_dims_note(tex, w, h);
    g_target_made++;
    MF_GL_LOGI("target made: fbo=%u tex=%u depth=%u %dx%d", (unsigned)fbo, (unsigned)tex, (unsigned)depth, w, h);
    return 1;
}
static void gles_target_free(GlTarget *t) {
    if (!t) return;
    MF_GL_LOGI("target free: fbo=%u tex=%u %dx%d", (unsigned)t->fbo, (unsigned)t->tex, t->w, t->h);
    if (t->fbo) { GLuint f = (GLuint)t->fbo; glDeleteFramebuffers(1, &f); }
    if (t->tex) { GLuint x = (GLuint)t->tex; glDeleteTextures(1, &x); }
    if (t->depth) { GLuint d = (GLuint)t->depth; glDeleteRenderbuffers(1, &d); }
    memset(t, 0, sizeof(*t));
}
static void gles_viewport(int x, int y, int w, int h) { if(g_inited) glViewport(x, y, w, h); }
static void gles_scissor(int on, int x, int y, int w, int h) { if(!g_inited) return; if(on){ glEnable(GL_SCISSOR_TEST); glScissor(x, y, w, h);} else glDisable(GL_SCISSOR_TEST); }
static void gles_clear(unsigned what, const float rgba[4]) {
    GLbitfield m=0; if(!g_inited) return;
    if (what & 1) {
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        float r = rgba ? rgba[0] : 0.0f, g = rgba ? rgba[1] : 0.0f, b = rgba ? rgba[2] : 0.0f, a = rgba ? rgba[3] : 1.0f;
        /* Soften bright cyan 3D clear color so any gap under the SKYBOXI skirt matches the horizon haze */
        if (b > 0.60f && g > 0.40f && r < 0.50f) {
            r = 0.66f; g = 0.74f; b = 0.82f;
        }
        glClearColor(r, g, b, a);
        m |= GL_COLOR_BUFFER_BIT;
    }
    if (what & 2) { glDepthMask(GL_TRUE); m |= GL_DEPTH_BUFFER_BIT; }
    if (what & 4) { m |= GL_STENCIL_BUFFER_BIT; }
    if (m) glClear(m);
    if (g_fbo_bound) glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
}
static float g_proj[16], g_mv[16];
/* Wet road reflection: the mirrored view's picture, sampled by the main view's road.
   Mode 0 other views, 1 drawing the mirrored view, 2 drawing the main view. */
static int g_mf_refl_mode, g_mf_refl_ready;
static unsigned g_mf_refl_tex;
static float g_mf_refl_view[16], g_mf_refl_vp[16], g_mf_main_view[16], g_mf_refl_plane[4];
/* The viewer's speed (m/s), from how far the main view's eye moves: in the driving cameras it is the car's. */
static float g_mf_speed;
static void mf_speed_update(const float *v) {
    static float last[3];
    static unsigned long long last_ms;
    unsigned long long now = (unsigned long long)SDL_GetTicks();
    float e[3], d[3], dt, inst;
    int i;
    for (i = 0; i < 3; i++) e[i] = -(v[i*4]*v[12] + v[i*4+1]*v[13] + v[i*4+2]*v[14]);
    if (now - last_ms < 30) return;
    dt = (float)(now - last_ms) * 0.001f;
    for (i = 0; i < 3; i++) { d[i] = e[i] - last[i]; last[i] = e[i]; }
    last_ms = now;
    inst = sqrtf(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]) / dt;
    if (dt < 0.5f && inst < 150.0f) g_mf_speed += (inst - g_mf_speed) * 0.25f; /* camera cuts are left out */
}
void mf_refl_view(int mode, const float view[16], float plane_y) {
    if (mode == 2) mf_speed_update(view);
    g_mf_refl_mode = mode;
    if (mode == 1) {
        const float *v = view;
        memcpy(g_mf_refl_view, v, sizeof(g_mf_refl_view));
        /* keep only what is above the road (in eye space): culling is off here, the ground would hide all */
        g_mf_refl_plane[0] = v[4]; g_mf_refl_plane[1] = v[5]; g_mf_refl_plane[2] = v[6];
        g_mf_refl_plane[3] = -(v[4]*v[12] + v[5]*v[13] + v[6]*v[14]) - (plane_y + 0.1f);
    } else if (mode == 2) {
        memcpy(g_mf_main_view, view, sizeof(g_mf_main_view));
    }
}
void mf_refl_picture(unsigned tex) { g_mf_refl_tex = tex; g_mf_refl_ready = tex != 0; g_mf_refl_mode = 0; }
static int g_blend_on = 0;
static int g_blend_src = 2; /* GFX_ONE */
static int g_blend_dst = 1; /* GFX_ZERO */
static void mat_copy(float *d,const float*s){ memcpy(d,s,16*sizeof(float)); }
static void mat_ortho(float *m,float l,float r,float b,float t,float n,float f){
    memset(m,0,16*sizeof(float));
    m[0]=2.0f/(r-l); m[5]=2.0f/(t-b); m[10]=-2.0f/(f-n); m[15]=1.0f;
    m[12]=-(r+l)/(r-l); m[13]=-(t+b)/(t-b); m[14]=-(f+n)/(f-n);
}
static void gles_view_3d(const GfxView3D *v) {
    if(!v) return;
    /* TASK035: camera state, at most once a second (no per-frame spam). */
    {
        uint64_t now = SDL_GetTicksNS();
        if (now - g_last_cam_log_ns > 1000000000ull) {
            g_last_cam_log_ns = now;
            memcpy(g_last_frustum, v->frustum, sizeof(g_last_frustum));
            MF_GL_LOGI("camera: viewport=%d,%d %dx%d frustum l=%.2f r=%.2f b=%.2f t=%.2f n=%.2f f=%.2f",
                       v->x, v->y, v->w, v->h, v->frustum[0], v->frustum[1], v->frustum[2],
                       v->frustum[3], v->frustum[4], v->frustum[5]);
        }
    }
    gles_viewport(v->x, v->y, v->w, v->h);
    gles_scissor(0,0,0,0,0);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    g_blend_on = 0;
    /* projection from frustum l,r,b,t,n,f (OpenGL-style as engine provides) */
    { float l=v->frustum[0], r=v->frustum[1], b=v->frustum[2], t=v->frustum[3], n=v->frustum[4], f=v->frustum[5];
      memset(g_proj,0,sizeof(g_proj));
      g_proj[0]=2*n/(r-l); g_proj[5]=2*n/(t-b); g_proj[8]=(r+l)/(r-l); g_proj[9]=(t+b)/(t-b);
      g_proj[10]=-(f+n)/(f-n); g_proj[11]=-1.0f; g_proj[14]=-(2*f*n)/(f-n); }
    mat_identity(g_mv);
    /* basic light state defaults from view */
    g_basic_lighting = 1;
    memcpy(g_basic_ambient, v->ambient, sizeof(g_basic_ambient));
    memcpy(g_basic_lightcol, v->light_color, sizeof(g_basic_lightcol));
    g_basic_color[0]=g_basic_color[1]=g_basic_color[2]=g_basic_color[3]=1.0f;
    g_basic_tex_on = 0;
}
static void gles_view_frustum(const float frustum[6]) {
    if(!frustum) return;
    { float l=frustum[0], r=frustum[1], b=frustum[2], t=frustum[3], n=frustum[4], f=frustum[5];
      memset(g_proj,0,sizeof(g_proj));
      g_proj[0]=2*n/(r-l); g_proj[5]=2*n/(t-b); g_proj[8]=(r+l)/(r-l); g_proj[9]=(t+b)/(t-b);
      g_proj[10]=-(f+n)/(f-n); g_proj[11]=-1.0f; g_proj[14]=-(2*f*n)/(f-n); }
}
static void gles_view_2d(int w, int h, float left, float right, float bottom, float top) {
    if (g_fbo_bound) gles_viewport(0, 0, w > 0 ? w : 1, h > 0 ? h : 1);
    else gles_viewport(0,0,g_w>0?g_w:w,g_h>0?g_h:h);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    g_blend_on = 1;
    mat_ortho(g_proj, left, right, bottom, top, -1.0f, 1.0f);
    mat_identity(g_mv);
}
static GLenum gl_blend_factor(int f){
    switch(f){
        case 1: return GL_ZERO; case 2: return GL_ONE; case 3: return GL_SRC_COLOR; case 4: return GL_ONE_MINUS_SRC_COLOR;
        case 5: return GL_SRC_ALPHA; case 6: return GL_ONE_MINUS_SRC_ALPHA; case 7: return GL_DST_ALPHA; case 8: return GL_ONE_MINUS_DST_ALPHA;
        case 9: return GL_DST_COLOR; case 10: return GL_ONE_MINUS_DST_COLOR; case 11: return GL_SRC_ALPHA_SATURATE;
        default: return GL_ONE;
    }
}
static GLenum gl_depth_func(int f){
    switch(f){ case 0:return GL_NEVER; case 1:return GL_LESS; case 2:return GL_EQUAL; case 3:return GL_LEQUAL;
        case 4:return GL_GREATER; case 5:return GL_NOTEQUAL; case 6:return GL_GEQUAL; case 7:return GL_ALWAYS; default:return GL_LEQUAL; }
}
static void gles_state(const GfxState *s) {
    if(!s) return;
    g_blend_on = s->blend ? 1 : 0;
    g_blend_src = s->src;
    g_blend_dst = s->dst;
    if(s->blend){ glEnable(GL_BLEND); glBlendFunc(gl_blend_factor(s->src), gl_blend_factor(s->dst)); } else glDisable(GL_BLEND);
    if(s->depth_test){ glEnable(GL_DEPTH_TEST); glDepthFunc(gl_depth_func(s->depth_func)); } else glDisable(GL_DEPTH_TEST);
    g_depth_write_state = s->depth_write ? GL_TRUE : GL_FALSE;
    glDepthMask(g_depth_write_state);
    glDisable(GL_CULL_FACE); /* TASK035: winding is D3D's; culling would hide whole models */
}
static void gles_blend(int on) { if(!g_inited) return; g_blend_on = on ? 1 : 0; if(g_blend_on) glEnable(GL_BLEND); else glDisable(GL_BLEND); }
static void gles_blend_func(int src, int dst) { g_blend_src = src; g_blend_dst = dst; if(g_inited) glBlendFunc(gl_blend_factor(src), gl_blend_factor(dst)); }
static void gles_depth_test(int on) { if(!g_inited) return; if(on) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST); }
static void gles_depth_write(int on) {
    if(!g_inited) return;
    g_depth_write_state = on ? GL_TRUE : GL_FALSE;
    glDepthMask(g_depth_write_state);
}
static void gles_depth_func(int func) { if(g_inited) glDepthFunc(gl_depth_func(func)); }
static void gles_cull(int on) { (void)on; if(!g_inited) return; glDisable(GL_CULL_FACE); /* TASK035: winding is D3D's; culling would hide whole models */ }
static void gles_front_flip(int on) { (void)on; if(g_inited) glFrontFace(on?GL_CW:GL_CCW); }
static int g_mf_casc; /* a shadow cascade is being drawn (set below) */
static void gles_depth_bias(int bias) {
    if (g_inited && g_mf_casc) { glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(1.75f, 4.0f); return; } /* the casters keep their slope bias */
    if (!g_inited) return;
    if (bias) {
        /* decals and ground marks: pull them toward the eye so coplanar surfaces do not fight */
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-1.0f, -(float)bias);
    } else {
        glDisable(GL_POLYGON_OFFSET_FILL);
    }
}
/* sizes of the textures this backend made (GLES2 cannot query them) */
static struct { GLuint id; int w, h; } g_tex_dims[1024];
static int g_tex_dims_n;
static void tex_dims_note(GLuint id, int w, int h) {
    if (g_tex_dims_n < (int)(sizeof(g_tex_dims)/sizeof(g_tex_dims[0]))) {
        g_tex_dims[g_tex_dims_n].id = id; g_tex_dims[g_tex_dims_n].w = w; g_tex_dims[g_tex_dims_n].h = h;
        g_tex_dims_n++;
    }
}
static int tex_dims_get(GLuint id, int *w, int *h) {
    int i;
    for (i = g_tex_dims_n - 1; i >= 0; i--) if (g_tex_dims[i].id == id) { *w = g_tex_dims[i].w; *h = g_tex_dims[i].h; return 1; }
    return 0;
}

static GLuint g_tex_white = 0;
static int g_max_tex = 0; /* the GPU's GL_MAX_TEXTURE_SIZE (queried once) */
static int g_max_aniso = 0; /* GL_EXT_texture_filter_anisotropic, 0 without */
static GLuint g_tex_black = 0;
static GLuint g_tex_flat = 0;
static GLuint g_tex_cube_black = 0;
static GLuint g_prog2d = 0;
static GLint g2_a_pos=-1,g2_a_uv=-1,g2_a_col=-1,g2_u_mvp=-1,g2_u_tex=-1,g2_u_use_tex=-1;
static void ensure_white_tex(void){
    if(g_tex_white) return;
    uint8_t px[4] = {255,255,255,255};
    glGenTextures(1,&g_tex_white); glBindTexture(GL_TEXTURE_2D,g_tex_white);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,px);
    { uint8_t bk[4] = {0,0,0,255}, fl[4] = {128,128,255,255};
      glGenTextures(1,&g_tex_black); glBindTexture(GL_TEXTURE_2D,g_tex_black);
      glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
      glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,bk);
      glGenTextures(1,&g_tex_flat); glBindTexture(GL_TEXTURE_2D,g_tex_flat);
      glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
      glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,fl);
      glGenTextures(1,&g_tex_cube_black); glBindTexture(GL_TEXTURE_CUBE_MAP,g_tex_cube_black);
      glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
      { int face; for (face = 0; face < 6; face++) glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face,0,GL_RGBA,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,bk); } }
}
static int make_prog2d(void){
    const char *vs =
        "attribute vec2 a_pos;\nattribute vec2 a_uv;\nattribute vec4 a_col;\n"
        "uniform mat4 u_mvp;\nvarying vec2 v_uv;\nvarying vec4 v_col;\n"
        "void main(){ v_uv=a_uv; v_col=a_col; gl_Position=u_mvp*vec4(a_pos,0.0,1.0); }\n";
    const char *fs =
        "precision mediump float;\nvarying vec2 v_uv;\nvarying vec4 v_col;\n"
        "uniform sampler2D u_tex; uniform float u_use_tex;\n"
        "void main(){ vec4 t = mix(vec4(1.0), texture2D(u_tex,v_uv), u_use_tex); gl_FragColor = v_col * t; }\n";
    GLuint v=compile_shader(GL_VERTEX_SHADER,vs,"?"), f=compile_shader(GL_FRAGMENT_SHADER,fs,"?"); GLint ok=0;
    if(!v||!f){ if(v)glDeleteShader(v); if(f)glDeleteShader(f); return 0; }
    g_prog2d = glCreateProgram(); glAttachShader(g_prog2d,v); glAttachShader(g_prog2d,f);
    glBindAttribLocation(g_prog2d,0,"a_pos"); glBindAttribLocation(g_prog2d,1,"a_uv"); glBindAttribLocation(g_prog2d,2,"a_col");
    glLinkProgram(g_prog2d); glDeleteShader(v); glDeleteShader(f);
    glGetProgramiv(g_prog2d,GL_LINK_STATUS,&ok);
    if(!ok){ char log[512]; GLsizei n=0; glGetProgramInfoLog(g_prog2d,sizeof(log),&n,log); MF_GL_LOGE("prog2d link failed: %s",log); g_shader_errors++; glDeleteProgram(g_prog2d); g_prog2d=0; return 0; }
    g2_a_pos=glGetAttribLocation(g_prog2d,"a_pos"); g2_a_uv=glGetAttribLocation(g_prog2d,"a_uv"); g2_a_col=glGetAttribLocation(g_prog2d,"a_col");
    g2_u_mvp=glGetUniformLocation(g_prog2d,"u_mvp"); g2_u_tex=glGetUniformLocation(g_prog2d,"u_tex"); g2_u_use_tex=glGetUniformLocation(g_prog2d,"u_use_tex");
    return 1;
}

/* Halve an RGBA picture (box filter), for textures over the GPU's limit. */
static uint8_t *halve_rgba(const uint8_t *src, int w, int h, int *ow, int *oh) {
    int nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1, x, y;
    uint8_t *out = (uint8_t*)malloc((size_t)nw * nh * 4);
    if (!out) return NULL;
    for (y = 0; y < nh; y++) for (x = 0; x < nw; x++) {
        int sx = x * 2, sy = y * 2, c;
        for (c = 0; c < 4; c++) {
            int x1 = sx + 1 < w ? sx + 1 : sx, y1 = sy + 1 < h ? sy + 1 : sy;
            unsigned v = src[((size_t)sy*w+sx)*4+c] + src[((size_t)sy*w+x1)*4+c]
                       + src[((size_t)y1*w+sx)*4+c] + src[((size_t)y1*w+x1)*4+c];
            out[((size_t)y*nw+x)*4+c] = (uint8_t)(v / 4);
        }
    }
    *ow = nw; *oh = nh;
    return out;
}

static GlTex gles_tex_rgba_mips(const uint8_t *rgba, int w, int h, int repeat, int mips) {
    GlTex t={0,0,0}; GLuint tex=0; uint8_t *shrunk = NULL; (void)mips;
    if(!g_inited || !rgba || w<=0 || h<=0) return t;
    if (!g_max_tex) {
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &g_max_tex); if (g_max_tex <= 0) g_max_tex = 2048;
        /* anisotropic filtering sharpens the track at grazing angles (GLES2 has it as an extension) */
        if (strstr((const char*)(glGetString(GL_EXTENSIONS) ? glGetString(GL_EXTENSIONS) : (const unsigned char*)""), "GL_EXT_texture_filter_anisotropic")) {
            glGetIntegerv(0x84FF, &g_max_aniso);
            if (g_max_aniso > 4) g_max_aniso = 4;
        }
    }
    while (w > g_max_tex || h > g_max_tex) {
        int nw, nh;
        uint8_t *n = halve_rgba(shrunk ? shrunk : rgba, w, h, &nw, &nh);
        free(shrunk);
        if (!n) break;
        shrunk = n; w = nw; h = nh;
    }
    if (shrunk) rgba = shrunk;
    ensure_white_tex();
    glGenTextures(1,&tex); glBindTexture(GL_TEXTURE_2D,tex);
    /* LINEAR only: any missing mip level makes the texture incomplete and every
       draw using it fails (0x502) */
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    { int pot = ((w & (w-1)) == 0) && ((h & (h-1)) == 0);
      int rep = repeat && pot; /* GLES2: NPOT textures only support CLAMP_TO_EDGE */
      glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S, rep?GL_REPEAT:GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T, rep?GL_REPEAT:GL_CLAMP_TO_EDGE);
      if (g_max_aniso > 1) glTexParameterf(GL_TEXTURE_2D, 0x84FE, (GLfloat)g_max_aniso); }
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
    g_tex_count++; g_tex_bytes += (unsigned long long)w*(unsigned long long)h*4ull;
    tex_dims_note(tex, w, h);
    if (g_tex_count <= 5) MF_GL_LOGI("tex made: id=%u %dx%d repeat=%d", (unsigned)tex, w, h, repeat);
    free(shrunk);
    gl_check("tex upload");
    t.tex=tex; t.w=w; t.h=h; return t;
}
static GlTex gles_tex_file(const char *name, const uint8_t *data, size_t size, int repeat, int mip_mode, int skip, int plain, uint32_t key) {
    Image img; GlTex t={0,0,0}; (void)mip_mode;
    if(!data || size==0) return t;
    memset(&img,0,sizeof(img));
    /* Try DDS first (common), then generic image decode. */
    if (size>=4 && memcmp(data,"DDS ",4)==0) {
        if (!image_dds_decode(data,size,0,&img)) { MF_GL_LOGE("tex decode FAILED (DDS): %s (%u bytes)", name?name:"?", (unsigned)size); return t; }
        if (plain) {
            /* image_file_alpha() rejects DDS.  Use the actual decoded source:
               keyed pixels are handled whether or not source alpha exists; don't
               force an opaque DDS or destroy alpha already decoded. */
            int file_alpha = 0;
            size_t npix = (size_t)(img.width > 0 ? img.width : 0) * (size_t)(img.height > 0 ? img.height : 0);
            size_t k;
            if (img.rgba) {
                for (k = 0; k < npix; k++) {
                    if (img.rgba[k * 4 + 3] != 255) { file_alpha = 1; break; }
                }
            }
            image_stage_keys(&img, key, file_alpha);
        }
        if (skip>0) image_reduce(&img, skip, 0);
    } else {
        if (plain) {
            if(!image_decode_plain(name?name:"tex",data,size,&img)) { MF_GL_LOGE("tex decode FAILED (plain): %s (%u bytes)", name?name:"?", (unsigned)size); return t; }
            image_stage_keys(&img, key, image_file_alpha(name?name:"tex",data,size));
        } else {
            if(!image_decode(name?name:"tex",data,size,&img)) { MF_GL_LOGE("tex decode FAILED: %s (%u bytes)", name?name:"?", (unsigned)size); return t; }
        }
        if (skip>0) image_reduce(&img, skip, 0);
    }
    t = gles_tex_rgba_mips(img.rgba, img.width, img.height, repeat, 0);
    image_free(&img);
    return t;
}
static GlTex gles_tex_stage(const char *name, const uint8_t *data, size_t size, int skip, int mip_mode, uint32_t key) { return gles_tex_file(name,data,size,1,mip_mode,skip,1,key); }
static GlTex gles_tex_stage_rgba(const char *name, uint8_t **rgba, int w, int h, int skip) {
    GlTex t={0,0,0}; Image img; (void)name;
    if(!rgba || !*rgba) return t;
    img.width=w; img.height=h; img.rgba=*rgba; *rgba=NULL;
    if (skip>0) image_reduce(&img, skip, 0);
    t = gles_tex_rgba_mips(img.rgba, img.width, img.height, 1, 0);
    image_free(&img);
    return t;
}
static unsigned gles_tex_cube(const uint8_t *data, size_t size) {
    /* A DDS cubemap: one header, then six faces, each a full mip chain. Each face is decoded
       through a one-level copy of the header (image_dds_decode takes one face at a time). */
    GLuint tex = 0;
    int w = 0, h = 0, mips = 0, block = 0, f, level;
    size_t chain = 0, off = 128;
    uint8_t hdr[128];
    if (!g_inited || !data || size <= 128 || memcmp(data, "DDS ", 4) != 0) return 0;
    if (!image_dds_info(data, size, &w, &h, &mips, &block) || w <= 0 || h <= 0) return 0;
    if (mips <= 0) mips = 1;
    { unsigned bpp = (unsigned)data[88] | (unsigned)data[89] << 8; /* dwRGBBitCount for uncompressed */
      for (level = 0; level < mips; level++) {
          int wi = w >> level, hi = h >> level;
          if (wi < 1) wi = 1;
          if (hi < 1) hi = 1;
          chain += block ? (size_t)((wi + 3) / 4) * (size_t)((hi + 3) / 4) * (size_t)block
                         : (size_t)wi * (size_t)hi * (bpp / 8 ? bpp / 8 : 4);
      } }
    if (128 + chain * 6 > size + chain) return 0; /* tolerate a short last face */
    memcpy(hdr, data, 128);
    hdr[8 + 20] = 1;         /* dwMipMapCount = 1 */
    hdr[8 + 24 + 4 + 4] = 0; /* dwCaps2: no cubemap bits (cleared below in one go) */
    memset(hdr + 8 + 24 + 4 + 4, 0, 4);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_CUBE_MAP, tex);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    {
        int faces = 0;
        for (f = 0; f < 6; f++) {
            uint8_t *tmp = (uint8_t*)malloc(128 + chain);
            Image img;
            if (!tmp) break;
            memcpy(tmp, hdr, 128);
            if (off + chain <= size) memcpy(tmp + 128, data + off, chain);
            else memset(tmp + 128, 0, chain);
            memset(&img, 0, sizeof(img));
            if (image_dds_decode(tmp, 128 + chain, 0, &img)) {
                glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, GL_RGBA, img.width, img.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, img.rgba);
                image_free(&img);
                g_tex_count++;
                faces++;
            } else {
                MF_GL_LOGE("cube face %d failed to decode", f);
            }
            free(tmp);
            off += chain;
        }
        if (faces != 6) {
            /* an incomplete cube makes every draw that samples it fail (0x502) */
            MF_GL_LOGE("cube %dx%d has %d of 6 faces: dropped", w, h, faces);
            glDeleteTextures(1, &tex);
            return 0;
        }
    }
    tex_dims_note(tex, w, h);
    MF_GL_LOGI("tex made: cube id=%u %dx%d", (unsigned)tex, w, h);
    return tex;
}
static unsigned gles_cube_from_targets(unsigned cube, const GlTarget faces[6], int n) { (void)faces;(void)n; return cube; }
static GlTex gles_tex_face(const uint8_t *rgba, int w, int h) { return gles_tex_rgba_mips(rgba,w,h,1,0); }
static int gles_tex_write_rect(unsigned tex, int w, int h, const uint8_t *rgba, int x0, int y0, int x1, int y1) {
    (void)w;(void)h;
    if(!tex||!rgba||x1<=x0||y1<=y0) return 0;
    glBindTexture(GL_TEXTURE_2D,(GLuint)tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    /* upload full row subset by temp copy */
    { int rw=x1-x0, rh=y1-y0; uint8_t *tmp=(uint8_t*)malloc((size_t)rw*rh*4);
      if(!tmp) return 0;
      for(int yy=0; yy<rh; yy++) memcpy(tmp + (size_t)yy*rw*4, rgba + ((size_t)(y0+yy)*w + x0)*4, (size_t)rw*4);
      glTexSubImage2D(GL_TEXTURE_2D,0,x0,y0,rw,rh,GL_RGBA,GL_UNSIGNED_BYTE,tmp); free(tmp);
      /* a partial write leaves the mip levels stale: the text would sample empty at any minified scale */
      gl_check("write_rect"); }
    return 1;
}
static void gles_tex_repeat(unsigned tex, int repeat) {
    int w = 0, h = 0;
    if(!tex) return;
    glBindTexture(GL_TEXTURE_2D,(GLuint)tex);
    /* GLES2: an NPOT texture with REPEAT is INCOMPLETE - every later use on it fails (0x502) */
    /* incomplete-texture rule: only known power-of-two textures may repeat */
    if (!tex_dims_get((GLuint)tex, &w, &h) || ((w & (w-1)) != 0) || ((h & (h-1)) != 0)) repeat = 0;
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,repeat?GL_REPEAT:GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,repeat?GL_REPEAT:GL_CLAMP_TO_EDGE);
}
static void gles_tex_free(unsigned tex) { GLuint t=(GLuint)tex; if(t) glDeleteTextures(1,&t); }
static uint32_t gles_tex_texel(unsigned tex, int w, int x, int y) { (void)tex;(void)w;(void)x;(void)y; return 0; }
/* old buffer/basic stubs removed: real implementations above */
static void gles_basic_arrays_on(unsigned arrays){ if(arrays&GFX_ARR_POS) g_basic_pos=1; if(arrays&GFX_ARR_NRM) g_basic_nrm=1; if(arrays&GFX_ARR_UV) g_basic_uv=1; if(arrays&GFX_ARR_COL) g_basic_col=1; }
static void gles_basic_arrays_off(unsigned arrays){ if(arrays&GFX_ARR_POS) g_basic_pos=0; if(arrays&GFX_ARR_NRM) g_basic_nrm=0; if(arrays&GFX_ARR_UV) g_basic_uv=0; if(arrays&GFX_ARR_COL) g_basic_col=0; }
static void gles_basic_pointers(int stride, size_t pos, int pos_dims, long nrm, long uv){
    g_prog_active = 0; g_stub_active = 0;
    g_client_mode=0; g_basic_stride=stride; g_basic_pos_off=pos; g_basic_pos_dims=pos_dims;
    if(nrm>=0) { g_basic_nrm_off=(size_t)nrm; g_basic_nrm=1; }
    if(uv>=0)  { g_basic_uv_off=(size_t)uv;  g_basic_uv=1; }
}
static void gles_basic_client(const float *xyz, const float *uv){ g_prog_active = 0; g_stub_active = 0; g_client_mode=1; g_client_xyz=xyz; g_client_uv=uv; g_basic_pos=1; g_basic_uv = uv?1:0; g_basic_nrm=0; g_basic_pos_dims=3; }
static void gles_basic_texture(int on){ g_basic_tex_on = on?1:0; }
static void gles_basic_bind(unsigned tex){ g_basic_tex = tex; }
static int g_at_func;
static float g_at_ref;
static GLint g3_u_atfunc = -1;
static GLint g3_u_atref = -1;

static void gles_basic_bias(float bias){ (void)bias; }
static void gles_basic_color(float r,float g,float b,float a){ g_basic_color[0]=r; g_basic_color[1]=g; g_basic_color[2]=b; g_basic_color[3]=a; }
static void gles_basic_alpha_test(int func, float ref){
    /* Alpha test parameters stored for shader-based testing.
       Fixed-function GL_ALPHA_TEST and glAlphaFunc are not available in GLES2 core.
       func=0 and func=GFX_ALWAYS (7) mean "never discard". */
    if (func <= 0 || func > 7)
        func = GFX_ALWAYS;
    g_at_func = func;
    g_at_ref = ref;
}static int gles_basic_lit(void){ return g_basic_lighting; }
static void gles_basic_light(const float dir[3], const float view[16]){
    if(view) mat_copy(g_mv, view);
    if(dir){
        /* Match Vulkan backend: transform by modelview and normalize, store as light eye direction. */
        float v[3], l;
        v[0] = -(g_mv[0]*dir[0] + g_mv[4]*dir[1] + g_mv[8]*dir[2]);
        v[1] = -(g_mv[1]*dir[0] + g_mv[5]*dir[1] + g_mv[9]*dir[2]);
        v[2] = -(g_mv[2]*dir[0] + g_mv[6]*dir[1] + g_mv[10]*dir[2]);
        l = sqrtf(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);
        if(l>0.0f){ v[0]/=l; v[1]/=l; v[2]/=l; }
        g_basic_lightdir[0]=v[0]; g_basic_lightdir[1]=v[1]; g_basic_lightdir[2]=v[2];
    }
}
static void gles_basic_fog(int mode, float start, float end, float density, const float color[3]){ (void)mode;(void)start;(void)end;(void)density;(void)color; }
static void gles_basic_lighting(int on){ g_basic_lighting = on?1:0; }
static void gles_basic_modelview(const float mv[16]){ if(mv) mat_copy(g_mv,mv); }

/* GfxProg is opaque to engine; local stub type */
/* ================= TASK037: the engine's per-material programs =================
   The engine gives a GfxProgDesc and the shared CG text (game/shaders.c); this
   backend makes one GLSL ES 1.00 program of it and binds the engine's
   attributes, maps and parameters. The interface contract is documented in
   game/gfx.h beside GfxProgNeeds, shader_vertex_body and shader_pixel_body. */

typedef struct SB { char *p; size_t n, cap; } SB;
static void sb_add(SB *b, const char *fmt, ...) {
    va_list ap; int k;
    if (b->n + 1 >= b->cap) return;
    va_start(ap, fmt);
    k = vsnprintf(b->p + b->n, b->cap - b->n, fmt, ap);
    va_end(ap);
    if (k > 0) b->n += ((size_t)k < b->cap - b->n) ? (size_t)k : (b->cap - b->n - 1);
}

/* CG names the shared text uses, mapped by the GLSL ES preprocessor. */
static void sb_cg_defs(SB *b) {
    sb_add(b, "#define float2 vec2\n#define float3 vec3\n#define float4 vec4\n"
              "#define saturate(x) clamp(x, 0.0, 1.0)\n#define lerp(a,b,t) mix(a,b,t)\n"
              "#define rsqrt(x) inversesqrt(x)\n");
}

struct GfxProg {
    GLuint prog;
    GLint uMVP, uMV, uModel;
    GLint uMap[RS_COUNT];
    GLint uAmb, uDif, uSun, uSpc, uKk, uKz, uTint;
    GLint uFog, uFogM, uFogColor;
    GLint uOn, uOp[GFX_OMNI_MAX], uOc[GFX_OMNI_MAX];
    GLint uAtFunc, uAtRef;
    GLint uTestOn, uRef;
    int test_on;
    int is_sky;
    int sky_kind;
    GLint uSky;
    GLint uSkyViewport, uSkyProj, uSkyCamR, uSkyCamU, uSkyCamF;
    GLint uSkyLUT, uSkyNoise;
    GLint uWet; GLint uClip, uRefl, uReflM, uReflOn;
    GLint uStill; /* car splashes fade with speed */
    GLint uDim; /* rain darkening of the scenery */
    GLint uDl, uDc, uDlLa, uDlW; int mf_dl; /* ~Directional Light */
    GLint uShMap, uShM, uShRD, uShF, uShK; int mf_sh;
    GLint uPuddle, uWmap, uWmap2, uWaterTable, uWaterAtlas;
    int cube_unit;
    GLint uBone;
    GLint uW0, uW1, uW2;
    int n_maps;
};
static GfxProg g_prog_stub; /* for a mod's shader: no GL program, the basic path draws */
/* The last per-material values, set as uniforms at the draw. */
static GfxMatParams g_mat;
static float g_wet[4] = {0.0f, 0.0f, 0.0f, 0.0f};
static float g_puddle[4] = {0.0f, 0.0f, 0.0f, 0.0f};
static float g_wmap[4] = {0.0f, 0.0f, 0.0f, 0.0f};
static float g_wmap2[4] = {0.0f, 0.0f, 0.0f, 0.0f};
static unsigned g_water_tex[2] = {0u, 0u};
static int g_car_wet_pass = 0;
static float g_wet3_saved = 0.0f;
static float g_car_speed_est = 0.0f;
static GLuint g_sky_lut_tex = 0;
static GLuint g_sky_noise_tex = 0;

static float mf_clampf(float v, float a, float b){ if(v<a) return a; if(v>b) return b; return v; }
static float mf_hash2d(float x, float y){
    float n = sinf(x*127.1f + y*311.7f) * 43758.5453f;
    return n - floorf(n);
}

static void sky_tex_ensure(void){
    unsigned char *lut;
    unsigned char *noise;
    int x,y;
    if(g_sky_lut_tex && g_sky_noise_tex) return;
    lut = (unsigned char*)malloc(64*32*4);
    noise = (unsigned char*)malloc(128*128*4);
    if(!lut || !noise){ if(lut) free(lut); if(noise) free(noise); return; }
    for(y=0;y<32;y++){
        for(x=0;x<64;x++){
            float u = (float)x/63.0f;
            float v = (float)y/31.0f;
            float sunCos = u*2.0f - 1.0f;
            float viewUp = v;
            float rayleigh = 0.6f + 0.4f*(1.0f - viewUp);
            float mie = (float)exp((double)((sunCos-1.0f)*8.0f)) * (0.4f + 0.6f*(1.0f-viewUp));
            float tR = mf_clampf(1.0f - rayleigh*0.45f, 0.05f, 1.0f);
            float tG = mf_clampf(1.0f - rayleigh*0.30f, 0.05f, 1.0f);
            float tB = mf_clampf(1.0f - rayleigh*0.18f, 0.05f, 1.0f);
            float ms = mf_clampf((1.0f-viewUp) * (0.25f + 0.75f*mf_clampf(sunCos*0.5f+0.5f,0.0f,1.0f)), 0.0f, 1.0f);
            int i = (y*64+x)*4;
            lut[i+0] = (unsigned char)(mf_clampf(tR + mie*0.15f,0.0f,1.0f)*255.0f);
            lut[i+1] = (unsigned char)(mf_clampf(tG + mie*0.12f,0.0f,1.0f)*255.0f);
            lut[i+2] = (unsigned char)(mf_clampf(tB + mie*0.10f,0.0f,1.0f)*255.0f);
            lut[i+3] = (unsigned char)(mf_clampf(ms,0.0f,1.0f)*255.0f);
        }
    }
    for(y=0;y<128;y++){
        for(x=0;x<128;x++){
            float nx = (float)x/128.0f;
            float ny = (float)y/128.0f;
            float n1 = mf_hash2d(nx*8.0f, ny*8.0f);
            float n2 = mf_hash2d(nx*16.0f + 3.1f, ny*16.0f + 7.3f);
            float n3 = mf_hash2d(nx*32.0f + 9.2f, ny*32.0f + 2.8f);
            float n4 = mf_hash2d(nx*64.0f + 1.7f, ny*64.0f + 5.4f);
            float fb = n1*0.5f + n2*0.25f + n3*0.125f + n4*0.125f;
            int i = (y*128+x)*4;
            noise[i+0] = (unsigned char)(mf_clampf(n1,0.0f,1.0f)*255.0f);
            noise[i+1] = (unsigned char)(mf_clampf(n2,0.0f,1.0f)*255.0f);
            noise[i+2] = (unsigned char)(mf_clampf(n3,0.0f,1.0f)*255.0f);
            noise[i+3] = (unsigned char)(mf_clampf(fb,0.0f,1.0f)*255.0f);
        }
    }
    if(!g_sky_lut_tex){ glGenTextures(1, &g_sky_lut_tex); }
    glBindTexture(GL_TEXTURE_2D, g_sky_lut_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, lut);
    if(!g_sky_noise_tex){ glGenTextures(1, &g_sky_noise_tex); }
    glBindTexture(GL_TEXTURE_2D, g_sky_noise_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 128, 128, 0, GL_RGBA, GL_UNSIGNED_BYTE, noise);
    glBindTexture(GL_TEXTURE_2D, 0);
    free(lut); free(noise);
}

static float g_car_last_x = 0.0f;
static float g_car_last_y = 0.0f;
static float g_car_last_z = 0.0f;
static int g_car_last_pos_ok = 0;
static GfxFrameParams g_frame_par;
static unsigned g_maps_tex[RS_COUNT];
static int g_maps_unit[RS_COUNT];
static int g_maps_n;
static GfxProg *g_prog_cur;


/* Which uv set each map reads, for the sampler declarations. */
static GLuint prog_compile(const char *vs_src, const char *fs_src, const char *what) {
    GLuint v = compile_shader(GL_VERTEX_SHADER, vs_src, what);
    GLuint f = compile_shader(GL_FRAGMENT_SHADER, fs_src, what);
    GLuint prog = 0;
    GLint ok = 0;
    if (!v || !f) { if (v) glDeleteShader(v); if (f) glDeleteShader(f); return 0; }
    prog = glCreateProgram();
    glAttachShader(prog, v);
    glAttachShader(prog, f);
    glBindAttribLocation(prog, 0, "aPos");
    glBindAttribLocation(prog, 1, "aNrm");
    glBindAttribLocation(prog, 2, "aCol");
    glBindAttribLocation(prog, 3, "aUV0");
    glBindAttribLocation(prog, 4, "aUV1");
    glBindAttribLocation(prog, 5, "aUV2");
    glBindAttribLocation(prog, 6, "aUV3");
    glBindAttribLocation(prog, 7, "aTan");
    glBindAttribLocation(prog, 8, "aBin");
    glLinkProgram(prog);
    glDeleteShader(v); glDeleteShader(f);
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048]; GLsizei n = 0; char line[2300];
        glGetProgramInfoLog(prog, sizeof(log), &n, log);
        snprintf(line, sizeof(line), "prog link failed (%s): %s", what ? what : "", log);
        MF_GL_LOGE("%s", line);
        glview_log(line);
        g_shader_errors++;
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

/* Build one material program from its description. */
static const char k_mf_sun[] =
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "uniform highp sampler2D uShMap;\n"
    "#else\n"
    "uniform sampler2D uShMap;\n"
    "#endif\n"
    "uniform mat4 uShM[5]; uniform vec2 uShRD[5]; uniform vec4 uShF; uniform vec4 uShK;\n"
    "varying float vSunShare;\n"
    "float sunV = 1.0;\n"
    "mat4 sh_m(int c) { if (c == 0) return uShM[0]; if (c == 1) return uShM[1]; if (c == 2) return uShM[2]; if (c == 3) return uShM[3]; return uShM[4]; }\n"
    "vec2 sh_rd(int c) { if (c == 0) return uShRD[0]; if (c == 1) return uShRD[1]; if (c == 2) return uShRD[2]; if (c == 3) return uShRD[3]; return uShRD[4]; }\n"
    "/* one depth texel of cascade c, held inside its tile of the 3 x 2 atlas */\n"
    "float sh_texel(int c, vec2 t) {\n"
    " t = clamp(t, vec2(0.5), vec2(uShF.z - 0.5));\n"
    " float row = c > 2 ? 1.0 : 0.0;\n"
    " return texture2D(uShMap, (vec2(float(c) - 3.0 * row, row) + t / uShF.z) / vec2(3.0, 2.0)).r;\n"
    "}\n"
    "/* hardware bilinear depth comparison, by hand */\n"
    "float sh_cmp(int c, vec2 uv, float z) {\n"
    " vec2 p = uv * uShF.z - 0.5; vec2 f = fract(p); vec2 b = floor(p) + 0.5;\n"
    " float a = step(z, sh_texel(c, b)); float x = step(z, sh_texel(c, b + vec2(1.0, 0.0)));\n"
    " float y = step(z, sh_texel(c, b + vec2(0.0, 1.0))); float w = step(z, sh_texel(c, b + vec2(1.0, 1.0)));\n"
    " return mix(mix(a, x, f.x), mix(y, w, f.x), f.y);\n"
    "}\n"
    "struct SunC { vec3 q; vec2 dz; float t; };\n"
    "SunC sun_at(int c, vec3 pe, vec3 ng, float off) {\n"
    " SunC a; vec2 rd = sh_rd(c); float R = rd.x; float D = rd.y; mat4 M = sh_m(c);\n"
    " a.t = 2.0 * R / uShF.y;\n"
    " vec3 v = mat3(M[0].xyz, M[1].xyz, M[2].xyz) * ng;\n"
    " vec3 n = vec3(v.xy * (2.0 * R * (uShF.z / uShF.y)), v.z * D);\n"
    " a.q = (M * vec4(pe + ng * off, 1.0)).xyz;\n"
    " a.q.z -= (0.5 * a.t + 0.05) / D;\n"
    " a.dz = -n.xy / (n.z < 0.0 ? min(n.z, -0.1) : max(n.z, 0.1)) * (a.t / D);\n"
    " return a;\n"
    "}\n"
    "float sun_pcf(int c, SunC a, float rho) {\n"
    " float lit = 0.0;\n"
    " for (int i = 0; i < 12; i++) {\n"
    "  float g = float(i) * 2.3999632;\n"
    "  vec2 o = vec2(cos(g), sin(g)) * (sqrt((float(i) + 0.5) / 12.0) * rho);\n"
    "  lit += sh_cmp(c, a.q.xy + o / uShF.z, a.q.z + dot(a.dz, o));\n"
    " }\n"
    " return lit * (1.0 / 12.0);\n"
    "}\n"
    "float sun_share(int c, float d, vec3 pe, vec3 ng) {\n"
    " vec2 rd = sh_rd(c);\n"
    " float off = 1.6 * rd.x / uShF.y + 0.03;\n"
    " SunC a = sun_at(c, pe, ng, off);\n"
    " if (a.q.x <= 0.0 || a.q.x >= 1.0 || a.q.y <= 0.0 || a.q.y >= 1.0) return 1.0;\n"
    " float sr = max(4.0, 0.3 / a.t);\n"
    " float eps = 0.75 * (abs(a.dz.x) + abs(a.dz.y)) + 0.5 * a.t / rd.y;\n"
    " float sum = 0.0; float nb = 0.0; float nc = 0.0;\n"
    " for (int i = 0; i < 8; i++) {\n"
    "  vec2 o;\n"
    "  if (i < 4) o = vec2(i == 0 || i == 3 ? -1.0 : 1.0, i < 2 ? -1.0 : 1.0);\n"
    "  else { float g = float(i - 4) * 2.3999632; o = vec2(cos(g), sin(g)) * (sqrt((float(i - 4) + 0.5) / 4.0) * sr); }\n"
    "  vec2 b0 = floor((a.q.xy + o / uShF.z) * uShF.z - 0.5) + 0.5;\n"
    "  vec4 z4 = vec4(sh_texel(c, b0), sh_texel(c, b0 + vec2(1.0, 0.0)), sh_texel(c, b0 + vec2(0.0, 1.0)), sh_texel(c, b0 + vec2(1.0, 1.0)));\n"
    "  float zp = a.q.z + dot(a.dz, o) - eps;\n"
    "  vec4 h = vec4(lessThan(z4, vec4(zp)));\n"
    "  sum += dot(h, vec4(zp) - z4);\n"
    "  nb += dot(h, vec4(1.0));\n"
    "  if (i == 3) nc = nb;\n"
    " }\n"
    " if (nb < 0.5) return 1.0;\n"
    " float pm = min(sum / nb * rd.y * 0.5 * uShK.y, 0.8 * sr * a.t);\n"
    " int cp = c;\n"
    " for (int j = 1; j < 5; j++) {\n"
    "  if (j > c && cp == j - 1 && pm > 0.6 * uShF.x * 2.0 * sh_rd(j).x / uShF.y) cp = j;\n"
    " }\n"
    " int lo = c; int hi = c < 4 ? c + 1 : c;\n"
    " float w = c < 4 ? smoothstep(0.8 * rd.x, 0.9 * rd.x, d) : 0.0;\n"
    " if (cp > c) {\n"
    "  lo = cp - 1; hi = cp;\n"
    "  float wp = smoothstep(0.6, 1.0, pm / (uShF.x * 2.0 * sh_rd(cp).x / uShF.y));\n"
    "  w = cp == c + 1 ? max(w, wp) : wp;\n"
    " }\n"
    " if (w <= 0.0 && max(pm / a.t, uShF.x) <= 1.0) {\n"
    "  if (nc < 0.5) return 1.0;\n"
    "  if (nc > 7.5) return 0.0;\n"
    " }\n"
    " float v = 1.0;\n"
    " if (w < 1.0) { SunC b = sun_at(lo, pe, ng, off); v = sun_pcf(lo, b, max(pm / b.t, uShF.x)); }\n"
    " if (w > 0.0) { SunC b = sun_at(hi, pe, ng, off); v = mix(v, sun_pcf(hi, b, max(pm / b.t, uShF.x)), w); }\n"
    " return v;\n"
    "}\n"
    "float sun_term(vec3 pe, vec3 nn) {\n"
    " if (uShK.x < 0.5) return 1.0;\n"
    " float nl = length(nn);\n"
    " vec3 ng = nl > 0.00001 ? nn / nl : vec3(0.0, 0.0, 1.0);\n"
    " if (dot(ng, pe) > 0.0) ng = -ng;\n"
    " float d = length(pe); float e = uShRD[4].x;\n"
    " if (d >= e) return 1.0;\n"
    " int c = 0;\n"
    " for (int i = 0; i < 4; i++) { if (c == i && d > 0.9 * sh_rd(i).x) c = i + 1; }\n"
    " float v = sun_share(c, d, pe, ng);\n"
    " v = mix(v, 1.0, smoothstep(uShK.w * e, 0.98 * e, d));\n"
    " return mix(1.0, v, uShK.z);\n"
    "}\n";
static GfxSceneLight g_mf_dl; /* sky.c's light for ~Directional Light */
static int g_mf_sh_skip; /* a program that failed with shadows is made again without them */
/* ~Dynamic Shadows: the five cascades in one depth atlas of 3 x 2 tiles */
static GLuint g_mf_sh_tex, g_mf_sh_fbo, g_mf_sh_color;
static int g_mf_sh_side, g_mf_sh_tile, g_mf_casc, g_mf_casc_held[5];
static float g_mf_casc_proj[16];
static GfxSunShadow g_mf_sh;
static int g_mf_sh_on;
static int mf_lightmap_stage(const GfxProgDesc *k, int t) {
    const char *c = k->f.combo;
    int i;
    if (t < RS_T1 || t > RS_T3 || k->f.lerp2 || k->uv[t] < 0 || k->uv[t] == k->uv[RS_T0]) return 0;
    for (i = 0; c[i]; i++) {
        if (c[i] != (char)('0' + t)) continue;
        if ((i > 0 && c[i - 1] == '*') || c[i + 1] == '*') return 1;
    }
    return 0;
}
static GfxProg *gles_prog_make(const GfxProgDesc *k, const char *what) {
    SB vsw, fsw;
    static char vs[65536], fs[65536];
    char body[8192];
    GfxProgNeeds nd;
    GfxProg *p;
    GLuint prog;
    int i, n_uv = 1, use5_o = 0, use6_o = 0;
    int unit[RS_COUNT];

    if (!k || !g_inited) return &g_prog_stub;
    if (k->f.sky == 1 || k->f.sky == 8) {
        /* Dynamic sky dome (GLES2): per-pixel ray from gl_FragCoord + camera basis. */
        static char svs[1024], sfs[14336];
        snprintf(svs, sizeof(svs),
            "#version 100\n"
            "attribute vec3 aPos;\n"
            "uniform mat4 uMVP; uniform mat4 uMV;\n"
            "varying vec3 vDir;\n"
            "varying vec3 vLocal;\n"
            "void main() { vDir = mat3(uMV) * aPos; vLocal = aPos; gl_Position = uMVP * vec4(aPos, 1.0); }\n");
        snprintf(sfs, sizeof(sfs),
            "#version 100\n"
            "#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n"
            "varying vec3 vDir;\n"
            "varying vec3 vLocal;\n"
            "uniform vec3 vSun; uniform vec4 vFogColor;\n"
            "uniform vec4 uSky[48];\n"
            "uniform sampler2D uMap0;\n"
            "uniform sampler2D uSkyLUT;\n"
            "uniform sampler2D uSkyNoise;\n"
            "uniform vec4 uSkyViewport;\n"
            "uniform vec2 uSkyProj;\n"
            "uniform vec3 uSkyCamR;\n"
            "uniform vec3 uSkyCamU;\n"
            "uniform vec3 uSkyCamF;\n"
            "float mf_hash(vec2 p){ p = mod(p, 289.0); vec3 q = fract(vec3(p.x, p.y, p.x) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }\n"
            "#define hash21 mf_hash\n"
            "float noise2(vec2 p){ vec2 i=floor(p); vec2 f=fract(p); float a=hash21(i); float b=hash21(i+vec2(1.0,0.0)); float c=hash21(i+vec2(0.0,1.0)); float d=hash21(i+vec2(1.0,1.0)); vec2 u=f*f*(3.0-2.0*f); return mix(mix(a,b,u.x), mix(c,d,u.x), u.y); }\n"
            "float fbm(vec2 p){ float v=0.0; float a=0.5; for(int i=0;i<5;i++){ v+=a*noise2(p); p=p*2.02+vec2(17.0,9.0); a*=0.55; } return v; }\n"
            "float ign(vec2 p){ return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }\n"
            "float h31(vec3 p){ p = fract(p * 0.1031); p += dot(p, p.yzx + 33.33); return fract((p.x + p.y) * p.z); }\n"
            "float n3(vec3 x){ vec3 i=floor(x); vec3 f=fract(x); f=f*f*(3.0-2.0*f);\n"
            " return mix(mix(mix(h31(i+vec3(0.0,0.0,0.0)),h31(i+vec3(1.0,0.0,0.0)),f.x), mix(h31(i+vec3(0.0,1.0,0.0)),h31(i+vec3(1.0,1.0,0.0)),f.x), f.y),\n"
            "            mix(mix(h31(i+vec3(0.0,0.0,1.0)),h31(i+vec3(1.0,0.0,1.0)),f.x), mix(h31(i+vec3(0.0,1.0,1.0)),h31(i+vec3(1.0,1.0,1.0)),f.x), f.y), f.z); }\n"
            "float fbm3(vec3 p){ float v=0.0; float a=0.5; for(int i=0;i<3;i++){ v+=a*n3(p); p=p*2.03+vec3(100.0); a*=0.5; } return v; }\n"
            "void main() {\n"
            " vec2 vp = max(uSkyViewport.zw, vec2(1.0));\n"
            " vec2 ndc = (gl_FragCoord.xy - uSkyViewport.xy) / vp * 2.0 - 1.0;\n"
            " vec3 viewRay = normalize(vec3(ndc.x * uSkyProj.x, ndc.y * uSkyProj.y, -1.0));\n"
            " vec3 rayW = normalize(uSkyCamR * viewRay.x + uSkyCamU * viewRay.y + uSkyCamF * (-viewRay.z));\n"
            " if (dot(uSkyCamR,uSkyCamR) < 0.0001) { rayW = normalize(vLocal); if (dot(vLocal,vLocal) < 0.0001) rayW = normalize(vDir); }\n"
            " float up = clamp(rayW.y, 0.0, 1.0);\n"
            " vec3 sunDirW = uSky[0].xyz; if (dot(sunDirW,sunDirW) < 0.0001) sunDirW = vec3(0.0,1.0,0.0); sunDirW = normalize(sunDirW);\n"
            " vec3 moonDirW = uSky[1].xyz; if (dot(moonDirW,moonDirW) < 0.0001) moonDirW = vec3(0.0,1.0,0.0); moonDirW = normalize(moonDirW);\n"
            " vec3 keyDir = uSky[2].xyz; if (dot(keyDir,keyDir) < 0.0001) keyDir = sunDirW; keyDir = normalize(keyDir);\n"
            " float sunI = max(uSky[0].w, 0.0);\n"
            " float moonI = max(uSky[1].w, 0.0);\n"
            " float sunup = clamp(sunDirW.y, -1.0, 1.0);\n"
            " float moonup = clamp(moonDirW.y, -1.0, 1.0);\n"
            " float dayk = max(smoothstep(-0.12, 0.25, sunup), clamp(sunI * 0.10, 0.0, 1.0));\n"
            " dayk = smoothstep(-0.12, 0.20, sunup);\n"
            " float nightk = 1.0 - smoothstep(-0.20, 0.05, sunup);\n"
            " float dusk = smoothstep(0.32, -0.02, sunup) * smoothstep(-0.30, 0.06, sunup);\n"
            " vec3 fogc = max(vFogColor.rgb, vec3(0.02,0.03,0.05));\n"
            " vec3 ambT = max(uSky[9].rgb, vec3(0.0));\n"
            " vec3 hazeC = max(uSky[11].rgb, fogc);\n"
            " vec3 keyC = max(uSky[3].rgb, vec3(1.0,0.95,0.9));\n"
            " float sunAng = max(uSky[17].x, 0.0045);\n"
            " ambT = min(ambT, vec3(0.40,0.55,0.90)); hazeC = min(hazeC, vec3(0.70,0.76,0.86));\n"
            " keyC = keyC / max(max(keyC.r, max(keyC.g, keyC.b)), 1.0) * 0.75;\n"
            " float sunDiscI = max(uSky[17].y, 1.0);\n"
            " float cov = clamp(uSky[6].x, 0.0, 1.0);\n"
            " float ckind = clamp(uSky[6].y, 0.0, 1.0);\n"
            " float windx = uSky[5].x * 0.00005;\n"
            " float windy = uSky[5].y * 0.00005;\n"
            " float t = uSky[5].w * 0.008;\n"
            /* base sky */
            " float cosSun = dot(rayW, sunDirW);\n"
            " float cosSunPos = max(cosSun, 0.0);\n"
            " vec3 dayZen = max(ambT, vec3(0.16,0.42,0.95));\n"
            " vec3 dayHor = mix(hazeC, vec3(0.72,0.86,0.98), 0.35);\n"
            " vec3 nightZen = vec3(0.0);\n"
            " vec3 nightHor = vec3(0.0);\n"
            " vec3 skyZen = mix(nightZen, dayZen, dayk);\n"
            " vec3 skyHor = mix(nightHor, dayHor, dayk);\n"
            " vec3 col = mix(skyZen, skyHor, pow(1.0-up, 1.6));\n"
            " vec3 sunsetCol = vec3(1.0,0.36,0.12) * dusk * (0.35 + 0.65 * pow(1.0-up,2.0));\n"
            " col += sunsetCol * (0.20 + 0.25 * pow(cosSunPos,2.0)) * dayk;\n"
            " col = mix(col, mix(vec3(0.0), mix(hazeC, skyHor, 0.4), dayk), clamp(pow(1.0-up,5.0) * 0.75 * dayk, 0.0, 0.8));\n"
            /* stars */
            " if (nightk > 0.01) {\n"
            "  vec2 sg = rayW.xz / max(abs(rayW.y) + 0.15, 0.2) * 140.0;\n"
            "  vec2 cell = floor(sg);\n"
            "  float hs = hash21(cell);\n"
            "  if (hs > 0.986 && up > 0.02) {\n"
            "   vec2 sp = cell + 0.2 + 0.6 * vec2(hash21(cell + 7.13), hash21(cell + 3.71));\n"
            "   float d2 = dot(sg-sp,sg-sp);\n"
            "   float tw = 0.75 + 0.25 * sin(uSky[5].w * (1.5 + 4.0 * hs) + hs * 30.0);\n"
            "   float mag = (hs - 0.986) / 0.014;\n"
            "   col += vec3(0.85,0.90,1.0) * exp(-d2 * 20.0) * mag * tw * nightk * 0.60;\n"
            "  }\n"
            " }\n"
            /* cheap layered clouds */
            " float horizonFade = smoothstep(0.02, 0.20, rayW.y);\n"
            " if (rayW.y > 0.01) {\n"
            "  float covv = clamp(cov, 0.10, 1.0);\n"
            "  vec2 cuv = rayW.xz / (rayW.y + 0.35);\n"
            "  vec2 wind = vec2(windx * 60.0 + t * 0.25, windy * 60.0 + t * 0.08);\n"
            "  float n1 = fbm(cuv * 1.4 + wind);\n"
            "  float n2 = fbm(cuv * 3.2 + wind * 1.4 + vec2(3.1, -1.7));\n"
            "  float shape = n1 * 0.72 + n2 * 0.28;\n"
            "  float th = mix(0.58, 0.30, covv);\n"
            "  float dens = smoothstep(th, th + 0.20, shape);\n"
            "  float edge = smoothstep(th, th + 0.08, shape);\n"
            "  dens *= smoothstep(0.01, 0.18, rayW.y);\n"
            "  if (dens > 0.001) {\n"
            "   float sunDot = clamp(dot(rayW, sunDirW), 0.0, 1.0);\n"
            "   float light = mix(0.55, 1.0, edge);\n"
            "   light += pow(sunDot, 8.0) * 0.18 * dayk;\n"
            "   vec3 cloudDay = mix(dayHor * 0.95, vec3(1.0,0.98,0.95), clamp(light,0.0,1.2));\n"
            "   vec3 cloudNight = vec3(0.05,0.06,0.08) * (0.4 + 0.6*edge);\n"
            "   vec3 ccol = mix(cloudNight, cloudDay, dayk);\n"
            "   ccol = mix(ccol, dayHor, clamp(pow(1.0-up,2.0) * 0.35 * dayk, 0.0, 1.0));\n"
            "   col = mix(col, ccol, dens * horizonFade * clamp(0.65 + 0.35*covv, 0.0, 1.0));\n"
            "  }\n"
            " }\n"
            /* sun */
            " float sd = cosSunPos;\n"
            " float sunVis = smoothstep(-0.12, 0.02, sunup);\n"
            " float sunCore = smoothstep(cos(sunAng), cos(sunAng * 0.35), sd);\n"
            " vec3 sunWarm = mix(vec3(1.0,0.45,0.18), vec3(1.0,0.96,0.88), smoothstep(-0.02,0.30,sunup));\n"
            " col += sunWarm * pow(sd, 8.0) * 0.22 * sunVis;\n"
            " col += sunWarm * pow(sd, 64.0) * 0.55 * sunVis;\n"
            " col += sunWarm * pow(sd, 512.0) * (1.6 + sunDiscI * 0.12) * sunVis;\n"
            " col += vec3(1.0,0.98,0.94) * sunCore * (1.8 + sunDiscI * 0.18) * sunVis;\n"
            /* moon */
            " float md = max(dot(rayW, moonDirW), 0.0);\n"
            " float moonR = max(uSky[16].w, 0.015);\n"
            " float moonVis = smoothstep(-0.06, 0.03, moonup) * clamp(moonI*4.0 + 0.12, 0.0, 1.0);\n"
            " vec3 moonCol = max(uSky[16].rgb, vec3(0.70,0.78,0.92));\n"
            " float moonCore = smoothstep(cos(moonR), cos(moonR * 0.35), md);\n"
            " col += moonCol * pow(md, 64.0) * 0.16 * moonVis;\n"
            " col += moonCol * pow(md, 900.0) * 1.0 * moonVis;\n"
            " col += vec3(0.95,0.97,1.0) * moonCore * 1.2 * moonVis;\n"
            " float over = smoothstep(0.55, 0.92, cov);\n"
            " if (over > 0.0) {\n"
            "  vec2 ouv = rayW.xz / (up + 0.25) * 1.4 + vec2(windx, windy) * 8.0 + vec2(t * 0.4, t * 0.1);\n"
            "  float otex = fbm(ouv);\n"
            "  vec3 grey = mix(vec3(0.50,0.53,0.58), vec3(0.24,0.26,0.31), clamp(uSky[6].w, 0.0, 1.0));\n"
            "  grey *= (0.62 + 0.75 * otex) * mix(1.08, 0.88, up) * dayk;\n"
            "  col = mix(col, grey, over);\n"
            " }\n"
            " col = clamp(col, 0.0, 1.0);\n"
            " gl_FragColor = vec4(col, 1.0);\n"
            "}\n");
        prog = prog_compile(svs, sfs, "sky");
        if (!prog) return &g_prog_stub;
        p = (GfxProg *)calloc(1, sizeof(GfxProg));
        if (p) { p->uClip = p->uRefl = p->uReflM = p->uReflOn = -1; p->uStill = -1; p->uDim = -1; }
        if (!p) { glDeleteProgram(prog); return &g_prog_stub; }
        p->prog = prog;
        p->is_sky = 1;
        p->uMVP = glGetUniformLocation(prog, "uMVP");
        p->uMV = glGetUniformLocation(prog, "uMV");
        p->uSun = glGetUniformLocation(prog, "vSun");
        p->uFogColor = glGetUniformLocation(prog, "vFogColor");
        p->uSky = glGetUniformLocation(prog, "uSky");
        p->uMap[0] = glGetUniformLocation(prog, "uMap0");
        p->uSkyViewport = glGetUniformLocation(prog, "uSkyViewport");
        p->uSkyProj = glGetUniformLocation(prog, "uSkyProj");
        p->uSkyCamR = glGetUniformLocation(prog, "uSkyCamR");
        p->uSkyCamU = glGetUniformLocation(prog, "uSkyCamU");
        p->uSkyCamF = glGetUniformLocation(prog, "uSkyCamF");
        p->uSkyLUT = glGetUniformLocation(prog, "uSkyLUT");
        p->uSkyNoise = glGetUniformLocation(prog, "uSkyNoise");
        MF_GL_LOGI("prog made (sky, dynamic uSky)");
        return p;
    }
    if (k->f.sky == 4) {
        /* Rain streaks (desktop sky kind 4): vertex passes cylinder point vE=aPos; fragment uses uSky rows
           kRain=22 (radius,halfHeight,clock,rainStrength), kRain2=23 (speed,layer,share,streakLen), row0 light. */
        static char svs[2048], sfs[8192];
        GLuint prog4;
        GfxProg *p4;
        snprintf(svs, sizeof(svs),
            "#version 100\n"
            "attribute vec3 aPos; attribute vec3 aNrm; attribute vec4 aCol; attribute vec2 aUV0;\n"
            "uniform mat4 uMVP; uniform mat4 uMV;\n"
            "uniform vec4 uSky[48];\n"
            "varying vec3 vE;\n"
            "varying vec3 vViewDir;\n"
            "varying vec2 vNdc;\n"
            "void main(){\n"
            "  vec4 pe = uMV * vec4(aPos, 1.0);\n"
            "  gl_Position = uMVP * vec4(aPos, 1.0);\n"
            "  vE = aPos;\n"
            "  vViewDir = pe.xyz;\n"
            "  vNdc = gl_Position.xy / max(gl_Position.w, 0.001);\n"
            "}\n");
        snprintf(sfs, sizeof(sfs),
            "#version 100\n"
            "#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n"
            "uniform sampler2D uMap0;\n"
            "uniform vec4 uSky[48];\n"
            "varying vec3 vE;\n"
            "varying vec3 vViewDir;\n"
            "varying vec2 vNdc;\n"
            "float sk_hash(vec2 p){ return fract(sin(dot(p, vec2(12.9898,78.233))) * 43758.5453); }\n"
            "void main(){\n"
            "  float R = max(uSky[22].x, 0.001);\n"
            "  float clock = uSky[22].z;\n"
            "  float rain = clamp(uSky[22].w, 0.0, 1.0);\n"
            "  float speed = uSky[23].x;\n"
            "  float layer = uSky[23].y;\n"
            "  float share = uSky[23].z;\n"
            "  float slen = max(uSky[23].w, 0.08);\n"
            "  vec3 d = normalize(vE + vec3(0.0001, 0.0001, 0.0));\n"
            "  vec2 p1 = vec2(d.x + d.z * 0.35, d.y);\n"
            "  vec2 p2 = vec2(d.z - d.x * 0.35, d.y);\n"
            "  float w1p = clamp(abs(d.z), 0.0, 1.0);\n"
            "  float w2p = 1.0 - w1p;\n"
            "  float wind = speed * 0.08 + uSky[23].x * 0.02;\n"
            "  float scroll = clock * (0.55 + speed * 0.35) * max(uSky[22].y, 0.25);\n"
            "  float a = 0.0;\n"
            "  int i;\n"
            "  for (i = 0; i < 2; i++) {\n"
            "    float fi = float(i);\n"
            "    float scale = 28.0 + fi * 14.0 + layer * 8.0;\n"
            "    vec2 uv1 = p1 * scale;\n"
            "    uv1.x += uv1.y * wind * (0.25 + fi * 0.10);\n"
            "    uv1.y += scroll * (0.9 + fi * 0.15);\n"
            "    float c1 = floor(uv1.x / 0.22);\n"
            "    float h1 = sk_hash(vec2(c1, 10.0 + fi * 7.0 + layer * 13.0));\n"
            "    float per1 = 0.55 + 0.75 * h1 + slen * 0.25;\n"
            "    float cell1 = floor(uv1.y / per1);\n"
            "    if (sk_hash(vec2(c1 + 1.7, cell1 + fi * 3.3)) <= rain * share) {\n"
            "      float x1 = (c1 + 0.15 + 0.70 * sk_hash(vec2(cell1, c1 + 3.1))) * 0.22;\n"
            "      float dx1 = abs(uv1.x - x1);\n"
            "      float cov1 = 1.0 - smoothstep(0.0025, 0.0075, dx1);\n"
            "      float along1 = fract(uv1.y / per1 + h1);\n"
            "      cov1 *= smoothstep(0.0, 0.08, along1) * (1.0 - smoothstep(0.35, 0.95, along1));\n"
            "      a = max(a, cov1 * (0.65 + 0.35 * w1p));\n"
            "    }\n"
            "    vec2 uv2 = p2 * scale;\n"
            "    uv2.x += uv2.y * wind * (0.20 + fi * 0.08);\n"
            "    uv2.y += scroll * (0.85 + fi * 0.12);\n"
            "    float c2 = floor(uv2.x / 0.22);\n"
            "    float h2 = sk_hash(vec2(c2, 40.0 + fi * 9.0 + layer * 11.0));\n"
            "    float per2 = 0.55 + 0.75 * h2 + slen * 0.25;\n"
            "    float cell2 = floor(uv2.y / per2);\n"
            "    if (sk_hash(vec2(c2 + 5.9, cell2 + fi * 4.7)) <= rain * share) {\n"
            "      float x2 = (c2 + 0.15 + 0.70 * sk_hash(vec2(cell2, c2 + 6.3))) * 0.22;\n"
            "      float dx2 = abs(uv2.x - x2);\n"
            "      float cov2 = 1.0 - smoothstep(0.0025, 0.0075, dx2);\n"
            "      float along2 = fract(uv2.y / per2 + h2);\n"
            "      cov2 *= smoothstep(0.0, 0.08, along2) * (1.0 - smoothstep(0.35, 0.95, along2));\n"
            "      a = max(a, cov2 * (0.55 + 0.45 * w2p));\n"
            "    }\n"
            "  }\n"
            "  vec3 lit = mix(uSky[0].rgb, vec3(0.90, 0.95, 1.0), 0.55);\n"
            "  float alpha = clamp(a * max(uSky[0].a, 0.30) * 0.45, 0.0, 0.38);\n"
            "  if (alpha <= 0.0015) discard;\n"
            "  gl_FragColor = vec4(lit, alpha);\n"
            "}\n");
        prog4 = prog_compile(svs, sfs, "sky4-rain");
        if (!prog4) return 0;
        p4 = (GfxProg *)calloc(1, sizeof(GfxProg)); if (p4) p4->uClip = p4->uRefl = p4->uReflM = p4->uReflOn = -1;
    if (p4) p4->cube_unit = -1;
        if (p4) p4->uSkyViewport = p4->uSkyProj = p4->uSkyCamR = p4->uSkyCamU = p4->uSkyCamF = -1;
    if (p4) p4->uStill = -1;
    if (p4) p4->uDim = -1;
        if (!p4) { glDeleteProgram(prog4); return 0; }
        {
            int _i;
            p4->uModel = -1; p4->uAmb = -1; p4->uDif = -1; p4->uSun = -1; p4->uSpc = -1; p4->uKk = -1; p4->uKz = -1; p4->uTint = -1;
            p4->uFog = -1; p4->uFogM = -1; p4->uFogColor = -1; p4->uOn = -1;
            p4->uAtFunc = -1; p4->uAtRef = -1; p4->uTestOn = -1; p4->uRef = -1;
            p4->uBone = -1; p4->uW0 = -1; p4->uW1 = -1; p4->uW2 = -1; p4->uSky = -1;
            for (_i = 0; _i < RS_COUNT; _i++) p4->uMap[_i] = -1;
            for (_i = 0; _i < GFX_OMNI_MAX; _i++) { p4->uOp[_i] = -1; p4->uOc[_i] = -1; }
        }
        p4->prog = prog4;
        p4->is_sky = 1;
        p4->sky_kind = 4;
        p4->uMVP = glGetUniformLocation(prog4, "uMVP");
        p4->uMV = glGetUniformLocation(prog4, "uMV");
        p4->uSky = glGetUniformLocation(prog4, "uSky");
        p4->uMap[0] = glGetUniformLocation(prog4, "uMap0");
        p4->n_maps = 1;
        MF_GL_LOGI("prog made (sky kind 4 rain streaks)");
        return p4;
    }
    if (k->f.sky == 5) {
        /* Spray/splash (desktop sky kind 5): vertex expansion matches vk_prog.c sky_vertex_glsl(kind==5).
           aCol is packed D3DCOLOR bytes; desktop reads as .zyxw. vC.rgb is light (lit = vC.rgb^2*8). */
        static char svs[4096], sfs[8192];
        GLuint prog5;
        GfxProg *p5;
        snprintf(svs, sizeof(svs),
            "#version 100\n"
            "attribute vec3 aPos; attribute vec3 aNrm; attribute vec4 aCol; attribute vec2 aUV0;\n"
            "attribute vec2 aUV1; attribute vec2 aUV2; attribute vec2 aUV3;\n"
            "uniform mat4 uMVP; uniform mat4 uMV;\n"
            "uniform vec4 uSky[48];\n"
            "varying vec3 vE;\n"
            "varying vec4 vK;\n"
            "varying vec4 vQ;\n"
            "varying vec4 vC;\n"
            "varying float vDist;\n"
            "void main(){\n"
            "  vec4 pe = uMV * vec4(aPos, 1.0);\n"
            "  gl_Position = uMVP * vec4(aPos, 1.0);\n"
            "  float shpV = floor(aNrm.y / 64.0 + 0.0001);\n"
            "  if (shpV > 7.5) {\n"
            "    vec2 qc = aUV0 * 2.0 - 1.0;\n"
            "    gl_Position.xy -= qc * 0.13 * gl_Position.w;\n"
            "    if (shpV > 8.5) gl_Position.xy += qc * 0.13 * gl_Position.w;\n"
            "  }\n"
            "  vE = vec3(aUV0, aNrm.x);\n"
            "  vK = vec4(aNrm.y, aNrm.z, aUV1);\n"
            "  vQ = vec4(aUV2, aUV3);\n"
            "  vC = aCol.zyxw;\n"
            "  vDist = length(pe.xyz);\n"
            "}\n");
        snprintf(sfs, sizeof(sfs),
            "#version 100\n"
            "#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n"
            "uniform sampler2D uMap0;\n"
            "uniform vec4 uSky[48];\n"
            "varying vec3 vE;\n"
            "varying vec4 vK;\n"
            "varying vec4 vQ;\n"
            "varying vec4 vC;\n"
            "varying float vDist;\n"
            "float sp_h(float s, float i){ return fract(sin(s * 91.3458 + i * 47.853) * 43758.5453); }\n"
            "float sp_seg(vec2 p, vec2 a, vec2 b, float r, float px){\n"
            "  vec2 ab=b-a; vec2 ap=p-a; float t=clamp(dot(ap,ab)/max(dot(ab,ab),1e-8),0.0,1.0);\n"
            "  float d=length(ap-ab*t); return 1.0-smoothstep(r-px,r+px,d);\n"
            "}\n"
            "void main(){\n"
            "  float code = vK.x;\n"
            "  float shp = floor(code / 64.0 + 0.0001);\n"
            "  float N = floor(code - shp * 64.0 + 0.0001);\n"
            "  float seed = code - shp * 64.0 - N;\n"
            "  vec3 lit = vC.rgb * vC.rgb * 8.0;\n"
            "  vec3 spray = clamp(lit, vec3(0.08), vec3(1.0));\n"
            "  spray = mix(vec3(dot(spray, vec3(0.299,0.587,0.114))), spray, 0.35);\n"
            "  spray = mix(spray, vec3(0.82, 0.86, 0.92), 0.20);\n"
            "  float nearFade = smoothstep(0.2, 1.0, vDist) * (1.0 - smoothstep(20.0, 40.0, vDist));\n"
            "  float groundFade = smoothstep(0.2, 1.0, vDist) * (1.0 - smoothstep(25.0, 45.0, vDist));\n"
            "  float clock = uSky[22].z;\n"
            "  float a = 0.0;\n"
            "  if (shp > 9.5) {\n"
            "    /* ~Spray Drops: mist parcel near the eye (original k_splash shape 10, GLES2 port) */\n"
            "    vec2 P = (vE.xy * 2.0 - 1.0) * vQ.x;\n"
            "    float px = 0.02;\n"
            "    float D = vK.y;\n"
            "    float Ls = length(vK.zw);\n"
            "    vec2 ax = Ls > 1e-6 ? vK.zw / Ls : vec2(1.0, 0.0);\n"
            "    float cw = max(Ls + 2.0 * D, D * 2.0);\n"
            "    float ch2 = max(D * 2.0, 0.01);\n"
            "    vec2 R = vec2(dot(P, ax), P.y * ax.x - P.x * ax.y);\n"
            "    vec2 cs = vec2(cw, ch2);\n"
            "    vec2 cell = floor(R / cs);\n"
            "    float cov = 0.0;\n"
            "    for (int cy = -1; cy <= 1; cy++) {\n"
            "      for (int cx = -1; cx <= 1; cx++) {\n"
            "        vec2 c0 = cell + vec2(float(cx), float(cy));\n"
            "        float h1 = sp_h(seed, c0.x * 13.1 + c0.y * 7.3);\n"
            "        float h2 = sp_h(seed, c0.x * 5.7 + c0.y * 11.9 + 3.0);\n"
            "        for (int di = 0; di < 2; di++) {\n"
            "          float fd = float(di);\n"
            "          vec2 cc = (c0 + vec2(fract(h1 + fd * 0.37), fract(h2 + fd * 0.29))) * cs;\n"
            "          float rr2 = dot((cc - R) / max(vQ.y, 0.001), (cc - R) / max(vQ.y, 0.001));\n"
            "          float dens = exp(-rr2 * 0.5);\n"
            "          if (h1 + fd * 0.35 <= dens * 1.3) {\n"
            "            cov += sp_seg(R, cc - vec2(0.5 * Ls, 0.0), cc + vec2(0.5 * Ls, 0.0), D * 0.5, px) * 0.7 * (1.0 - cov);\n"
            "          }\n"
            "        }\n"
            "      }\n"
            "    }\n"
            "    a = cov;\n"
            "  } else if (shp > 8.5) {\n"
            "    /* ~Spray Drops: mist cloud parcel (original k_splash shape 9, GLES2 port) */\n"
            "    vec2 uu = vE.xy * 2.0 - 1.0;\n"
            "    vec2 qq = uu * vK.z;\n"
            "    vec3 so = vec3(seed * 37.0, seed * 53.0, seed * 11.0 + vK.w * 2.0);\n"
            "    vec2 nbuv = fract((vE.xy * 24.0 + so.xy) * 0.015625);\n"
            "    vec2 nwuv = fract((vE.xy * 32.0 + vec2(17.0, 29.0) + so.yz) * 0.015625);\n"
            "    float nb = texture2D(uMap0, nbuv).g;\n"
            "    float nw = texture2D(uMap0, nwuv).b;\n"
            "    float ss = 1.0 + 1.6 * (0.478 - (0.7 * nb + 0.3 * nw));\n"
            "    float ww = clamp(1.0 - dot(uu, uu), 0.0, 1.0);\n"
            "    a = 1.0 - exp(-max(vK.y, 0.0) * ss * ss * exp(-0.5 * dot(qq, qq) * ss * ss) * (0.522 + nw) * ww * ww);\n"
            "  } else if (shp > 7.5) {\n"
            "    /* ~Spray Drops: a parcel of a few drops (original k_splash shape 8, GLES2 port) */\n"
            "    vec2 P = vec2((vE.x * 2.0 - 1.0) * vQ.x, (vE.y * 2.0 - 1.0) * vQ.y);\n"
            "    float px = 0.02;\n"
            "    for (int i = 0; i < 9; i++) {\n"
            "      if (float(i) < N) {\n"
            "        vec2 o = (vec2(sp_h(seed, float(i)), sp_h(seed, float(i) + 31.0)) * 2.0 - 1.0) * (1.2 * vQ.z);\n"
            "        float d = vK.y * (0.85 + 0.3 * sp_h(seed, float(i) + 57.0));\n"
            "        a += sp_seg(P, o - 0.5 * vK.zw, o + 0.5 * vK.zw, d * 0.5, px) * 0.8 * (1.0 - a);\n"
            "      }\n"
            "    }\n"
            "  } else if (shp > 6.5) {\n"
            "    /* A spray's puff: soft cloud (original k_splash shape 7, GLES2 port) */\n"
            "    float ph = vE.z;\n"
            "    vec2 q = vE.xy * 2.0 - 1.0;\n"
            "    float nn = clamp(0.55 + 0.25 * sin(vE.x * 9.0 + ph * 37.0) * sin(vE.y * 9.0 + clock * 2.0 + 17.5 + ph * 20.0) + 0.20 * sin((vE.x + vE.y) * 13.0 + ph * 23.0) * sin((vE.x - vE.y) * 11.0 - ph * 17.0), 0.0, 1.0);\n"
            "    float edge = 1.0 - smoothstep(0.35, 1.0, length(q));\n"
            "    a = edge * smoothstep(0.3, 0.75, nn) * vK.y * 0.4 * (1.0 - ph * 0.85);\n"
            "  } else if (shp > 5.5) {\n"
            "    /* Wheel burst in standing water (original k_splash shape 6, GLES2 port) */\n"
            "    float ph = vE.z;\n"
            "    vec2 q = vec2(vE.x * 2.0 - 1.0, vE.y);\n"
            "    float r = ph * 0.9;\n"
            "    a = (1.0 - smoothstep(0.0, 0.06, abs(length(vec2(q.x, q.y * 6.0)) - r))) * (1.0 - ph) * 0.5 * step(q.y, 0.12);\n"
            "    for (int i = 0; i < 8; i++) {\n"
            "      float an = (float(i) + 0.5) / 8.0 * 6.28318;\n"
            "      float sx = cos(an) * (0.35 + 0.25 * sin(an * 3.0));\n"
            "      float vy = 0.6 + 0.3 * cos(an * 5.0);\n"
            "      vec2 d = vec2(sx * ph * 1.1, vy * 4.0 * ph * (1.0 - ph) * 0.9 + 0.02);\n"
            "      float rr2 = 0.07 * (1.0 - 0.6 * ph);\n"
            "      vec2 e = (q - d) / vec2(rr2, rr2 * 1.3);\n"
            "      a = max(a, (1.0 - smoothstep(0.4, 1.0, dot(e, e))) * (1.0 - ph * ph));\n"
            "    }\n"
            "    a *= 0.85;\n"
            "  } else {\n"
            "    /* Ground impact splash: crisp micro-crown + expanding ripple ring. */\n"
            "    vec2 q = vE.xy * 2.0 - 1.0;\n"
            "    float rr = length(q);\n"
            "    float life = clamp(vC.a, 0.0, 1.0);\n"
            "    float phase = fract(seed * 11.37 + life * 0.73);\n"
            "    float grow = 0.30 + 0.80 * phase;\n"
            "    float fade = smoothstep(1.0, 0.10, phase);\n"
            "    float tick = exp(-rr * rr * (1100.0 / (grow * grow))) * 0.85 * fade;\n"
            "    float ring = exp(-pow(abs(rr - 0.28 * grow) * 16.0, 2.0)) * 0.35 * fade;\n"
            "    float dots = 0.0;\n"
            "    for (int di = 0; di < 4; di++) {\n"
            "      float fi = float(di);\n"
            "      float ang = fi * 1.5707963 + seed * 6.2831853;\n"
            "      float rad = (0.010 + 0.055 * phase) * (0.75 + 0.25 * fract(sin(fi * 12.7 + seed * 41.3) * 43758.5453));\n"
            "      vec2 p = vec2(cos(ang), sin(ang)) * rad;\n"
            "      float d2d = length(q - p);\n"
            "      dots += exp(-d2d * d2d * (1400.0 / grow)) * 0.40 * fade;\n"
            "    }\n"
            "    a = (tick + ring + dots) * life;\n"
            "  }\n"
            "  if ((shp > 7.5 && shp < 8.5) || shp > 9.5) { vec2 mfU = vE.xy * 2.0 - 1.0; float mfW = clamp(1.0 - dot(mfU, mfU), 0.0, 1.0); a *= mfW * mfW; }\n"
            "  if (shp < 5.5) { a *= groundFade; spray = vec3(0.95, 0.98, 1.0); a = clamp(a, 0.0, 0.65); }\n"
            "  else { a *= nearFade; a = clamp(a, 0.0, 0.35); }\n"
            "  if (shp < 5.5) { float mfR = length(vE.xy * 2.0 - 1.0); float mfRing = 1.0 - smoothstep(0.0, 0.10, abs(mfR - 0.60)); a = max(a, mfRing * 0.45 * clamp(vC.a, 0.0, 1.0) * groundFade); }\n"
            "  gl_FragColor = vec4(spray, a);\n"
            "}\n");
        prog5 = prog_compile(svs, sfs, "sky5-spray");
        if (!prog5) return 0;
        p5 = (GfxProg *)calloc(1, sizeof(GfxProg)); if (p5) p5->uClip = p5->uRefl = p5->uReflM = p5->uReflOn = -1;
    if (p5) p5->cube_unit = -1;
        if (p5) p5->uSkyViewport = p5->uSkyProj = p5->uSkyCamR = p5->uSkyCamU = p5->uSkyCamF = -1;
    if (p5) p5->uStill = -1;
    if (p5) p5->uDim = -1;
        if (!p5) { glDeleteProgram(prog5); return 0; }
        {
            int _i;
            p5->uModel = -1; p5->uAmb = -1; p5->uDif = -1; p5->uSun = -1; p5->uSpc = -1; p5->uKk = -1; p5->uKz = -1; p5->uTint = -1;
            p5->uFog = -1; p5->uFogM = -1; p5->uFogColor = -1; p5->uOn = -1;
            p5->uAtFunc = -1; p5->uAtRef = -1; p5->uTestOn = -1; p5->uRef = -1;
            p5->uBone = -1; p5->uW0 = -1; p5->uW1 = -1; p5->uW2 = -1; p5->uSky = -1;
            for (_i = 0; _i < RS_COUNT; _i++) p5->uMap[_i] = -1;
            for (_i = 0; _i < GFX_OMNI_MAX; _i++) { p5->uOp[_i] = -1; p5->uOc[_i] = -1; }
        }
        p5->prog = prog5;
        p5->is_sky = 1;
        p5->sky_kind = 5;
        p5->uMVP = glGetUniformLocation(prog5, "uMVP");
        p5->uMV = glGetUniformLocation(prog5, "uMV");
        p5->uSky = glGetUniformLocation(prog5, "uSky");
        p5->uMap[0] = glGetUniformLocation(prog5, "uMap0");
        p5->n_maps = 1;
        MF_GL_LOGI("prog made (sky kind 5 spray drops)");
        return p5;
    }
    if (k->f.sky == 11) {
        /* Car drips / road impact rings (game/rainfx_drips.c sky kind 11). */
        static char svs[2048], sfs[4096];
        GLuint prog11;
        GfxProg *p11;
        snprintf(svs, sizeof(svs),
            "#version 100\n"
            "attribute vec3 aPos; attribute vec3 aNrm; attribute vec4 aCol; attribute vec2 aUV0;\n"
            "uniform mat4 uMVP; uniform mat4 uMV;\n"
            "varying vec3 vE;\n"
            "varying vec4 vK;\n"
            "varying vec4 vQ;\n"
            "varying vec4 vC;\n"
            "void main(){\n"
            "  vec4 pe = uMV * vec4(aPos, 1.0);\n"
            "  gl_Position = uMVP * vec4(aPos, 1.0);\n"
            "  vE = vec3(aUV0, 0.0);\n"
            "  vK = vec4(aNrm, 0.0);\n"
            "  vQ = vec4(0.0);\n"
            "  vC = aCol.zyxw;\n"
            "}\n");
        snprintf(sfs, sizeof(sfs),
            "#version 100\n"
            "#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n"
            "uniform vec4 uSky[48];\n"
            "varying vec3 vE;\n"
            "varying vec4 vK;\n"
            "varying vec4 vQ;\n"
            "varying vec4 vC;\n"
            "float sk_hash(vec2 p){ return fract(sin(dot(p, vec2(12.9898,78.233))) * 43758.5453); }\n"
            "void main(){\n"
            "  vec4 kS = uSky[0];\n"
            "  vec4 kT = uSky[1];\n"
            "  vec4 kE = uSky[2];\n"
            "  vec4 kF = uSky[3];\n"
            "  vec2 u = vE.xy;\n"
            "  vec3 col;\n"
            "  float al;\n"
            "  if (vK.x < 0.5) {\n"
            "    float ax = max(abs(u.x) - vK.y, 0.0);\n"
            "    vec2 q = vec2(ax * sign(u.x), u.y);\n"
            "    float an = atan(q.y, q.x) * 1.2732395 + 4.0;\n"
            "    float fa = fract(an);\n"
            "    float s0 = floor(an);\n"
            "    float n0 = sk_hash(vec2(s0 - 8.0 * floor(s0 / 8.0), vC.w * 97.0));\n"
            "    float s1 = s0 + 1.0;\n"
            "    float n1 = sk_hash(vec2(s1 - 8.0 * floor(s1 / 8.0), vC.w * 97.0));\n"
            "    float rad = 1.0 + 0.12 * (mix(n0, n1, fa * fa * (3.0 - 2.0 * fa)) - 0.5);\n"
            "    float d = length(q) / max(rad, 0.001);\n"
            "    float cov = 1.0 - smoothstep(0.75, 1.0, d);\n"
            "    if (cov <= 0.002) discard;\n"
            "    float nz = sqrt(clamp(1.0 - d * d, 0.0, 1.0));\n"
            "    float fr = 0.02 + 0.98 * pow(1.0 - nz, 5.0);\n"
            "    vec2 g = vC.xy * 2.0 - 1.0;\n"
            "    vec2 dg = q / max(rad, 0.001) - g;\n"
            "    float gl = exp(-dot(dg, dg) * 30.0);\n"
            "    col = mix(kT.rgb, kE.rgb, fr) + kS.rgb * gl;\n"
            "    al = cov * vK.z;\n"
            "  } else {\n"
            "    float r = length(u);\n"
            "    float wd = 0.2 * max(vK.y, 0.001);\n"
            "    float ring = 1.0 - smoothstep(0.0, wd, abs(r - vK.y));\n"
            "    if (ring <= 0.002) discard;\n"
            "    col = mix(kE.rgb, vec3(0.92, 0.96, 1.0), 0.35);\n"
            "    al = ring * vK.z * 0.85;\n"
            "  }\n"
            "  col = mix(kF.rgb, col, vC.z);\n"
            "  gl_FragColor = vec4(col, clamp(al, 0.0, 1.0));\n"
            "}\n");
        prog11 = prog_compile(svs, sfs, "sky11-drips");
        if (!prog11) return 0;
        p11 = (GfxProg *)calloc(1, sizeof(GfxProg)); if (p11) p11->uClip = p11->uRefl = p11->uReflM = p11->uReflOn = -1;
    if (p11) p11->cube_unit = -1;
        if (p11) p11->uSkyViewport = p11->uSkyProj = p11->uSkyCamR = p11->uSkyCamU = p11->uSkyCamF = -1;
    if (p11) p11->uStill = -1;
    if (p11) p11->uDim = -1;
        if (!p11) { glDeleteProgram(prog11); return 0; }
        {
            int _i;
            p11->uModel = -1; p11->uAmb = -1; p11->uDif = -1; p11->uSun = -1; p11->uSpc = -1; p11->uKk = -1; p11->uKz = -1; p11->uTint = -1;
            p11->uFog = -1; p11->uFogM = -1; p11->uFogColor = -1; p11->uOn = -1;
            p11->uAtFunc = -1; p11->uAtRef = -1; p11->uTestOn = -1; p11->uRef = -1;
            p11->uBone = -1; p11->uW0 = -1; p11->uW1 = -1; p11->uW2 = -1; p11->uSky = -1; p11->uWet = -1;
            p11->uPuddle = -1; p11->uWmap = -1; p11->uWmap2 = -1; p11->uWaterTable = -1; p11->uWaterAtlas = -1;
            for (_i = 0; _i < RS_COUNT; _i++) p11->uMap[_i] = -1;
            for (_i = 0; _i < GFX_OMNI_MAX; _i++) { p11->uOp[_i] = -1; p11->uOc[_i] = -1; }
        }
        p11->prog = prog11;
        p11->is_sky = 1;
        p11->sky_kind = 11;
        p11->uMVP = glGetUniformLocation(prog11, "uMVP");
        p11->uMV = glGetUniformLocation(prog11, "uMV");
        p11->uSky = glGetUniformLocation(prog11, "uSky");
        p11->n_maps = 0;
        MF_GL_LOGI("prog made (sky kind 11 car drips)");
        return p11;
    }
    if (k->f.sky == 9 || k->f.sky == 10) {
        static char svs[2048], sfs[4096];
        GLuint prog9;
        GfxProg *p9;
        const char *name = (k->f.sky == 9) ? "sky9-lens" : "sky10-mirror";
        snprintf(svs, sizeof(svs),
            "#version 100\n"
            "attribute vec3 aPos; attribute vec3 aNrm; attribute vec4 aCol; attribute vec2 aUV0;\n"
            "uniform mat4 uMVP; uniform mat4 uMV;\n"
            "uniform vec4 uSky[48];\n"
            "varying vec2 vUv;\n"
            "varying vec4 vK;\n"
            "varying vec4 vC;\n"
            "void main(){\n"
            "  gl_Position = vec4(aPos.xy, 0.5, 1.0);\n"
            "  vUv = aUV0;\n"
            "  vK = vec4(aNrm, aPos.z);\n"
            "  vC = aCol.zyxw;\n"
            "}\n");
        snprintf(sfs, sizeof(sfs),
            "#version 100\n"
            "#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n"
            "uniform sampler2D uMap0;\n"
            "uniform vec4 uSky[48];\n"
            "varying vec2 vUv;\n"
            "varying vec4 vK;\n"
            "varying vec4 vC;\n"
            "void main(){\n"
            "  vec2 d = vUv;\n"
            "  float r2 = dot(d,d);\n"
            "  if (r2 > 1.0) discard;\n"
            "  vec2 center = vK.xy * 0.5 + 0.5;\n"
            "  vec2 refr = d * (0.095 * (1.0 - r2));\n"
            "  vec2 uv = center + refr;\n"
            "  uv.y = 1.0 - uv.y;\n" /* glCopyTexImage2D is bottom-up */
            "  uv = clamp(uv, 0.001, 0.999);\n"
            "  vec3 bg = texture2D(uMap0, uv).rgb;\n"
            "  float edge = smoothstep(0.70, 0.98, r2);\n"
            "  float rim = smoothstep(0.82, 0.99, r2) * (1.0 - smoothstep(0.99, 1.0, r2));\n"
            "  vec2 glp = d - vec2(-0.26, 0.30);\n"
            "  float hi = exp(-dot(glp, glp) * 18.0) * (1.0 - r2 * 0.5);\n"
            "  float lens = (1.0 - smoothstep(0.0, 1.0, r2));\n"
            "  vec3 col = mix(bg, vec3(0.76, 0.84, 0.92), 0.25 * lens);\n"
            "  col += vec3(hi + rim * 0.35);\n"
            "  col = mix(col, bg * 0.96, edge * 0.15);\n"
            "  float a = clamp((0.38 * lens + rim * 0.20 + hi * 0.28 + edge * 0.08) * clamp(max(vK.w, 0.15), 0.15, 1.0), 0.0, 0.72);\n"
            /* lens (not mirror) drops: clear water that bends the picture */
            "  if (uSky[1].z > 0.5) {\n"
            "    vec2 half_ = vec2(vK.z / max(uSky[1].x, 0.1), vK.z);\n"
            "    vec2 bend = vec2(vK.x / max(uSky[1].x, 0.1), vK.y) + 0.5 - d * half_ * 0.6;\n"
            "    col = texture2D(uMap0, clamp(uSky[0].xy + bend * uSky[0].zw, 0.001, 0.999)).rgb;\n"
            "    col *= 1.0 - 0.22 * smoothstep(0.45, 1.0, r2);\n"
            "    col += vec3(0.22 * exp(-dot(d - vec2(-0.30, 0.38), d - vec2(-0.30, 0.38)) * 40.0));\n"
            "    a = (1.0 - smoothstep(0.70, 1.0, r2)) * clamp(max(vK.w, 0.35), 0.0, 0.92);\n"
            "  }\n"
            "  gl_FragColor = vec4(col, a);\n"
            "}\n");
        prog9 = prog_compile(svs, sfs, name);
        if (!prog9) return 0;
        p9 = (GfxProg *)calloc(1, sizeof(GfxProg)); if (p9) p9->uClip = p9->uRefl = p9->uReflM = p9->uReflOn = -1;
    if (p9) p9->cube_unit = -1;
        if (p9) p9->uSkyViewport = p9->uSkyProj = p9->uSkyCamR = p9->uSkyCamU = p9->uSkyCamF = -1;
    if (p9) p9->uStill = -1;
    if (p9) p9->uDim = -1;
        if (!p9) { glDeleteProgram(prog9); return 0; }
        {
            int _i;
            p9->uModel = -1; p9->uAmb = -1; p9->uDif = -1; p9->uSun = -1; p9->uSpc = -1; p9->uKk = -1; p9->uKz = -1; p9->uTint = -1;
            p9->uFog = -1; p9->uFogM = -1; p9->uFogColor = -1; p9->uOn = -1;
            p9->uAtFunc = -1; p9->uAtRef = -1; p9->uTestOn = -1; p9->uRef = -1;
            p9->uBone = -1; p9->uW0 = -1; p9->uW1 = -1; p9->uW2 = -1; p9->uSky = -1; p9->uWet = -1;
            p9->uPuddle = -1; p9->uWmap = -1; p9->uWmap2 = -1; p9->uWaterTable = -1; p9->uWaterAtlas = -1;
            for (_i = 0; _i < RS_COUNT; _i++) p9->uMap[_i] = -1;
            for (_i = 0; _i < GFX_OMNI_MAX; _i++) { p9->uOp[_i] = -1; p9->uOc[_i] = -1; }
        }
        p9->prog = prog9;
        p9->is_sky = 1;
        p9->sky_kind = k->f.sky;
        p9->uMVP = glGetUniformLocation(prog9, "uMVP");
        p9->uMV = glGetUniformLocation(prog9, "uMV");
        p9->uSky = glGetUniformLocation(prog9, "uSky");
        p9->uMap[0] = glGetUniformLocation(prog9, "uMap0");
        p9->n_maps = 1;
        MF_GL_LOGI("prog made (sky kind %d lens/mirror drops)", k->f.sky);
        return p9;
    }
    if (k->f.sky != 0) {
        /* Sky kinds other than 1/8/4/5/9/10 implemented above are not supported on this GLES2 backend. */
        return 0;
    }
    shader_prog_needs(k, &nd);
    /* The engine's own sampler ranks (T0 first, then the other declared ones in RS order). */
    shader_prog_units(k, unit);
    for (i = 0; i < RS_COUNT; i++) {
        int uvi = k->uv[i];
        if (unit[i] < 0) continue;
        if (uvi < 0 || uvi > 3) uvi = 0;
        if (uvi + 1 > n_uv) n_uv = uvi + 1;
    }

    /* ---------------- vertex shader ---------------- */
    vsw.p = vs; vsw.n = 0; vsw.cap = sizeof(vs);
    sb_add(&vsw, "#version 100\n");
    sb_cg_defs(&vsw);
    sb_add(&vsw, "attribute vec3 aPos;\n");
    sb_add(&vsw, "attribute vec3 aNrm;\n");
    sb_add(&vsw, "attribute vec4 aCol;\n");
    for (i = 0; i < n_uv; i++) sb_add(&vsw, "attribute vec2 aUV%d;\n", i);
    if (k->tangents) sb_add(&vsw, "attribute vec3 aTan; attribute vec3 aBin;\n");
    sb_add(&vsw, "uniform mat4 uMVP; uniform mat4 uMV; uniform mat4 uModel;\n");
    sb_add(&vsw, "uniform vec3 vSun; uniform vec4 vAmb; uniform vec3 vDif; uniform vec4 vSpc;\n");
    sb_add(&vsw, "uniform mediump vec4 uDl; uniform mediump vec3 uDc[6]; uniform mediump vec3 uDlLa; uniform mediump vec3 uDlW[3];\n");
    sb_add(&vsw, "vec3 dl_lin(vec3 x) { return pow(max(x, vec3(0.0)), vec3(2.2)); }\n");
    sb_add(&vsw, "vec3 dl_enc(vec3 x) { return pow(max(x, vec3(0.0)), vec3(1.0 / 2.2)); }\n");
    sb_add(&vsw, "vec3 dl_sky(vec3 ne) {\n");
    sb_add(&vsw, " vec3 n = vec3(dot(uDlW[0], ne), dot(uDlW[1], ne), dot(uDlW[2], ne));\n");
    sb_add(&vsw, " float l = length(n); n = l > 0.00001 ? n / l : vec3(0.0, 1.0, 0.0);\n");
    sb_add(&vsw, " vec3 q = n * n;\n");
    sb_add(&vsw, " vec3 c = q.x * (n.x >= 0.0 ? uDc[0] : uDc[1]) + q.y * (n.y >= 0.0 ? uDc[2] : uDc[3]) + q.z * (n.z >= 0.0 ? uDc[4] : uDc[5]);\n");
    sb_add(&vsw, " return dl_lin(uDlLa) * c;\n");
    sb_add(&vsw, "}\n");
    sb_add(&vsw, "vec4 dl_amb(vec4 amb, vec3 sky) { return vec4(mix(amb.rgb, dl_enc(sky) + max(amb.rgb - uDlLa, vec3(0.0)), uDl.x), amb.a); }\n");
    sb_add(&vsw, "vec3 dl_dif(vec3 dif, vec3 sky, float c) {\n");
    sb_add(&vsw, " float k = clamp(c, 0.0, 1.0);\n");
    sb_add(&vsw, " vec3 d = (dl_enc(sky + dl_lin(dif) * uDl.yzw * k) - dl_enc(sky)) / max(k, 0.0001);\n");
    sb_add(&vsw, " return mix(dif, d, uDl.x);\n");
    sb_add(&vsw, "}\n");
    sb_add(&vsw, "uniform vec4 vFog; uniform float vFogM;\n");
    if (k->f.omni) {
        sb_add(&vsw, "uniform float vOn;\n");
        for (i = 0; i < GFX_OMNI_MAX; i++)
            sb_add(&vsw, "uniform vec4 vOp%d; uniform vec4 vOc%d;\n", i, i);
    }
    if (k->skin) {
        sb_add(&vsw, "attribute vec4 aJnt;\nattribute vec4 aWgt;\n");
        sb_add(&vsw, "uniform vec4 vBone[192];\n#define SKIN_ROW(j) int((j) * 3.0)\n");
    }
    sb_add(&vsw, "varying vec4 oCol;\nvarying vec4 oN;\n");
    sb_add(&vsw, "varying vec3 vWPos;\nvarying vec3 vVPos;\n");
    if (nd.e) sb_add(&vsw, "varying vec3 oE;\n");
    { int use5 = nd.tframe || nd.tlight || nd.vh || nd.vs || k->f.spec || k->f.bump;
      int use6 = nd.tframe || nd.et || nd.vr || k->f.bump;
      if (use5) sb_add(&vsw, "varying vec3 o5;\n");
      if (use6) sb_add(&vsw, "varying vec3 o6;\n");
      use5_o = use5; use6_o = use6; }
    if (k->f.omni == 1 || k->f.omni_smooth) sb_add(&vsw, "varying vec4 oO;\n");
    for (i = 0; i < n_uv; i++) sb_add(&vsw, "varying vec2 vUV%d;\n", i);

    if (!g_mf_sh_skip && (k->f.light == 1 || k->f.light == 2)) /* a varying stands outside main() */
        sb_add(&vsw, "varying float vSunShare;\n");
    sb_add(&vsw, "void main() {\n");
    if (k->skin) {
        body[0] = 0;
        shader_skin_body(body, sizeof(body));
        sb_add(&vsw, "%s", body);
        sb_add(&vsw, " vec4 pe = uMV * vec4(sp, 1.0);\n vec3 nr = mat3(uMV) * sn;\n");
    } else {
        sb_add(&vsw, " vec4 pe = uMV * vec4(aPos, 1.0);\n vec3 nr = mat3(uMV) * aNrm;\n");
    }
    if (k->tangents) sb_add(&vsw, " vec3 tg = mat3(uMV) * aTan;\n vec3 bn = mat3(uMV) * aBin;\n");
    else sb_add(&vsw, " vec3 tg = vec3(0.0);\n vec3 bn = vec3(0.0);\n");
    sb_add(&vsw, " vec4 col = aCol;\n");
    for (i = 0; i < n_uv; i++) sb_add(&vsw, " vUV%d = aUV%d;\n", i, i);
    sb_add(&vsw, " vWPos = (uModel * vec4(%s, 1.0)).xyz;\n", k->skin ? "sp" : "aPos");
    sb_add(&vsw, " vVPos = pe.xyz;\n");
    sb_add(&vsw, " gl_Position = uMVP * vec4(%s, 1.0);\n", k->skin ? "sp" : "aPos");
    if (k->f.light == 1 && !k->skin) { /* ~Directional Light, per vertex */
    sb_add(&vsw, " vec3 DLS = dl_sky(nr); vec4 DLAMB = dl_amb(vAmb, DLS); vec3 DLDIF = vDif;\n");
    sb_add(&vsw, "#define vAmb DLAMB\n");
    sb_add(&vsw, "#define vDif dl_dif(DLDIF, DLS, dot(nr, vSun))\n");
    }
    body[0] = 0;
    shader_vertex_body(k, body, sizeof(body));
    sb_add(&vsw, "%s", body);
    if (!g_mf_sh_skip && k->f.light == 1) /* the sun's part of the vertex's light, for the shadows */
        sb_add(&vsw, " { float mfL = dot(saturate(vDif * saturate(dot(nr, vSun)) + vAmb.rgb), vec3(0.333)); float mfA = dot(saturate(vAmb.rgb), vec3(0.333)); vSunShare = mfL > 0.001 ? clamp(1.0 - mfA / mfL, 0.0, 1.0) : 0.0; }\n");
    else if (!g_mf_sh_skip && k->f.light == 2)
        sb_add(&vsw, " vSunShare = 0.0;\n");
    sb_add(&vsw, "}\n");

    /* ---------------- pixel shader ---------------- */
    fsw.p = fs; fsw.n = 0; fsw.cap = sizeof(fs);
    sb_add(&fsw, "#version 100\n#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n");
    sb_cg_defs(&fsw);
    sb_add(&fsw, "varying vec4 oCol;\nvarying vec4 oN;\n");
    sb_add(&fsw, "varying vec3 vWPos;\nvarying vec3 vVPos;\n");
    if (nd.e) sb_add(&fsw, "varying vec3 oE;\n");
    if (use5_o) sb_add(&fsw, "varying vec3 o5;\n");
    if (use6_o) sb_add(&fsw, "varying vec3 o6;\n");
    if (k->f.omni == 1 || k->f.omni_smooth) sb_add(&fsw, "varying vec4 oO;\n");
    for (i = 0; i < n_uv; i++) sb_add(&fsw, "varying vec2 vUV%d;\n", i);
    for (i = 0; i < RS_COUNT; i++)
        if (unit[i] >= 0) sb_add(&fsw, "uniform %s uMap%d;\n", i == RS_CUBE ? "samplerCube" : "sampler2D", unit[i]);
    sb_add(&fsw, "uniform vec3 fSun; uniform vec4 fAmb; uniform vec3 fDif; uniform vec4 fSpc;\n");
    sb_add(&fsw, "uniform float fKk; uniform float fKz;\n");
    sb_add(&fsw, "uniform vec3 fW0; uniform vec3 fW1; uniform vec3 fW2;\n");
    sb_add(&fsw, "uniform vec4 fTint;\nuniform int uATFunc;\nuniform float uATRef;\nuniform vec4 vFogColor;\nuniform int uTestOn;\nuniform float fRef;\n");
    sb_add(&fsw, "uniform vec4 uWet;\n");
    sb_add(&fsw, "uniform vec4 uClip; uniform sampler2D uRefl; uniform mat4 uReflM; uniform float uReflOn;\n");
    sb_add(&fsw, "uniform float uStill;\n");
    sb_add(&fsw, "uniform float uDim;\n");
    sb_add(&fsw, "uniform mediump vec4 uDl; uniform mediump vec3 uDc[6]; uniform mediump vec3 uDlLa; uniform mediump vec3 uDlW[3];\n");
    sb_add(&fsw, "vec3 dl_lin(vec3 x) { return pow(max(x, vec3(0.0)), vec3(2.2)); }\n");
    sb_add(&fsw, "vec3 dl_enc(vec3 x) { return pow(max(x, vec3(0.0)), vec3(1.0 / 2.2)); }\n");
    sb_add(&fsw, "vec3 dl_sky(vec3 ne) {\n");
    sb_add(&fsw, " vec3 n = vec3(dot(uDlW[0], ne), dot(uDlW[1], ne), dot(uDlW[2], ne));\n");
    sb_add(&fsw, " float l = length(n); n = l > 0.00001 ? n / l : vec3(0.0, 1.0, 0.0);\n");
    sb_add(&fsw, " vec3 q = n * n;\n");
    sb_add(&fsw, " vec3 c = q.x * (n.x >= 0.0 ? uDc[0] : uDc[1]) + q.y * (n.y >= 0.0 ? uDc[2] : uDc[3]) + q.z * (n.z >= 0.0 ? uDc[4] : uDc[5]);\n");
    sb_add(&fsw, " return dl_lin(uDlLa) * c;\n");
    sb_add(&fsw, "}\n");
    sb_add(&fsw, "vec4 dl_amb(vec4 amb, vec3 sky) { return vec4(mix(amb.rgb, dl_enc(sky) + max(amb.rgb - uDlLa, vec3(0.0)), uDl.x), amb.a); }\n");
    sb_add(&fsw, "vec3 dl_dif(vec3 dif, vec3 sky, float c) {\n");
    sb_add(&fsw, " float k = clamp(c, 0.0, 1.0);\n");
    sb_add(&fsw, " vec3 d = (dl_enc(sky + dl_lin(dif) * uDl.yzw * k) - dl_enc(sky)) / max(k, 0.0001);\n");
    sb_add(&fsw, " return mix(dif, d, uDl.x);\n");
    sb_add(&fsw, "}\n");
    sb_add(&fsw, "uniform vec4 uPuddle; uniform vec4 uWmap; uniform vec4 uWmap2;\n");
    sb_add(&fsw, "uniform sampler2D uWaterTable; uniform sampler2D uWaterAtlas;\n");
    if (k->f.omni) {
        sb_add(&fsw, "uniform float vOn;\n");
        for (i = 0; i < GFX_OMNI_MAX; i++)
            sb_add(&fsw, "uniform vec4 vOp%d; uniform vec4 vOc%d;\n", i, i);
    }
    /* the pixel body's names for the varyings */
    sb_add(&fsw, "#define vCol oCol\n#define vN oN\n");
    if (nd.e) sb_add(&fsw, "#define vE oE\n");
    if (k->f.omni == 1 || k->f.omni_smooth) sb_add(&fsw, "#define vO oO\n");
    /* o5 / o6 carry whichever meaning the vertex body wrote last; each
       alias is read only by the branch that matches it */
    if (use6_o) sb_add(&fsw, "#define vR o6\n#define vEt o6\n#define vBn o6\n");
    if (use5_o) sb_add(&fsw, "#define vS o5\n#define vH o5\n#define vL o5\n#define vT o5\n");

    if (!g_mf_sh_skip && (k->f.light == 1 || k->f.light == 2))
        sb_add(&fsw, "%s", k_mf_sun);
    sb_add(&fsw, "void main() {\n");
    sb_add(&fsw, " if (dot(vec4(vVPos, 1.0), uClip) < 0.0) discard;\n float mfNoLift = 0.0;\n");
    for (i = 0; i < RS_COUNT; i++) {
        int uvi = k->uv[i];
        if (i == RS_CUBE) continue;
        if (uvi < 0 || uvi > 3) uvi = 0;
        if (unit[i] >= 0) sb_add(&fsw, " vec4 t%d = texture2D(uMap%d, vUV%d);\n", i, unit[i], uvi);
        else sb_add(&fsw, " vec4 t%d = %s;\n", i, i == RS_BUMP ? "vec4(0.5, 0.5, 1.0, 1.0)" : "vec4(1.0)");
    }
    sb_add(&fsw, " vec4 E = vec4(0.0);\n");
    /* defaults for names a form may use but the body does not declare in that combination */
    { int lit2 = k->f.light == 2;
      int declares_N = (k->f.bump == 3) || (!k->f.bump && (lit2 || (k->f.cube && !k->f.vcube)));
      if (!declares_N) sb_add(&fsw, " float3 N = normalize(vN.xyz);\n");
      if (!(k->f.spec && lit2)) sb_add(&fsw, " float3 S = float3(0.0);\n float4 S4 = float4(0.0);\n"); }
    if (k->f.light == 2) { /* ~Directional Light, per pixel */
    sb_add(&fsw, " vec3 DLS = dl_sky(oN.xyz); vec4 DLAMB = dl_amb(fAmb, DLS); vec3 DLDIF = fDif;\n");
    sb_add(&fsw, "#define fAmb DLAMB\n");
    sb_add(&fsw, "#define fDif dl_dif(DLDIF, DLS, %s)\n", shader_pixel_nl(&k->f));
    }
    if (!g_mf_sh_skip && (k->f.light == 1 || k->f.light == 2)) { /* ~Dynamic Shadows */
        int t;
        sb_add(&fsw, " sunV = sun_term(vVPos, oN.xyz);\n");
        for (t = RS_T1; t <= RS_T3; t++)
            if (mf_lightmap_stage(k, t))
                sb_add(&fsw, " t%d.rgb = mix(t%d.rgb, vec3(1.0), uShF.w * (1.0 - sunV));\n", t, t);
    }
    body[0] = 0;
    shader_pixel_body(k, 0, body, sizeof(body));
    sb_add(&fsw, "%s", body);
    /* If multi-texture blend/multiply produced pure black (e.g. failed T1/T2 map or zero vertex-alpha), fall back to base texture t0 */
    sb_add(&fsw, " if (c.r + c.g + c.b < 0.002 && t0.r + t0.g + t0.b > 0.01) c.rgb = t0.rgb;\n");
    if (k->f.cube && unit[RS_CUBE] >= 0)
        sb_add(&fsw, " E = textureCube(uMap%d, float3(dot(fW0, R), dot(fW1, R), dot(fW2, R)));\n", unit[RS_CUBE]);
    body[0] = 0;
    shader_pixel_body(k, 1, body, sizeof(body));
    sb_add(&fsw, "%s", body);
    sb_add(&fsw, " o = clamp(o * clamp(fTint, 0.0, 1.2), 0.0, 1.0);\n");
    /* Minimal Android wet-look (GLES2): road wet/puddle sheen when wet pass active (uWet.w),
       and car/body wet clearcoat when track wetness exists but not in road-wet pass. */
    sb_add(&fsw, " { float wetBase = clamp(uWet.x, 0.0, 1.0);\n");
    sb_add(&fsw, "   float wetEff = clamp(uWet.x * 1.55, 0.0, 1.0);\n");
    sb_add(&fsw, "   float roadWet = wetEff * step(0.5, uWet.w);\n");
    sb_add(&fsw, "   float carPass = step(uWet.w, -0.5);\n");
    sb_add(&fsw, "   float carSpeed = clamp((-uWet.w - 1.0) * 100.0, 0.0, 100.0);\n");
    sb_add(&fsw, "   float carWet = wetEff * carPass * step(0.02, uWet.x);\n");
    sb_add(&fsw, "   if (roadWet > 0.001 || carWet > 0.01) {\n");
    sb_add(&fsw, "     vec3 Nv = oN.xyz;\n");
    sb_add(&fsw, "     float nlen = length(Nv);\n");
    sb_add(&fsw, "     Nv = (nlen > 0.0001) ? (Nv / nlen) : vec3(0.0, 1.0, 0.0);\n");
    sb_add(&fsw, "     vec3 sunv = fSun;\n");
    sb_add(&fsw, "     float sl = length(sunv);\n");
    sb_add(&fsw, "     sunv = (sl > 0.0001) ? (sunv / sl) : vec3(0.0, 1.0, 0.0);\n");
    sb_add(&fsw, "     float vVlen = length(vVPos);\n");
    sb_add(&fsw, "     vec3 Vv = (vVlen > 0.0001) ? (-vVPos / vVlen) : vec3(0.0, 0.0, 1.0);\n");
    sb_add(&fsw, "     vec3 Hv = normalize(Vv + sunv);\n");
    sb_add(&fsw, "     float ndv = max(dot(Nv, Vv), 0.0);\n");
    sb_add(&fsw, "     float spec = pow(max(dot(Nv, Hv), 0.0), 28.0);\n");
    sb_add(&fsw, "     float fres = 0.04 + 0.96 * pow(1.0 - ndv, 3.0);\n");
    sb_add(&fsw, "     float up = clamp(abs(Nv.y), 0.0, 1.0);\n");
    sb_add(&fsw, "     if (roadWet > 0.001) {\n");
    sb_add(&fsw, "       float roadMask = smoothstep(0.15, 0.55, up);\n");
    sb_add(&fsw, "       float puddle = smoothstep(0.20, 0.90, roadWet) * (0.35 + 0.65 * up) * roadMask;\n");
    sb_add(&fsw, "       float pmapMask = 0.0;\n");
    sb_add(&fsw, "       if (uPuddle.x > 0.001 && uWmap2.z > 0.5 && uWmap2.w > 0.5) {\n");
    sb_add(&fsw, "         vec2 g = (vWPos.xz - uWmap.xy) * uWmap.z;\n");
    sb_add(&fsw, "         vec2 tf = floor(g * 0.0625);\n");
    sb_add(&fsw, "         if (tf.x >= 0.0 && tf.y >= 0.0 && tf.x < uWmap2.z && tf.y < uWmap2.w) {\n");
    sb_add(&fsw, "           vec2 tuv = (tf + 0.5) / uWmap2.zw;\n");
    sb_add(&fsw, "           vec4 e = texture2D(uWaterTable, tuv);\n");
    sb_add(&fsw, "           if (e.a > 0.5) {\n");
    sb_add(&fsw, "             vec4 b = floor(e * 255.0 + 0.5);\n");
    sb_add(&fsw, "             vec2 slot = vec2(b.x + mod(b.z, 16.0) * 256.0, b.y + floor(b.z / 16.0) * 256.0);\n");
    sb_add(&fsw, "             vec2 local = clamp(g - tf * 16.0, 0.5, 15.5);\n");
    sb_add(&fsw, "             vec2 auv = (slot * 18.0 + 1.0 + local) / uWmap2.xy;\n");
    sb_add(&fsw, "             vec4 a = texture2D(uWaterAtlas, auv);\n");
    sb_add(&fsw, "             float d = a.r * 25.5;\n");
    sb_add(&fsw, "             if (d > 0.001) {\n");
    sb_add(&fsw, "               float nedge = 0.5 + 0.25 * sin(vWPos.x * 0.45) * cos(vWPos.z * 0.45) + 0.15 * sin(vWPos.x * 0.13 + vWPos.z * 0.17) + 0.10 * cos(vWPos.x * 0.07 - vWPos.z * 0.11);\n");
    sb_add(&fsw, "               float edge = d - uPuddle.y + uPuddle.z * (2.0 * nedge - 1.0);\n");
    sb_add(&fsw, "               float pdepth = smoothstep(-0.18, 0.45, edge);\n");
    sb_add(&fsw, "               vec2 lf = fract(g * 0.0625);\n");
    sb_add(&fsw, "               float edgeFade = smoothstep(0.0, 0.12, lf.x) * smoothstep(0.0, 0.12, lf.y) * smoothstep(0.0, 0.12, 1.0 - lf.x) * smoothstep(0.0, 0.12, 1.0 - lf.y);\n");
    sb_add(&fsw, "               pdepth *= edgeFade;\n");
    sb_add(&fsw, "               puddle = max(puddle, pdepth);\n");
    sb_add(&fsw, "               pmapMask = max(pmapMask, pdepth);\n");
    sb_add(&fsw, "             }\n");
    sb_add(&fsw, "           }\n");
    sb_add(&fsw, "         }\n");
    sb_add(&fsw, "       }\n");
    sb_add(&fsw, "       float pmask = clamp(puddle, 0.0, 1.0);\n");
    sb_add(&fsw, "       float graze = pow(1.0 - ndv, 3.5);\n");
    sb_add(&fsw, "       o.rgb = mix(o.rgb, o.rgb * mix(0.30, 0.12, pmask), roadWet * (0.62 + 0.38 * up) * roadMask);\n");
    sb_add(&fsw, "       vec3 skyRef = vec3(0.62, 0.70, 0.80);\n");
    sb_add(&fsw, "       o.rgb = mix(o.rgb, skyRef, graze * pmask * 0.28 * roadMask);\n");
    sb_add(&fsw, "       o.rgb += (0.05 + 0.60 * spec) * fres * (roadWet * 0.22 + pmask * 0.20) * roadMask * skyRef;\n");
    sb_add(&fsw, "       mfNoLift = step(0.05, roadWet * roadMask);\n");
    sb_add(&fsw, "       if (uReflOn > 0.5) {\n");
    sb_add(&fsw, "         vec4 rc = uReflM * vec4(vVPos, 1.0);\n");
    sb_add(&fsw, "         if (rc.w > 0.0) {\n");
    sb_add(&fsw, "           vec2 ruv = rc.xy / rc.w * 0.5 + 0.5;\n");
    sb_add(&fsw, "           ruv += (1.0 - pmask) * 0.003 * vec2(sin(vWPos.x * 9.0 + vWPos.z * 4.0), cos(vWPos.z * 8.0 - vWPos.x * 3.0));\n");
    sb_add(&fsw, "           if (ruv.x > 0.0 && ruv.x < 1.0 && ruv.y > 0.0 && ruv.y < 1.0) {\n");
    sb_add(&fsw, "             float rk = clamp((0.10 + 0.45 * pow(1.0 - ndv, 2.0)) * (0.35 + 0.65 * pmask), 0.0, 0.40);\n");
    sb_add(&fsw, "             /* puddles reflect more; rest of road gets a slight reflection (upward road only) */\n");
    sb_add(&fsw, "             float reflAmt = roadWet * roadMask * mix(0.12, 1.0, smoothstep(0.05, 0.35, pmapMask));\n");
    sb_add(&fsw, "             o.rgb = mix(o.rgb, texture2D(uRefl, ruv).rgb, rk * reflAmt);\n");
    sb_add(&fsw, "           }\n");
    sb_add(&fsw, "         }\n");
    sb_add(&fsw, "       }\n");

    /* rain rings on the wet road, as on the PC: expanding, fading, near the camera */
    sb_add(&fsw, "       if (vVlen < 30.0) {\n");
    sb_add(&fsw, "         vec2 rq = vWPos.xz * 4.0;\n");
    sb_add(&fsw, "         float rh = fract(sin(dot(floor(rq), vec2(12.9898, 78.233))) * 43758.5453);\n");
    sb_add(&fsw, "         float rl = fract(uWet.z * 1.6 + rh * 9.0);\n");
    sb_add(&fsw, "         vec2 rc2 = fract(rq) - 0.5 - (vec2(fract(rh * 17.0), fract(rh * 31.0)) - 0.5) * 0.3;\n");
    sb_add(&fsw, "         float rg = 1.0 - smoothstep(0.015, 0.06, abs(length(rc2) - rl * 0.33));\n");
    sb_add(&fsw, "         o.rgb += rg * (1.0 - rl) * step(0.4, rh) * roadWet * roadMask * (1.0 - vVlen / 30.0) * 0.28;\n");
    sb_add(&fsw, "       }\n");
    sb_add(&fsw, "       float distFog = clamp((vVlen - 35.0) / 380.0, 0.0, 0.35) * wetEff * roadMask;\n");
    sb_add(&fsw, "       o.rgb = mix(o.rgb, vec3(0.44, 0.49, 0.56), distFog);\n");
    sb_add(&fsw, "     }\n");
    sb_add(&fsw, "     if (carPass > 0.5 && carWet > 0.01) {\n");
    sb_add(&fsw, "       float carEff = clamp(uWet.x * 2.4, 0.0, 1.0);\n");
    sb_add(&fsw, "       float cw = max(carEff, carWet);\n");
    sb_add(&fsw, "       vec3 mfPaint = o.rgb;\n");
    sb_add(&fsw, "       float coat = 0.18 + 0.82 * pow(max(dot(Nv, Hv), 0.0), 64.0);\n");
    sb_add(&fsw, "       float gloss = (0.16 + 1.05 * spec + 1.10 * coat) * fres;\n");
    sb_add(&fsw, "       o.rgb = mix(o.rgb, o.rgb * 0.72, cw * 0.45);\n");
    sb_add(&fsw, "       vec3 wetRef = vec3(0.75, 0.82, 0.92);\n");
    sb_add(&fsw, "       o.rgb += gloss * cw * wetRef * 1.20;\n");
    sb_add(&fsw, "       o.rgb = mix(o.rgb, wetRef, fres * cw * 0.18);\n");
    /* the PC's car water (vk_prog.c car_rain_terms) rebuilt for GLES2, its tiled maps made in the shader */
    sb_add(&fsw, "       mfNoLift = 1.0;\n");
    sb_add(&fsw, "       float up = Nv.y;\n");
    sb_add(&fsw, "       float top = clamp((abs(up) - 0.4) * 2.5, 0.0, 1.0);\n");
    /* drops on the top: domes that land, sit and dry (subtle) */
    sb_add(&fsw, "       vec2 tg = vWPos.xz * 24.0;\n");
    sb_add(&fsw, "       float th = fract(sin(dot(floor(tg), vec2(12.9898, 78.233))) * 43758.5453);\n");
    sb_add(&fsw, "       float life = fract(uWet.z * 0.45 + th * 7.0);\n");
    sb_add(&fsw, "       vec2 td = (fract(tg) - 0.5 - (vec2(fract(th * 13.0), fract(th * 29.0)) - 0.5) * 0.4) / 0.28;\n");
    sb_add(&fsw, "       float tm = (1.0 - smoothstep(0.6, 1.0, length(td))) * step(0.72, th) * (1.0 - smoothstep(0.7, 1.0, life)) * top;\n");
    sb_add(&fsw, "       tm = 0.0;\n"); /* no filled dots: the splash rings below take their place */
    /* streaks on the sides, running down and, with speed, back */
    sb_add(&fsw, "       vec2 sq = vec2(vWPos.x + vWPos.z, -vWPos.y);\n");
    sb_add(&fsw, "       sq.x += sq.y * clamp(carSpeed / 40.0, 0.0, 1.5);\n");
    sb_add(&fsw, "       float col_ = floor(sq.x * 30.0);\n");
    sb_add(&fsw, "       float ch = fract(sin(col_ * 91.345) * 47453.32);\n");
    sb_add(&fsw, "       float run = fract(sq.y * 3.0 - uWet.z * (0.35 + ch * 0.7 + carSpeed * 0.02) + ch);\n");
    sb_add(&fsw, "       float across = (fract(sq.x * 30.0) - 0.5) / 0.22;\n");
    sb_add(&fsw, "       float sm = (1.0 - smoothstep(0.4, 1.0, abs(across))) * smoothstep(0.45, 0.95, run) * step(0.78, ch) * (1.0 - top);\n");
    sb_add(&fsw, "       float m = clamp(tm + sm, 0.0, 1.0);\n");
    sb_add(&fsw, "       vec2 dn = td * tm + vec2(across, 0.0) * sm;\n");
    sb_add(&fsw, "       vec3 nf = normalize(Nv + vec3(dn, 0.0) * 0.6 * m);\n");
    /* PC terms: Fresnel 0.02, paint darkened by 0.35, highlight power 80, the drops' 250 */
    sb_add(&fsw, "       float F = 0.02 + 0.98 * pow(1.0 - clamp(dot(nf, Vv), 0.0, 1.0), 5.0);\n");
    sb_add(&fsw, "       vec3 rv = reflect(-Vv, nf);\n");
    sb_add(&fsw, "       vec3 env = mix(vec3(0.04, 0.045, 0.05), vec3(0.45, 0.49, 0.55), smoothstep(-0.15, 0.35, rv.y));\n");
    sb_add(&fsw, "       o.rgb = mfPaint * (1.0 - 0.35 * cw) * (1.0 - F * cw) + env * F * cw;\n");
    sb_add(&fsw, "       float hl = max(dot(nf, Hv), 0.0);\n");
    sb_add(&fsw, "       o.rgb += mix(pow(hl, 80.0) * 0.20, pow(hl, 250.0) * 0.45, m) * cw;\n");
    sb_add(&fsw, "       o.rgb += m * cw * env * 0.08;\n");
    /* splashes where drops hit the car's top: a short bright crown */
    sb_add(&fsw, "       vec2 kq = vWPos.xz * 11.0 + 3.7;\n");
    sb_add(&fsw, "       float kh = fract(sin(dot(floor(kq), vec2(39.346, 11.135))) * 43758.5453);\n");
    sb_add(&fsw, "       float kl = fract(uWet.z * 1.8 + kh * 5.0);\n");
    sb_add(&fsw, "       float kr = 1.0 - smoothstep(0.03, 0.10, abs(length(fract(kq) - 0.5) - kl * 0.35));\n");
    sb_add(&fsw, "       kr *= uStill;\n"); /* gone once the car is moving */
    sb_add(&fsw, "       o.rgb += kr * max(1.0 - kl * 2.2, 0.0) * step(0.82, kh) * top * cw * 0.06;\n");
    /* splash rings on the car's top, spreading and fading */
    sb_add(&fsw, "       vec2 zq = vWPos.xz * 16.0 + 1.3;\n");
    sb_add(&fsw, "       float zh = fract(sin(dot(floor(zq), vec2(27.619, 57.583))) * 43758.5453);\n");
    sb_add(&fsw, "       float zl = fract(uWet.z * 1.6 + zh * 11.0);\n");
    sb_add(&fsw, "       float zr = 1.0 - smoothstep(0.03, 0.09, abs(length(fract(zq) - 0.5) - 0.08 - zl * 0.32));\n");
    sb_add(&fsw, "       zr *= uStill;\n");
    sb_add(&fsw, "       o.rgb += zr * (1.0 - zl) * step(0.55, zh) * top * cw * 0.12;\n");
    sb_add(&fsw, "     }\n");
    sb_add(&fsw, "   } }\n");
    /* the alpha cut of this program: its own test flag and the material's reference
       (a sticky global function is what hid the whole world once) */
    /* the cutout test on the base map's alpha (the vertex colour's alpha is baked lighting) */
    if (k->f.light == 0 && k->f.combo[0] == 'k') {
        sb_add(&fsw, " float cyan = clamp((o.b - o.r) * 2.5, 0.0, 1.0);\n");
        sb_add(&fsw, " o.rgb = mix(o.rgb, float3(0.75, 0.79, 0.84), cyan * 0.65);\n");
    }
    if (!(k->f.light == 0 && k->f.combo[0] == 'k')) {
        /* Lift dark baked shadows and recover any failed/black textures (including traffic/start lights) across all tracks */
        sb_add(&fsw, " vec3 mfPre = o.rgb;\n");
        sb_add(&fsw, " if (mfNoLift < 0.5) o.rgb = max(o.rgb, c.rgb * max(vCol.rgb, float3(0.85, 0.85, 0.85)));\n");
        if (k->f.light == 1 || k->f.light == 2) { /* in the dry the floor is lower, or it flattens the directional light; keep shadow contrast */
            if (!g_mf_sh_skip)
                sb_add(&fsw, " if (mfNoLift < 0.5 && uDl.x > 0.5 && uDim < 0.01) o.rgb = max(mfPre, c.rgb * mix(0.35, 0.82, sunV));\n");
            else
                sb_add(&fsw, " if (mfNoLift < 0.5 && uDl.x > 0.5 && uDim < 0.01) o.rgb = max(mfPre, c.rgb * 0.82);\n");
        }
        /* rain: the lift above keeps scenery at full brightness, so darken it after */
        sb_add(&fsw, " if (mfNoLift < 0.5) o.rgb *= 1.0 - 0.38 * uDim;\n");
        #ifdef MF_RECOVER_BLACK_TEXELS
        sb_add(&fsw, " if (t0.r + t0.g + t0.b < 0.001 && (uTestOn == 0 || t0.a > 0.5)) o.rgb = max(o.rgb, float3(0.78, 0.80, 0.83) * max(vCol.rgb, float3(0.85, 0.85, 0.85)));\n");
        #endif
    }
    if (!g_mf_sh_skip && k->f.light == 1)
        sb_add(&fsw, " o.rgb *= 1.0 - (1.0 - sunV) * vSunShare;\n");
    if (!g_mf_sh_skip && k->f.light == 2)
        sb_add(&fsw, " { float mfL = dot(saturate(vec3(saturate(%s)) * fDif + fAmb.rgb), vec3(0.333)); float mfA = dot(saturate(fAmb.rgb), vec3(0.333)); if (mfL > 0.001) o.rgb *= 1.0 - (1.0 - sunV) * clamp(1.0 - mfA / mfL, 0.0, 1.0); }\n", shader_pixel_nl(&k->f));
    sb_add(&fsw, " if (uTestOn > 0 && t0.a < fRef) discard;\n");
    sb_add(&fsw, " gl_FragColor = o;\n}\n");

    prog = prog_compile(vs, fs, what);
    if (!prog && !g_mf_sh_skip && (k->f.light == 1 || k->f.light == 2)) {
        GfxProg *r;
        MF_GL_LOGE("shadow program failed (%s): made again without shadows", what);
        glview_log("shadows: SHADER FAILED, built without shadows");
        g_mf_sh_skip = 1;
        r = gles_prog_make(k, what);
        g_mf_sh_skip = 0;
        return r;
    }
    if (!prog) return &g_prog_stub;

    p = (GfxProg *)calloc(1, sizeof(GfxProg)); if (p) p->uClip = p->uRefl = p->uReflM = p->uReflOn = -1;
        if (p) p->uSkyViewport = p->uSkyProj = p->uSkyCamR = p->uSkyCamU = p->uSkyCamF = -1;
    if (p) p->uStill = -1;
    if (p) p->uDim = -1;
    if (!p) { glDeleteProgram(prog); return &g_prog_stub; }
    p->prog = prog;
    p->uMVP = glGetUniformLocation(prog, "uMVP");
    p->uMV = glGetUniformLocation(prog, "uMV");
    p->uModel = glGetUniformLocation(prog, "uModel");
    { char nm[16]; for (i = 0; i < RS_COUNT; i++) { snprintf(nm, sizeof(nm), "uMap%d", i); p->uMap[i] = glGetUniformLocation(prog, nm); } }
    /* the sampler types the driver really linked (sampler2D 0x8B5E, samplerCube 0x8B60) */
    {
        GLint nu = 0, j;
        glGetProgramiv(prog, GL_ACTIVE_UNIFORMS, &nu);
        for (j = 0; j < nu && j < 64; j++) {
            char nm[64]; GLint sz = 0; GLenum ty = 0; GLsizei len = 0;
            glGetActiveUniform(prog, (GLuint)j, sizeof(nm), &len, &sz, &ty, nm);
            if (strncmp(nm, "uMap", 4) == 0)
                MF_GL_LOGI("prog %u uniform %s type=0x%x size=%d", (unsigned)prog, nm, (unsigned)ty, (int)sz);
        }
    }
    p->uAmb = glGetUniformLocation(prog, "fAmb");
    p->uDif = glGetUniformLocation(prog, "fDif");
    p->uSun = glGetUniformLocation(prog, "fSun");
    p->uSpc = glGetUniformLocation(prog, "fSpc");
    p->uKk = glGetUniformLocation(prog, "fKk");
    p->uKz = glGetUniformLocation(prog, "fKz");
    p->uTint = glGetUniformLocation(prog, "fTint");
    p->uFog = glGetUniformLocation(prog, "vFog");
    p->uFogM = glGetUniformLocation(prog, "vFogM");
    p->uFogColor = -1;
    p->uOn = glGetUniformLocation(prog, "vOn");
    { char nm[16]; for (i = 0; i < GFX_OMNI_MAX; i++) {
        snprintf(nm, sizeof(nm), "vOp%d", i); p->uOp[i] = glGetUniformLocation(prog, nm);
        snprintf(nm, sizeof(nm), "vOc%d", i); p->uOc[i] = glGetUniformLocation(prog, nm);
    } }
    p->uAtFunc = glGetUniformLocation(prog, "uATFunc");
    p->uAtRef = glGetUniformLocation(prog, "uATRef");
    p->uTestOn = glGetUniformLocation(prog, "uTestOn");
    p->uRef = glGetUniformLocation(prog, "fRef");
    p->test_on = k->test ? 1 : 0;
    p->uFogColor = glGetUniformLocation(prog, "vFogColor");
    p->uBone = glGetUniformLocation(prog, "vBone[0]");
    p->uW0 = glGetUniformLocation(prog, "fW0");
    p->uW1 = glGetUniformLocation(prog, "fW1");
    p->uW2 = glGetUniformLocation(prog, "fW2");
    p->uWet = glGetUniformLocation(prog, "uWet");
    p->uClip = glGetUniformLocation(prog, "uClip");
    p->uStill = glGetUniformLocation(prog, "uStill");
    p->uDim = glGetUniformLocation(prog, "uDim");
    p->uDl = glGetUniformLocation(prog, "uDl");
    p->uDc = glGetUniformLocation(prog, "uDc[0]");
    p->uDlLa = glGetUniformLocation(prog, "uDlLa");
    p->uDlW = glGetUniformLocation(prog, "uDlW[0]");
    p->mf_dl = p->uDl >= 0;
    p->uShMap = glGetUniformLocation(prog, "uShMap");
    p->uShM = glGetUniformLocation(prog, "uShM[0]");
    p->uShRD = glGetUniformLocation(prog, "uShRD[0]");
    p->uShF = glGetUniformLocation(prog, "uShF");
    p->uShK = glGetUniformLocation(prog, "uShK");
    p->mf_sh = p->uShK >= 0;
    p->uRefl = glGetUniformLocation(prog, "uRefl");
    p->uReflM = glGetUniformLocation(prog, "uReflM");
    p->uReflOn = glGetUniformLocation(prog, "uReflOn");
    p->uPuddle = glGetUniformLocation(prog, "uPuddle");
    p->uWmap = glGetUniformLocation(prog, "uWmap");
    p->uWmap2 = glGetUniformLocation(prog, "uWmap2");
    p->uWaterTable = glGetUniformLocation(prog, "uWaterTable");
    p->uWaterAtlas = glGetUniformLocation(prog, "uWaterAtlas");
    p->n_maps = 0;
    p->cube_unit = (k->f.cube && unit[RS_CUBE] >= 0) ? unit[RS_CUBE] : -1;
    if (k->f.light == 0 && k->f.combo[0] == 'k') p->is_sky = 1;
    if (k->f.sky == 8) p->is_sky = 1;
    MF_GL_LOGI("prog made (%s): feat light=%d dx8=%d bump=%d cube=%d skin=%d maps=%d",
               what ? what : "", k->f.light, k->f.dx8, k->f.bump, k->f.cube, k->skin, p->n_maps);
    return p;
}
static GfxProg *gles_prog_make_mod(const struct HlslShader *s) {
    (void)s;
    g_stub_made++;
    if (g_stub_made <= 12) MF_GL_LOGI("mod shader #%u has no GLES program: drawn by the basic textured path (stub_draw)", g_stub_made);
    return &g_prog_stub;
}
static void gles_prog_free(GfxProg *p) {
    if (!p || p == &g_prog_stub) return;
    if (p->prog) glDeleteProgram(p->prog);
    free(p);
}
static void gles_prog_use(GfxProg *p) {
    g_stub_active = (p == &g_prog_stub);
    g_prog_active = (p && p != &g_prog_stub && p->prog) ? 1 : 0;
    if (g_prog_active) g_prog_cur = p;
}

static void prog_set_uniforms(GfxProg *p) {
    float mvp[16];
    int i;
    { static int logged; if (logged < 8) { logged++;
        GLint cur = 0; glGetIntegerv(0x8B8D /* GL_CURRENT_PROGRAM */, &cur);
        MF_GL_LOGI("set prog=%u (current %d) mvp=%d mv=%d amb=%d dif=%d spc=%d kk=%d tint=%d at=%d test=%d maps=%d,%d,%d,%d,%d,%d,%d",
                   (unsigned)p->prog, (int)cur, (int)p->uMVP, (int)p->uMV, (int)p->uAmb, (int)p->uDif, (int)p->uSpc,
                   (int)p->uKk, (int)p->uTint, (int)p->uAtFunc, (int)p->uTestOn,
                   (int)p->uMap[0], (int)p->uMap[1], (int)p->uMap[2], (int)p->uMap[3], (int)p->uMap[4], (int)p->uMap[5], (int)p->uMap[6]); } }
    glUseProgram(p->prog);
    gl_check("u:use");
    mat_mul(mvp, g_proj, g_mv);
    glUniformMatrix4fv(p->uMVP, 1, GL_FALSE, mvp);
    gl_check("u:mx1");
    glUniformMatrix4fv(p->uMV, 1, GL_FALSE, g_mv);
    gl_check("u:mx2");
    if (p->uModel >= 0) { float id[16]; mat_identity(id); glUniformMatrix4fv(p->uModel, 1, GL_FALSE, id); }
    gl_check("u:matrix");
    if (p->uAmb >= 0) glUniform4fv(p->uAmb, 1, g_mat.amb);
    gl_check("u:m1");
    if (p->uDif >= 0) glUniform3fv(p->uDif, 1, g_mat.dif);
    gl_check("u:m2");
    if (p->uSpc >= 0) glUniform4fv(p->uSpc, 1, g_mat.spc);
    gl_check("u:m3");
    if (p->uKk >= 0) glUniform1f(p->uKk, g_mat.kk);
    if (p->uKz >= 0) glUniform1f(p->uKz, g_mat.kz);
    if (p->uTint >= 0) glUniform4fv(p->uTint, 1, g_mat.tint);
    if (g_car_wet_pass) {
        float cx = g_mv[12], cy = g_mv[13], cz = g_mv[14];
        if (g_car_last_pos_ok) {
            float dx = cx - g_car_last_x, dy = cy - g_car_last_y, dz = cz - g_car_last_z;
            float inst = sqrtf(dx * dx + dy * dy + dz * dz) * 60.0f;
            g_car_speed_est += (inst - g_car_speed_est) * 0.15f;
            if (g_car_speed_est < 0.0f) g_car_speed_est = 0.0f;
            if (g_car_speed_est > 100.0f) g_car_speed_est = 100.0f;
        }
        g_car_last_x = cx; g_car_last_y = cy; g_car_last_z = cz; g_car_last_pos_ok = 1;
        g_wet[3] = -1.0f - (g_car_speed_est / 100.0f);
    }
    if (p->uWet >= 0) {
        float w[4];
        w[0] = g_wet[0]; w[1] = g_wet[1]; w[2] = g_wet[2]; w[3] = g_wet[3];
        /* Transparent/additive overlay passes must not receive wet road fog/reflection.
           No-depth-write passes include decals/shadows/overlays; ONE-involved blends are additive. */
        if (!g_depth_write_state) {
            static int wet_ndw_logged = 0;
            w[0] = 0.0f; w[1] = 0.0f;
            if (!wet_ndw_logged) {
                wet_ndw_logged = 1;
                { FILE *fp = fopen("/storage/emulated/0/Download/mf_wet_diag.txt", "a"); if (fp) { fprintf(fp, "wet suppressed no-depth-write: blend=%d src=%d dst=%d dw=%d\n", g_blend_on, g_blend_src, g_blend_dst, (int)g_depth_write_state); fclose(fp); } }
                MF_GL_LOGI("gles: wet suppressed no-depth-write (blend=%d src=%d dst=%d)", g_blend_on, g_blend_src, g_blend_dst);
            }
        } else if (g_blend_on && (g_blend_dst == 2 || g_blend_src == 2)) {
            /* Additive-like blend (ONE involved) even if depth write is on. */
            static int wet_add_logged = 0;
            w[0] = 0.0f; w[1] = 0.0f;
            if (!wet_add_logged) {
                wet_add_logged = 1;
                { FILE *fp = fopen("/storage/emulated/0/Download/mf_wet_diag.txt", "a"); if (fp) { fprintf(fp, "wet suppressed additive-like: src=%d dst=%d dw=%d\n", g_blend_src, g_blend_dst, (int)g_depth_write_state); fclose(fp); } }
                MF_GL_LOGI("gles: wet suppressed for additive-like pass (src=%d dst=%d dw=%d)", g_blend_src, g_blend_dst, (int)g_depth_write_state);
            }
        } else if (w[0] > 0.001f) {
            static int wet_active_logged = 0;
            if (!wet_active_logged) {
                wet_active_logged = 1;
                {
                    FILE *fp = fopen("/storage/emulated/0/Download/mf_wet_diag.txt", "a");
                    if (fp) {
                        fprintf(fp, "wet active: wet=%.3f blend=%d depth_write=%d src=%d dst=%d\n", w[0], g_blend_on, (int)g_depth_write_state, g_blend_src, g_blend_dst);
                        fclose(fp);
                    }
                }
                MF_GL_LOGI("gles: wet active on base pass (wet=%.3f blend=%d depth_write=%d src=%d dst=%d)", w[0], g_blend_on, (int)g_depth_write_state, g_blend_src, g_blend_dst);
            }
        }
        glUniform4fv(p->uWet, 1, w);
    }
    /* from the weather itself, so fences and other passes with no wet road effect darken too */
    if (p->uDim >= 0) {
        float dim = g_wet[0] * 3.0f;
        if (g_blend_on && (g_blend_dst == 2 || g_blend_src == 2)) dim = 0.0f; /* lamps and glows stay */
        glUniform1f(p->uDim, dim > 1.0f ? 1.0f : dim < 0.0f ? 0.0f : dim);
    }
    if (p->mf_dl) { /* ~Directional Light: sky.c's sun factor and six-direction sky cube */
        const float *v = g_mf_refl_mode == 1 ? g_mf_refl_view : g_mf_main_view;
        float dl[4], dc[18], w[9];
        int i, j;
        dl[0] = (g_mf_refl_mode == 0 || (g_blend_on && (g_blend_dst == 2 || g_blend_src == 2))) ? 0.0f : g_mf_dl.on;
        for (i = 0; i < 3; i++) dl[1 + i] = g_mf_dl.sun[i];
        for (i = 0; i < 6; i++) for (j = 0; j < 3; j++) dc[i * 3 + j] = g_mf_dl.cube[i][j];
        for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) w[i * 3 + j] = v[i * 4 + j];
        glUniform4fv(p->uDl, 1, dl);
        if (p->uDc >= 0) glUniform3fv(p->uDc, 6, dc);
        if (p->uDlLa >= 0) glUniform3fv(p->uDlLa, 1, g_mat.la);
        if (p->uDlW >= 0) glUniform3fv(p->uDlW, 3, w);
    }
    if (p->mf_sh) { /* ~Dynamic Shadows: the atlas on unit 9, never while it is being drawn */
        float k4[4] = {0.0f, 0.0f, 0.0f, 0.0f}, f4[4] = {1.0f, 1.0f, 1.0f, 0.0f}, rd[10];
        int c, on = g_mf_sh_on && g_mf_sh_tex && !g_mf_casc && !(g_blend_on && (g_blend_dst == 2 || g_blend_src == 2));
        if (on) {
            float scale = (float)g_mf_sh_tile / (float)g_mf_sh_side;
            memcpy(k4, g_mf_sh.k, sizeof(k4));
            f4[0] = g_mf_sh.filt[0];
            f4[1] = g_mf_sh.filt[1] * scale;
            f4[2] = (float)g_mf_sh_tile;
            f4[3] = g_mf_sh.cl[1];
            for (c = 0; c < 5; c++) { rd[2 * c] = g_mf_sh.radius[c]; rd[2 * c + 1] = g_mf_sh.depth[c]; }
            glUniformMatrix4fv(p->uShM, 5, GL_FALSE, &g_mf_sh.m[0][0]);
            glUniform2fv(p->uShRD, 5, rd);
        }
        glUniform4fv(p->uShF, 1, f4);
        glUniform4fv(p->uShK, 1, k4);
        glUniform1i(p->uShMap, 9);
        glActiveTexture(GL_TEXTURE9);
        glBindTexture(GL_TEXTURE_2D, on ? g_mf_sh_tex : 0);
        glActiveTexture(GL_TEXTURE0);
    }
    if (p->uStill >= 0) { /* full below 3 m/s, none above 20 m/s */
        float st = 1.0f - (g_mf_speed - 3.0f) / 17.0f;
        glUniform1f(p->uStill, st > 1.0f ? 1.0f : st < 0.0f ? 0.0f : st);
    }
    if (p->uClip >= 0) {
        static const float keep_all[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        glUniform4fv(p->uClip, 1, g_mf_refl_mode == 1 ? g_mf_refl_plane : keep_all);
        if (g_mf_refl_mode == 1) mat_mul(g_mf_refl_vp, g_proj, g_mf_refl_view);
    }
    {
        int on = g_mf_refl_mode == 2 && g_mf_refl_ready;
        if (p->uReflOn >= 0) glUniform1f(p->uReflOn, on ? 1.0f : 0.0f);
        /* its own unit always, so the sampler never shares one with a cube map */
        if (p->uRefl >= 0) glUniform1i(p->uRefl, 8);
        glActiveTexture(GL_TEXTURE8);
        glBindTexture(GL_TEXTURE_2D, on ? (GLuint)g_mf_refl_tex : 0);
        glActiveTexture(GL_TEXTURE0);
        if (on && p->uReflM >= 0) {
            float inv[16], m[16];
            const float *v = g_mf_main_view;
            int i, j;
            memset(inv, 0, sizeof(inv));
            for (i = 0; i < 3; i++) {
                for (j = 0; j < 3; j++) inv[j*4+i] = v[i*4+j];
                inv[12+i] = -(v[i*4]*v[12] + v[i*4+1]*v[13] + v[i*4+2]*v[14]);
            }
            inv[15] = 1.0f;
            mat_mul(m, g_mf_refl_vp, inv);
            glUniformMatrix4fv(p->uReflM, 1, GL_FALSE, m);
        }
    }
    if (p->uPuddle >= 0) glUniform4fv(p->uPuddle, 1, g_puddle);
    if (p->uWmap >= 0) glUniform4fv(p->uWmap, 1, g_wmap);
    if (p->uWmap2 >= 0) glUniform4fv(p->uWmap2, 1, g_wmap2);
    if (p->uWaterTable >= 0) {
        glActiveTexture(GL_TEXTURE6);
        glBindTexture(GL_TEXTURE_2D, (g_water_tex[0] && g_puddle[0] > 0.001f) ? g_water_tex[0] : 0);
        if (g_water_tex[0] && g_puddle[0] > 0.001f) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        glUniform1i(p->uWaterTable, 6);
    }
    if (p->uWaterAtlas >= 0) {
        glActiveTexture(GL_TEXTURE7);
        glBindTexture(GL_TEXTURE_2D, (g_water_tex[1] && g_puddle[0] > 0.001f) ? g_water_tex[1] : 0);
        if (g_water_tex[1] && g_puddle[0] > 0.001f) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        glUniform1i(p->uWaterAtlas, 7);
    }
    if ((p->uWaterTable >= 0 || p->uWaterAtlas >= 0)) glActiveTexture(GL_TEXTURE0);
    gl_check("u:m4");
    gl_check("u:mat");
    if (p->uSun >= 0) {
        float s[3] = { g_frame_par.sun[0], g_frame_par.sun[1], g_frame_par.sun[2] };
        float l = sqrtf(s[0]*s[0] + s[1]*s[1] + s[2]*s[2]);
        if (l > 1e-6f) { s[0] /= l; s[1] /= l; s[2] /= l; } else { s[0] = 0; s[1] = 0; s[2] = 1; }
        glUniform3fv(p->uSun, 1, s);
    }
    gl_check("u:sun");
    if (p->uFog >= 0) {
        float fog[4];
        memcpy(fog, g_frame_par.fog, sizeof(fog));
        /* a degenerate range with fog on would fog everything to one colour: no fog then */
        if (fog[3] >= 0.5f && fog[1] <= fog[0] + 0.5f) fog[3] = 0.0f;
        glUniform4fv(p->uFog, 1, fog);
    }
    if (p->uFogColor >= 0) glUniform4fv(p->uFogColor, 1, g_frame_par.fog_color);
    if (p->uFogM >= 0) glUniform1f(p->uFogM, 0.0f);
    gl_check("u:fog");
    if (p->uOn >= 0) glUniform1f(p->uOn, g_mat.on);
    for (i = 0; i < GFX_OMNI_MAX; i++) {
        if (p->uOp[i] >= 0) glUniform4fv(p->uOp[i], 1, g_mat.op[i]);
        if (p->uOc[i] >= 0) glUniform4fv(p->uOc[i], 1, g_mat.oc[i]);
    }
    gl_check("u:omni");
    if (p->uAtFunc >= 0) glUniform1i(p->uAtFunc, g_at_func); /* kept for the basic shader's diagnostics */
    if (p->uAtRef >= 0) glUniform1f(p->uAtRef, g_at_ref);
    if (p->uTestOn >= 0) glUniform1i(p->uTestOn, p->test_on);
    if (p->uRef >= 0) glUniform1f(p->uRef, g_mat.ref);
    gl_check("u:at");
    if (p->uBone >= 0) {
        /* identity joints (nothing animates the skeleton yet) */
        float idb[192][4];
        int j;
        for (j = 0; j < 64; j++) {
            idb[j*3+0][0]=1; idb[j*3+0][1]=0; idb[j*3+0][2]=0; idb[j*3+0][3]=0;
            idb[j*3+1][0]=0; idb[j*3+1][1]=1; idb[j*3+1][2]=0; idb[j*3+1][3]=0;
            idb[j*3+2][0]=0; idb[j*3+2][1]=0; idb[j*3+2][2]=1; idb[j*3+2][3]=0;
        }
        glUniform4fv(p->uBone, 192, (const float*)idb);
    }
    gl_check("u:bone");
    if (p->uW0 >= 0) { glUniform3f(p->uW0, 1, 0, 0); glUniform3f(p->uW1, 0, 1, 0); glUniform3f(p->uW2, 0, 0, 1); }
    gl_check("u:world");
    /* TASK035: the first draws' map bindings, to trace the white material */
    {
        static int map_logged;
        if (map_logged < 10) {
            char mb[256]; int off = 0;
            map_logged++;
            for (i = 0; i < g_maps_n && i < RS_COUNT && off < 200; i++)
                off += snprintf(mb + off, sizeof(mb) - off, " u%d=tex%u", g_maps_unit[i], g_maps_tex[i]);
            MF_GL_LOGI("maps for draw (n=%d):%s", g_maps_n, mb);
        }
    }
    /* maps: entry i goes to sampler unit[i] (the engine's contract) */
    for (i = 0; i < RS_COUNT; i++)
        if (p->uMap[i] >= 0) {
            glActiveTexture(GL_TEXTURE0 + i);
            if (i == p->cube_unit) { glBindTexture(GL_TEXTURE_CUBE_MAP, g_tex_cube_black); }
            else glBindTexture(GL_TEXTURE_2D, g_tex_white);
            glUniform1i(p->uMap[i], i);
        }
    for (i = 0; i < g_maps_n; i++) {
        int u = g_maps_unit[i];
        if (u < 0 || u >= RS_COUNT || p->uMap[u] < 0) continue;
        glActiveTexture(GL_TEXTURE0 + u);
        if (u == p->cube_unit) {
            glBindTexture(GL_TEXTURE_CUBE_MAP, (GLuint)g_maps_tex[i]);
        } else {
            glBindTexture(GL_TEXTURE_2D, g_maps_tex[i] ? (GLuint)g_maps_tex[i] : g_tex_white);
            { int tw = 0, th = 0;
              if (g_maps_tex[i] && tex_dims_get((GLuint)g_maps_tex[i], &tw, &th) && tw >= 512 && th >= 32 && tw >= th * 8) {
                  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
                  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
              } }
        }
        glUniform1i(p->uMap[u], u);
    }
    if (p->is_sky) {
        GLint vp[4];
        float svp[4];
        float spro[2];
        float camR[3];
        float camU[3];
        float camF[3];
        glGetIntegerv(GL_VIEWPORT, vp);
        svp[0] = (float)vp[0]; svp[1] = (float)vp[1]; svp[2] = (float)vp[2]; svp[3] = (float)vp[3];
        spro[0] = (g_proj[0] != 0.0f) ? (1.0f / g_proj[0]) : 1.0f;
        spro[1] = (g_proj[5] != 0.0f) ? (1.0f / g_proj[5]) : 1.0f;
        camR[0] = g_mv[0]; camR[1] = g_mv[4]; camR[2] = g_mv[8];
        camU[0] = g_mv[1]; camU[1] = g_mv[5]; camU[2] = g_mv[9];
        camF[0] = -g_mv[2]; camF[1] = -g_mv[6]; camF[2] = -g_mv[10];
        if (p->uSkyViewport >= 0) glUniform4fv(p->uSkyViewport, 1, svp);
        if (p->uSkyProj >= 0) glUniform2fv(p->uSkyProj, 1, spro);
        if (p->uSkyCamR >= 0) glUniform3fv(p->uSkyCamR, 1, camR);
        if (p->uSkyCamU >= 0) glUniform3fv(p->uSkyCamU, 1, camU);
        if (p->uSkyCamF >= 0) glUniform3fv(p->uSkyCamF, 1, camF);
        sky_tex_ensure();
        if (p->uSkyLUT >= 0) {
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, g_sky_lut_tex ? g_sky_lut_tex : g_tex_white);
            glUniform1i(p->uSkyLUT, 1);
        }
        if (p->uSkyNoise >= 0) {
            glActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_2D, g_sky_noise_tex ? g_sky_noise_tex : g_tex_white);
            glUniform1i(p->uSkyNoise, 2);
        }
        if (p->uSkyLUT >= 0 || p->uSkyNoise >= 0) glActiveTexture(GL_TEXTURE0);
    }
    glActiveTexture(GL_TEXTURE0);
    gl_check("u:maps");
}

static void gles_prog_frame(GfxProg *p, const GfxFrameParams *f) {
    (void)p;
    if (f) {
        memcpy(&g_frame_par, f, sizeof(g_frame_par));
        memcpy(g_proj, f->proj, sizeof(g_proj));
        if (g_mf_casc) memcpy(g_proj, g_mf_casc_proj, sizeof(g_proj));
    }
}
static void gles_prog_material(GfxProg *p, const GfxMatParams *m) {
    if (!p || !m) return;
    memcpy(&g_mat, m, sizeof(g_mat));
    /* TASK034: log only the first few materials; one logcat write per draw was a menu-FPS drain. */
    {
        static int logged;
        if (logged < 5) {
            logged++;
            MF_GL_LOGI("material: kk=%.2f ref=%.2f spc=%f,%f,%f,%f", m->kk, m->ref,
                m->spc[0], m->spc[1], m->spc[2], m->spc[3]);
            MF_GL_LOGI("material: tint=%f,%f,%f,%f", m->tint[0], m->tint[1], m->tint[2], m->tint[3]);
            if (logged == 5) MF_GL_LOGI("material: further material logs suppressed");
        }
    }
}
static void gles_prog_projector(GfxProg *p, const GfxProjParams *pp) { (void)p;(void)pp; }
static void gles_prog_shadow(GfxProg *p, const GfxShadowParams *sp) { (void)p;(void)sp; }
static void gles_prog_sky(GfxProg *p, const GfxSkyParams *sp) {
    if (!p || !sp) return;
    if (p->prog) glUseProgram(p->prog);
    if (p->uSky >= 0) glUniform4fv(p->uSky, GFX_SKY_ROWS, (const float *)sp->v);
}
static int gles_sun_shadow_make(int side, int n) {
    GLint max_tex = 0, max_units = 0, was = 0;
    const char *ext = (const char *)glGetString(GL_EXTENSIONS);
    int tile;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_tex);
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &max_units);
    if (n != 5 || side < 16 || !ext || !strstr(ext, "GL_OES_depth_texture") || max_units < 10) {
        MF_GL_LOGE("shadows: not supported (cascades %d, units %d)", n, (int)max_units);
        glview_log("shadows: NOT SUPPORTED on this device");
        return 0;
    }
    /* 1088: a 1024 map and its sixteenth of margin; raise for sharper shadows at a higher cost */
    tile = side < 1088 ? side : 1088;
    if (tile > max_tex / 3) tile = max_tex / 3;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &was);
    if (g_mf_sh_tex) glDeleteTextures(1, &g_mf_sh_tex);
    if (g_mf_sh_color) glDeleteTextures(1, &g_mf_sh_color);
    if (g_mf_sh_fbo) glDeleteFramebuffers(1, &g_mf_sh_fbo);
    g_mf_sh_color = 0;
    glActiveTexture(GL_TEXTURE9);
    glGenTextures(1, &g_mf_sh_tex);
    glBindTexture(GL_TEXTURE_2D, g_mf_sh_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 3 * tile, 2 * tile, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenFramebuffers(1, &g_mf_sh_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_mf_sh_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, g_mf_sh_tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { /* some GPUs want a colour too */
        glGenTextures(1, &g_mf_sh_color);
        glBindTexture(GL_TEXTURE_2D, g_mf_sh_color);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 3 * tile, 2 * tile, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_mf_sh_color, 0);
    }
    glActiveTexture(GL_TEXTURE0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        MF_GL_LOGE("shadows: framebuffer incomplete");
        glview_log("shadows: FRAMEBUFFER INCOMPLETE");
        glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)was);
        return 0;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)was);
    g_mf_sh_side = side;
    g_mf_sh_tile = tile;
    memset(g_mf_casc_held, 0, sizeof(g_mf_casc_held));
    glview_log("shadows: maps made");
    MF_GL_LOGI("shadows: atlas %d x %d made (maps of %d asked)", 3 * tile, 2 * tile, side);
    return 1;
}
static GLint g_mf_was_fbo, g_mf_was_vp[4], g_mf_was_box[4];
static GLboolean g_mf_was_scissor;
static float g_mf_was_proj[16];
static int g_mf_was_mode;
static void mf_casc_box(const int *q) { /* a rectangle of the asked map's texels, in this cascade's tile */
    int c = g_mf_casc - 1, t = g_mf_sh_tile, x0 = 0, y0 = 0, x1 = t, y1 = t;
    float s = (float)t / (float)g_mf_sh_side;
    if (q) {
        x0 = (int)floorf(q[0] * s); y0 = (int)floorf(q[1] * s);
        x1 = (int)ceilf(q[2] * s);  y1 = (int)ceilf(q[3] * s);
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > t) x1 = t;
        if (y1 > t) y1 = t;
        if (x1 < x0) x1 = x0;
        if (y1 < y0) y1 = y0;
    }
    glScissor((c % 3) * t + x0, (c / 3) * t + y0, x1 - x0, y1 - y0);
}
static int gles_sun_cascade_begin(int k, const float proj[16], int keep) {
    if (!g_mf_sh_fbo || k < 0 || k >= 5 || g_mf_casc) return 0;
    keep = keep && g_mf_casc_held[k];
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &g_mf_was_fbo);
    glGetIntegerv(GL_VIEWPORT, g_mf_was_vp);
    glGetIntegerv(GL_SCISSOR_BOX, g_mf_was_box);
    g_mf_was_scissor = glIsEnabled(GL_SCISSOR_TEST);
    memcpy(g_mf_was_proj, g_proj, sizeof(g_proj));
    g_mf_was_mode = g_mf_refl_mode;
    g_mf_refl_mode = 0;
    g_mf_casc = k + 1;
    memcpy(g_mf_casc_proj, proj, sizeof(g_mf_casc_proj));
    memcpy(g_proj, proj, sizeof(g_proj));
    glActiveTexture(GL_TEXTURE9);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_FRAMEBUFFER, g_mf_sh_fbo);
    glViewport((k % 3) * g_mf_sh_tile, (k / 3) * g_mf_sh_tile, g_mf_sh_tile, g_mf_sh_tile);
    glEnable(GL_SCISSOR_TEST);
    mf_casc_box(0);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.75f, 4.0f);
    if (!keep) { glClearDepthf(1.0f); glClear(GL_DEPTH_BUFFER_BIT); }
    return keep;
}
static void gles_sun_cascade_clear(const int *rects, int n) {
    int i;
    if (!g_mf_casc) return;
    glDepthMask(GL_TRUE);
    glClearDepthf(1.0f);
    for (i = 0; i < n; i++) { mf_casc_box(rects + 4 * i); glClear(GL_DEPTH_BUFFER_BIT); }
    mf_casc_box(0);
}
static void gles_sun_cascade_scissor(const int *rect) { if (g_mf_casc) mf_casc_box(rect); }
static void gles_sun_cascade_end(void) {
    if (!g_mf_casc) return;
    g_mf_casc_held[g_mf_casc - 1] = 1;
    g_mf_casc = 0;
    glDisable(GL_POLYGON_OFFSET_FILL);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)g_mf_was_fbo);
    glViewport(g_mf_was_vp[0], g_mf_was_vp[1], g_mf_was_vp[2], g_mf_was_vp[3]);
    glScissor(g_mf_was_box[0], g_mf_was_box[1], g_mf_was_box[2], g_mf_was_box[3]);
    if (!g_mf_was_scissor) glDisable(GL_SCISSOR_TEST);
    memcpy(g_proj, g_mf_was_proj, sizeof(g_proj));
    g_mf_refl_mode = g_mf_was_mode;
}
static float g_wet_clock = 0.0f;
static unsigned long long g_wet_clock_ms = 0;
static float g_wet_last_src = -999.0f;
static int g_wet_null_count = 0;
static void gles_wet_forget(void) {
    memset(g_wet, 0, sizeof(g_wet));
    memset(g_puddle, 0, sizeof(g_puddle));
    memset(g_wmap, 0, sizeof(g_wmap));
    memset(g_wmap2, 0, sizeof(g_wmap2));
    g_water_tex[0] = g_water_tex[1] = 0u;
    g_wet3_saved = 0.0f;
    g_wet_last_src = -999.0f;
    g_wet_clock_ms = 0;
    g_car_wet_pass = 0;
    g_mf_refl_ready = 0;
    g_mf_refl_mode = 0;
}
static void gles_car_wet_pass(int on) {
    if (on && !g_car_wet_pass) {
        g_wet3_saved = g_wet[3];
        g_wet[3] = -1.0f - (g_car_speed_est > 100.0f ? 1.0f : g_car_speed_est / 100.0f);
        g_car_wet_pass = 1;
    } else if (!on && g_car_wet_pass) {
        g_wet[3] = g_wet3_saved;
        g_car_wet_pass = 0;
        g_car_last_pos_ok = 0;
    }
}
static void gles_sun_shadow_set(const GfxSunShadow *s) {
    g_mf_sh_on = 0;
    if (s && s->k[0] > 0.5f) { g_mf_sh = *s; g_mf_sh_on = 1; }
    if (s) {
        g_wet_seen = 1;
        if (s->wet[0] > 0.001f || s->puddle[0] > 0.001f) {
            g_wet_null_count = 0;
            g_wet[0] = s->wet[0]; g_wet[1] = s->wet[1]; g_wet[2] = s->wet[2]; g_wet[3] = s->wet[3];
            g_puddle[0] = s->puddle[0]; g_puddle[1] = s->puddle[1]; g_puddle[2] = s->puddle[2]; g_puddle[3] = s->puddle[3];
            g_wmap[0] = s->wmap[0]; g_wmap[1] = s->wmap[1]; g_wmap[2] = s->wmap[2]; g_wmap[3] = s->wmap[3];
            g_wmap2[0] = s->wmap2[0]; g_wmap2[1] = s->wmap2[1]; g_wmap2[2] = s->wmap2[2]; g_wmap2[3] = s->wmap2[3];
            g_water_tex[0] = s->water_tex[0]; g_water_tex[1] = s->water_tex[1];
            /* keep rain animation clock advancing even if source is static */
            if (fabsf(s->wet[2] - g_wet_last_src) > 0.0001f) {
                g_wet_last_src = s->wet[2];
                g_wet_clock = s->wet[2];
                g_wet_clock_ms = (unsigned long long)SDL_GetTicks();
            } else {
                unsigned long long wet_now = (unsigned long long)SDL_GetTicks();
                if (g_wet_clock_ms != 0 && wet_now > g_wet_clock_ms) {
                    float wet_dt = (float)(wet_now - g_wet_clock_ms) * 0.001f;
                    if (wet_dt > 0.1f) wet_dt = 0.1f;
                    g_wet_clock += wet_dt * 0.48f; /* ~0.008 per 60fps frame, time-based */
                }
                g_wet_clock_ms = wet_now;
                g_wet[2] = g_wet_clock;
            }
            if (g_car_wet_pass) { g_wet3_saved = g_wet[3]; g_wet[3] = -1.0f - (g_car_speed_est > 100.0f ? 1.0f : g_car_speed_est / 100.0f); }
        } else {
            g_wet_null_count = 0;
            g_wet[0] = g_wet[1] = g_wet[2] = g_wet[3] = 0.0f;
            g_puddle[0] = g_puddle[1] = g_puddle[2] = g_puddle[3] = 0.0f;
            g_wmap[0] = g_wmap[1] = g_wmap[2] = g_wmap[3] = 0.0f;
            g_wmap2[0] = g_wmap2[1] = g_wmap2[2] = g_wmap2[3] = 0.0f;
            g_water_tex[0] = g_water_tex[1] = 0u;
            g_wet3_saved = 0.0f;
            g_wet_last_src = -999.0f;
            g_wet_clock_ms = 0;
        }
    } else {
        /* NULL sun shadow: keep wet latched briefly for race/mirror passes, but
           clear after repeated NULLs to avoid showroom/menu leak after wet race. */
        if (!g_car_wet_pass && g_mf_refl_mode != 1) {
            g_wet_null_count++;
            if (g_wet_null_count > 6) {
                g_wet[0] = g_wet[1] = g_wet[2] = g_wet[3] = 0.0f;
                g_puddle[0] = g_puddle[1] = g_puddle[2] = g_puddle[3] = 0.0f;
                g_wmap[0] = g_wmap[1] = g_wmap[2] = g_wmap[3] = 0.0f;
                g_wmap2[0] = g_wmap2[1] = g_wmap2[2] = g_wmap2[3] = 0.0f;
                g_water_tex[0] = g_water_tex[1] = 0u;
                g_wet3_saved = 0.0f;
                g_wet_last_src = -999.0f;
                g_wet_clock_ms = 0;
                g_mf_refl_ready = 0;
                g_mf_refl_mode = 0;
                g_mf_refl_tex = 0;
            }
        }
    }
}
static void gles_scene_light_set(const GfxSceneLight *l) { (void)l; }
void mf_scene_light(const GfxSceneLight *l) { if (l) g_mf_dl = *l; }
static int gles_car_cover_make(int k, int side) { (void)k;(void)side; return 0; /* no cover maps */ }
static void gles_car_cover_begin(int k, const float proj[16]) { (void)k;(void)proj; }
static void gles_car_cover_end(void) {}
static unsigned gles_car_cover_tex(int k) { (void)k; return 0; }
static void gles_rain_car(const GfxRainCar *car) { (void)car; }
static void gles_rain_part(unsigned tex, int first, int cls) { (void)tex;(void)first;(void)cls; }
static void gles_rain_part_cover(unsigned map, int uv, float ref) { (void)map;(void)uv;(void)ref; }
static void gles_rain_maps(const GfxRainMaps *m) { (void)m; }
static int gles_rain_able(void) { return 0; }
static void gles_rain_glass(const GfxRainGlass *g) { (void)g; }
static void gles_rain_glass_part(unsigned tex, int first, int flags, unsigned copy) { (void)tex;(void)first;(void)flags;(void)copy; }
static unsigned gles_rain_glass_copy(void) { return 0; }
static int gles_rain_glass_escaped(float *out, int cap) { (void)out;(void)cap; return 0; }
static GLuint g_scr_copy_tex = 0;
static int g_scr_copy_w = 0, g_scr_copy_h = 0;
static unsigned gles_screen_copy(void) {
    GLint vp[4];
    GLint prev_tex = 0;
    GLint fbo = 0;
    if (!g_inited) return 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
    glGetIntegerv(GL_VIEWPORT, vp);
    if (fbo != 0 || vp[2] < 800 || vp[3] < 600) {
        return (g_scr_copy_tex && g_scr_copy_w > 0 && g_scr_copy_h > 0) ? (unsigned)g_scr_copy_tex : 0;
    }
    if (vp[2] <= 0 || vp[3] <= 0) return 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);
    if (!g_scr_copy_tex) glGenTextures(1, &g_scr_copy_tex);
    glBindTexture(GL_TEXTURE_2D, g_scr_copy_tex);
    if (g_scr_copy_w != vp[2] || g_scr_copy_h != vp[3]) {
        glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, vp[0], vp[1], vp[2], vp[3], 0);
        /* A screen without alpha rejects an RGBA copy and leaves the texture black. */
        glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, vp[0], vp[1], vp[2], vp[3], 0);
        g_scr_copy_w = vp[2];
        g_scr_copy_h = vp[3];
    } else {
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, vp[0], vp[1], vp[2], vp[3]);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex);
    return (unsigned)g_scr_copy_tex;
}
static unsigned gles_target_copy(void) { return 0; }
static unsigned gles_screen_depth_copy(void) { return 0; }
static unsigned gles_target_depth_copy(void) { return 0; }
static void gles_world(int on, int x, int y, int w, int h) { (void)on;(void)x;(void)y;(void)w;(void)h; }
static void gles_post(const GfxPost *p) { (void)p; }
static void gles_prog_modelview(GfxProg *p, const float mv[16]) { (void)p; if (mv) mat_copy(g_mv, mv); }
static void gles_prog_reg(GfxProg *p, int pixel, int reg, const float *v, int regs) { (void)p;(void)pixel;(void)reg;(void)v;(void)regs; }
static void gles_prog_maps(const int *unit, const unsigned *tex, const float *bias, const uint8_t *addr, int n) {
    int i;
    (void)bias; (void)addr;
    g_maps_n = n > RS_COUNT ? RS_COUNT : n;
    for (i = 0; i < g_maps_n; i++) {
        g_maps_unit[i] = unit ? unit[i] : i;
        g_maps_tex[i] = tex ? tex[i] : 0;
    }
}
static void gles_prog_arrays(GfxProg *p, const GfxLayout *l) {
    (void)p;
    if (l) { g_prog_layout = *l; g_prog_layout_ok = 1; }
}
static unsigned gles_prog_default_map(int which) { (void)which; return 0; }
static void gles_prog_bones(GfxProg *p, const float *rows, int n) { (void)p;(void)rows;(void)n; }
static void gles_prog_unbind(int was_used) { (void)was_used; g_prog_active = 0; g_stub_active = 0; g_prog_cur = NULL; }
static void gles_prog_status(char *out, size_t cap) { if(out&&cap) snprintf(out,cap,"gles diagnostic backend"); }
static int gles_prog_cache_hits(void) { return 0; }
static void gles_prog_limits(char *out, size_t cap) { if(out&&cap) snprintf(out,cap,"gles diagnostic"); }
static GLuint g_dyn_vbo = 0;
static GLuint g_dyn_ibo = 0;
/* TASK034: one streaming buffer for the 2D path, orphaned once per frame and
   filled with glBufferSubData per draw (was: glBufferData realloc per draw). */
static size_t g_dyn_vbo_cap = 0;
static size_t g_dyn_vbo_used = 0;
static void ensure_dyn_vbo(void){ if(!g_dyn_vbo) glGenBuffers(1,&g_dyn_vbo); }
static void ensure_dyn_ibo(void){ if(!g_dyn_ibo) glGenBuffers(1,&g_dyn_ibo); }
static void dyn_vbo_frame_reset(void){
    if (!g_dyn_vbo) return;
    if (!g_dyn_vbo_cap) g_dyn_vbo_cap = 65536;
    glBindBuffer(GL_ARRAY_BUFFER, g_dyn_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)g_dyn_vbo_cap, NULL, GL_STREAM_DRAW);
    g_dyn_vbo_used = 0;
}

/* --- minimal buffer tracking (VBO/EBO) --- */
typedef struct { GLuint gl; GLsizeiptr bytes; int kind; const void *block; void *cpu; int used; } GBuf;
static GBuf *g_bufs=NULL; static unsigned g_nbuf=0,g_capbuf=0;
static unsigned g_bind_vbo=0, g_bind_ibo=0;

/* buffer id 0: the engine passes client-memory blocks; vertices and indices
   are different storage and must not share one slot (the index block was
   overwritten by the vertex block: indices read from vertex memory, SIGSEGV) */
static GBuf g_buf_zero[2]; /* [0] vertices, [1] indices */
static GBuf *gbuf_zero_of(int kind){ return &g_buf_zero[kind == GFX_INDICES ? 1 : 0]; }
static GBuf *gbuf_get(unsigned id){ if(id == 0) return &g_buf_zero[0]; if(id>g_nbuf) return NULL; return &g_bufs[id-1]; }
static GBuf *gbuf_slot(unsigned id){ if(id == 0) return &g_buf_zero[0]; return (id<=g_nbuf) ? &g_bufs[id-1] : NULL; }
static GBuf *gbuf_slot_k(unsigned id, int kind){ if(id == 0) return gbuf_zero_of(kind); return (id<=g_nbuf) ? &g_bufs[id-1] : NULL; }

static unsigned gles_buf_new(void){
    /* a slot is free only when never handed out: a buffer given by gfx_buf_new() but not yet filled (the track's run IBO) must stay reserved */
    for(unsigned i=0;i<g_nbuf;i++) if(!g_bufs[i].used){ g_bufs[i].used=1; return i+1; }
    if(g_nbuf>=g_capbuf){ unsigned nc=g_capbuf?g_capbuf*2:256; GBuf *nb=(GBuf*)realloc(g_bufs,nc*sizeof(GBuf)); if(!nb) return 0; memset(nb+g_capbuf,0,(nc-g_capbuf)*sizeof(GBuf)); g_bufs=nb; g_capbuf=nc; }
    g_nbuf++; memset(&g_bufs[g_nbuf-1],0,sizeof(GBuf)); g_bufs[g_nbuf-1].used=1; return g_nbuf;
}
static int gles_buf_data(unsigned id, int kind, size_t bytes, const void *data, int dynamic, const char *what){
    GBuf *b=gbuf_slot(id); (void)what;
    if(!b) return 0;
    b->kind = kind;
    b->block = NULL;
    if(bytes==0) bytes=4;
    /* actual GL store size: glBufferData reallocates to this upload's size */
    b->bytes = (GLsizeiptr)bytes;
    if(!b->gl) glGenBuffers(1,&b->gl);
    glBindBuffer(kind==GFX_INDICES?GL_ELEMENT_ARRAY_BUFFER:GL_ARRAY_BUFFER, b->gl);
    glBufferData(kind==GFX_INDICES?GL_ELEMENT_ARRAY_BUFFER:GL_ARRAY_BUFFER, (GLsizeiptr)bytes, data, dynamic?GL_DYNAMIC_DRAW:GL_STATIC_DRAW);
    { GLenum e = glGetError();
      if (e != GL_NO_ERROR) {
          /* no storage: every draw from it is INVALID_OPERATION (0x502) until memory comes back */
          GLuint gl = b->gl;
          MF_GL_LOGE("buffer alloc FAILED: %u bytes (err 0x%x) buf=%u", (unsigned)bytes, (unsigned)e, id);
          glDeleteBuffers(1, &gl);
          b->gl = 0; b->bytes = 0;
          return 0;
      } }
    g_buf_count++; g_buf_bytes += (unsigned long long)bytes;
    /* keep CPU copy for peek/debug minimalism (optional) */
    if(data){ void *n=realloc(b->cpu, bytes); if(n){ memcpy(n,data,bytes); b->cpu=n; } }
    else { free(b->cpu); b->cpu=NULL; }
    if(kind==GFX_INDICES) g_bind_ibo=id; else g_bind_vbo=id;
    return 1;
}
static void gles_buf_free(unsigned *buf){ if(!buf||!*buf) return; GBuf *b=gbuf_slot(*buf); if(b){ if(b->gl){ GLuint gl=b->gl; glDeleteBuffers(1,&gl);} free(b->cpu); memset(b,0,sizeof(*b)); }
    if(g_bind_vbo==*buf) g_bind_vbo=0; if(g_bind_ibo==*buf) g_bind_ibo=0; *buf=0; }
static const void *gles_buf_peek(int kind, unsigned buf){ GBuf *b=gbuf_slot(buf); (void)kind; return b?b->cpu:NULL; }
static const void *gles_buf_storage(unsigned buf){ GBuf *b=gbuf_slot(buf); if(!b) return NULL; if(b->block) return b->block; return b->cpu; }
static void *gles_block_new(size_t bytes){ void *p=calloc(1,bytes?bytes:1); return p; }
static void gles_block_free(void *block){
    /* no buffer may keep a pointer to freed memory: the driver reads it at the next draw (SIGSEGV) */
    unsigned i;
    if (g_buf_zero[0].block == block) g_buf_zero[0].block = NULL;
    if (g_buf_zero[1].block == block) g_buf_zero[1].block = NULL;
    for (i = 0; i < g_nbuf; i++) if (g_bufs[i].block == block) g_bufs[i].block = NULL;
    free(block);
}
static void gles_buf_block(int kind, unsigned buf, const void *block){
    /* engine contract (as the PC backends): buffer 0 means the buffer bound now */
    if (buf == 0) buf = (kind == GFX_INDICES) ? g_bind_ibo : g_bind_vbo;
    GBuf *b=gbuf_slot_k(buf, kind); if(!b) return;
    if (b->block != block) /* log only changes: per-call spam filled the log */
        MF_GL_LOGI("block set: buf=%u kind=%d ptr=%p", buf, kind, block);
    b->kind=kind; b->block=block; /* block is CPU memory owned elsewhere; drawn via client pointer */
    if(b->gl){ GLuint gl=b->gl; glDeleteBuffers(1,&gl); b->gl=0; }
    b->bytes=0; free(b->cpu); b->cpu=NULL;
}
static void gles_bind_vertices(unsigned buf){ g_bind_vbo=buf; }
static void gles_bind_indices(unsigned buf){ g_bind_ibo=buf; }

/* --- basic 3D path state (minimal) --- */
static GLuint g_prog3d=0; static GLint g3_a_pos=-1,g3_a_nrm=-1,g3_a_uv=-1,g3_a_col=-1,g3_u_mvp=-1,g3_u_mv=-1,g3_u_tex=-1,g3_u_use_tex=-1,g3_u_color=-1,g3_u_lightdir=-1,g3_u_lightcol=-1,g3_u_ambient=-1,g3_u_lighting=-1;

static int make_prog3d(void){
    const char *vs =
        "attribute vec3 a_pos;\nattribute vec3 a_nrm;\nattribute vec2 a_uv;\nattribute vec4 a_col;\n"
        "uniform mat4 u_mvp; uniform mat4 u_mv;\n"
        "varying vec2 v_uv; varying vec4 v_col; varying vec3 v_nrm; varying vec3 v_pos;\n"
        "void main(){ vec4 p=u_mv*vec4(a_pos,1.0); v_pos=p.xyz; v_nrm=mat3(u_mv[0].xyz,u_mv[1].xyz,u_mv[2].xyz)*a_nrm; v_uv=a_uv; v_col=a_col; gl_Position=u_mvp*vec4(a_pos,1.0); }\n";
    const char *fs =
        "#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\nvarying vec2 v_uv; varying vec4 v_col; varying vec3 v_nrm; varying vec3 v_pos;\n"
        "uniform sampler2D u_tex; uniform float u_use_tex; uniform vec4 u_color; uniform vec3 u_lightdir; uniform vec3 u_lightcol; uniform vec3 u_ambient; uniform float u_lighting; uniform int u_alpha_test_func; uniform float u_alpha_test_ref;\n"
        "void main(){ vec4 base = u_color * v_col; vec4 texc = mix(vec4(1.0), texture2D(u_tex,v_uv), u_use_tex); vec3 n = length(v_nrm) > 0.000001 ? normalize(v_nrm) : vec3(0.0,0.0,1.0); float ndl = 0.0; if(dot(u_lightdir,u_lightdir) > 0.000001) ndl = max(dot(n, normalize(-u_lightdir)), 0.0); vec3 lit = u_ambient + u_lightcol*ndl; vec3 rgb = base.rgb*texc.rgb*mix(vec3(1.0),lit,u_lighting); if(u_alpha_test_func >= 0){ float a = base.a * texc.a; if(u_alpha_test_func == 1) { /* GFX_LESS: pass if alpha < ref */ if(a >= u_alpha_test_ref) discard; } else if(u_alpha_test_func == 2) { /* GFX_EQUAL: discard if alpha != ref */ if(abs(a - u_alpha_test_ref) > 0.001) discard; } else if(u_alpha_test_func == 3) { /* GFX_LEQUAL: discard if alpha > ref */ if(a > u_alpha_test_ref) discard; } else if(u_alpha_test_func == 4) { /* GFX_GREATER: discard if alpha <= ref */ if(a <= u_alpha_test_ref) discard; } else if(u_alpha_test_func == 5) { /* GFX_NOTEQUAL: discard if alpha != ref */ if(abs(a - u_alpha_test_ref) <= 0.001) discard; } else if(u_alpha_test_func == 6) { /* GFX_GEQUAL: pass if alpha >= ref */ if(a < u_alpha_test_ref) discard; } } gl_FragColor=vec4(rgb, base.a*texc.a); }\n";
    GLuint v=compile_shader(GL_VERTEX_SHADER,vs,"?"), f=compile_shader(GL_FRAGMENT_SHADER,fs,"?"); GLint ok=0;
    if(!v||!f){ if(v)glDeleteShader(v); if(f)glDeleteShader(f); return 0; }
    g_prog3d=glCreateProgram(); glAttachShader(g_prog3d,v); glAttachShader(g_prog3d,f);
    glBindAttribLocation(g_prog3d,0,"a_pos"); glBindAttribLocation(g_prog3d,1,"a_nrm"); glBindAttribLocation(g_prog3d,2,"a_uv"); glBindAttribLocation(g_prog3d,3,"a_col");
    glLinkProgram(g_prog3d); glDeleteShader(v); glDeleteShader(f); glGetProgramiv(g_prog3d,GL_LINK_STATUS,&ok);
    if(!ok){ char log[512]; GLsizei n=0; glGetProgramInfoLog(g_prog3d,sizeof(log),&n,log); MF_GL_LOGE("prog3d link failed: %s",log); g_shader_errors++; glDeleteProgram(g_prog3d); g_prog3d=0; return 0; }
    g3_a_pos=glGetAttribLocation(g_prog3d,"a_pos"); g3_a_nrm=glGetAttribLocation(g_prog3d,"a_nrm"); g3_a_uv=glGetAttribLocation(g_prog3d,"a_uv"); g3_a_col=glGetAttribLocation(g_prog3d,"a_col");
    g3_u_mvp=glGetUniformLocation(g_prog3d,"u_mvp"); g3_u_mv=glGetUniformLocation(g_prog3d,"u_mv"); g3_u_tex=glGetUniformLocation(g_prog3d,"u_tex"); g3_u_use_tex=glGetUniformLocation(g_prog3d,"u_use_tex"); g3_u_color=glGetUniformLocation(g_prog3d,"u_color");
    g3_u_lightdir=glGetUniformLocation(g_prog3d,"u_lightdir"); g3_u_lightcol=glGetUniformLocation(g_prog3d,"u_lightcol"); g3_u_ambient=glGetUniformLocation(g_prog3d,"u_ambient"); g3_u_lighting=glGetUniformLocation(g_prog3d,"u_lighting");
    return 1;
}

static void apply_basic_uniforms(void){
    float mvp[16];
    float amb[3];
    float dif[3];
    int c;
    memcpy(mvp,g_proj,sizeof(mvp));
    /* mvp = proj * mv */
    {
        float r[16]; memset(r,0,sizeof(r));
        for(int c=0;c<4;c++) for(int rr=0;rr<4;rr++) for(int k=0;k<4;k++) r[c*4+rr]+=g_proj[k*4+rr]*g_mv[c*4+k];
        memcpy(mvp,r,sizeof(r));
    }
    for (c = 0; c < 3; c++) {
        amb[c] = g_basic_ambient[c];
        dif[c] = g_basic_lightcol[c];
    }
    if (dif[0] + dif[1] + dif[2] < 0.01f) {
        for (c = 0; c < 3; c++) dif[c] = 0.85f;
    }
    if (g_target_mirror || (amb[0] + amb[1] + amb[2] < 0.05f)) {
        for (c = 0; c < 3; c++) {
            if (amb[c] < 0.35f) amb[c] = 0.35f;
        }
    }
    glUseProgram(g_prog3d);
    glUniformMatrix4fv(g3_u_mvp,1,GL_FALSE,mvp);
    glUniformMatrix4fv(g3_u_mv,1,GL_FALSE,g_mv);
    glUniform4fv(g3_u_color,1,g_basic_color);
    glUniform3fv(g3_u_lightdir,1,g_basic_lightdir);
    glUniform3fv(g3_u_lightcol,1,dif);
    glUniform3fv(g3_u_ambient,1,amb);
    { float l2 = g_basic_lightdir[0]*g_basic_lightdir[0]+g_basic_lightdir[1]*g_basic_lightdir[1]+g_basic_lightdir[2]*g_basic_lightdir[2];
      glUniform1f(g3_u_lighting, (g_basic_lighting && l2 > 1e-6f)?1.0f:0.0f); }
    if (g3_u_atfunc >= 0)
        glUniform1i(g3_u_atfunc, g_at_func);
    if (g3_u_atref >= 0)
        glUniform1f(g3_u_atref, g_at_ref);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, (g_basic_tex_on && g_basic_tex)?(GLuint)g_basic_tex:g_tex_white);
    if (g_basic_tex_on && g_basic_tex) {
        int tw = 0, th = 0;
        if (tex_dims_get((GLuint)g_basic_tex, &tw, &th) && tw >= 512 && th >= 32 && tw >= th * 8) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        }
    }
    glUniform1i(g3_u_tex,0);
    glUniform1f(g3_u_use_tex, (g_basic_tex_on && g_basic_tex)?1.0f:0.0f);
}

static void bind_basic_arrays_for_draw(int vertex_count){
    /* Returns; caller ensures shader active. */
    const uint8_t *base = NULL;
    GBuf *vbc = gbuf_slot_k(g_bind_vbo, GFX_VERTICES);
    if (g_client_mode) {
        /* client arrays: xyz tightly packed float3, uv tightly packed float2 */
        glBindBuffer(GL_ARRAY_BUFFER,0);
        glVertexAttribPointer((GLuint)g3_a_pos,3,GL_FLOAT,GL_FALSE,0,g_client_xyz);
        glEnableVertexAttribArray((GLuint)g3_a_pos);
        if(g3_a_uv>=0){ if(g_client_uv){ glVertexAttribPointer((GLuint)g3_a_uv,2,GL_FLOAT,GL_FALSE,0,g_client_uv); glEnableVertexAttribArray((GLuint)g3_a_uv);} else { glDisableVertexAttribArray((GLuint)g3_a_uv); glVertexAttrib2f((GLuint)g3_a_uv,0,0);} }
        if(g3_a_nrm>=0){ glDisableVertexAttribArray((GLuint)g3_a_nrm); glVertexAttrib3f((GLuint)g3_a_nrm,0,0,1); }
        if(g3_a_col>=0){ glDisableVertexAttribArray((GLuint)g3_a_col); glVertexAttrib4f((GLuint)g3_a_col,1,1,1,1); }
        (void)vertex_count;
        return;
    }
    if(vbc && vbc->gl){ glBindBuffer(GL_ARRAY_BUFFER, vbc->gl); base = (const uint8_t*)0; }
    else if(vbc && vbc->block){ glBindBuffer(GL_ARRAY_BUFFER,0); base = (const uint8_t*)vbc->block; }
    else { glBindBuffer(GL_ARRAY_BUFFER,0); base = NULL; }
    if(!base && !(vbc && vbc->gl)) {
        /* no vertex data */
        glDisableVertexAttribArray((GLuint)g3_a_pos);
        return;
    }
    glVertexAttribPointer((GLuint)g3_a_pos, g_basic_pos_dims, GL_FLOAT, GL_FALSE, g_basic_stride, base + g_basic_pos_off);
    glEnableVertexAttribArray((GLuint)g3_a_pos);
    if(g_basic_uv && g3_a_uv>=0){ glVertexAttribPointer((GLuint)g3_a_uv,2,GL_FLOAT,GL_FALSE,g_basic_stride, base + g_basic_uv_off); glEnableVertexAttribArray((GLuint)g3_a_uv); }
    else if(g3_a_uv>=0){ glDisableVertexAttribArray((GLuint)g3_a_uv); glVertexAttrib2f((GLuint)g3_a_uv,0,0); }
    if(g_basic_nrm && g3_a_nrm>=0){ glVertexAttribPointer((GLuint)g3_a_nrm,3,GL_FLOAT,GL_FALSE,g_basic_stride, base + g_basic_nrm_off); glEnableVertexAttribArray((GLuint)g3_a_nrm); }
    else if(g3_a_nrm>=0){ glDisableVertexAttribArray((GLuint)g3_a_nrm); glVertexAttrib3f((GLuint)g3_a_nrm,0,1,0); }
    if(g3_a_col>=0){ glDisableVertexAttribArray((GLuint)g3_a_col); glVertexAttrib4f((GLuint)g3_a_col,1,1,1,1); }
    (void)vertex_count;
}

/* TASK034: attribute pointers from the program path's GfxLayout.
   present bits: 0 pos, 1 nrm, 2 col, 3..6 uv0..3, 7 tangent, 8 binormal. */
static void bind_prog_arrays(void) {
    GBuf *vb = gbuf_slot_k(g_bind_vbo, GFX_VERTICES);
    const uint8_t *base = NULL;
    int st = g_prog_layout.stride;
    if (!g_prog_layout_ok) return;
    if (vb && vb->gl) glBindBuffer(GL_ARRAY_BUFFER, vb->gl);
    else {
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        if (vb) base = (const uint8_t*)(vb->block ? vb->block : vb->cpu);
    }
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, st, base + g_prog_layout.off[0]);
    glEnableVertexAttribArray(0);
    if (g_prog_layout.present & 2u) {
        if (g_prog_layout.packed) glVertexAttribPointer(1, 3, GL_BYTE, GL_TRUE, st, base + g_prog_layout.off[1]);
        else glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, st, base + g_prog_layout.off[1]);
        glEnableVertexAttribArray(1);
    } else { glDisableVertexAttribArray(1); glVertexAttrib3f(1, 0, 0, 1); }
    if (g_prog_layout.present & 4u) {
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, st, base + g_prog_layout.off[2]);
        glEnableVertexAttribArray(2);
    } else { glDisableVertexAttribArray(2); glVertexAttrib4f(2, 1, 1, 1, 1); }
    { int k; for (k = 0; k < 4; k++) {
        if (g_prog_layout.present & (8u << k)) {
            glVertexAttribPointer(3 + k, 2, GL_FLOAT, GL_FALSE, st, base + g_prog_layout.off[3 + k]);
            glEnableVertexAttribArray(3 + k);
        } else { glDisableVertexAttribArray(3 + k); glVertexAttrib2f(3 + k, 0, 0); }
    } }
    if (g_prog_layout.present & (1u << 7)) {
        if (g_prog_layout.packed) glVertexAttribPointer(7, 3, GL_BYTE, GL_TRUE, st, base + g_prog_layout.off[7]);
        else glVertexAttribPointer(7, 3, GL_FLOAT, GL_FALSE, st, base + g_prog_layout.off[7]);
        glEnableVertexAttribArray(7);
    } else glDisableVertexAttribArray(7);
    if (g_prog_layout.present & (1u << 8)) {
        if (g_prog_layout.packed) glVertexAttribPointer(8, 3, GL_BYTE, GL_TRUE, st, base + g_prog_layout.off[8]);
        else glVertexAttribPointer(8, 3, GL_FLOAT, GL_FALSE, st, base + g_prog_layout.off[8]);
        glEnableVertexAttribArray(8);
    } else glDisableVertexAttribArray(8);
}

/* The full state of the first failing draw (the 0x502 that makes surfaces vanish). */
static void draw_error_dump(const char *where, GLenum err, int count) {
    static int dumped;
    int mi, ui;
    if (dumped) return;
    dumped = 1;
    MF_GL_LOGE("first failing draw %s (err 0x%x): prog=%u cube_unit=%d count=%d stride=%d present=0x%x packed=%d",
               where, (unsigned)err, g_prog_cur ? (unsigned)g_prog_cur->prog : 0u,
               g_prog_cur ? g_prog_cur->cube_unit : -1,
               count, g_prog_layout.stride, g_prog_layout.present, g_prog_layout.packed);
    { GBuf *ib = gbuf_slot_k(g_bind_ibo, GFX_INDICES); GBuf *vb = gbuf_slot_k(g_bind_vbo, GFX_VERTICES);
      MF_GL_LOGE("  ibo bytes=%d (draw needs %d) vbo bytes=%d gl=%u",
                 ib ? (int)ib->bytes : -1, count * 2, vb ? (int)vb->bytes : -1, vb ? (unsigned)vb->gl : 0u); }
    for (mi = 0; mi < g_maps_n; mi++) {
        GLint ws = 0, wt = 0, w = 0, h = 0;
        int target = (g_prog_cur && g_maps_unit[mi] == g_prog_cur->cube_unit) ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D;
        glBindTexture((GLenum)target, (GLuint)g_maps_tex[mi]);
        glGetTexParameteriv((GLenum)target, GL_TEXTURE_WRAP_S, &ws);
        glGetTexParameteriv((GLenum)target, GL_TEXTURE_WRAP_T, &wt);
        tex_dims_get((GLuint)g_maps_tex[mi], &w, &h);
        MF_GL_LOGE("  map %d: unit=%d tex=%u target=%s size=%dx%d wrapS=0x%x wrapT=0x%x",
                   mi, g_maps_unit[mi], g_maps_tex[mi], target == GL_TEXTURE_CUBE_MAP ? "cube" : "2d",
                   w, h, (unsigned)ws, (unsigned)wt);
    }
    for (ui = 0; ui < RS_COUNT; ui++)
        if (g_prog_cur && g_prog_cur->uMap[ui] >= 0)
            MF_GL_LOGE("  declared sampler uMap%d (loc %d)%s", ui, (int)g_prog_cur->uMap[ui], ui == g_prog_cur->cube_unit ? " CUBE" : "");
}

/* Redraw a rejected material draw with the simple textured program, so the
   surface shows instead of disappearing. */
static void fallback_draw(int first, int count, int is_index_vbo, const uint16_t *idx) {
    GBuf *vb = gbuf_slot_k(g_bind_vbo, GFX_VERTICES);
    const uint8_t *base = NULL;
    int st = g_prog_layout.stride;
    if (!g_prog3d) return;
    g_basic_tex = g_maps_n > 0 ? g_maps_tex[0] : 0;
    g_basic_tex_on = g_basic_tex ? 1 : 0;
    g_basic_color[0] = g_basic_color[1] = g_basic_color[2] = g_basic_color[3] = 1.0f;
    apply_basic_uniforms();
    if (vb && vb->gl) glBindBuffer(GL_ARRAY_BUFFER, vb->gl);
    else { glBindBuffer(GL_ARRAY_BUFFER, 0); if (vb) base = (const uint8_t*)(vb->block ? vb->block : vb->cpu); }
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, st, base + g_prog_layout.off[0]);
    glEnableVertexAttribArray(0);
    if (g_prog_layout.present & 2u) { glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, st, base + g_prog_layout.off[1]); glEnableVertexAttribArray(1); }
    if (g_prog_layout.present & 8u) { glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, st, base + g_prog_layout.off[3]); glEnableVertexAttribArray(2); }
    if (g_prog_layout.present & 4u) { glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, st, base + g_prog_layout.off[2]); glEnableVertexAttribArray(3); }
    glDisableVertexAttribArray(4); glDisableVertexAttribArray(5); glDisableVertexAttribArray(6);
    glDisableVertexAttribArray(7); glDisableVertexAttribArray(8);
    if (is_index_vbo) {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gbuf_slot_k(g_bind_ibo, GFX_INDICES)->gl);
        glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, (const void*)(size_t)(first * (int)sizeof(uint16_t)));
    } else {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, idx + first);
    }
}


/* A track mod's own HLSL shader has no GLES program here (gles_prog_make_mod gives the stub).  Its draws used to fall to the basic
   path with stale array pointers and no vertex colour, which draws black.  Draw them with the basic textured program instead, through
   the vertex layout and maps the engine set for the stub: stage 0's map, white vertex colour when the layout has none, a cut at
   alpha 0.5 for cutouts (fences, trees). */
static unsigned stub_pick_tex(void) {
    int i;
    for (i = 0; i < g_maps_n; i++) if (g_maps_unit[i] == 0) return g_maps_tex[i];
    return g_maps_n > 0 ? g_maps_tex[0] : 0;
}
static void stub_draw(int first, int count, const uint16_t *idx) {
    GBuf *vb = gbuf_slot_k(g_bind_vbo, GFX_VERTICES);
    GBuf *ib = gbuf_slot_k(g_bind_ibo, GFX_INDICES);
    const uint8_t *base = NULL;
    int st = g_prog_layout.stride, sf = g_at_func;
    float sr = g_at_ref;
    int sl = g_basic_lighting;
    float save_amb[4], save_dif[4];
    unsigned t = stub_pick_tex();
    if (!g_prog3d || !vb || count <= 0) return;
    memcpy(save_amb, g_basic_ambient, sizeof(save_amb));
    memcpy(save_dif, g_basic_lightcol, sizeof(save_dif));

    g_basic_tex = t; g_basic_tex_on = t ? 1 : 0;
    g_basic_color[0] = g_basic_color[1] = g_basic_color[2] = g_basic_color[3] = 1.0f;
    if (g_mat.ref > 0.001f) { g_at_func = 4; g_at_ref = g_mat.ref; }
    else { g_at_func = 7; g_at_ref = 0.0f; }

    /* If the material is unlit (skybox, glowing signs, emissive) or has no normals, draw fullbright unlit */
    int unlit_mat = !(g_prog_layout.present & 2u) ||
                    (g_mat.dif[0] + g_mat.dif[1] + g_mat.dif[2] < 0.01f &&
                     g_mat.amb[0] + g_mat.amb[1] + g_mat.amb[2] > 0.5f);
    if (unlit_mat) {
        g_basic_lighting = 0;
    } else {
        g_basic_lighting = 1;
        /* Ensure minimum ambient floor so signs/walls facing away from the sun never turn pure black */
        for (int c = 0; c < 3; c++) {
            float a = g_mat.amb[c] > 0.35f ? g_mat.amb[c] : 0.35f;
            g_basic_ambient[c] = a;
            g_basic_lightcol[c] = g_mat.dif[c] > 0.01f ? g_mat.dif[c] : save_dif[c];
        }
    }

    apply_basic_uniforms();
    if (vb->gl) glBindBuffer(GL_ARRAY_BUFFER, vb->gl);
    else { glBindBuffer(GL_ARRAY_BUFFER, 0); base = (const uint8_t*)(vb->block ? vb->block : vb->cpu); }
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, st, base + g_prog_layout.off[0]);
    glEnableVertexAttribArray(0);
    if (g_prog_layout.present & 2u) {
        if (g_prog_layout.packed) glVertexAttribPointer(1, 3, GL_BYTE, GL_TRUE, st, base + g_prog_layout.off[1]);
        else glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, st, base + g_prog_layout.off[1]);
        glEnableVertexAttribArray(1);
    } else { glDisableVertexAttribArray(1); glVertexAttrib3f(1, 0.0f, 1.0f, 0.0f); }
    if (g_prog_layout.present & 8u) {
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, st, base + g_prog_layout.off[3]);
        glEnableVertexAttribArray(2);
    } else { glDisableVertexAttribArray(2); glVertexAttrib2f(2, 0.0f, 0.0f); }
    glDisableVertexAttribArray(3);
    glVertexAttrib4f(3, 1.0f, 1.0f, 1.0f, 1.0f);
    glDisableVertexAttribArray(4); glDisableVertexAttribArray(5); glDisableVertexAttribArray(6);
    glDisableVertexAttribArray(7); glDisableVertexAttribArray(8);

    /* If depth write was disabled by the engine (e.g. mod SKYBOXI), keep it disabled */
    glDepthMask(g_depth_write_state);

    if (idx) {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, idx + first);
    } else if (ib && ib->gl) {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib->gl);
        glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, (const void*)(size_t)(first * (int)sizeof(uint16_t)));
    }
    g_at_func = sf; g_at_ref = sr; g_basic_lighting = sl;
    memcpy(g_basic_ambient, save_amb, sizeof(save_amb));
    memcpy(g_basic_lightcol, save_dif, sizeof(save_dif));
}
static void stub_indexed(int first, int count) {
    GBuf *ib = gbuf_slot_k(g_bind_ibo, GFX_INDICES);
    if (!ib) return;
    if (ib->gl && ib->bytes > 0) {
        long avail = (long)(ib->bytes / 2);
        if (first < 0) first = 0;
        if ((long)first >= avail) return;
        if ((long)first + (long)count > avail) count = (int)(avail - first);
        stub_draw(first, count, NULL);
    } else if (ib->block || ib->cpu) {
        stub_draw(first, count, (const uint16_t*)(ib->block ? ib->block : ib->cpu));
    }
}

static int no_vertex_data(void) {
    GBuf *vb = gbuf_slot_k(g_bind_vbo, GFX_VERTICES);
    if (vb && (vb->gl || vb->block || vb->cpu)) return 0;
    { static int logged; if (logged < 3) { logged++; MF_GL_LOGE("draw skipped: vertex buffer %u has no storage", g_bind_vbo); } }
    return 1;
}

static void gles_draw_indexed(int first, int count) {
    if(!g_inited || count<=0) return;
    if(!g_prog3d) { if(!make_prog3d()) return; }
    if(no_vertex_data()) return;
    if (g_stub_active && g_prog_layout_ok && !(g_prog_cur && g_prog_cur->is_sky)) { stub_indexed(first, count); g_drawi_count++; g_frame_drawi++; return; }
    if ((g_prog_active && g_prog_layout_ok && g_prog_cur) || (g_prog_cur && g_prog_cur->is_sky && g_prog_cur->prog)) {
        int sky = g_prog_cur->is_sky;
        GfxLayout mf_keep = g_prog_layout;
        int mf_had = g_prog_layout_ok;
        /* The sky writes no depth; it keeps the test so a late sky batch cannot cover the world. */
        if (sky) {
            if (!g_prog_layout_ok) {
                g_prog_layout.stride = 32;
                g_prog_layout.off[0] = 0;
                g_prog_layout.present = 1;
                g_prog_layout.packed = 0;
                g_prog_layout_ok = 1;
            }
            /* sky shader only needs position; avoid bad normal/uv attrib bindings */
            g_prog_layout.present = 1;
            g_prog_layout.packed = 0;
            if (g_prog_layout.stride < 12) g_prog_layout.stride = 32;
        }
        if (sky) glDepthMask(GL_FALSE);
        if (sky && mf_had && g_prog_cur->uSkyCamR < 0) g_prog_layout = mf_keep;
        prog_set_uniforms(g_prog_cur);
        gl_check("after_uniforms");
        bind_prog_arrays();
        gl_check("after_arrays");
        if (sky && g_prog_cur->uSkyCamR >= 0) {
            /* Dynamic sky: the ray comes from gl_FragCoord, so the dome mesh is not needed.
               Draw one triangle that covers the whole viewport. */
            static const float tri[9] = { -1,-1,0,  3,-1,0,  -1,3,0 };
            float id[16];
            GLboolean depth = glIsEnabled(GL_DEPTH_TEST);
            mat_identity(id);
            glUniformMatrix4fv(g_prog_cur->uMVP, 1, GL_FALSE, id);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, tri);
            glEnableVertexAttribArray(0);
            glDisable(GL_DEPTH_TEST);
            glDepthMask(GL_FALSE);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            if (depth) glEnable(GL_DEPTH_TEST);
            glDepthMask(g_depth_write_state);
            g_sky_draws++;
            return;
        }
        if (sky) {
            g_sky_draws++;
            glDepthMask(g_depth_write_state);
            if (g_sky_draws <= 10) {
                GBuf *vb = gbuf_slot_k(g_bind_vbo, GFX_VERTICES);
                GBuf *ib = gbuf_slot_k(g_bind_ibo, GFX_INDICES);
                float mvp[16];
                mat_mul(mvp, g_proj, g_mv);
                MF_GL_LOGE("sky draw %u: count=%d first=%d stride=%d present=0x%x packed=%d off0=%u off1=%u off2=%u off3=%u vbo=%u ibo=%u vbgl=%d ibgl=%d vbbytes=%d ibbytes=%d mvpT=(%.2f,%.2f,%.2f,%.2f)",
                           g_sky_draws, count, first, g_prog_layout.stride, g_prog_layout.present, g_prog_layout.packed,
                           (unsigned)g_prog_layout.off[0], (unsigned)g_prog_layout.off[1], (unsigned)g_prog_layout.off[2], (unsigned)g_prog_layout.off[3],
                           g_bind_vbo, g_bind_ibo,
                           (vb && vb->gl) ? 1 : 0, (ib && ib->gl) ? 1 : 0,
                           vb ? (int)vb->bytes : -1, ib ? (int)ib->bytes : -1,
                           mvp[12], mvp[13], mvp[14], mvp[15]);
            }
        }
        if (g_prog_draws < 20) {
            float mvp[16];
            g_prog_draws++;
            mat_mul(mvp, g_proj, g_mv);
            MF_GL_LOGI("prog draw %u: count=%d stride=%d present=0x%x packed=%d vbo=%s ibo=%s mvp0=%.2f,%.2f,%.2f,%.2f mvp3=%.2f,%.2f,%.2f,%.2f",
                       g_prog_draws, count, g_prog_layout.stride, g_prog_layout.present, g_prog_layout.packed,
                       (gbuf_slot(g_bind_vbo) && gbuf_slot(g_bind_vbo)->gl) ? "gl" : "client",
                       (gbuf_slot(g_bind_ibo) && gbuf_slot(g_bind_ibo)->gl) ? "gl" : "client",
                       mvp[0], mvp[1], mvp[2], mvp[3], mvp[12], mvp[13], mvp[14], mvp[15]);
        }
    } else {
        if (g_prog_cur && g_prog_cur->is_sky) {
            static int logged;
            if (logged < 10) { logged++; MF_GL_LOGI("sky draw fell to basic path: active=%d layout_ok=%d stub=%d cur=%p prog=%u", g_prog_active, g_prog_layout_ok, g_stub_active, (void*)g_prog_cur, g_prog_cur ? (unsigned)g_prog_cur->prog : 0u); }
        }
        apply_basic_uniforms();
        bind_basic_arrays_for_draw(0);
    }
    GBuf *ib = gbuf_slot_k(g_bind_ibo, GFX_INDICES);
    if (ib && ib->gl && ib->bytes > 0) {
        /* never read past the index buffer: GLES2 rejects such a draw (0x502).  Clamp; log what we trimmed. */
        long avail = (long)(ib->bytes / 2);
        if (first < 0) first = 0;
        if ((long)first >= avail) return;
        if ((long)first + (long)count > avail) {
            static int logged;
            if (logged < 20) { logged++; MF_GL_LOGE("index overrun trimmed: first=%d count->%d avail=%ld ibo=%u (was %d)", first, (int)(avail - first), avail, g_bind_ibo, count); }
            count = (int)(avail - first);
        }
    }
    { GBuf *vbb = gbuf_slot_k(g_bind_vbo, GFX_VERTICES);
      snprintf(g_last_op, sizeof(g_last_op), "draw prog=%u count=%d stride=%d ibo=%s idx=%p vb=%s vptr=%p off0=%u",
             g_prog_cur ? (unsigned)g_prog_cur->prog : 0u, count, g_prog_layout.stride,
             (ib && ib->gl) ? "gl" : "client", ib ? (ib->gl ? (void*)0 : ib->block) : (void*)0,
             (vbb && vbb->gl) ? "gl" : "client", vbb ? (vbb->gl ? (void*)0 : (vbb->block ? vbb->block : vbb->cpu)) : (void*)0,
             (unsigned)g_prog_layout.off[0]); }
    if(ib && ib->gl){
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib->gl);
        glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, (const void*)(size_t)(first * (int)sizeof(uint16_t)));
        { GLenum err = glGetError();
          if (err != GL_NO_ERROR) {
              draw_error_dump("vbo", err, count);
              fallback_draw(first, count, 1, NULL);
              MF_GL_LOGE("fallback draw done: err after 0x%x", (unsigned)glGetError());
              /* bisect: retry with no texture and only the position attribute */
              {
                  static int retries;
                  if (retries < 5) {
                      GLenum e2;
                      retries++;
                      glDisableVertexAttribArray(1);
                      glDisableVertexAttribArray(2);
                      glDisableVertexAttribArray(3);
                      glBindTexture(GL_TEXTURE_2D, 0);
                      {
                          GLint prev_fb = 0, prev_vp[4] = {0,0,0,0};
                          glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fb);
                          glGetIntegerv(GL_VIEWPORT, prev_vp);
                          diag_fbo();
                          glBindFramebuffer(GL_FRAMEBUFFER, g_diag_fbo);
                          glViewport(0, 0, 16, 16);
                          glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, (const void*)(size_t)(first * (int)sizeof(uint16_t)));
                          e2 = glGetError();
                          MF_GL_LOGE("retry draw %d: full err 0x%x (fbo %d), stripped+diagfbo err 0x%x", retries, (unsigned)err, (int)prev_fb, (unsigned)e2);
                          glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev_fb);
                          glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
                      }
                  }
              }
          } }
    } else if(ib && ib->block){
        const uint16_t *idx = (const uint16_t*)ib->block;
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, idx + first);
        { GLenum err = glGetError(); if (err != GL_NO_ERROR) { draw_error_dump("client", err, count); fallback_draw(first, count, 0, idx); } }
    } else {
        /* no index buffer */
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0);
    }
    g_drawi_count++; g_frame_drawi++;
}
static void gles_draw_indexed_client(const uint16_t *idx, int count) {
    if(!g_inited || !idx || count<=0) return;
    if(!g_prog3d) { if(!make_prog3d()) return; }
    if(no_vertex_data()) return;
    if (g_stub_active && g_prog_layout_ok && !(g_prog_cur && g_prog_cur->is_sky)) { stub_draw(0, count, idx); g_drawi_count++; g_frame_drawi++; return; }
    if ((g_prog_active && g_prog_layout_ok && g_prog_cur) || (g_prog_cur && g_prog_cur->is_sky && g_prog_cur->prog)) {
        int sky = g_prog_cur->is_sky;
        GfxLayout mf_keep = g_prog_layout;
        int mf_had = g_prog_layout_ok;
        if (sky) {
            if (!g_prog_layout_ok) {
                g_prog_layout.stride = 32;
                g_prog_layout.off[0] = 0;
                g_prog_layout.present = 1;
                g_prog_layout.packed = 0;
                g_prog_layout_ok = 1;
            }
            /* sky shader only needs position; avoid bad normal/uv attrib bindings */
            g_prog_layout.present = 1;
            g_prog_layout.packed = 0;
            if (g_prog_layout.stride < 12) g_prog_layout.stride = 32;
        }
        if (sky) glDepthMask(GL_FALSE);
        if (sky && mf_had && g_prog_cur->uSkyCamR < 0) g_prog_layout = mf_keep;
        prog_set_uniforms(g_prog_cur);
        bind_prog_arrays();
        if (sky) {
            g_sky_draws++;
            glDepthMask(g_depth_write_state);
            if (g_sky_draws <= 10) {
                GBuf *vb = gbuf_slot_k(g_bind_vbo, GFX_VERTICES);
                MF_GL_LOGE("sky draw(client) %u: count=%d stride=%d present=0x%x packed=%d off0=%u vb=%u vbgl=%d vbbytes=%d",
                           g_sky_draws, count, g_prog_layout.stride, g_prog_layout.present, g_prog_layout.packed,
                           (unsigned)g_prog_layout.off[0], g_bind_vbo, (vb && vb->gl) ? 1 : 0, vb ? (int)vb->bytes : -1);
            }
        }
    } else {
        if (g_prog_cur && g_prog_cur->is_sky) {
            static int logged;
            if (logged < 10) { logged++; MF_GL_LOGI("sky draw fell to basic path: active=%d layout_ok=%d stub=%d cur=%p prog=%u", g_prog_active, g_prog_layout_ok, g_stub_active, (void*)g_prog_cur, g_prog_cur ? (unsigned)g_prog_cur->prog : 0u); }
        }
        apply_basic_uniforms();
        bind_basic_arrays_for_draw(0);
    }
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    snprintf(g_last_op, sizeof(g_last_op), "drawc prog=%u count=%d stride=%d", g_prog_cur ? (unsigned)g_prog_cur->prog : 0u, count, g_prog_layout.stride);
    glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, idx);
    gl_check("draw_indexed_client2");
    if (g_prog_draws < 20) {
        float mvp[16];
        g_prog_draws++;
        mat_mul(mvp, g_proj, g_mv);
        MF_GL_LOGI("prog drawc %u: count=%d stride=%d present=0x%x packed=%d vbo=%s mvp0=%.2f,%.2f,%.2f,%.2f mvp3=%.2f,%.2f,%.2f,%.2f",
                   g_prog_draws, count, g_prog_layout.stride, g_prog_layout.present, g_prog_layout.packed,
                   (gbuf_slot(g_bind_vbo) && gbuf_slot(g_bind_vbo)->gl) ? "gl" : "client",
                   mvp[0], mvp[1], mvp[2], mvp[3], mvp[12], mvp[13], mvp[14], mvp[15]);
        log_gl("prog drawc");
    }
    g_drawi_count++; g_frame_drawi++;
}
static void gles_draw_2d(unsigned tex, const Gfx2DVert *v, int count) {
    /* Gfx2DVert: float x,y,u,v; uint32_t c (RGBA8). Draw as triangles. */
    size_t bytes, voff;
    if(!g_inited || !v || count<=0) return;
    if(!g_prog2d) { if(!make_prog2d()) return; }
    ensure_white_tex(); ensure_dyn_vbo();
    glUseProgram(g_prog2d);
    glUniformMatrix4fv(g2_u_mvp,1,GL_FALSE,g_proj);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex ? (GLuint)tex : g_tex_white);
    glUniform1i(g2_u_tex,0);
    glUniform1f(g2_u_use_tex, 1.0f);
    bytes = sizeof(Gfx2DVert) * (size_t)count;
    glBindBuffer(GL_ARRAY_BUFFER, g_dyn_vbo);
    if (g_dyn_vbo_used + bytes > g_dyn_vbo_cap) {
        size_t ncap = g_dyn_vbo_cap ? g_dyn_vbo_cap : 65536;
        while (ncap < g_dyn_vbo_used + bytes) ncap *= 2;
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)ncap, NULL, GL_STREAM_DRAW);
        g_dyn_vbo_cap = ncap;
        g_dyn_vbo_used = 0;
    }
    glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)g_dyn_vbo_used, (GLsizeiptr)bytes, v);
    voff = g_dyn_vbo_used;
    g_dyn_vbo_used += bytes;
    glEnableVertexAttribArray((GLuint)g2_a_pos);
    glEnableVertexAttribArray((GLuint)g2_a_uv);
    glEnableVertexAttribArray((GLuint)g2_a_col);
    glVertexAttribPointer((GLuint)g2_a_pos,2,GL_FLOAT,GL_FALSE,sizeof(Gfx2DVert),(void*)voff);
    glVertexAttribPointer((GLuint)g2_a_uv,2,GL_FLOAT,GL_FALSE,sizeof(Gfx2DVert),(void*)(voff+2*sizeof(float)));
    glVertexAttribPointer((GLuint)g2_a_col,4,GL_UNSIGNED_BYTE,GL_TRUE,sizeof(Gfx2DVert),(void*)(voff+4*sizeof(float)));
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    if (g_blend_on) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    } else {
        glDisable(GL_BLEND);
    }
    /* TASK035: 2D must not write depth: the menu's quads at z=0 filled the depth buffer with
       0.5 before the 3D car/track drew, making every 3D fragment fail the depth test. */
    glDepthMask(GL_FALSE);
    glDrawArrays(GL_TRIANGLES,0,count);
    gl_check("draw2d");
    glDepthMask(GL_TRUE);
    glDisableVertexAttribArray((GLuint)g2_a_pos);
    glDisableVertexAttribArray((GLuint)g2_a_uv);
    glDisableVertexAttribArray((GLuint)g2_a_col);
    glBindBuffer(GL_ARRAY_BUFFER,0);
    g_draw2d_count++; g_frame_draw2d++;
}
static int gles_read_pixels(int x, int y, int w, int h, uint8_t *rgba) {
    if (!g_inited || !rgba || w <= 0 || h <= 0) return 0;
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return 1;
}
static uint64_t gles_mem_free(void) { return (uint64_t)128*1024*1024; }
static void gles_mem_heaps(char *out, size_t cap) { if(out&&cap) snprintf(out,cap,"gles diagnostic"); }
static void gles_stats_lines(void (*log)(const char *line)) {
    char b[320];
    if (!log) return;
    /* TASK035: the backend's counters, compact (one line). */
    snprintf(b, sizeof(b),
             "prof gles: frames=%u draws=%u (2d=%u 3d=%u sky=%u) textures=%u (%.1f MiB) buffers=%u (%.1f MiB) shader_err=%u targets=%u made/%u failed",
             g_frame, g_draw2d_count + g_drawi_count, g_draw2d_count, g_drawi_count, g_sky_draws,
             g_tex_count, (double)g_tex_bytes / (1024.0*1024.0),
             g_buf_count, (double)g_buf_bytes / (1024.0*1024.0),
             g_shader_errors, g_target_made, g_target_failed);
    log(b);
}
static void gles_stats_tail(char *out, size_t cap) {
    if(out&&cap) snprintf(out,cap,"gles diag frame=%u draws=%u tex=%u shader_err=%u targets=%u/%u sky=%u",
                          g_frame, g_draw2d_count + g_drawi_count, g_tex_count, g_shader_errors, g_target_made, g_target_failed, g_sky_draws);
}
static int gles_gpu_zone(int zone) { (void)zone; return 0; }
static void gles_gpu_take(GfxGpuTimes *t) { if(t) memset(t,0,sizeof(*t)); }
static void gles_wet_stats(GfxWetStats *out) { if(out) memset(out,0,sizeof(*out)); }
static int gles_prog_reads_wet(const GfxProgDesc *k) { return k && !k->f.sky; }
static int gles_prog_reads_rain(const GfxProgDesc *k) { (void)k; return 0; }
static void gles_mark(const char *what, int car) { (void)what;(void)car; }
static void gles_mark_clock(float seconds) { (void)seconds; }
static unsigned gles_targets_epoch(void) { return 1; }

/* expose as gfx_vk_backend symbol name because gfx_pc.c/gfx_android_stub expects it */
const GfxBackend gfx_vk_backend = {
    "gles-android-diagnostic",
#define GFX_ENTRY(ret, name, params, args) gles_##name,
    GFX_BACKEND_API(GFX_ENTRY)
#undef GFX_ENTRY
};

/* provide android_window() for platform input code */
SDL_Window *android_gfx_window(void) { return g_win; }
