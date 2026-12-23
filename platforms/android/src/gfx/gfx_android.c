/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "gfx_pc.h"
#include "plat_android.h"
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stdlib.h>
#include <math.h>

static const GfxBackend *G = &gfx_null_backend;

/* pc_* symbols expected by reused gfx_null/pc code */
const char *pc_setting(const char *key, const char *def) {
    if (strcmp(key, "Headless") == 0) return "1";
    if (strcmp(key, "Width") == 0) return "1280";
    if (strcmp(key, "Height") == 0) return "720";
    if (strcmp(key, "VSync") == 0) return "1";
    if (strcmp(key, "ControllerHotPlug") == 0) return "1";
    return def;
}
int pc_setting_int(const char *key, int def) { const char *v = pc_setting(key, NULL); return v ? atoi(v) : def; }
int pc_setting_given(const char *key) { (void)key; return 0; }
void pc_log(const char *fmt, ...) { va_list ap; char b[1024]; va_start(ap,fmt); vsnprintf(b,sizeof(b),fmt,ap); va_end(ap); android_log("%s", b); }
void pc_log_attach(void (*fn)(const char *line)) { (void)fn; }
void pc_fatal(const char *title, const char *text) { android_log("FATAL %s: %s", title?title:"", text?text:""); }
void pc_on_exit(void (*fn)(void)) { (void)fn; }
void pc_surface_default(int *w, int *h) { if(w)*w=1280; if(h)*h=720; }
int pc_test_run(void) { return 0; }
int pc_dedicated(void) { return 0; }
int pc_window_exclusive(void) { return 0; }
struct SDL_Window *pc_window_open(void) { return android_window(); }
struct SDL_Window *pc_window(void) { return android_window(); }
int pc_window_windowed(void) { return 1; }
int pc_quit_requested(void) { return 0; }
void pc_gfx_test_lost(int surface) { (void)surface; }

int gfx_init(void) {
    android_log("gfx_android: using null renderer (milestone 1)");
    G = &gfx_null_backend;
    return G->init();
}
void gfx_screen_size(int *w, int *h) { G->screen_size(w,h); }
void gfx_shutdown(void) { G->shutdown(); }
void gfx_frame_begin(void) { G->frame_begin(); }
void gfx_frame_end(int system_dialog) { G->frame_end(system_dialog); }
unsigned gfx_frame_number(void) { return G->frame_number(); }
void gfx_mark(const char *what, int car) { G->mark(what,car); }
void gfx_mark_clock(float seconds) { G->mark_clock(seconds); }
unsigned gfx_targets_epoch(void) { return G->targets_epoch(); }
void gfx_finish(void) { G->finish(); }
void gfx_target_bind(const GlTarget *t) { G->target_bind(t); }
int gfx_target_create(GlTarget *t, int w, int h, int with_depth) { return G->target_create(t,w,h,with_depth); }
void gfx_target_free(GlTarget *t) { G->target_free(t); }
void gfx_viewport(int x, int y, int w, int h) { G->viewport(x,y,w,h); }
void gfx_scissor(int on, int x, int y, int w, int h) { G->scissor(on,x,y,w,h); }
void gfx_clear(unsigned what, const float rgba[4]) { G->clear(what,rgba); }
void gfx_view_3d(const GfxView3D *v) { G->view_3d(v); }
void gfx_view_frustum(const float frustum[6]) { G->view_frustum(frustum); }
void gfx_view_2d(int w, int h, float left, float right, float bottom, float top) { G->view_2d(w,h,left,right,bottom,top); }
void gfx_state(const GfxState *s) { G->state(s); }
void gfx_blend(int on) { G->blend(on); }
void gfx_blend_func(int src, int dst) { G->blend_func(src,dst); }
void gfx_depth_test(int on) { G->depth_test(on); }
void gfx_depth_write(int on) { G->depth_write(on); }
void gfx_depth_func(int func) { G->depth_func(func); }
void gfx_cull(int on) { G->cull(on); }
void gfx_front_flip(int on) { G->front_flip(on); }
void gfx_depth_bias(int bias) { G->depth_bias(bias); }

