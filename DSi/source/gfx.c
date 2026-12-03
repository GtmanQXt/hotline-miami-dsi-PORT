// Render: motor 3D del DS en proyeccion ortografica. Cada sprite/tile = 1 quad.
#include "hm.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

ObjDef *g_objs;
int g_nobjs;
Sprite *g_sprites;
int g_nsprites;
static char (*g_sprnames)[40];
u32 g_frame;

static int g_polyid;
static long g_ramUsed, g_ramBudget = 1024 * 1024;  // cache de sprites en RAM
// presupuesto de geometria: el DS admite 2048 poligonos / 6144 vertices por frame;
// por encima se pierden poligonos al azar. Se descartan antes las sombras y se pone un tope.
static int g_quads;
#define QUAD_SHADOW_LIMIT 1300
#define QUAD_HARD_LIMIT 1900

void gfx_init(void) {
    videoSetMode(MODE_0_3D);
    vramSetBankA(VRAM_A_TEXTURE);
    vramSetBankB(VRAM_B_TEXTURE);
    vramSetBankD(VRAM_D_TEXTURE);
    vramSetBankE(VRAM_E_TEX_PALETTE);
    glInit();
    // cache de sprites en RAM: la DSi tiene 16 MB, la DS 4 MB
    g_ramBudget = isDSiMode() ? 6 * 1024 * 1024 : 1024 * 1024;
    glEnable(GL_TEXTURE_2D | GL_BLEND);
    glClearColor(0, 0, 0, 31);
    glClearPolyID(63);
    glClearDepth(GL_MAX_DEPTH);
    glViewport(0, 0, 255, 191);
}

static FILE *nopen(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) iprintf("Falta %s\n", path);
    return f;
}

void gfx_load_tables(void) {
    FILE *f = nopen("nitro:/objects.bin");
    char magic[4];
    u16 n;
    fread(magic, 1, 4, f);
    fread(&n, 2, 1, f);
    g_nobjs = n;
    g_objs = calloc(n, sizeof(ObjDef));
    for (int i = 0; i < n; i++) {
        u8 b[40];
        fread(b, 1, 40, f);
        g_objs[i].cls = b[0];
        g_objs[i].flags = b[1];
        g_objs[i].sprite = (s16)(b[2] | b[3] << 8);
        g_objs[i].mask = (s16)(b[4] | b[5] << 8);
        g_objs[i].depth = (s16)(b[6] | b[7] << 8);
        memcpy(g_objs[i].name, b + 8, 32);
        g_objs[i].name[31] = 0;
    }
    fclose(f);
    // nombres de sprites
    f = nopen("nitro:/sprites.txt");
    int cap = 64;
    g_sprnames = malloc(cap * 40);
    char line[64];
    g_nsprites = 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0]) continue;
        if (g_nsprites == cap) { cap *= 2; g_sprnames = realloc(g_sprnames, cap * 40); }
        strncpy(g_sprnames[g_nsprites++], line, 39);
    }
    fclose(f);
    g_sprites = calloc(g_nsprites, sizeof(Sprite));
    for (int i = 0; i < g_nsprites; i++) g_sprites[i].pal = -1;
}

int spr_find(const char *name) {
    for (int i = 0; i < g_nsprites; i++)
        if (!strcmp(g_sprnames[i], name)) return i;
    return -1;
}

// ---------------------------------------------------------------- paletas
// Gestion propia de la VRAM de paletas (banco E, 64 KB): libnds no avisa cuando se
// llena y los sprites acaban usando la paleta de otro (colores rotos).
//   [0, 40 KB): 80 ranuras de 256 colores (512 B)   [40, 64 KB): 768 ranuras de 16 colores (32 B)
#define PAL8_N 80
#define PAL4_N 768
#define PAL4_BASE (40 * 1024)
static u8 g_pal8[PAL8_N], g_pal4[PAL4_N];
static int g_tilePal = -1;

