// Backend de dibujo por software (misma API que source/gfx.c) para pruebas en PC.
// Emula: proyeccion ortografica 320x240 -> 256x192, z-buffer (gana el mas cercano,
// a igual z gana el primero, como GL_LESS), color 0 transparente y alpha por poligono.
#include "nds.h"
#include "../source/hm.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

ObjDef *g_objs; int g_nobjs; Sprite *g_sprites; int g_nsprites; u32 g_frame;
static char (*g_names)[40];
typedef struct { u16 pal[256]; u8 *pix; int tw, th; } SprData;
static SprData *g_sd;

#define FW VIEW_W
#define FH VIEW_H
static u16 fb[FH][FW]; static int zb[FH][FW];
static int g_camx, g_camy;
static float g_tiltc = 1, g_tilts = 0;

void gfx_init(void) {}

void gfx_load_tables(void) {
    FILE *f = fopen("nitro:/objects.bin", "rb");
    if (!f) { fprintf(stderr, "sin objects.bin\n"); exit(1); }
    char m[4]; u16 n; fread(m, 1, 4, f); fread(&n, 2, 1, f);
    g_nobjs = n; g_objs = calloc(n, sizeof(ObjDef));
    for (int i = 0; i < n; i++) {
        u8 b[40]; fread(b, 1, 40, f);
        g_objs[i].cls = b[0]; g_objs[i].flags = b[1];
        g_objs[i].sprite = (s16)(b[2] | b[3] << 8); g_objs[i].mask = (s16)(b[4] | b[5] << 8);
        g_objs[i].depth = (s16)(b[6] | b[7] << 8); memcpy(g_objs[i].name, b + 8, 32); g_objs[i].name[31] = 0;
    }
    fclose(f);
    f = fopen("nitro:/sprites.txt", "rb");
    g_names = malloc(4096 * 40); char line[64]; g_nsprites = 0;
    while (fgets(line, sizeof line, f)) { line[strcspn(line, "\r\n")] = 0; if (line[0]) strncpy(g_names[g_nsprites++], line, 39); }
    fclose(f);
    g_sprites = calloc(g_nsprites, sizeof(Sprite)); g_sd = calloc(g_nsprites, sizeof(SprData));
}

int spr_find(const char *name) { for (int i = 0; i < g_nsprites; i++) if (!strcmp(g_names[i], name)) return i; return -1; }

