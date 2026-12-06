/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Minimal Android GLES diagnostic backend for MFactor (Task 011).
 * Goal: present a REAL frame on Android (no null renderer), using SDL3 + GLES2.
 * This is NOT the full Open-rFactor renderer; most draw calls are safe no-ops.
 */
#include "gfx_pc.h"
#include "plat_android.h"

#include <SDL3/SDL.h>
#include <GLES2/gl2.h>
#include <android/log.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

#define MF_GL_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "MFactorGL", __VA_ARGS__)
#define MF_GL_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "MFactorGL", __VA_ARGS__)

static SDL_Window *g_win = NULL;
static SDL_GLContext g_ctx = NULL;
static int g_w = 1280, g_h = 720;
static unsigned g_frame = 0;
static int g_inited = 0;
static GLuint g_prog = 0;
static GLint g_a_pos = -1;
static GLint g_a_col = -1;
static GLint g_u_mvp = -1;

static void log_gl(const char *where) {
    GLenum e = glGetError();
    if (e != GL_NO_ERROR) MF_GL_LOGE("%s: glGetError=0x%x", where, (unsigned)e);
}

static GLuint compile_shader(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512]; GLsizei n=0;
        glGetShaderInfoLog(s, sizeof(log), &n, log);
        MF_GL_LOGE("shader compile failed: %s", log);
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
    GLuint v = compile_shader(GL_VERTEX_SHADER, vs);
    GLuint f = compile_shader(GL_FRAGMENT_SHADER, fs);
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
        MF_GL_LOGE("program link failed: %s", log);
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
    SDL_SetHint(SDL_HINT_VIDEO_ORIENTATIONS, "landscape");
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
    SDL_GL_SetSwapInterval(1);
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
static void gles_screen_size(int *w, int *h) {
    if (g_win) SDL_GetWindowSizeInPixels(g_win, &g_w, &g_h);
    if (w) *w = g_w; if (h) *h = g_h;
}