static int pal_alloc(int bpp) {
    u8 *t = bpp == 4 ? g_pal4 : g_pal8;
    int n = bpp == 4 ? PAL4_N : PAL8_N;
    for (int i = 0; i < n; i++) if (!t[i]) { t[i] = 1; return i; }
    return -1;
}
static void pal_free(int bpp, int slot) {
    if (slot < 0) return;
    (bpp == 4 ? g_pal4 : g_pal8)[slot] = 0;
}
static inline u32 pal_addr(int bpp, int slot) { return bpp == 4 ? PAL4_BASE + slot * 32 : slot * 512; }
static void pal_upload(int bpp, int slot, const u16 *pal) {
    int n = bpp == 4 ? 16 : 256;
    vramSetBankE(VRAM_E_LCD);
    vu16 *dst = (vu16 *)VRAM_E + pal_addr(bpp, slot) / 2;
    for (int i = 0; i < n; i++) dst[i] = pal[i];
    vramSetBankE(VRAM_E_TEX_PALETTE);
}
static inline void pal_bind(int bpp, int slot) { GFX_PAL_FORMAT = pal_addr(bpp, slot) >> 4; }

// ---------------------------------------------------------------- sprites
// Dos niveles de cache:
//  * RAM: paleta + pixeles de todos los frames, leidos de NitroFS una sola vez y conservados
//    entre escenas (LRU con presupuesto). Se precargan al cambiar de escena.
//  * VRAM: solo los frames que de verdad se dibujan (una textura por frame, subida desde RAM
//    al primer uso). Antes se subian todos los frames de golpe (p. ej. sprWeapons, 35 frames).

static inline int spr_fsz(const Sprite *s) {
    int tw = 8 << s->twlog, th = 8 << s->thlog;
    return s->bpp == 4 ? tw * th / 2 : tw * th;
}

static void spr_unload(Sprite *s) {  // libera la VRAM (texturas y paleta); la RAM se conserva
    if (!s->loaded) return;
    pal_free(s->bpp, s->pal);
    s->pal = -1;
    for (int i = 0; i < s->nframes; i++) if (s->tex[i]) glDeleteTextures(1, &s->tex[i]);
    free(s->tex);
    s->tex = NULL;
    s->loaded = false;
}

// libera la VRAM del sprite menos usado recientemente (nunca uno dibujado en los 2 ultimos frames)
static bool spr_evict(void) {
    int best = -1;
    u32 bestAge = 0;
    for (int i = 0; i < g_nsprites; i++) {
        Sprite *s = &g_sprites[i];
        if (!s->loaded) continue;
        u32 age = g_frame - s->lastUse;
        if (age > 2 && age >= bestAge) { bestAge = age; best = i; }
    }
    if (best < 0) return false;
    spr_unload(&g_sprites[best]);
    return true;
}

static void ram_free(Sprite *s) {
    if (!s->ram) return;
    free(s->ram);
    s->ram = NULL;
    g_ramUsed -= s->ramSize;
}
// libera la RAM del sprite menos usado (las texturas ya subidas siguen valiendo)
static bool ram_evict(int keep) {
    int best = -1;
    u32 bestAge = 0;
    for (int i = 0; i < g_nsprites; i++) {
        Sprite *s = &g_sprites[i];
        if (!s->ram || i == keep) continue;
        u32 age = g_frame - s->ramUse;
        if (age >= bestAge) { bestAge = age; best = i; }
    }
    if (best < 0) return false;
    ram_free(&g_sprites[best]);
    return true;
}

static FILE *spr_open_hdr(int id) {
    Sprite *s = &g_sprites[id];
    char path[64];
    sprintf(path, "nitro:/spr/%d.spr", id);
    FILE *f = fopen(path, "rb");
    if (!f) { s->failed = true; return NULL; }
    u8 hdr[28];
    fread(hdr, 1, 28, f);
    s->nframes = hdr[4] | hdr[5] << 8;
    s->w = hdr[6] | hdr[7] << 8;
    s->h = hdr[8] | hdr[9] << 8;
    s->xorig = (s16)(hdr[10] | hdr[11] << 8);
    s->yorig = (s16)(hdr[12] | hdr[13] << 8);
    s->twlog = hdr[14];
    s->thlog = hdr[15];
    s->scale = hdr[16] ? hdr[16] : 1;
    s->bpp = hdr[17] == 4 ? 4 : 8;
    s->packed = hdr[26] == 1;
    s->bbl = (s16)(hdr[18] | hdr[19] << 8);
    s->bbt = (s16)(hdr[20] | hdr[21] << 8);
    s->bbr = (s16)(hdr[22] | hdr[23] << 8);
    s->bbb = (s16)(hdr[24] | hdr[25] << 8);
    s->hdr = true;
    return f;
}