GlTex gfx_tex_rgba(const uint8_t *rgba, int w, int h, int repeat) { return G->tex_rgba_mips(rgba,w,h,repeat,repeat); }
GlTex gfx_tex_rgba_mips(const uint8_t *rgba, int w, int h, int repeat, int mips) { return G->tex_rgba_mips(rgba,w,h,repeat,mips); }
GlTex gfx_tex_file(const char *name, const uint8_t *data, size_t size, int repeat, int mip_mode, int skip, int plain, uint32_t key) { return G->tex_file(name,data,size,repeat,mip_mode,skip,plain,key); }
GlTex gfx_tex_stage(const char *name, const uint8_t *data, size_t size, int skip, int mip_mode, uint32_t key) { return G->tex_stage(name,data,size,skip,mip_mode,key); }
GlTex gfx_tex_stage_rgba(const char *name, uint8_t **rgba, int w, int h, int skip) { return G->tex_stage_rgba(name,rgba,w,h,skip); }
unsigned gfx_tex_cube(const uint8_t *data, size_t size) { return G->tex_cube(data,size); }
unsigned gfx_cube_from_targets(unsigned cube, const GlTarget faces[6], int n) { return G->cube_from_targets(cube,faces,n); }
GlTex gfx_tex_face(const uint8_t *rgba, int w, int h) { return G->tex_face(rgba,w,h); }
int gfx_tex_write_rect(unsigned tex, int w, int h, const uint8_t *rgba, int x0, int y0, int x1, int y1) { return G->tex_write_rect(tex,w,h,rgba,x0,y0,x1,y1); }
void gfx_tex_repeat(unsigned tex, int repeat) { G->tex_repeat(tex,repeat); }
void gfx_tex_free(unsigned tex) { G->tex_free(tex); }
uint32_t gfx_tex_texel(unsigned tex, int w, int x, int y) { return G->tex_texel(tex,w,x,y); }