static bool load(int id, bool pixels) {
    Sprite *s = &g_sprites[id];
    if (s->failed) return false;
    if (s->hdr && (!pixels || s->loaded)) return true;
    char p[64]; sprintf(p, "nitro:/spr/%d.spr", id);
    FILE *f = fopen(p, "rb"); if (!f) { s->failed = true; return false; }
    u8 h[28]; fread(h, 1, 28, f);
    s->nframes = h[4] | h[5] << 8; s->w = h[6] | h[7] << 8; s->h = h[8] | h[9] << 8;
    s->xorig = (s16)(h[10] | h[11] << 8); s->yorig = (s16)(h[12] | h[13] << 8);
    s->twlog = h[14]; s->thlog = h[15]; s->scale = h[16] ? h[16] : 1; s->bpp = h[17] == 4 ? 4 : 8;
    s->bbl = (s16)(h[18] | h[19] << 8); s->bbt = (s16)(h[20] | h[21] << 8);
    s->bbr = (s16)(h[22] | h[23] << 8); s->bbb = (s16)(h[24] | h[25] << 8);
    s->hdr = true;
    if (pixels) {
        SprData *d = &g_sd[id];
        d->tw = 8 << s->twlog; d->th = 8 << s->thlog;
        size_t n = (size_t)d->tw * d->th * s->nframes;
        size_t pn = h[17] == 4 ? n / 2 : n;
        u8 *raw = malloc(512 + pn);
        if (!spr_body_read(f, h[26] == 1, raw, 512 + pn)) { free(raw); fclose(f); s->failed = true; return false; }
        memcpy(d->pal, raw, 512);
        d->pix = malloc(n);
        if (h[17] == 4) {  // 4 bpp: nibble bajo = pixel izquierdo
            u8 *tmp = raw + 512;
            for (size_t i = 0; i < n / 2; i++) { d->pix[2 * i] = tmp[i] & 15; d->pix[2 * i + 1] = tmp[i] >> 4; }
        } else memcpy(d->pix, raw + 512, n);
        free(raw);
        s->loaded = true; s->tex = (int *)1;
    }
    fclose(f); return true;
}
Sprite *spr_info(int id) { if (id < 0 || id >= g_nsprites) return NULL; return load(id, false) ? &g_sprites[id] : NULL; }
// ---- simulacion (HM_VRAM=1): lecturas de tarjeta fuera de la precarga y VRAM de texturas (384 KB)
// con el mismo esquema que gfx.c: frames subidos bajo demanda, sprites <= 32 KB enteros, LRU edad > 2
static u8 *v_fr[4096]; static long v_sz[4096]; static u32 v_use[4096]; static long v_used;
static int v_frame, v_up; static long v_upB; static int v_on = -1, v_disk, v_fail;
static bool v_preloading;
static long v_fsz(Sprite *s) { return (long)(8 << s->twlog) * (8 << s->thlog) * (s->bpp == 4 ? 1 : 2) / 2; }
static void v_unload(int i) { v_used -= v_sz[i]; v_sz[i] = 0; free(v_fr[i]); v_fr[i] = NULL; }
static bool v_evict(void) {
    int best = -1; u32 ba = 0;
    for (int i = 0; i < g_nsprites; i++) if (v_fr[i]) { u32 a = v_frame - v_use[i]; if (a > 2 && a >= ba) { ba = a; best = i; } }
    if (best < 0) return false; v_unload(best); return true;
}
static bool v_up1(int id, int f) {
    long fs = v_fsz(&g_sprites[id]);
    while (v_used + fs > 384 * 1024 - 16384) if (!v_evict()) { v_fail++; return false; }
    v_fr[id][f] = 1; v_sz[id] += fs; v_used += fs; v_up++; v_upB += fs; return true;
}
static void v_touch(int id, int frame) {
    if (v_on < 0) v_on = getenv("HM_VRAM") != NULL;
    if (!v_on) return;
    Sprite *s = &g_sprites[id];
    v_use[id] = v_frame;
    if (!v_fr[id]) v_fr[id] = calloc(s->nframes, 1);
    if (v_fr[id][frame]) return;
    if (v_fsz(s) * s->nframes <= 32 * 1024) { for (int k = 0; k < s->nframes; k++) if (!v_fr[id][k] && !v_up1(id, k)) break; }
    else v_up1(id, frame);
}
void pc_vram_frame(void) {
    if (v_on > 0 && (v_up || v_disk)) fprintf(stderr, "[vram f%d] subidas %d (%ld KB) usado %ld KB, lecturas de tarjeta %d, fallos %d\n", v_frame, v_up, v_upB / 1024, v_used / 1024, v_disk, v_fail);
    v_up = 0; v_upB = 0; v_disk = 0; v_frame++;
}
void spr_preload(int id) { if (id < 0 || id >= g_nsprites) return; v_preloading = true; load(id, true); v_preloading = false; }
Sprite *spr_get(int id) {
    if (id < 0 || id >= g_nsprites) return NULL;
    if (!g_sprites[id].loaded && !v_preloading && v_on > 0) { v_disk++; fprintf(stderr, "  [tarjeta] %s\n", g_names[id]); }
    if (!load(id, true)) return NULL;
    return &g_sprites[id];
}
void gfx_reset_textures(void) {}

void gfx_begin_frame(int camx, int camy, int angle, u16 clear) {
    pc_vram_frame();
    g_camx = camx; g_camy = camy;
    g_tiltc = cosf(angle * 0.0174533f); g_tilts = sinf(angle * 0.0174533f);
    for (int y = 0; y < FH; y++) for (int x = 0; x < FW; x++) { fb[y][x] = clear; zb[y][x] = -(1 << 30); }
}
static int g_quads, g_qmax; static long g_qsum; static int g_qn;
void gfx_end_frame(void) {
    if (g_quads > g_qmax) g_qmax = g_quads;
    g_qsum += g_quads; g_qn++;
    if (getenv("HM_QUADS") && g_qn == 600) { fprintf(stderr, "  [quads] max %d media %ld\n", g_qmax, g_qsum / g_qn); g_qmax = 0; g_qsum = 0; g_qn = 0; }
    g_quads = 0;
}