static void gles_frame_begin(void) {
    if (!g_inited) return;
    if (!SDL_GL_GetCurrentContext()) {
        if (g_ctx && g_win) SDL_GL_MakeCurrent(g_win, g_ctx);
    }
    if (g_win) SDL_GetWindowSizeInPixels(g_win, &g_w, &g_h);
    glViewport(0, 0, g_w > 0 ? g_w : 1, g_h > 0 ? g_h : 1);
    /* distinct diagnostic background */
    glClearColor(0.07f, 0.10f, 0.16f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    draw_diagnostic_cube();
    draw_overlay_bars();
}

static void gles_frame_end(int system_dialog) {
    (void)system_dialog;
    if (!g_inited) return;
    if ((g_frame % 120) == 0) {
        MF_GL_LOGI("frame=%u size=%dx%d", g_frame, g_w, g_h);
    }
    g_frame++;
    SDL_GL_SwapWindow(g_win);
    log_gl("swap");
}

static unsigned gles_frame_number(void) { return g_frame; }
static void gles_finish(void) { if(g_inited) glFinish(); }
static void gles_target_bind(const GlTarget *t) { (void)t; if(g_inited){ glBindFramebuffer(GL_FRAMEBUFFER,0); glViewport(0,0,g_w,g_h);} }
static int gles_target_create(GlTarget *t, int w, int h, int with_depth) { if(!t) return 0; memset(t,0,sizeof(*t)); t->w=w; t->h=h; t->tex=g_frame+1000+(unsigned)w; return 1; }
static void gles_target_free(GlTarget *t) { if(t) memset(t,0,sizeof(*t)); }
static void gles_viewport(int x, int y, int w, int h) { if(g_inited) glViewport(x,y,w,h); }
static void gles_scissor(int on, int x, int y, int w, int h) { if(!g_inited) return; if(on){ glEnable(GL_SCISSOR_TEST); glScissor(x,y,w,h);} else glDisable(GL_SCISSOR_TEST); }
static void gles_clear(unsigned what, const float rgba[4]) {
    GLbitfield m=0; if(!g_inited) return;
    if (what & 1) { glClearColor(rgba?rgba[0]:0,rgba?rgba[1]:0,rgba?rgba[2]:0,rgba?rgba[3]:1); m|=GL_COLOR_BUFFER_BIT; }
    if (what & 2) { m|=GL_DEPTH_BUFFER_BIT; }
    if (m) glClear(m);
}
static void gles_view_3d(const GfxView3D *v) { (void)v; }
static void gles_view_frustum(const float frustum[6]) { (void)frustum; }
static void gles_view_2d(int w, int h, float left, float right, float bottom, float top) { (void)w;(void)h;(void)left;(void)right;(void)bottom;(void)top; }
static void gles_state(const GfxState *s) { (void)s; }
static void gles_blend(int on) { if(!g_inited) return; if(on) glEnable(GL_BLEND); else glDisable(GL_BLEND); }
static void gles_blend_func(int src, int dst) { (void)src; (void)dst; if(g_inited) glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); }
static void gles_depth_test(int on) { if(!g_inited) return; if(on) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST); }
static void gles_depth_write(int on) { if(g_inited) glDepthMask(on?GL_TRUE:GL_FALSE); }
static void gles_depth_func(int func) { (void)func; }
static void gles_cull(int on) { if(!g_inited) return; if(on) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE); }
static void gles_front_flip(int on) { (void)on; }
static void gles_depth_bias(int bias) { (void)bias; }
static GlTex gles_tex_rgba_mips(const uint8_t *rgba, int w, int h, int repeat, int mips) { (void)rgba;(void)repeat;(void)mips; GlTex t={0,0,0}; if(w>0&&h>0){ static unsigned id=1; t.tex=++id; t.w=w; t.h=h;} return t; }
static GlTex gles_tex_file(const char *name, const uint8_t *data, size_t size, int repeat, int mip_mode, int skip, int plain, uint32_t key) { (void)name;(void)data;(void)size;(void)repeat;(void)mip_mode;(void)skip;(void)plain;(void)key; GlTex t={0,0,0}; static unsigned id=10000; t.tex=++id; t.w=1; t.h=1; return t; }
static GlTex gles_tex_stage(const char *name, const uint8_t *data, size_t size, int skip, int mip_mode, uint32_t key) { return gles_tex_file(name,data,size,1,mip_mode,skip,1,key); }
static GlTex gles_tex_stage_rgba(const char *name, uint8_t **rgba, int w, int h, int skip) { (void)name; (void)skip; if(rgba&&*rgba){free(*rgba); *rgba=NULL;} GlTex t={0,0,0}; static unsigned id=20000; t.tex=++id; t.w=w; t.h=h; return t; }
static unsigned gles_tex_cube(const uint8_t *data, size_t size) { (void)data;(void)size; static unsigned id=30000; return ++id; }
static unsigned gles_cube_from_targets(unsigned cube, const GlTarget faces[6], int n) { (void)faces;(void)n; static unsigned id=40000; return cube?cube:++id; }
static GlTex gles_tex_face(const uint8_t *rgba, int w, int h) { return gles_tex_rgba_mips(rgba,w,h,1,0); }
static int gles_tex_write_rect(unsigned tex, int w, int h, const uint8_t *rgba, int x0, int y0, int x1, int y1) { (void)tex;(void)w;(void)h;(void)rgba;(void)x0;(void)y0;(void)x1;(void)y1; return 1; }
static void gles_tex_repeat(unsigned tex, int repeat) { (void)tex;(void)repeat; }
static void gles_tex_free(unsigned tex) { (void)tex; }
static uint32_t gles_tex_texel(unsigned tex, int w, int x, int y) { (void)tex;(void)w;(void)x;(void)y; return 0; }
static unsigned gles_buf_new(void) { static unsigned id=50000; return ++id; }
static int gles_buf_data(unsigned buf, int kind, size_t bytes, const void *data, int dynamic, const char *what) { (void)buf;(void)kind;(void)bytes;(void)data;(void)dynamic;(void)what; return 1; }
static void gles_buf_free(unsigned *buf) { if(buf) *buf=0; }
static const void *gles_buf_peek(int kind, unsigned buf) { (void)kind;(void)buf; return NULL; }
static void *gles_block_new(size_t bytes) { return calloc(1, bytes?bytes:1); }
static void gles_block_free(void *block) { free(block); }
static void gles_buf_block(int kind, unsigned buf, const void *block) { (void)kind;(void)buf;(void)block; }
static void gles_bind_vertices(unsigned buf) { (void)buf; }
static void gles_bind_indices(unsigned buf) { (void)buf; }
static void gles_basic_arrays_on(unsigned arrays) { (void)arrays; }
static void gles_basic_arrays_off(unsigned arrays) { (void)arrays; }
static void gles_basic_pointers(int stride, size_t pos, int pos_dims, long nrm, long uv) { (void)stride;(void)pos;(void)pos_dims;(void)nrm;(void)uv; }
static void gles_basic_client(const float *xyz, const float *uv) { (void)xyz;(void)uv; }
static void gles_basic_texture(int on) { (void)on; }
static void gles_basic_bind(unsigned tex) { (void)tex; }
static void gles_basic_bias(float bias) { (void)bias; }
static void gles_basic_color(float r, float g, float b, float a) { (void)r;(void)g;(void)b;(void)a; }
static void gles_basic_alpha_test(int func, float ref) { (void)func;(void)ref; }
static void gles_basic_lighting(int on) { (void)on; }
static int gles_basic_lit(void) { return 0; }
static void gles_basic_light(const float dir[3], const float view[16]) { (void)dir;(void)view; }
static void gles_basic_fog(int mode, float start, float end, float density, const float color[3]) { (void)mode;(void)start;(void)end;(void)density;(void)color; }
static void gles_basic_modelview(const float mv[16]) { (void)mv; }