unsigned gfx_buf_new(void) { return G->buf_new(); }
int gfx_buf_data(unsigned buf, int kind, size_t bytes, const void *data, int dynamic, const char *what) { return G->buf_data(buf,kind,bytes,data,dynamic,what); }
void gfx_buf_free(unsigned *buf) { G->buf_free(buf); }
const void *gfx_buf_peek(int kind, unsigned buf) { return G->buf_peek(kind,buf); }
void *gfx_block_new(size_t bytes) { return G->block_new(bytes); }
void gfx_block_free(void *block) { G->block_free(block); }
void gfx_buf_block(int kind, unsigned buf, const void *block) { G->buf_block(kind,buf,block); }
void gfx_bind_vertices(unsigned buf) { G->bind_vertices(buf); }
void gfx_bind_indices(unsigned buf) { G->bind_indices(buf); }
void gfx_basic_arrays_on(unsigned arrays) { G->basic_arrays_on(arrays); }
void gfx_basic_arrays_off(unsigned arrays) { G->basic_arrays_off(arrays); }
void gfx_basic_pointers(int stride, size_t pos, int pos_dims, long nrm, long uv) { G->basic_pointers(stride,pos,pos_dims,nrm,uv); }
void gfx_basic_client(const float *xyz, const float *uv) { G->basic_client(xyz,uv); }
void gfx_basic_texture(int on) { G->basic_texture(on); }
void gfx_basic_bind(unsigned tex) { G->basic_bind(tex); }
void gfx_basic_bias(float bias) { G->basic_bias(bias); }
void gfx_basic_color(float r, float g, float b, float a) { G->basic_color(r,g,b,a); }
void gfx_basic_alpha_test(int func, float ref) { G->basic_alpha_test(func,ref); }
void gfx_basic_lighting(int on) { G->basic_lighting(on); }
int gfx_basic_lit(void) { return G->basic_lit(); }
void gfx_basic_light(const float dir[3], const float view[16]) { G->basic_light(dir,view); }
void gfx_basic_fog(int mode, float start, float end, float density, const float color[3]) { G->basic_fog(mode,start,end,density,color); }
void gfx_basic_modelview(const float mv[16]) { G->basic_modelview(mv); }
GfxProg *gfx_prog_make(const GfxProgDesc *d, const char *what) { return G->prog_make(d,what); }
GfxProg *gfx_prog_make_mod(const struct HlslShader *s) { return G->prog_make_mod(s); }
void gfx_prog_free(GfxProg *p) { G->prog_free(p); }
void gfx_prog_use(GfxProg *p) { G->prog_use(p); }
void gfx_prog_frame(GfxProg *p, const GfxFrameParams *f) { G->prog_frame(p,f); }
void gfx_prog_material(GfxProg *p, const GfxMatParams *m) { G->prog_material(p,m); }
void gfx_prog_projector(GfxProg *p, const GfxProjParams *pp) { G->prog_projector(p,pp); }
void gfx_prog_shadow(GfxProg *p, const GfxShadowParams *sp) { G->prog_shadow(p,sp); }
void gfx_prog_sky(GfxProg *p, const GfxSkyParams *sp) { G->prog_sky(p,sp); }
int gfx_sun_shadow_make(int side, int n) { return G->sun_shadow_make(side,n); }
int gfx_sun_cascade_begin(int k, const float proj[16], int keep) { return G->sun_cascade_begin(k,proj,keep); }
void gfx_sun_cascade_clear(const int *rects, int n) { G->sun_cascade_clear(rects,n); }
void gfx_sun_cascade_scissor(const int *rect) { G->sun_cascade_scissor(rect); }
void gfx_sun_cascade_end(void) { G->sun_cascade_end(); }
void gfx_sun_shadow_set(const GfxSunShadow *s) { G->sun_shadow_set(s); }
void gfx_car_wet_pass(int on) { G->car_wet_pass(on); }
void gfx_scene_light_set(const GfxSceneLight *l) { G->scene_light_set(l); }
int gfx_car_cover_make(int k, int side) { return G->car_cover_make(k,side); }
void gfx_car_cover_begin(int k, const float proj[16]) { G->car_cover_begin(k,proj); }
void gfx_car_cover_end(void) { G->car_cover_end(); }
unsigned gfx_car_cover_tex(int k) { return G->car_cover_tex(k); }
void gfx_rain_car(const GfxRainCar *car) { G->rain_car(car); }
void gfx_rain_part(unsigned tex, int first, int cls) { G->rain_part(tex,first,cls); }
void gfx_rain_part_cover(unsigned map, int uv, float ref) { G->rain_part_cover(map,uv,ref); }
void gfx_rain_maps(const GfxRainMaps *m) { G->rain_maps(m); }
int gfx_rain_able(void) { return G->rain_able(); }
void gfx_rain_glass(const GfxRainGlass *g) { G->rain_glass(g); }
void gfx_rain_glass_part(unsigned tex, int first, int flags, unsigned copy) { G->rain_glass_part(tex,first,flags,copy); }
unsigned gfx_rain_glass_copy(void) { return G->rain_glass_copy(); }
int gfx_rain_glass_escaped(float *out, int cap) { return G->rain_glass_escaped(out,cap); }
unsigned gfx_screen_copy(void) { return G->screen_copy(); }
unsigned gfx_target_copy(void) { return G->target_copy(); }
unsigned gfx_screen_depth_copy(void) { return G->screen_depth_copy(); }
unsigned gfx_target_depth_copy(void) { return G->target_depth_copy(); }
void gfx_world(int on, int x, int y, int w, int h) { G->world(on,x,y,w,h); }
void gfx_post(const GfxPost *p) { G->post(p); }
void gfx_prog_modelview(GfxProg *p, const float mv[16]) { G->prog_modelview(p,mv); }
void gfx_prog_reg(GfxProg *p, int pixel, int reg, const float *v, int regs) { G->prog_reg(p,pixel,reg,v,regs); }
void gfx_prog_reg_sampler(GfxProg *p, int pixel, int reg, unsigned tex) { G->prog_reg_sampler(p,pixel,reg,tex); }
void gfx_arrays(unsigned on) { G->arrays(on); }
void gfx_vertex_pointer(int n, int stride, const void *p) { G->vertex_pointer(n,stride,p); }
void gfx_color_pointer(int n, int stride, const void *p) { G->color_pointer(n,stride,p); }
void gfx_normal_pointer(int stride, const void *p) { G->normal_pointer(stride,p); }
void gfx_texcoord_pointer(int unit, int n, int stride, const void *p) { G->texcoord_pointer(unit,n,stride,p); }
void gfx_draw_arrays(int mode, int first, int count) { G->draw_arrays(mode,first,count); }
void gfx_draw_elements(int mode, int count, const uint16_t *idx) { G->draw_elements(mode,count,idx); }
void gfx_draw_elements_buf(int mode, int count, unsigned idx) { G->draw_elements_buf(mode,count,idx); }
int gfx_basic_shaders(void) { return G->basic_shaders(); }
void gfx_basic_use(int on) { G->basic_use(on); }
void gfx_read_pixels(int x, int y, int w, int h, uint8_t *rgba) { G->read_pixels(x,y,w,h,rgba); }
int gfx_pick_color(int x, int y, uint8_t *rgba) { return G->pick_color(x,y,rgba); }
int gfx_2d(const Gfx2D *s) { return G->gfx_2d(s); }
int gfx_circle(const float *vp, const float *center, float radius, const float *rgba) { return G->gfx_circle(vp,center,radius,rgba); }
int gfx_line(const float *vp, const float *a, const float *b, const float *rgba) { return G->gfx_line(vp,a,b,rgba); }
void gfx_tex_stats(int *textures, size_t *bytes) { G->tex_stats(textures,bytes); }
void gfx_target_stats(int *targets, size_t *tex_bytes, size_t *rt_bytes) { G->target_stats(targets,tex_bytes,rt_bytes); }
void gfx_post_rt_bytes(size_t *rt_bytes) { G->post_rt_bytes(rt_bytes); }
void gfx_buffer_stats(size_t *vtx, size_t *idx) { G->buffer_stats(vtx,idx); }
void gfx_vram_free(size_t *bytes) { G->vram_free(bytes); }
void gfx_draw_stats(unsigned *draws, unsigned *tris) { G->draw_stats(draws,tris); }
void gfx_label_push(const char *name) { G->label_push(name); }
void gfx_label_pop(void) { G->label_pop(); }
const char *gfx_report(void) { return G->report(); }

