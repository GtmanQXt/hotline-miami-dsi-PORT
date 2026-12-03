// Hotline Miami DS - motor del port. Codigo propio (C/libnds) que reimplementa
// el comportamiento del proyecto GameMaker leyendo los datos convertidos.
#pragma once
#include <nds.h>
#include <stdio.h>
#include <stdbool.h>

// ---- clases de objeto (deben coincidir con tools/convert.py)
enum { C_NONE, C_DECOR, C_WALL, C_SOLID, C_DOOR, C_ENEMY, C_WEAPON, C_PLAYER,
       C_TRANSITION, C_GLASS };

// ---- vista: 320x240 unidades de mundo -> 256x192 pixeles
#define VIEW_W 320
#define VIEW_H 240

typedef struct {
    u8 cls, flags;
    s16 sprite, mask, depth;
    char name[32];
} ObjDef;

typedef struct {
    bool loaded, failed, hdr;
    u16 nframes, w, h;
    s16 xorig, yorig;
    u8 twlog, thlog, scale;
    s16 bbl, bbt, bbr, bbb;
    u8 bpp;          // 4 u 8
    u8 packed;       // cuerpo comprimido con zlib
    s16 pal;         // ranura de paleta propia (-1 = ninguna)
    int *tex;        // un nombre de textura por frame (0 = aun no subido a VRAM)
    u32 lastUse;
    u8 *ram;         // paleta (512 B) + pixeles de todos los frames, en RAM
    long ramSize;
    u32 ramUse;
} Sprite;

extern ObjDef *g_objs;
extern int g_nobjs;
extern Sprite *g_sprites;
extern int g_nsprites;
extern u32 g_frame;

// gfx.c
void gfx_init(void);
void gfx_load_tables(void);
int  spr_find(const char *name);
Sprite *spr_get(int id);
Sprite *spr_info(int id);  // solo cabecera (bbox, origen), sin texturas
void spr_preload(int id);  // lee el sprite a la cache de RAM (al cambiar de escena)
void gfx_begin_frame(int camx, int camy, int angle, u16 clear);
void gfx_end_frame(void);
// dibuja frame de sprite: angulo en grados (convencion GM: antihorario), escala *256
void draw_sprite(int id, int frame, int x, int y, int xs256, int ys256, int angDeg,
                 int z, int alpha, u16 color);
void draw_rect(int x, int y, int w, int h, int z, u16 color, int alpha);
void draw_gradient(int x, int y, int w, int h, int z, u16 ctop, u16 cbot);
// barra solida girada: desde (x,y) con longitud len y grosor thick
void draw_bar(int x, int y, int len, int thick, int angDeg, int z, u16 color, int alpha);

// ---- pantalla inferior (sub.c): bitmap 16 bpp bajo la consola de texto
extern u16 g_subbuf[256 * 192];
void sub_init(void);
void sub_flush(void);
void sub_flush_rect(int x, int y, int w, int h);
void sub_gradient(int y0, int y1, u16 c0, u16 c1);
void sub_rect(int x, int y, int w, int h, u16 c, int alpha);
void sub_text(int font, int x, int y, const char *s, int scale, u16 color, u16 shadow);
int  sub_text_width(const char *s, int scale);
void sub_frame(int x, int y, int w, int h, u16 c);
void sub_sprite_fit(int id, int frame, int bx, int by, int bw, int bh, int maxScale);
bool tiles_load(const char *room);
void tiles_free(void);
void tiles_draw_quad(int x, int y, int cell, int z);
void gfx_reset_textures(void);

// utilidades matematicas (grados GM)
float lengthdir_x(float len, float dir);
float lengthdir_y(float len, float dir);
float point_direction(float x1, float y1, float x2, float y2);
float point_distance(float x1, float y1, float x2, float y2);
float angle_diff(float a, float b);
int irand(int n);

// lee paleta + pixeles de un .spr (descomprime si hdr[26] == 1); size = bytes sin comprimir
bool spr_body_read(FILE *f, int packed, u8 *dst, long size);