Sprite *spr_info(int id) {
    if (id < 0 || id >= g_nsprites) return NULL;
    Sprite *s = &g_sprites[id];
    if (!s->hdr) {
        FILE *f = spr_open_hdr(id);
        if (!f) return NULL;
        fclose(f);
    }
    return s;
}

// lee paleta + pixeles a RAM (una lectura); true si quedan disponibles
static bool spr_ram(int id) {
    Sprite *s = &g_sprites[id];
    s->ramUse = g_frame;
    if (s->ram) return true;
    if (s->failed) return false;
    FILE *f = spr_open_hdr(id);
    if (!f) return false;
    long size = 512 + (long)spr_fsz(s) * s->nframes;
    while (g_ramUsed + size > g_ramBudget && ram_evict(id)) {}
    u8 *m = malloc(size);
    while (!m && ram_evict(id)) m = malloc(size);
    if (!m) { fclose(f); return false; }
    bool ok = spr_body_read(f, s->packed, m, size);
    fclose(f);
    if (!ok) { free(m); s->failed = true; return false; }
    s->ram = m;
    s->ramSize = size;
    g_ramUsed += size;
    return true;
}

void spr_preload(int id) {
    if (id < 0 || id >= g_nsprites) return;
    spr_ram(id);
}

// prepara el sprite en VRAM: ranura de paleta y tabla de texturas (los frames se suben al dibujarlos)
static bool spr_load(int id) {
    Sprite *s = &g_sprites[id];
    if (!spr_ram(id)) return false;
    s->pal = pal_alloc(s->bpp);
    while (s->pal < 0 && spr_evict()) s->pal = pal_alloc(s->bpp);
    if (s->pal < 0) return false;  // sin ranura este frame: se reintenta el siguiente
    pal_upload(s->bpp, s->pal, (const u16 *)s->ram);
    s->tex = calloc(s->nframes, sizeof(int));
    s->loaded = true;
    return true;
}

static int spr_upload(Sprite *s, int frame) {
    int t = 0;
    glGenTextures(1, &t);
    glBindTexture(0, t);
    const u8 *px = s->ram + 512 + (long)spr_fsz(s) * frame;
    int tries = 0;
    while (!glTexImage2D(0, 0, s->bpp == 4 ? GL_RGB16 : GL_RGB256, s->twlog, s->thlog, 0,
                         TEXGEN_TEXCOORD | GL_TEXTURE_COLOR0_TRANSPARENT, (u8 *)px)) {
        // spr_evict nunca libera este sprite: se esta usando en este frame
        if (++tries > 64 || !spr_evict()) { glDeleteTextures(1, &t); return 0; }
        glBindTexture(0, t);
    }
    s->tex[frame] = t;
    return t;
}

// textura del frame (subida desde RAM la primera vez); 0 si no hay sitio en VRAM.
// Los sprites pequenos (<= 32 KB) suben todos sus frames de una vez; los grandes, frame a frame.
static int spr_frame_tex(int id, int frame) {
    Sprite *s = &g_sprites[id];
    if (s->tex[frame]) return s->tex[frame];
    if (!spr_ram(id)) return 0;
    if ((long)spr_fsz(s) * s->nframes <= 32 * 1024) {
        for (int k = 0; k < s->nframes; k++) if (!s->tex[k] && !spr_upload(s, k)) break;
        return s->tex[frame];
    }
    return spr_upload(s, frame);
}

Sprite *spr_get(int id) {
    if (id < 0 || id >= g_nsprites) return NULL;
    Sprite *s = &g_sprites[id];
    if (s->failed) return NULL;
    s->lastUse = g_frame;
    if (!s->loaded && !spr_load(id)) return NULL;
    return s;
}