/* GfxProg is opaque to engine; local stub type */
struct GfxProg { int dummy; };
static GfxProg g_prog_stub = {1};
static GfxProg *gles_prog_make(const GfxProgDesc *d, const char *what) { (void)d;(void)what; return &g_prog_stub; }
static GfxProg *gles_prog_make_mod(const struct HlslShader *s) { (void)s; return &g_prog_stub; }
static void gles_prog_free(GfxProg *p) { (void)p; }
static void gles_prog_use(GfxProg *p) { (void)p; }
static void gles_prog_frame(GfxProg *p, const GfxFrameParams *f) { (void)p;(void)f; }
static void gles_prog_material(GfxProg *p, const GfxMatParams *m) { (void)p;(void)m; }
static void gles_prog_projector(GfxProg *p, const GfxProjParams *pp) { (void)p;(void)pp; }
static void gles_prog_shadow(GfxProg *p, const GfxShadowParams *sp) { (void)p;(void)sp; }
static void gles_prog_sky(GfxProg *p, const GfxSkyParams *sp) { (void)p;(void)sp; }
static int gles_sun_shadow_make(int side, int n) { (void)side;(void)n; return 1; }
static int gles_sun_cascade_begin(int k, const float proj[16], int keep) { (void)k;(void)proj;(void)keep; return 1; }
static void gles_sun_cascade_clear(const int *rects, int n) { (void)rects;(void)n; }
static void gles_sun_cascade_scissor(const int *rect) { (void)rect; }
static void gles_sun_cascade_end(void) {}
static void gles_sun_shadow_set(const GfxSunShadow *s) { (void)s; }
static void gles_scene_light_set(const GfxSceneLight *l) { (void)l; }
static int gles_car_cover_make(int k, int side) { (void)k;(void)side; return 1; }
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
static unsigned gles_screen_copy(void) { return 0; }
static unsigned gles_target_copy(void) { return 0; }
static unsigned gles_screen_depth_copy(void) { return 0; }
static unsigned gles_target_depth_copy(void) { return 0; }
static void gles_world(int on, int x, int y, int w, int h) { (void)on;(void)x;(void)y;(void)w;(void)h; }
static void gles_post(const GfxPost *p) { (void)p; }
static void gles_prog_modelview(GfxProg *p, const float mv[16]) { (void)p;(void)mv; }
static void gles_prog_reg(GfxProg *p, int pixel, int reg, const float *v, int regs) { (void)p;(void)pixel;(void)reg;(void)v;(void)regs; }
static void gles_prog_maps(const int *unit, const unsigned *tex, const float *bias, const uint8_t *addr, int n) { (void)unit;(void)tex;(void)bias;(void)addr;(void)n; }
static unsigned gles_prog_default_map(int which) { (void)which; return 0; }
static void gles_prog_arrays(GfxProg *p, const GfxLayout *l) { (void)p;(void)l; }
static void gles_prog_bones(GfxProg *p, const float *rows, int n) { (void)p;(void)rows;(void)n; }
static void gles_prog_unbind(int was_used) { (void)was_used; }
static void gles_prog_status(char *out, size_t cap) { if(out&&cap) snprintf(out,cap,"gles diagnostic backend"); }
static int gles_prog_cache_hits(void) { return 0; }
static void gles_prog_limits(char *out, size_t cap) { if(out&&cap) snprintf(out,cap,"gles diagnostic"); }
static void gles_draw_indexed(int first, int count) { (void)first;(void)count; }
static void gles_draw_indexed_client(const uint16_t *idx, int count) { (void)idx;(void)count; }
static void gles_draw_2d(unsigned tex, const Gfx2DVert *v, int count) { (void)tex;(void)v;(void)count; /* UI drawing not yet mapped in diagnostic backend */ }
static int gles_read_pixels(int x, int y, int w, int h, uint8_t *rgba) { (void)x;(void)y;(void)w;(void)h;(void)rgba; return 0; }
static uint64_t gles_mem_free(void) { return (uint64_t)128*1024*1024; }
static void gles_mem_heaps(char *out, size_t cap) { if(out&&cap) snprintf(out,cap,"gles diagnostic"); }
static void gles_stats_lines(void (*log)(const char *line)) { if(log) log("prof gles: diagnostic backend"); }
static void gles_stats_tail(char *out, size_t cap) { if(out&&cap) snprintf(out,cap,"gles diag frame=%u", g_frame); }
static int gles_gpu_zone(int zone) { (void)zone; return 0; }
static void gles_gpu_take(GfxGpuTimes *t) { if(t) memset(t,0,sizeof(*t)); }
static void gles_wet_stats(GfxWetStats *out) { if(out) memset(out,0,sizeof(*out)); }
static int gles_prog_reads_wet(const GfxProgDesc *k) { (void)k; return 0; }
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