static inline u16 blend(u16 dst, u16 src, int a, u16 tint) {
    int r = (src & 31) * (tint & 31) / 31, g = ((src >> 5) & 31) * ((tint >> 5) & 31) / 31, b = ((src >> 10) & 31) * ((tint >> 10) & 31) / 31;
    if (a >= 31) return r | g << 5 | b << 10;
    int dr = dst & 31, dg = (dst >> 5) & 31, db = (dst >> 10) & 31;
    return ((r * a + dr * (31 - a)) / 31) | ((g * a + dg * (31 - a)) / 31) << 5 | ((b * a + db * (31 - a)) / 31) << 10;
}

// rasteriza una textura paletizada con transformacion afin (mundo -> pantalla)
static void raster(const u8 *tex, int tw, const u16 *pal, int u0, int v0, int u1, int v1,
                   float x, float y, float sx, float sy, float angDeg, int lx0, int ly0, int lx1, int ly1,
                   int z, int alpha, u16 tint, bool solid) {
    float a = angDeg * 0.0174533f, c = cosf(a), s = sinf(a);
    // esquinas en pantalla
    float minx = 1e9, miny = 1e9, maxx = -1e9, maxy = -1e9;
    int cx[4] = {lx0, lx1, lx1, lx0}, cy[4] = {ly0, ly0, ly1, ly1};
    for (int i = 0; i < 4; i++) {
        float lx = cx[i] * sx, ly = cy[i] * sy;
        float wx = x + lx * c + ly * s, wy = y - lx * s + ly * c;
        float px = wx - g_camx, py = wy - g_camy;
        // inclinacion de vista alrededor del centro
        float qx = (px - FW / 2) * g_tiltc - (py - FH / 2) * g_tilts + FW / 2;
        float qy = (px - FW / 2) * g_tilts + (py - FH / 2) * g_tiltc + FH / 2;
        if (qx < minx) minx = qx; if (qx > maxx) maxx = qx; if (qy < miny) miny = qy; if (qy > maxy) maxy = qy;
    }
    int X0 = (int)floorf(minx), X1 = (int)ceilf(maxx), Y0 = (int)floorf(miny), Y1 = (int)ceilf(maxy);
    if (X0 < 0) X0 = 0; if (Y0 < 0) Y0 = 0; if (X1 > FW) X1 = FW; if (Y1 > FH) Y1 = FH;
    if (sx == 0 || sy == 0) return;
    for (int py = Y0; py < Y1; py++) for (int px = X0; px < X1; px++) {
        float qx = px + 0.5f - FW / 2, qy = py + 0.5f - FH / 2;
        float ux = qx * g_tiltc + qy * g_tilts + FW / 2 + g_camx - x;
        float uy = -qx * g_tilts + qy * g_tiltc + FH / 2 + g_camy - y;
        float lx = (ux * c - uy * s) / sx, ly = (ux * s + uy * c) / sy;
        if (lx < lx0 || lx >= lx1 || ly < ly0 || ly >= ly1) continue;
        if (z <= zb[py][px]) continue;
        u16 col;
        if (solid) col = 0x7FFF;
        else {
            int tu = u0 + (int)((lx - lx0) / (lx1 - lx0) * (u1 - u0));
            int tv = v0 + (int)((ly - ly0) / (ly1 - ly0) * (v1 - v0));
            u8 ix = tex[tv * tw + tu];
            if (!ix) continue;
            col = pal[ix];
        }
        fb[py][px] = blend(fb[py][px], col, alpha, tint);
        if (alpha >= 31) zb[py][px] = z;
    }
}

