// Pantalla inferior: fondo de mapa de bits 16 bpp (BG3 del motor secundario) bajo
// la consola de texto (BG0). Se dibuja en un bufer en RAM y se copia con sub_flush().
#include "hm.h"
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

u16 g_subbuf[256 * 192];

bool spr_body_read(FILE *f, int packed, u8 *dst, long size) {
    if (!packed) return fread(dst, 1, size, f) == (size_t)size;
    u32 cs = 0;
    if (fread(&cs, 4, 1, f) != 1) return false;
    u8 *c = malloc(cs);
    if (!c) return false;
    bool ok = fread(c, 1, cs, f) == cs;
    uLongf n = size;
    if (ok) ok = uncompress(dst, &n, c, cs) == Z_OK && (long)n == size;
    free(c);
    return ok;
}
#ifndef PC_BUILD
static u16 *g_subvram;
void sub_init(void) {
    videoSetModeSub(MODE_5_2D);
    vramSetBankC(VRAM_C_SUB_BG);
    // consola: mapa en 0 KB, fuente en 16 KB; bitmap en 32 KB (96 KB usados)
    consoleInit(NULL, 0, BgType_Text4bpp, BgSize_T_256x256, 0, 1, false, true);
    int bg = bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 2, 0);
    bgSetPriority(bg, 3);
    bgSetPriority(0, 0);
    g_subvram = bgGetGfxPtr(bg);
    memset(g_subbuf, 0, sizeof g_subbuf);
    sub_flush();
}
void sub_flush(void) {
    DC_FlushRange(g_subbuf, sizeof g_subbuf);
    dmaCopy(g_subbuf, g_subvram, sizeof g_subbuf);
}
void sub_flush_rect(int x, int y, int w, int h) {
    if (y < 0) { h += y; y = 0; }
    if (y + h > 192) h = 192 - y;
    if (h <= 0) return;
    (void)x; (void)w;  // filas completas: mas simple y rapido con DMA
    DC_FlushRange(g_subbuf + y * 256, h * 512);
    dmaCopy(g_subbuf + y * 256, g_subvram + y * 256, h * 512);
}
#endif

static inline u16 mix(u16 a, u16 b, int t, int n) {
    int r = ((a & 31) * (n - t) + (b & 31) * t) / n;
    int g = (((a >> 5) & 31) * (n - t) + ((b >> 5) & 31) * t) / n;
    int bl = (((a >> 10) & 31) * (n - t) + ((b >> 10) & 31) * t) / n;
    return r | g << 5 | bl << 10 | 0x8000;
}

void sub_gradient(int y0, int y1, u16 c0, u16 c1) {
    for (int y = y0; y < y1 && y < 192; y++) {
        u16 c = mix(c0, c1, y - y0, y1 - y0 > 1 ? y1 - y0 - 1 : 1);
        // lineas horizontales sutiles (estetica VHS)
        if ((y & 3) == 3) c = mix(c, 0, 1, 4);
        for (int x = 0; x < 256; x++) g_subbuf[y * 256 + x] = c;
    }
}

void sub_rect(int x, int y, int w, int h, u16 c, int alpha) {
    for (int j = y; j < y + h; j++) {
        if (j < 0 || j >= 192) continue;
        for (int i = x; i < x + w; i++) {
            if (i < 0 || i >= 256) continue;
            u16 *p = &g_subbuf[j * 256 + i];
            *p = alpha >= 31 ? (c | 0x8000) : mix(*p, c, alpha, 31);
        }
    }
}

void sub_frame(int x, int y, int w, int h, u16 c) {
    sub_rect(x, y, w, 2, c, 31);
    sub_rect(x, y + h - 2, w, 2, c, 31);
    sub_rect(x, y, 2, h, c, 31);
    sub_rect(x + w - 2, y, 2, h, c, 31);
}

// dibuja un frame de sprite ajustado (y centrado) dentro de la caja; maxScale en 1/256
// cache del ultimo sprite usado (cabecera, paleta y frames ya desempaquetados)
static int c_id = -1, c_nframes, c_w, c_h, c_tw, c_th, c_sc;
static u16 c_pal[256];
static u8 *c_pix;