void gfx_reset_textures(void) {
    for (int i = 0; i < g_nsprites; i++) { spr_unload(&g_sprites[i]); g_sprites[i].failed = false; }
    tiles_free();
}

void gfx_begin_frame(int camx, int camy, int angle, u16 clear) {
    glClearColor(clear & 31, (clear >> 5) & 31, (clear >> 10) & 31, 31);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    // proyeccion en unidades "raw" (1 = 1 pixel de mundo), z en [-4096, 4096]
    glOrthof32(0, VIEW_W, VIEW_H, 0, -4096 * 4096, 4096 * 4096);
    if (angle) {
        glTranslatef32(VIEW_W / 2, VIEW_H / 2, 0);
        glRotateZi(degreesToAngle(angle));
        glTranslatef32(-VIEW_W / 2, -VIEW_H / 2, 0);
    }
    glTranslatef32(-camx, -camy, 0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    g_polyid = 0;
    g_quads = 0;
}

void gfx_end_frame(void) {
    glFlush(GL_TRANS_MANUALSORT);
}

static inline void quad(int x0, int y0, int x1, int y1, int u0, int v0, int u1, int v1) {
    glBegin(GL_QUAD);
    glTexCoord2t16(inttot16(u0), inttot16(v0)); glVertex3v16(x0, y0, 0);
    glTexCoord2t16(inttot16(u0), inttot16(v1)); glVertex3v16(x0, y1, 0);
    glTexCoord2t16(inttot16(u1), inttot16(v1)); glVertex3v16(x1, y1, 0);
    glTexCoord2t16(inttot16(u1), inttot16(v0)); glVertex3v16(x1, y0, 0);
    glEnd();
}

static void polyfmt(int alpha) {
    if (alpha < 31) g_polyid = (g_polyid + 1) & 31;
    glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(alpha < 31 ? 32 + g_polyid : 0));
}

void draw_sprite(int id, int frame, int x, int y, int xs256, int ys256, int angDeg,
                 int z, int alpha, u16 color) {
    if (g_quads >= QUAD_HARD_LIMIT || (color == 0 && alpha < 31 && g_quads >= QUAD_SHADOW_LIMIT)) return;
    Sprite *s = spr_get(id);
    if (!s || !s->tex) return;
    if (frame < 0) frame = 0;
    frame %= s->nframes;
    int t = spr_frame_tex(id, frame);
    if (!t) return;
    g_quads++;
    glBindTexture(0, t);
    pal_bind(s->bpp, s->pal);
    polyfmt(alpha);
    glColor(color);
    glPushMatrix();
    glTranslatef32(x, y, z * 4096);
    if (angDeg) glRotateZi(-degreesToAngle(angDeg));
    if (xs256 != 256 || ys256 != 256) glScalef32(xs256 << 4, ys256 << 4, 4096);
    int sc = s->scale;
    quad(-s->xorig, -s->yorig, s->w - s->xorig, s->h - s->yorig,
         0, 0, s->w / sc, s->h / sc);
    glPopMatrix(1);
}

void draw_rect(int x, int y, int w, int h, int z, u16 color, int alpha) {
    if (g_quads >= QUAD_HARD_LIMIT) return;
    g_quads++;
    glBindTexture(0, 0);
    polyfmt(alpha);
    glColor(color);
    glPushMatrix();
    glTranslatef32(x, y, z * 4096);
    glBegin(GL_QUAD);
    glVertex3v16(0, 0, 0);
    glVertex3v16(0, h, 0);
    glVertex3v16(w, h, 0);
    glVertex3v16(w, 0, 0);
    glEnd();
    glPopMatrix(1);
}

// rectangulo sin textura con degradado vertical (color por vertice)
void draw_gradient(int x, int y, int w, int h, int z, u16 ctop, u16 cbot) {
    glBindTexture(0, 0);
    polyfmt(31);
    glPushMatrix();
    glTranslatef32(x, y, z * 4096);
    glBegin(GL_QUAD);
    glColor(ctop); glVertex3v16(0, 0, 0);
    glColor(cbot); glVertex3v16(0, h, 0);
    glColor(cbot); glVertex3v16(w, h, 0);
    glColor(ctop); glVertex3v16(w, 0, 0);
    glEnd();
    glPopMatrix(1);
    glColor(0x7FFF);
}

