// Arnes de pruebas: ejecuta el juego con entradas guionizadas y guarda capturas.
// Uso: hmpc <nitrofiles> <guion> <salida_prefijo>
//   guion: "f0-f1:TECLAS[@tx,ty];..."  TECLAS separadas por ',' (UP,DOWN,LEFT,RIGHT,A,B,X,Y,L,R,START,SELECT,TOUCH)
//          y "shot:f1,f2,..." para capturas; "end:N" para terminar.
#include "nds.h"
#include "../source/hm.h"
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
void game_main(void);
void pc_save_frame(const char *path);

static const char *g_nitro; static char g_script[4096]; static const char *g_out;
static u32 g_held, g_prev, g_cur; static int g_f; static touchPosition g_touch;
static int g_shots[64], g_nshots, g_end = 600, g_every; static u32 g_everyKey;

#undef fopen
FILE *pc_fopen(const char *p, const char *m) {
    char buf[512];
    if (!strncmp(p, "nitro:/", 7)) { snprintf(buf, sizeof buf, "%s/%s", g_nitro, p + 7); p = buf; }
    else if (!strcmp(p, "/hmds.sav")) { snprintf(buf, sizeof buf, "%s.sav", g_out); p = buf; }
    return fopen(p, m);
}
// consola 32x24 como la de libnds (solo ESC[2J y ESC[f;cH)
static char g_grid[24][33]; static int g_cx, g_cy;
static void con_clear(void) { memset(g_grid, ' ', sizeof g_grid); for (int i = 0; i < 24; i++) g_grid[i][32] = 0; g_cx = g_cy = 0; }
static void con_put(char c) {
    if (c == '\n') { g_cx = 0; g_cy++; }
    else { if (g_cx >= 32) { g_cx = 0; g_cy++; } if (g_cy < 24) g_grid[g_cy][g_cx] = c; g_cx++; }
    if (g_cy >= 24) { memmove(g_grid[0], g_grid[1], 23 * 33); memset(g_grid[23], ' ', 32); g_cy = 23; }
}
int pc_iprintf(const char *fmt, ...) {
    static int init; if (!init) { con_clear(); init = 1; }
    va_list ap; va_start(ap, fmt);
    char tmp[1024]; int n = vsnprintf(tmp, sizeof tmp, fmt, ap); va_end(ap);
    for (char *c = tmp; *c; c++) {
        if (*c == 0x1b && c[1] == '[') {
            char *e = c + 2; while (*e && !((*e >= 'A' && *e <= 'Z') || (*e >= 'a' && *e <= 'z'))) e++;
            if (!*e) break;
            if (*e == 'J') con_clear();
            else if (*e == 'H') { int r = 0, col = 0; sscanf(c + 2, "%d;%d", &r, &col); g_cy = r; g_cx = col; }
            c = e; continue;
        }
        con_put(*c);
    }
    if (getenv("HMLOG")) fputs(tmp, stderr);
    return n;
}
void sub_init(void) {}
void sub_flush(void) {}
void sub_flush_rect(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
extern u16 g_subbuf[256 * 192];
static void save_sub(const char *path) {
    FILE *f = fopen(path, "wb"); fprintf(f, "P6 256 192 255\n");
    for (int i = 0; i < 256 * 192; i++) { u16 c = g_subbuf[i]; u8 rgb[3] = {(c & 31) << 3, ((c >> 5) & 31) << 3, ((c >> 10) & 31) << 3}; fwrite(rgb, 1, 3, f); }
    fclose(f);
}
static u32 keybit(const char *k) {
    static const char *N[] = {"A","B","SELECT","START","RIGHT","LEFT","UP","DOWN","R","L","X","Y","TOUCH"};
    for (int i = 0; i < 13; i++) if (!strcmp(k, N[i])) return 1u << i;
    return 0;
}
static void eval_script(void) {
    g_cur = 0;
    char s[4096]; strcpy(s, g_script);
    for (char *tok = strtok(s, ";"); tok; tok = strtok(NULL, ";")) {
        int a, b; char keys[256] = "";
        if (sscanf(tok, "%d-%d:%255s", &a, &b, keys) == 3 && g_f >= a && g_f < b) {
            char *at = strchr(keys, '@');
            if (at) { *at = 0; int tx, ty; sscanf(at + 1, "%d,%d", &tx, &ty); g_touch.px = tx; g_touch.py = ty; g_cur |= KEY_TOUCH; }
            for (char *k = strtok_r(keys, ",", &at); k; k = strtok_r(NULL, ",", &at)) g_cur |= keybit(k);
        }
    }
}
void scanKeys(void) { g_prev = g_held; eval_script(); if (g_every && g_f % g_every < 2) g_cur |= g_everyKey; g_held = g_cur; }
u32 keysHeld(void) { return g_held; }
u32 keysDown(void) { return g_held & ~g_prev; }
void touchRead(touchPosition *t) { *t = g_touch; }
void swiWaitForVBlank(void) {
    for (int i = 0; i < g_nshots; i++) if (g_shots[i] == g_f) {
        char p[512]; snprintf(p, sizeof p, "%s_%05d.ppm", g_out, g_f); pc_save_frame(p);
        snprintf(p, sizeof p, "%s_%05d_sub.ppm", g_out, g_f); save_sub(p);
        snprintf(p, sizeof p, "%s_%05d.txt", g_out, g_f);
        FILE *f = fopen(p, "w"); for (int i = 0; i < 24; i++) { fputs(g_grid[i], f); fputc('\n', f); } fclose(f);
    }
    g_f++;
    if (g_f >= g_end) { fprintf(stderr, "fin: %d frames\n", g_f); exit(0); }
}
int main(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "uso: hmpc nitro guion salida\n"); return 1; }
    g_nitro = argv[1]; g_out = argv[3];
    char s[4096]; strncpy(s, argv[2], 4095); g_script[0] = 0;
    for (char *tok = strtok(s, ";"); tok; tok = strtok(NULL, ";")) {
        if (!strncmp(tok, "shot:", 5)) { for (char *q = tok + 5; *q; ) { g_shots[g_nshots++] = strtol(q, &q, 10); if (*q == ',') q++; else break; } }
        else if (!strncmp(tok, "end:", 4)) g_end = atoi(tok + 4);
        else if (!strncmp(tok, "every:", 6)) { char k[32]; sscanf(tok + 6, "%d:%31s", &g_every, k); g_everyKey = keybit(k); }
        else { strcat(g_script, tok); strcat(g_script, ";"); }
    }
    srand(1234);
    gfx_init();
    gfx_load_tables();
    game_main();
    return 0;
}