/* fixed helpers also expected by engine */
void gfx_mat_identity(float m[16]) { memset(m,0,16*sizeof(float)); m[0]=m[5]=m[10]=m[15]=1.0f; }
void gfx_mat_mul(float o[16], const float a[16], const float b[16]) {
    float r[16]; int c,i; for(c=0;c<4;c++) for(i=0;i<4;i++) r[c*4+i]=a[0*4+i]*b[c*4+0]+a[1*4+i]*b[c*4+1]+a[2*4+i]*b[c*4+2]+a[3*4+i]*b[c*4+3]; memcpy(o,r,sizeof(r));
}
void gfx_mat_translate(float m[16], float x, float y, float z) { float t[16]; gfx_mat_identity(t); t[12]=x; t[13]=y; t[14]=z; gfx_mat_mul(m,m,t); }
void gfx_mat_rotate(float m[16], float deg, float x, float y, float z) { float t[16], a=(float)(deg*3.14159265358979323846/180.0), c=cosf(a), s=sinf(a), l=sqrtf(x*x+y*y+z*z); if(l==0) return; x/=l;y/=l;z/=l; gfx_mat_identity(t);
 t[0]=x*x*(1-c)+c; t[1]=y*x*(1-c)+z*s; t[2]=x*z*(1-c)-y*s; t[4]=x*y*(1-c)-z*s; t[5]=y*y*(1-c)+c; t[6]=y*z*(1-c)+x*s; t[8]=x*z*(1-c)+y*s; t[9]=y*z*(1-c)-x*s; t[10]=z*z*(1-c)+c; gfx_mat_mul(m,m,t); }
void gfx_mat_scale(float m[16], float x, float y, float z) { float t[16]; gfx_mat_identity(t); t[0]=x; t[5]=y; t[10]=z; gfx_mat_mul(m,m,t); }

void gfx_target_selftest(int run) { (void)run; }
const char *gfx_target_report(void) { return "target: null"; }
int gfx_target_check(void) { return 2; }
int gfx_target_flip(void) { return 0; }
int gfx_target_basic_flipped(void) { return 0; }
int gfx_face_level_mode(void) { return 0; }
void gfx_target_begin2d(const GlTarget *t) { G->target_bind(t); G->view_2d(t?t->w:0, t?t->h:0, 0, (float)(t?t->w:0), (float)(t?t->h:0), 0); }

int gfx_mem_room(void) { return 1; }
size_t gfx_mem_free(void) { return 256*1024*1024; }
int gfx_cubemap_ok(void) { return 1; }
int gfx_cubemap_kludge(void) { return 0; }
void gfx_frag_tune_reset(void) {}
void gfx_frag_tune(const char *tex0, const char *tex1, const char *tex2, int multitex, int stage1, float mul, float add) { (void)tex0;(void)tex1;(void)tex2;(void)multitex;(void)stage1;(void)mul;(void)add; }
void gfx_tex_unload(void) {}
void gfx_tex_evict(int level) { (void)level; }