void draw_bar(int x, int y, int len, int thick, int angDeg, int z, u16 color, int alpha) {
    if (g_quads >= QUAD_HARD_LIMIT) return;
    g_quads++;
    glBindTexture(0, 0);
    polyfmt(alpha);
    glColor(color);
    glPushMatrix();
    glTranslatef32(x, y, z * 4096);
    if (angDeg) glRotateZi(-degreesToAngle(angDeg));
    int t0 = -thick / 2, t1 = thick - thick / 2;
    glBegin(GL_QUAD);
    glVertex3v16(0, t0, 0);
    glVertex3v16(0, t1, 0);
    glVertex3v16(len, t1, 0);
    glVertex3v16(len, t0, 0);
    glEnd();
    glPopMatrix(1);
}

// ---------------------------------------------------------------- tiles
static int g_tileTex = -1;
static int g_tileH;

void tiles_free(void) {
    if (g_tileTex >= 0) glDeleteTextures(1, &g_tileTex);
    g_tileTex = -1;
    pal_free(8, g_tilePal);
    g_tilePal = -1;
}

bool tiles_load(const char *room) {
    tiles_free();
    char path[96];
    sprintf(path, "nitro:/rm/%s.til", room);
    FILE *f = nopen(path);
    if (!f) return false;
    u8 hdr[8];
    fread(hdr, 1, 8, f);
    int w = hdr[4] | hdr[5] << 8, h = hdr[6] | hdr[7] << 8;
    static u16 pal[256];
    fread(pal, 2, 256, f);
    u8 *buf = malloc(w * h);
    fread(buf, 1, w * h, f);
    fclose(f);
    glGenTextures(1, &g_tileTex);
    glBindTexture(0, g_tileTex);
    int hl = 0;
    while ((8 << hl) < h) hl++;
    while (!glTexImage2D(0, 0, GL_RGB256, TEXTURE_SIZE_256, hl, 0,
                         TEXGEN_TEXCOORD | GL_TEXTURE_COLOR0_TRANSPARENT, buf)) {
        if (!spr_evict()) break;
        glBindTexture(0, g_tileTex);
    }
    g_tilePal = pal_alloc(8);
    while (g_tilePal < 0 && spr_evict()) g_tilePal = pal_alloc(8);
    if (g_tilePal >= 0) pal_upload(8, g_tilePal, pal);
    free(buf);
    g_tileH = h;
    return true;
}

void tiles_draw_quad(int x, int y, int cell, int z) {
    if (g_quads >= QUAD_HARD_LIMIT) return;
    g_quads++;
    glBindTexture(0, g_tileTex);
    if (g_tilePal >= 0) pal_bind(8, g_tilePal);
    int u = (cell & 15) * 16, v = (cell >> 4) * 16;
    glPushMatrix();
    glTranslatef32(x, y, z * 4096);
    quad(0, 0, 16, 16, u, v, u + 16, v + 16);
    glPopMatrix(1);
}

// ---------------------------------------------------------------- math
#define DEG2RAD 0.017453292f
float lengthdir_x(float len, float dir) { return len * cosf(dir * DEG2RAD); }
float lengthdir_y(float len, float dir) { return -len * sinf(dir * DEG2RAD); }
float point_direction(float x1, float y1, float x2, float y2) {
    float d = atan2f(-(y2 - y1), x2 - x1) / DEG2RAD;
    return d < 0 ? d + 360 : d;
}
float point_distance(float x1, float y1, float x2, float y2) {
    return sqrtf((x2 - x1) * (x2 - x1) + (y2 - y1) * (y2 - y1));
}
float angle_diff(float a, float b) {
    float d = fmodf(a - b + 540.0f, 360.0f) - 180.0f;
    return d;
}
int irand(int n) { return n > 0 ? rand() % n : 0; }