void sub_sprite_fit(int id, int frame, int bx, int by, int bw, int bh, int maxScale) {
    if (id < 0) return;
    if (id == c_id && c_pix) goto draw;
    char p[48];
    sprintf(p, "nitro:/spr/%d.spr", id);
    FILE *f = fopen(p, "rb");
    if (!f) return;
    u8 h[28];
    fread(h, 1, 28, f);
    int nframes = h[4] | h[5] << 8, w = h[6] | h[7] << 8, hh = h[8] | h[9] << 8;
    int tw = 8 << h[14], th = 8 << h[15], sc = h[16] ? h[16] : 1;
    int sw = w / sc, sh = hh / sc;  // tamano almacenado
    static u16 pal[256];
    if (nframes <= 0) { fclose(f); return; }
    frame %= nframes;
    if (frame < 0) frame = 0;
    bool b4 = h[17] == 4;
    int fsz = b4 ? tw * th / 2 : tw * th;
    free(c_pix); c_pix = NULL; c_id = -1;
    // cuerpo entero (paleta + frames empaquetados)
    long body = 512 + (long)fsz * nframes;
    u8 *raw = malloc(body);
    if (!raw || !spr_body_read(f, h[26] == 1, raw, body)) { free(raw); fclose(f); return; }
    fclose(f);
    memcpy(pal, raw, 512);
    // si cabe (< 96 KB) se guardan todos los frames; si no, solo el pedido
    int keepAll = (long)tw * th * nframes <= 96 * 1024;
    int nf = keepAll ? nframes : 1;
    u8 *all = malloc((size_t)tw * th * nf);
    if (!all) { free(raw); return; }
    for (int k = 0; k < nf; k++) {
        u8 *pix = all + (size_t)k * tw * th;
        memcpy(pix, raw + 512 + (long)(keepAll ? k : frame) * fsz, fsz);
        if (b4)  // desempaquetar de atras hacia delante
            for (int i = fsz - 1; i >= 0; i--) { u8 v = pix[i]; pix[2 * i + 1] = v >> 4; pix[2 * i] = v & 15; }
    }
    free(raw);
    memcpy(c_pal, pal, sizeof c_pal);
    c_nframes = nf; c_w = w; c_h = hh; c_tw = tw; c_th = th; c_sc = sc;
    c_pix = all;
    c_id = keepAll ? id : -1;  // sin todos los frames no se reutiliza
    (void)sw; (void)sh;
draw:;
    w = c_w; hh = c_h; tw = c_tw; sc = c_sc;
    sw = w / sc; sh = hh / sc;
    u8 *pix = c_pix + (size_t)(c_nframes > 1 ? frame % c_nframes : 0) * c_tw * c_th;
    // escala respecto al tamano original (w x hh)
    int s = bw * 256 / w;
    if (bh * 256 / hh < s) s = bh * 256 / hh;
    if (s > maxScale) s = maxScale;
    if (s < 16) s = 16;
    int dw = w * s / 256, dh = hh * s / 256;
    int ox = bx + (bw - dw) / 2, oy = by + (bh - dh) / 2;
    for (int y = 0; y < dh; y++) {
        int yy = oy + y;
        if (yy < 0 || yy >= 192) continue;
        int v = y * sh / dh;
        for (int x = 0; x < dw; x++) {
            int xx = ox + x;
            if (xx < 0 || xx >= 256) continue;
            u8 ix = pix[v * tw + x * sw / dw];
            if (ix) g_subbuf[yy * 256 + xx] = c_pal[ix] | 0x8000;
        }
    }
}

// texto con la fuente bitmap del juego ("__font": ASCII 32..95, 16x16, idx1 relleno, idx2 contorno)
static u8 *f_pix;
static int f_tw, f_th, f_n = -1, f_id = -1;
static bool font_load(int id) {
    if (id == f_id && f_pix) return true;
    char p[48];
    sprintf(p, "nitro:/spr/%d.spr", id);
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    u8 h[28];
    fread(h, 1, 28, f);
    int n = h[4] | h[5] << 8, tw = 8 << h[14], th = 8 << h[15];
    bool b4 = h[17] == 4;
    int fsz = b4 ? tw * th / 2 : tw * th;
    long body = 512 + (long)fsz * n;
    u8 *raw = malloc(body);
    if (!raw || !spr_body_read(f, h[26] == 1, raw, body)) { free(raw); fclose(f); return false; }
    fclose(f);
    free(f_pix);
    f_pix = malloc((size_t)tw * th * n);
    if (!f_pix) { free(raw); return false; }
    for (int k = 0; k < n; k++) {
        u8 *pix = f_pix + (size_t)k * tw * th;
        memcpy(pix, raw + 512 + (long)k * fsz, fsz);
        if (b4) for (int i = fsz - 1; i >= 0; i--) { u8 v = pix[i]; pix[2 * i + 1] = v >> 4; pix[2 * i] = v & 15; }
    }
    free(raw);
    f_tw = tw; f_th = th; f_n = n; f_id = id;
    return true;
}

int sub_text_width(const char *s, int scale) { return (int)strlen(s) * 11 * scale / 256; }

void sub_text(int font, int x, int y, const char *s, int scale, u16 color, u16 shadow) {
    if (font < 0 || !font_load(font)) return;
    int dw = 16 * scale / 256, adv = 11 * scale / 256;
    if (dw < 4) return;
    for (int pass = shadow ? 0 : 1; pass < 2; pass++) {
        int off = pass ? 0 : (scale >= 256 ? 2 : 1);
        for (int i = 0; s[i]; i++) {
            int c = s[i];
            if (c >= 'a' && c <= 'z') c -= 32;
            if (c < 33 || c > 95 || c - 32 >= f_n) continue;
            u8 *g = f_pix + (size_t)(c - 32) * f_tw * f_th;
            int gx = x + i * adv + off, gy = y + off;
            for (int yy = 0; yy < dw; yy++) {
                int py = gy + yy;
                if (py < 0 || py >= 192) continue;
                int v = yy * 16 / dw;
                for (int xx = 0; xx < dw; xx++) {
                    int px = gx + xx;
                    if (px < 0 || px >= 256) continue;
                    u8 ix = g[v * f_tw + xx * 16 / dw];
                    if (!ix) continue;
                    g_subbuf[py * 256 + px] = (pass == 0 ? shadow : ix == 1 ? color : 0) | 0x8000;
                }
            }
        }
    }
}