void draw_sprite(int id, int frame, int x, int y, int xs256, int ys256, int angDeg, int z, int alpha, u16 color) {
    Sprite *s = spr_get(id); if (!s) return;
    g_quads++;
    if (frame < 0) frame = 0; frame %= s->nframes;
    v_touch(id, frame);
    SprData *d = &g_sd[id];
    int sc = s->scale;
    raster(d->pix + (size_t)frame * d->tw * d->th, d->tw, d->pal, 0, 0, s->w / sc, s->h / sc,
           x, y, xs256 / 256.0f, ys256 / 256.0f, angDeg, -s->xorig, -s->yorig, s->w - s->xorig, s->h - s->yorig,
           z, alpha, color, false);
}
void draw_rect(int x, int y, int w, int h, int z, u16 color, int alpha) {
    g_quads++;
    raster(NULL, 0, NULL, 0, 0, 1, 1, x, y, 1, 1, 0, 0, 0, w, h, z, alpha, color, true);
}

void draw_gradient(int x, int y, int w, int h, int z, u16 ctop, u16 cbot) {
    // aproximacion para pruebas: degradado por fila de pantalla sobre lo que cubre
    (void)x; (void)y; (void)w; (void)h;
    for (int py = 0; py < FH; py++) {
        int t = py * 31 / (FH - 1);
        u16 c = (((ctop & 31) * (31 - t) + (cbot & 31) * t) / 31) |
                (((((ctop >> 5) & 31) * (31 - t) + ((cbot >> 5) & 31) * t) / 31) << 5) |
                (((((ctop >> 10) & 31) * (31 - t) + ((cbot >> 10) & 31) * t) / 31) << 10);
        for (int px = 0; px < FW; px++) if (z > zb[py][px]) { fb[py][px] = c; zb[py][px] = z; }
    }
}

void draw_bar(int x, int y, int len, int thick, int angDeg, int z, u16 color, int alpha) {
    g_quads++;
    raster(NULL, 0, NULL, 0, 0, 1, 1, x, y, 1, 1, angDeg, 0, -thick / 2, len, thick - thick / 2, z, alpha, color, true);
}

static u8 *g_atlas; static u16 g_apal[256]; static int g_aw, g_ah;
void tiles_free(void) { free(g_atlas); g_atlas = NULL; }
bool tiles_load(const char *room) {
    tiles_free(); char p[128]; sprintf(p, "nitro:/rm/%s.til", room);
    FILE *f = fopen(p, "rb"); if (!f) return false;
    u8 h[8]; fread(h, 1, 8, f); g_aw = h[4] | h[5] << 8; g_ah = h[6] | h[7] << 8;
    fread(g_apal, 2, 256, f); g_atlas = malloc(g_aw * g_ah); fread(g_atlas, 1, g_aw * g_ah, f); fclose(f);
    return true;
}
void tiles_draw_quad(int x, int y, int cell, int z) {
    if (!g_atlas) return;
    g_quads++;
    int u = (cell & 15) * 16, v = (cell >> 4) * 16;
    raster(g_atlas, g_aw, g_apal, u, v, u + 16, v + 16, x, y, 1, 1, 0, 0, 0, 16, 16, z, 31, 0x7FFF, false);
}

void pc_save_frame(const char *path) {
    // escala 320x240 -> 256x192 como el DS (vecino mas cercano)
    FILE *f = fopen(path, "wb"); fprintf(f, "P6 256 192 255\n");
    for (int y = 0; y < 192; y++) for (int x = 0; x < 256; x++) {
        u16 c = fb[y * FH / 192][x * FW / 256];
        u8 rgb[3] = {(c & 31) << 3, ((c >> 5) & 31) << 3, ((c >> 10) & 31) << 3}; fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

#define DEG2RAD 0.017453292f
float lengthdir_x(float len, float dir) { return len * cosf(dir * DEG2RAD); }
float lengthdir_y(float len, float dir) { return -len * sinf(dir * DEG2RAD); }
float point_direction(float x1, float y1, float x2, float y2) { float d = atan2f(-(y2 - y1), x2 - x1) / DEG2RAD; return d < 0 ? d + 360 : d; }
float point_distance(float x1, float y1, float x2, float y2) { return sqrtf((x2 - x1) * (x2 - x1) + (y2 - y1) * (y2 - y1)); }
float angle_diff(float a, float b) { return fmodf(a - b + 540.0f, 360.0f) - 180.0f; }
int irand(int n) { return n > 0 ? rand() % n : 0; }
