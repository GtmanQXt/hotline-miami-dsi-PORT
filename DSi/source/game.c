// Logica de juego del vertical slice: rooms, colision, jugador, enemigos,
// armas, puertas y transiciones. Reimplementacion propia en C.
#include "hm.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stddef.h>
#include <fat.h>
#include "audio.h"

// ================================================================ datos room
typedef struct {
    u16 obj;
    s16 x, y, xs, ys, ang;
    u16 idx, flags;
    s16 spr;  // sprite_index sobrescrito en el codigo de instancia (-1 = el del objeto)
    u8 cls;
} Inst;

typedef struct { s16 x, y; u16 cell; s16 z; } Tile;
static int tile_cmp(const void *a, const void *b);

typedef struct { float a, av, rest; int len; } Door;

static char g_roomNames[160][40];
// capitulos (chapters.txt): nombre, primera room, numero de rooms
#define MAXCH 32
static char g_chName[MAXCH][24];
static int g_chStart[MAXCH], g_chCount[MAXCH], g_nch, g_chapter;
static char g_chMusic[MAXCH][24];
// mascaras (masks.txt): nombre y capitulo que la desbloquea
#define MAXMASK 32
static char g_maskName[MAXMASK][20];
static int g_maskUnlock[MAXMASK], g_nmasks, g_mask;
static int g_extraHits;  // mascaras que permiten aguantar un golpe
// secretos: piezas del puzle (objToken, 16) y mascaras escondidas (objSecretMask)
static u16 g_letters;
static u32 g_smask;
static int g_secInst[16], g_secId[16], g_nsec;
static int g_sewerRet = -1;   // en la alcantarilla secreta: piso al que volver
static int g_manhole = -1;    // instancia de la tapa (objSecretSewer) en el piso actual  // instancia y (pieza | 0x100 + mascara)
static int g_nrooms, g_room;
static int g_rw, g_rh;
static u16 g_bgcol;
static Tile *g_tiles;
static int g_ntiles;
static Inst *g_insts;
static int g_ninsts;
static Door *g_doors;  // paralelo a g_insts (solo usado si cls == C_DOOR)

// rejilla de colision 4x4 px: bit0 bloquea vista/balas, bit1 bloquea movimiento
#define GRID 4
static u8 *g_grid;
static int g_gw, g_gh;

// ================================================================ armas
typedef struct {
    const char *pwalk, *pattack, *ewalk, *eattack;
    bool gun;
    int ammo, delay, pellets, spread;
} WeaponDef;

// indices = image_index de sprWeapons / scrCurrentWeapon del original
#define NWEAP 17
static const WeaponDef WEAP[NWEAP] = {
    {"sprPWalkM16", "sprPAttackM16", "sprEWalkM16", "sprEAttackM16", true, 24, 6, 1, 4},
    {"sprPWalkShotgun", "sprPAttackShotgun", "sprEWalkShotgun", "sprEAttackShotgun", true, 6, 30, 6, 22},
    {"sprPWalkClub", "sprPAttackClub", "sprEWalkClub", "sprEAttackClub", false, 0, 0, 0, 0},
    {"sprPWalkPipe", "sprPAttackPipe", "sprEWalkPipe", "sprEAttackPipe", false, 0, 0, 0, 0},
    {"sprPWalkBat", "sprPAttackBat", "sprEWalkBat", "sprEAttackBat", false, 0, 0, 0, 0},
    {"sprPWalkKnife", "sprPAttackKnife", "sprEWalkKnife", "sprEAttackKnife", false, 0, 0, 0, 0},
    {"sprPWalkDoubleBarrel", "sprPAttackDoubleBarrel1", "sprEWalkDoubleBarrel", "sprEAttackShotgun", true, 2, 20, 8, 26},
    {"sprPWalkSilencer", "sprPAttackSilencer", "sprEWalkSilencer", "sprEAttackM16", true, 13, 12, 1, 3},
    {"sprPWalkSword", "sprPAttackSword", "sprEWalkKnife", "sprEAttackKnife", false, 0, 0, 0, 0},
    {"sprPWalkUzi", "sprPAttackUzi", "sprEWalkM16", "sprEAttackM16", true, 30, 4, 1, 8},
    {"sprPWalkMagnum", "sprPAttackMagnum", "sprEWalkSilencer", "sprEAttackM16", true, 6, 18, 1, 1},
    {"sprPWalkScorpion", "sprPAttackScorpion", "sprEWalkM16", "sprEAttackM16", true, 20, 5, 1, 6},
    {"sprPWalkMP5", "sprPAttackMP5", "sprEWalkM16", "sprEAttackM16", true, 30, 5, 1, 5},
    {"sprPWalkPool", "sprPAttackPool", "sprEWalkClub", "sprEAttackClub", false, 0, 0, 0, 0},
    {"sprPWalkPoolBroke", "sprPAttackPoolBroke", "sprEWalkKnife", "sprEAttackKnife", false, 0, 0, 0, 0},
    {"sprPWalkAxe", "sprPAttackAxe", "sprEWalkBat", "sprEAttackBat", false, 0, 0, 0, 0},
    {"sprPWalkNightStick", "sprPAttackNightStick", "sprEWalkClub", "sprEAttackClub", false, 0, 0, 0, 0},
};
static int SPW[NWEAP][4];  // ids de sprite resueltos
// armas iniciales que se desbloquean con la suma de los records de todos los capitulos
static const struct { int w; int pts; } LOADOUT[] = {
    {-1, 0}, {2, 30000}, {4, 80000}, {5, 150000}, {3, 250000}, {7, 400000}, {15, 550000}, {1, 750000}, {8, 1000000}};
#define NLOAD (int)(sizeof LOADOUT / sizeof *LOADOUT)
static int g_load;  // indice en LOADOUT
static int mask_weapon(int m) {
    static const struct { int mask, w; } START[] = {{6, 5}, {7, 4}, {15, 8}, {16, 1}, {19, 15}, {23, 3}, {24, 10}, {25, 9}};
    for (unsigned k = 0; k < sizeof START / sizeof *START; k++)
        if (m == START[k].mask) return START[k].w;
    return -1;
}
static int S_PUNCHW, S_PUNCHA, S_LEGS, S_ELEGS, S_WEAPONS, S_BULLET, S_EUNARMED,
    S_EBACK, S_EFRONT, S_EBACKMG, S_EBACKSG, S_EBACKCUT, S_PDEAD, S_PDEADMG, S_POOL;

// ================================================================ entidades
enum { E_IDLE, E_PATROL, E_CHASE, E_SEARCH, E_KO, E_DEAD };
enum { K_NORMAL, K_DOG, K_FAT, K_POLICE, K_BOSS1, K_BOSS2, K_BOSS4, K_GUARD, K_PANTHER };
static int S_DOGWALK, S_DOGRUN, S_DOGDEADB, S_DOGDEADC, S_DOGDEADS, S_FATWALK, S_FATLEGS, S_FATATT,
    S_FATDEAD, S_POLM16, S_POLSG, S_POLGUN, S_POLNS, S_POLUN, S_POLATTNS, S_POLLEGS, S_POLKO, S_POLMG, S_POLSGD;

typedef struct {
    float x, y, dir;
    int state, weapon, timer, reload, react, attack;
    float anim, legs;
    float lx, ly;  // ultima posicion vista del jugador
    float wx, wy;  // siguiente punto de la ruta
    bool hasWp;
    int idleSprite;
    int kind, hp;
    bool required;  // cuenta para despejar el piso (alcanzable desde el inicio)
    int deadSprite, deadFrame;
    bool active;
    bool seesCache;
    int phase, stun, hits;  // jefes: fase, aturdimiento, golpes recibidos
    int stuck;  // frames casi sin avanzar queriendo moverse
    float orbit;
} Enemy;
static bool boss_hit(Enemy *e, int how, float fromDir);
static int S_B1WALK, S_B1ATT, S_B1TAUNT, S_FATLEGS2, S_B2WALK, S_B2WALKC, S_B2ATT, S_B2COMP, S_B2DODGE, S_BIKERLEGS,
    S_B2CORPSE, S_B4IDLE, S_B4SHOOT, S_B4GUNS, S_B4DIE, S_B4RELOAD, S_BGATT, S_BGLEGS, S_BGKO, S_PANWALK, S_PANRUN,
    S_PANSIT, S_PANDEAD;

typedef struct { float x, y, dx, dy; int life; bool player; } Bullet;
typedef struct { float x, y, dx, dy, rot; int weapon, ammo; bool flying; bool active; } Pickup;
typedef struct { s16 x, y, spr, frame, ang; } Decal;

#define MAXE 64
#define MAXB 96
#define MAXP 48
#define MAXD 128
static Enemy E[MAXE];
static int g_nenemies;
static Bullet B[MAXB];
static Pickup P[MAXP];
static Decal D[MAXD];
static int g_ndecals;

static struct {
    float x, y, dir, vx, vy, legs, anim;
    int weapon, ammo, attack, reload;
    bool alive;
    int deadSpr;
} PL;

static float g_camx, g_camy;
static int g_shake;
static bool g_clear;
static bool g_exitArmed;
static bool g_hasExit;
static float g_exitX, g_exitY;  // punto de salida alcanzable (junto a la escalera)
static int g_clearTimer;  // el jugador se ha alejado de la escalera por la que entro
static int g_score, g_combo, g_comboTimer;
// estadisticas del capitulo (para las bonificaciones y la nota final)
static struct { int kills, maxCombo, frames, bold, moving, enemies; u32 weapons; } ST;
static const char *GRADE_NAME[7] = {"-", "F", "D", "C", "B", "A", "A+"};
// opcion de apuntado: sin ayuda, ayuda al atacar, automatico (apunta solo al enemigo mas cercano)
enum { AIM_OFF, AIM_ASSIST, AIM_AUTO };
static int g_aimMode = 1;
static int g_aimTarget = -1;
// ---- botones configurables: accion -> boton fisico (indice en BTN)
enum { ACT_ATTACK, ACT_PICK, ACT_AIMUP, ACT_AIMDOWN, ACT_AIMLEFT, ACT_AIMRIGHT, NACT };
static const u32 BTN[6] = {KEY_A, KEY_B, KEY_X, KEY_Y, KEY_L, KEY_R};
static const char *BTN_NAME[6] = {"A", "B", "X", "Y", "L", "R"};
// "tecla logica" que entiende el juego para cada accion (los defectos de siempre)
static const u32 ACT_LOGIC[NACT] = {KEY_R, KEY_L, KEY_X, KEY_B, KEY_Y, KEY_A};
static const u8 KEYS_DEFAULT[NACT] = {5, 4, 2, 1, 3, 0};
static u8 g_keys[NACT] = {5, 4, 2, 1, 3, 0};
// traduce los botones fisicos pulsados a las teclas logicas del juego
static u32 remap_keys(u32 phys) {
    u32 out = phys & ~(KEY_A | KEY_B | KEY_X | KEY_Y | KEY_L | KEY_R);
    for (int a = 0; a < NACT; a++) if (phys & BTN[g_keys[a]]) out |= ACT_LOGIC[a];
    return out;
}
static int g_hitstop;     // congelar unos frames al matar (impacto)
static int g_execute;     // frames bloqueado rematando a un enemigo
static float g_lookx, g_looky;  // desplazamiento de camara al mirar con el stylus
static int S_SHELL[3], S_SPLAT[3];
static int g_muzzle;      // destello del disparo
// textos flotantes "+500PTS"
typedef struct { float x, y; int val, t; } Popup;
static Popup g_pop[8];
static void popup(float x, float y, int val) {
    for (int i = 0; i < 8; i++) if (g_pop[i].t <= 0) { g_pop[i] = (Popup){x, y, val, 70}; return; }
}
static int g_hudDirty;
static char g_msg[40];
static int g_msgTimer;

// ================================================================ colision
static inline int gcell(int x, int y) {
    x /= GRID; y /= GRID;
    if (x < 0 || y < 0 || x >= g_gw || y >= g_gh) return 3;
    return g_grid[y * g_gw + x];
}

static bool inst_bbox(const Inst *in, int *x0, int *y0, int *x1, int *y1);
static void grid_build(void);
static void add_glass_shards(int x0, int y0, int x1, int y1);
static void grid_fill(int x0, int y0, int x1, int y1, u8 bits) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    for (int y = y0 / GRID; y <= (y1 - 1) / GRID; y++)
        for (int x = x0 / GRID; x <= (x1 - 1) / GRID; x++)
            if (x >= 0 && y >= 0 && x < g_gw && y < g_gh) g_grid[y * g_gw + x] |= bits;
}

// caja del sprite/mascara de una instancia
static bool inst_bbox(const Inst *in, int *x0, int *y0, int *x1, int *y1) {
    const ObjDef *o = &g_objs[in->obj];
    int sid = o->mask >= 0 ? o->mask : o->sprite;
    Sprite *s = spr_info(sid);
    if (!s) return false;
    float xs = in->xs / 256.0f, ys = in->ys / 256.0f;
    float a = (s->bbl - s->xorig) * xs, b = (s->bbr + 1 - s->xorig) * xs;
    float c = (s->bbt - s->yorig) * ys, d = (s->bbb + 1 - s->yorig) * ys;
    *x0 = in->x + (int)fminf(a, b); *x1 = in->x + (int)fmaxf(a, b);
    *y0 = in->y + (int)fminf(c, d); *y1 = in->y + (int)fmaxf(c, d);
    return true;
}

// rejilla a partir de muros, solidos y cristales intactos
static void grid_build(void) {
    memset(g_grid, 0, g_gw * g_gh);
    for (int i = 0; i < g_ninsts; i++) {
        Inst *in = &g_insts[i];
        int x0, y0, x1, y1;
        if (in->cls != C_WALL && in->cls != C_SOLID && in->cls != C_GLASS) continue;
        if (!inst_bbox(in, &x0, &y0, &x1, &y1)) continue;
        // muros: bloquean vista, balas y paso; solidos y cristales: solo el paso
        grid_fill(x0, y0, x1, y1, in->cls == C_WALL ? 3 : 2);
    }
}

// rompe el cristal que toque (x,y); devuelve true si rompio alguno
static int *g_glassList, g_nglass;   // indices de cristales (precalculado al cargar)
static int *g_doorList, g_ndoorList;
static bool glass_break_at(float x, float y, int r) {
    bool any = false;
    for (int gi = 0; gi < g_nglass; gi++) {
        int i = g_glassList[gi];
        Inst *in = &g_insts[i];
        if (in->cls != C_GLASS) continue;
        int x0, y0, x1, y1;
        if (!inst_bbox(in, &x0, &y0, &x1, &y1)) continue;
        if (x + r < x0 || x - r > x1 || y + r < y0 || y - r > y1) continue;
        in->cls = C_NONE;
        add_glass_shards(x0, y0, x1, y1);
        any = true;
    }
    if (any) grid_build();
    return any;
}

// caja 12x12 centrada (cuerpos)
static bool box_free(float x, float y, int r) {
    int x0 = (int)x - r, x1 = (int)x + r, y0 = (int)y - r, y1 = (int)y + r;
    for (int yy = y0; yy <= y1; yy += GRID)
        for (int xx = x0; xx <= x1; xx += GRID)
            if (gcell(xx, yy) & 2) return false;
    if (gcell(x1, y1) & 2) return false;
    if (gcell(x1, y0) & 2) return false;
    if (gcell(x0, y1) & 2) return false;
    return true;
}

static void move_body(float *x, float *y, float dx, float dy, int r) {
    if (box_free(*x + dx, *y, r)) *x += dx;
    if (box_free(*x, *y + dy, r)) *y += dy;
}

static bool line_clear(float x0, float y0, float x1, float y1) {
    float d = point_distance(x0, y0, x1, y1);
    int n = (int)(d / 3) + 1;
    for (int i = 1; i < n; i++) {
        float t = (float)i / n;
        if (gcell((int)(x0 + (x1 - x0) * t), (int)(y0 + (y1 - y0) * t)) & 1) return false;
    }
    return true;
}

// ================================================================ navegacion (BFS en celdas de 8px)
// equivalente al mp_grid del original: los enemigos rodean paredes para llegar al jugador
#define NAV 8
static u8 *g_nav;      // 1 = libre
static s16 *g_navPrev; // celda previa en la busqueda
static u16 *g_navQ;
static int g_nw, g_nh;
static u16 *g_navGen;  // marca de visita por busqueda (evita borrar la rejilla cada vez)
static u16 g_gen;
static inline void gen_next(void) {
    if (++g_gen == 0) { memset(g_navGen, 0, g_nw * g_nh * sizeof(u16)); g_gen = 1; }
}

static void nav_build(void) {
    g_nw = g_rw / NAV + 1; g_nh = g_rh / NAV + 1;
    g_nav = calloc(g_nw * g_nh, 1);
    g_navPrev = malloc(g_nw * g_nh * sizeof(s16) * 2);
    g_navQ = malloc(g_nw * g_nh * sizeof(u16) * 2);
    g_navGen = calloc(g_nw * g_nh, sizeof(u16));
    g_gen = 0;
    for (int y = 0; y < g_nh; y++)
        for (int x = 0; x < g_nw; x++)
            g_nav[y * g_nw + x] = box_free(x * NAV + NAV / 2, y * NAV + NAV / 2, 5);
}

static void nav_free(void) {
    free(g_nav); free(g_navPrev); free(g_navQ); free(g_navGen);
    g_nav = NULL; g_navPrev = NULL; g_navQ = NULL; g_navGen = NULL;
}

// un cuerpo puede ir en linea recta de (x0,y0) a (x1,y1) sin chocar con nada
static bool move_clear(float x0, float y0, float x1, float y1) {
    float d = point_distance(x0, y0, x1, y1);
    int n = (int)(d / 3) + 1;
    for (int i = 1; i <= n; i++) {
        float t = (float)i / n;
        if (!box_free(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, 5)) return false;
    }
    return true;
}

// siguiente punto hacia (tx,ty) desde (x,y); false si no hay camino
static bool nav_step(float x, float y, float tx, float ty, float *nx, float *ny) {
    if (!g_nav) return false;
    int sx = (int)x / NAV, sy = (int)y / NAV, gx = (int)tx / NAV, gy = (int)ty / NAV;
    if (sx < 0 || sy < 0 || sx >= g_nw || sy >= g_nh || gx < 0 || gy < 0 || gx >= g_nw || gy >= g_nh) return false;
    int n = g_nw * g_nh;
    int *prev = (int *)g_navPrev;
    int *q = (int *)g_navQ;
    (void)n;
    gen_next();
    u16 G = g_gen;
    int start = sy * g_nw + sx, goal = gy * g_nw + gx;
    // la busqueda va desde el objetivo hacia nosotros: asi prev[] apunta hacia el objetivo
    int qh = 0, qt = 0;
    q[qt++] = goal;
    prev[goal] = goal;
    g_navGen[goal] = G;
    bool found = false;
    while (qh < qt) {
        int c = q[qh++];
        if (c == start) { found = true; break; }
        int cx = c % g_nw, cy = c / g_nw;
        static const int D[8][2] = {{1,0},{-1,0},{0,1},{0,-1},{1,1},{1,-1},{-1,1},{-1,-1}};
        for (int k = 0; k < 8; k++) {
            int xx = cx + D[k][0], yy = cy + D[k][1];
            if (xx < 0 || yy < 0 || xx >= g_nw || yy >= g_nh) continue;
            int m = yy * g_nw + xx;
            if (g_navGen[m] == G) continue;
            if (!g_nav[m] && m != start) continue;
            if (k >= 4 && (!g_nav[cy * g_nw + xx] || !g_nav[yy * g_nw + cx])) continue;  // sin cortar esquinas
            prev[m] = c;
            g_navGen[m] = G;
            q[qt++] = m;
        }
    }
    if (!found) return false;
    // avanzar un par de celdas para suavizar
    int c = prev[start];
    for (int k = 0; k < 2 && c != goal; k++) {
        int nc = prev[c];
        if (!move_clear(x, y, (nc % g_nw) * NAV + NAV / 2, (nc / g_nw) * NAV + NAV / 2)) break;
        c = nc;
    }
    *nx = (c % g_nw) * NAV + NAV / 2;
    *ny = (c / g_nw) * NAV + NAV / 2;
    return true;
}

// punto alcanzable (desde x,y) mas cercano a (tx,ty), recorriendo la rejilla de navegacion
static bool nav_nearest_reachable(float x, float y, float tx, float ty, float *ox, float *oy) {
    if (!g_nav) return false;
    int sx = (int)x / NAV, sy = (int)y / NAV;
    if (sx < 0 || sy < 0 || sx >= g_nw || sy >= g_nh) return false;
    int n = g_nw * g_nh;
    int *q = (int *)g_navQ;
    (void)n;
    gen_next();
    u16 G = g_gen;
    int qh = 0, qt = 0, st = sy * g_nw + sx, best = st;
    int itx = (int)tx, ity = (int)ty, bd = 0x7fffffff;
    q[qt++] = st; g_navGen[st] = G;
    while (qh < qt) {
        int c = q[qh++], cx = c % g_nw, cy = c / g_nw;
        int ddx = cx * NAV + NAV / 2 - itx, ddy = cy * NAV + NAV / 2 - ity;
        int d = ddx * ddx + ddy * ddy;  // distancia al cuadrado (sin sqrt)
        if (d < bd && g_nav[c]) { bd = d; best = c; }
        static const int D4[4][2] = {{1,0},{-1,0},{0,1},{0,-1}};
        for (int k = 0; k < 4; k++) {
            int xx = cx + D4[k][0], yy = cy + D4[k][1];
            if (xx < 0 || yy < 0 || xx >= g_nw || yy >= g_nh) continue;
            int m = yy * g_nw + xx;
            if (g_nav[m] && g_navGen[m] != G) { g_navGen[m] = G; q[qt++] = m; }
        }
    }
    *ox = (best % g_nw) * NAV + NAV / 2;
    *oy = (best / g_nw) * NAV + NAV / 2;
    return true;
}

// ================================================================ carga room
static void read_rooms_list(void) {
    FILE *f = fopen("nitro:/rooms.txt", "rb");
    char line[64];
    g_nrooms = 0;
    while (f && fgets(line, sizeof line, f) && g_nrooms < 160) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0]) strncpy(g_roomNames[g_nrooms++], line, 39);
    }
    if (f) fclose(f);
}

static void msg(const char *m, int t) {
    strncpy(g_msg, m, 39);
    g_msgTimer = t;
    g_hudDirty = 1;
}


// ================================================================ historia: dialogos
// dialogs.txt (generado de scrGetMessage): D|room|disparador|sprite|objetos ; P|linea1|linea2
typedef struct { char room[28]; char trig[24]; s16 spr; u16 first, npages; char owners[64]; } DlgDef;
#define MAXDLG 160
#define MAXPAGES 1200
static DlgDef g_dlg[MAXDLG];
static int g_ndlg;
static char *g_pages[MAXPAGES][2];
static int g_npages;
// estado por room
typedef struct { int def; int inst; bool seen, required, autoplay, hasApp; float cx, cy, ax, ay; } RoomDlg;
static RoomDlg g_rd[24];
static int g_nrd;
static int g_curDlg = -1, g_curPage, g_dlgShown = -1;
static bool g_story;
static bool g_carExit;  // la salida es el coche (se ignoran las escaleras)  // room de historia (sin enemigos)
static bool g_title;  // pantalla de titulo de capitulo (rmChapter)
static int g_titleTimer;

static char *dupstr(const char *a) { char *r = malloc(strlen(a) + 1); strcpy(r, a); return r; }


// ================================================================ pantalla inferior
#define C_DARK RGB15(4, 0, 9)
#define C_PURP RGB15(20, 3, 16)
#define C_PINK RGB15(31, 8, 20)
#define C_CYAN RGB15(4, 26, 28)
static int g_subKey = -1;  // lo que hay dibujado en el bitmap (para no repetir)
static int S_MASKSBIG, S_MASKS;

static void cprint(int row, const char *t) {
    int n = strlen(t);
    if (n > 32) n = 32;
    iprintf("\x1b[%d;%dH%.*s", row, (32 - n) / 2, n, t);
}
static int S_FONT = -1;
// fondo de la pantalla inferior con cabecera: franja neon y titulo con la fuente grande
static void sub_bg(const char *title) {
    sub_gradient(0, 192, C_DARK, C_PURP);
    // rejilla tenue al fondo (estetica synthwave)
    for (int y = 150; y < 192; y += (y - 140) / 6 + 2) sub_rect(0, y, 256, 1, C_PINK, 6);
    for (int k = -8; k <= 8; k++)
        for (int y = 150; y < 192; y++) sub_rect(128 + k * 16 * (y - 140) / 12, y, 1, 1, C_PINK, 6);
    sub_rect(0, 0, 256, 14, C_PINK, 20);
    sub_rect(0, 0, 256, 2, C_PINK, 26);
    sub_rect(0, 14, 256, 1, C_CYAN, 31);
    sub_rect(0, 15, 256, 1, C_PINK, 31);
    if (title) {
        int sc = 176, w = sub_text_width(title, sc);
        sub_text(S_FONT, 128 - w / 2, 1, title, sc, 0x7FFF, C_PINK);
    }
}

static void read_dialogs(void) {
    FILE *f = fopen("nitro:/dialogs.txt", "rb");
    if (!f) return;
    static char line[400];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *fld[6] = {0};
        int nf = 0;
        char *p = line;
        while (nf < 6) { fld[nf++] = p; p = strchr(p, '|'); if (!p) break; *p++ = 0; }
        if (line[0] == 'D' && nf >= 5 && g_ndlg < MAXDLG) {
            DlgDef *d = &g_dlg[g_ndlg++];
            strncpy(d->room, fld[1], 27); strncpy(d->trig, fld[2], 23);
            d->spr = fld[3][0] ? spr_find(fld[3]) : -1;
            strncpy(d->owners, fld[4], 63);
            d->first = g_npages; d->npages = 0;
        } else if (line[0] == 'P' && nf >= 3 && g_ndlg && g_npages < MAXPAGES) {
            g_pages[g_npages][0] = dupstr(fld[1]);
            g_pages[g_npages][1] = dupstr(fld[2]);
            g_npages++;
            g_dlg[g_ndlg - 1].npages++;
        }
    }
    fclose(f);
}

static int find_inst_by_name(const char *name) {
    for (int i = 0; i < g_ninsts; i++)
        if (g_insts[i].obj < g_nobjs && !strcmp(g_objs[g_insts[i].obj].name, name)) return i;
    return -1;
}

static void dialogs_room_setup(const char *room) {
    g_nrd = 0; g_curDlg = -1; g_dlgShown = -1;
    for (int i = 0; i < g_ndlg && g_nrd < 24; i++) {
        DlgDef *d = &g_dlg[i];
        if (strcmp(d->room, room) || !d->npages) continue;
        // escena final: con el puzle completo se ve la conversacion secreta (rama 2) y no la normal (rama 1)
        if (!strcmp(room, "rmJanitors") && !strcmp(d->trig, g_letters == 0xFFFF ? "1" : "2")) continue;
        RoomDlg *r = &g_rd[g_nrd++];
        memset(r, 0, sizeof *r);
        r->def = i; r->inst = -1;
        char own[64]; strcpy(own, d->owners);
        for (char *t = strtok(own, ","); t && r->inst < 0; t = strtok(NULL, ",")) r->inst = find_inst_by_name(t);
        // contestador y la caja de la mascara: obligatorios para salir del apartamento
        r->required = r->inst >= 0 && (strstr(d->owners, "objAnsweringMachine") || strstr(d->owners, "objBox") ||
                                       (g_story && !strstr(d->owners, "Clip")));
        // sin objeto: se reproduce al entrar (rooms de historia) o al despejar el piso
        r->autoplay = r->inst < 0;
    }
}

static void dialog_start(int rd) {
    g_curDlg = rd; g_curPage = 0; g_rd[rd].seen = true; g_dlgShown = -1; g_subKey = -1;
#ifdef HM_AUTOPLAY
    fprintf(stderr, "   [dialogo f%u] %s %s (%d paginas)\n", (unsigned)g_frame, g_dlg[g_rd[rd].def].room, g_dlg[g_rd[rd].def].trig, g_dlg[g_rd[rd].def].npages);
#endif
}

// devuelve true si hay un dialogo en pantalla (el juego queda en pausa)
static bool dialogs_update(u32 down) {
    if (g_curDlg >= 0) {
        if (down & (KEY_A | KEY_B | KEY_R | KEY_L | KEY_TOUCH)) {
            if (++g_curPage >= g_dlg[g_rd[g_curDlg].def].npages) { g_curDlg = -1; g_hudDirty = 1; g_subKey = -1; }
            else g_dlgShown = -1;
        }
        if (g_curDlg >= 0) return true;
    }
    if (!PL.alive) return false;
    bool tutorial = !strcmp(g_roomNames[g_room], "rmTutorial");
    bool autoNow = g_story || g_clear || tutorial;
    // tutorial: un consejo al empezar y el siguiente cada vez que se tumba o mata a un enemigo
    int stage = 0;
    if (tutorial) for (int k = 0; k < g_nenemies; k++) if (E[k].state >= E_KO) stage++;
    int autoIdx = 0;
    for (int i = 0; i < g_nrd; i++) {
        RoomDlg *r = &g_rd[i];
        if (r->autoplay && !r->seen && tutorial && autoIdx > stage) break;
        if (r->autoplay) autoIdx++;
        if (r->seen) continue;
        if (r->autoplay) { if (autoNow) { dialog_start(i); return true; } continue; }
        if (!r->hasApp) {
            // centro del objeto y punto alcanzable mas cercano (p. ej. tras una barra)
            Inst *in = &g_insts[r->inst];
            Sprite *s = spr_info(g_objs[in->obj].sprite);
            r->cx = in->x; r->cy = in->y;
            if (s) { r->cx += (s->w / 2 - s->xorig) * in->xs / 256; r->cy += (s->h / 2 - s->yorig) * in->ys / 256; }
            nav_nearest_reachable(PL.x, PL.y, r->cx, r->cy, &r->ax, &r->ay);
            r->hasApp = true;
        }
        if (point_distance(PL.x, PL.y, r->cx, r->cy) < 34 ||
            (point_distance(PL.x, PL.y, r->ax, r->ay) < 16 && point_distance(r->ax, r->ay, r->cx, r->cy) < 80)) {
            dialog_start(i); return true;
        }
    }
    return false;
}

static bool dialogs_pending_required(void) {
    for (int i = 0; i < g_nrd; i++)
        if (!g_rd[i].seen && (g_rd[i].required || (g_rd[i].autoplay && g_story))) return true;
    return g_curDlg >= 0;
}

static void wrap_print(const char *src) {
    // marcadores de botones del tutorial -> botones asignados ahora mismo (se pueden cambiar en Opciones)
    static char t[256];
    int o = 0;
    for (int i = 0; src[i] && o < 250; i++) {
        const char *rep = NULL;
        if (!strncmp(src + i, "{ATK}", 5)) rep = BTN_NAME[g_keys[ACT_ATTACK]];
        else if (!strncmp(src + i, "{PICK}", 6)) rep = BTN_NAME[g_keys[ACT_PICK]];
        if (rep) { o += snprintf(t + o, 256 - o, "%s", rep); i += src[i + 1] == 'A' ? 4 : 5; }
        else t[o++] = src[i];
    }
    t[o] = 0;
    // ajusta a 30 columnas cortando por palabras
    int len = strlen(t), pos = 0;
    while (pos < len) {
        int n = len - pos;
        if (n > 30) { n = 30; while (n > 0 && t[pos + n] != ' ') n--; if (n == 0) n = 30; }
        iprintf(" %.*s\n", n, t + pos);
        pos += n;
        while (t[pos] == ' ') pos++;
    }
}

// retrato grande arriba y texto abajo, todo en la pantalla inferior
static void dialog_portrait(DlgDef *d) {
    sub_gradient(6, 112, RGB15(2, 0, 6), RGB15(12, 1, 12));
    sub_rect(0, 6, 256, 1, C_CYAN, 31);
    sub_rect(0, 111, 256, 1, C_CYAN, 31);
    if (d->spr >= 0) {
        Sprite *s = spr_info(d->spr);
        int fr = s && s->nframes > 1 ? (g_frame / 10) % s->nframes : 0;
        sub_sprite_fit(d->spr, fr, 8, 8, 240, 102, 512);
    }
}
static void dialog_hud(void) {
    if (g_curDlg < 0) return;
    DlgDef *d = &g_dlg[g_rd[g_curDlg].def];
    Sprite *ps = d->spr >= 0 ? spr_info(d->spr) : NULL;
    if (g_dlgShown == g_curPage) {
        // retrato animado (boca) cada 10 frames
        if (ps && ps->nframes > 1 && (g_frame % 10) == 0) { dialog_portrait(d); sub_flush_rect(0, 6, 256, 107); }
        return;
    }
    if (g_dlgShown < 0 || g_subKey != 2) {
        g_subKey = 2;
        sub_gradient(0, 192, C_DARK, C_PURP);
        dialog_portrait(d);
        sub_rect(4, 116, 248, 72, 0, 24);
        sub_frame(4, 116, 248, 72, C_PINK);
        sub_flush();
    }
    g_dlgShown = g_curPage;
    int pg = d->first + g_curPage;
    iprintf("\x1b[2J\x1b[15;0H");
    wrap_print(g_pages[pg][0]);
    if (g_pages[pg][1][0]) wrap_print(g_pages[pg][1]);
    iprintf("\x1b[23;1H%d/%d", g_curPage + 1, d->npages);
    iprintf("\x1b[23;18HA / toca: >>");
}

static void dialog_draw(void) {
    // pantalla superior: solo se oscurece un poco el juego mientras se habla
    if (g_curDlg < 0) return;
    draw_rect((int)g_camx - 40, (int)g_camy - 40, VIEW_W + 80, VIEW_H + 80, 4090, 0, 10);
}
static int weapon_from_enemy_sprite(int sid) {
    for (int i = 0; i < NWEAP; i++)
        if (SPW[i][2] == sid) return i;
    return -2;  // desconocido
}

static void spawn_pickup(float x, float y, int w, int ammo, float dx, float dy) {
    for (int i = 0; i < MAXP; i++)
        if (!P[i].active) {
            P[i] = (Pickup){x, y, dx, dy, irand(360), w, ammo, dx != 0 || dy != 0, true};
            return;
        }
}

static void add_decal(float x, float y, int spr, int frame, int ang);
static void add_glass_shards(int x0, int y0, int x1, int y1) {
    for (int k = 0; k < 10; k++)
        add_decal(x0 + irand(x1 - x0 + 1) + irand(9) - 4, y0 + irand(y1 - y0 + 1) + irand(9) - 4, -2, 0, 0);
    sfx_play(SND_GLASS);
    g_shake = 3;
}

static void add_decal(float x, float y, int spr, int frame, int ang) {
    if (spr < 0 && spr != -2 && spr != -3) return;
    Decal *d = &D[g_ndecals % MAXD];
    *d = (Decal){(s16)x, (s16)y, (s16)spr, (s16)frame, (s16)ang};
    g_ndecals++;
}

// chorros de sangre: gotas que vuelan y dejan mancha al caer (o al chocar con la pared)
typedef struct { float x, y, dx, dy; int life; } Drop;
#define MAXDROP 64
static Drop g_drops[MAXDROP];
static int g_ndrop;
static void blood_spray(float x, float y, float dir, int n, float speed) {
    for (int k = 0; k < n; k++) {
        Drop *d = &g_drops[g_ndrop++ % MAXDROP];
        float a = dir + irand(60) - 30, v = speed * (0.4f + irand(60) / 100.0f);
        *d = (Drop){x, y, lengthdir_x(v, a), lengthdir_y(v, a), 8 + irand(14)};
    }
}
static void drops_update(void) {
    for (int i = 0; i < MAXDROP; i++) {
        Drop *d = &g_drops[i];
        if (d->life <= 0) continue;
        float nx = d->x + d->dx, ny = d->y + d->dy;
        if (!box_free(nx, ny, 1)) {  // contra la pared: mancha en el borde
            add_decal(d->x, d->y, S_SPLAT[2], irand(4), irand(360));
            d->life = 0;
            continue;
        }
        d->x = nx; d->y = ny; d->dx *= 0.9f; d->dy *= 0.9f;
        if (--d->life == 0) add_decal(d->x, d->y, irand(3) ? -3 : S_SPLAT[2], irand(4), irand(360));
    }
}
static void drops_draw(void) {
    for (int i = 0; i < MAXDROP; i++)
        if (g_drops[i].life > 0) draw_rect((int)g_drops[i].x - 1, (int)g_drops[i].y - 1, 3, 3, -3480, RGB15(22, 0, 0), 31);
}

static void room_free(void) {
    memset(g_drops, 0, sizeof g_drops);
    free(g_tiles); g_tiles = NULL;
    free(g_insts); g_insts = NULL;
    free(g_doors); g_doors = NULL;
    free(g_grid); g_grid = NULL;
    nav_free();
}

// precarga a RAM los sprites que la escena va a usar (mientras la pantalla esta en negro),
// para no leer de la tarjeta en mitad de la accion
static void room_preload(void) {
    static const int *common[] = {&S_PUNCHW, &S_PUNCHA, &S_LEGS, &S_ELEGS, &S_WEAPONS, &S_BULLET, &S_EBACK,
                                  &S_EFRONT, &S_EBACKMG, &S_EBACKSG, &S_EBACKCUT, &S_PDEAD, &S_PDEADMG, &S_POOL};
    for (unsigned i = 0; i < sizeof common / sizeof *common; i++) spr_preload(*common[i]);
    for (int i = 0; i < 3; i++) { spr_preload(S_SHELL[i]); spr_preload(S_SPLAT[i]); }
    spr_preload(S_FONT);
    if (PL.weapon >= 0) { spr_preload(SPW[PL.weapon][0]); spr_preload(SPW[PL.weapon][1]); }
    for (int i = 0; i < g_ninsts; i++) {
        Inst *in = &g_insts[i];
        if (in->obj < g_nobjs && in->cls != C_ENEMY) spr_preload(in->spr >= 0 ? in->spr : g_objs[in->obj].sprite);
    }
    for (int i = 0; i < MAXP; i++) if (P[i].active && P[i].weapon >= 0) { spr_preload(SPW[P[i].weapon][0]); spr_preload(SPW[P[i].weapon][1]); }
    for (int i = 0; i < g_nenemies; i++) {
        Enemy *e = &E[i];
        spr_preload(e->idleSprite);
        if (e->kind >= K_BOSS1) {
            int d[] = {S_B1WALK, S_B1ATT, S_B1TAUNT, S_FATLEGS2, S_FATDEAD, S_B2WALK, S_B2WALKC, S_B2ATT, S_B2COMP, S_B2DODGE,
                       S_BIKERLEGS, S_B2CORPSE, S_B4IDLE, S_B4SHOOT, S_B4GUNS, S_B4DIE, S_B4RELOAD, S_BGATT, S_BGLEGS,
                       S_BGKO, S_PANWALK, S_PANRUN, S_PANSIT, S_PANDEAD};
            int from = e->kind == K_BOSS1 ? 0 : e->kind == K_BOSS2 ? 5 : 12, to = e->kind == K_BOSS1 ? 5 : e->kind == K_BOSS2 ? 12 : 24;
            for (int k = from; k < to; k++) spr_preload(d[k]);
        }
        else if (e->kind == K_DOG) { int d[] = {S_DOGWALK, S_DOGRUN, S_DOGDEADB, S_DOGDEADC, S_DOGDEADS}; for (int k = 0; k < 5; k++) spr_preload(d[k]); }
        else if (e->kind == K_FAT) { int d[] = {S_FATWALK, S_FATLEGS, S_FATATT, S_FATDEAD}; for (int k = 0; k < 4; k++) spr_preload(d[k]); }
        else if (e->kind == K_POLICE) {
            int d[] = {S_POLM16, S_POLSG, S_POLGUN, S_POLNS, S_POLUN, S_POLATTNS, S_POLLEGS, S_POLKO, S_POLMG, S_POLSGD};
            for (int k = 0; k < 10; k++) spr_preload(d[k]);
        } else if (e->weapon >= 0) { spr_preload(SPW[e->weapon][2]); spr_preload(SPW[e->weapon][3]); }
        // el jugador puede recoger el arma del enemigo
        if (e->weapon >= 0) { spr_preload(SPW[e->weapon][0]); spr_preload(SPW[e->weapon][1]); }
        else spr_preload(S_EUNARMED);
    }
}

static void room_load(int idx);
static void room_preload(void);
// cambio de escena con fundido a negro (brillo maestro del hardware: no hace falta redibujar y
// no se ve basura mientras se reemplazan texturas) y fundido de entrada en los frames siguientes
static int g_fadeIn;
static bool room_is_secret(int r) { return r >= 0 && r < g_nrooms && !strncmp(g_roomNames[r], "rmSecret", 8); }
// siguiente piso del capitulo (las salas secretas solo se visitan por su entrada); -1 = fin del capitulo
static int room_next(int ch) {
    if (room_is_secret(g_room) && g_sewerRet >= 0) return g_sewerRet;
    for (int r = g_room + 1; r < g_chStart[ch] + g_chCount[ch]; r++) if (!room_is_secret(r)) return r;
    return -1;
}
static void room_change(int idx) {
    for (int b = 2; b <= 16; b += 2) { setBrightness(1, -b); music_update(); swiWaitForVBlank(); }
    // un frame vacio: el motor 3D deja de usar las texturas de la escena anterior
    gfx_begin_frame(0, 0, 0, 0);
    gfx_end_frame();
    swiWaitForVBlank();
    room_load(idx);
    ST.enemies += g_nenemies;
    room_preload();  // con la pantalla en negro
    g_fadeIn = 8;
}

static void room_load(int idx) {
    room_free();
    g_room = idx;
    const char *name = g_roomNames[idx];
    char path[96];
    sprintf(path, "nitro:/rm/%s.rm", name);
    FILE *f = fopen(path, "rb");
    if (!f) { iprintf("No se pudo abrir %s\n", path); return; }
    u8 h[14];
    fread(h, 1, 14, f);
    g_rw = h[4] | h[5] << 8;
    g_rh = h[6] | h[7] << 8;
    g_bgcol = h[8] | h[9] << 8;
    g_ntiles = h[10] | h[11] << 8;
    g_ninsts = h[12] | h[13] << 8;
    g_tiles = malloc(sizeof(Tile) * (g_ntiles + 1));
    fread(g_tiles, sizeof(Tile), g_ntiles, f);
    qsort(g_tiles, g_ntiles, sizeof(Tile), tile_cmp);
    g_insts = calloc(g_ninsts + 1, sizeof(Inst));
    g_doors = calloc(g_ninsts + 1, sizeof(Door));
    for (int i = 0; i < g_ninsts; i++) {
        u16 v[9];
        fread(v, 2, 9, f);
        Inst *in = &g_insts[i];
        in->obj = v[0]; in->x = v[1]; in->y = v[2]; in->xs = v[3]; in->ys = v[4];
        in->ang = (s16)v[5]; in->idx = v[6]; in->flags = v[7]; in->spr = (s16)v[8];
        in->cls = in->obj < g_nobjs ? g_objs[in->obj].cls : C_NONE;
        if (in->ang < 0) in->ang = irand(360);
    }
    fclose(f);
    tiles_load(name);

    // rejilla de colision
    g_gw = g_rw / GRID + 1;
    g_gh = g_rh / GRID + 1;
    g_grid = calloc(g_gw * g_gh, 1);
    memset(E, 0, sizeof E); memset(B, 0, sizeof B); memset(P, 0, sizeof P);
    g_nenemies = 0; g_ndecals = 0;
    PL.alive = true; PL.weapon = -1; PL.ammo = 0; PL.attack = 0; PL.reload = 0;
    PL.vx = PL.vy = 0; PL.dir = 0;
    g_clear = false; g_combo = 0; g_aimTarget = -1; g_hitstop = 0; g_execute = 0; g_muzzle = 0;
    memset(g_pop, 0, sizeof g_pop);
    bool spawned = false;
    free(g_glassList); free(g_doorList);
    g_glassList = malloc(sizeof(int) * (g_ninsts + 1)); g_doorList = malloc(sizeof(int) * (g_ninsts + 1));
    g_nglass = g_ndoorList = 0;
    for (int i = 0; i < g_ninsts; i++) {
        if (g_insts[i].cls == C_GLASS) g_glassList[g_nglass++] = i;
        if (g_insts[i].cls == C_DOOR) g_doorList[g_ndoorList++] = i;
        // marcar instancias "objShadow*" (se dibujan como sombra) para no comparar nombres cada frame
        if (g_insts[i].obj < g_nobjs && !strncmp(g_objs[g_insts[i].obj].name, "objShadow", 9)) g_insts[i].flags |= 0x8000;
    }
    grid_build();
    int npanther = 0;
    g_nsec = 0;
    g_manhole = find_inst_by_name("objSecretSewer");
    for (int i = 0; i < g_ninsts; i++) {
        Inst *in = &g_insts[i];
        const ObjDef *o = &g_objs[in->obj];
        // jefes (en los datos son decorado): se crean como enemigos especiales y se oculta la instancia
        {
            const char *on = o->name;
            int bk = !strcmp(on, "objBoss1Spawn") ? K_BOSS1 : !strcmp(on, "objBoss2") ? K_BOSS2 :
                     !strcmp(on, "objBoss4") ? K_BOSS4 : !strcmp(on, "objBodyguard") ? K_GUARD :
                     !strcmp(on, "objPanther") ? K_PANTHER : -1;
            if (bk >= 0 && g_nenemies < MAXE) {
                Enemy *e = &E[g_nenemies++];
                memset(e, 0, sizeof *e);
                e->active = true;
                e->x = in->x + (bk == K_BOSS1 ? 8 : 0); e->y = in->y + (bk == K_BOSS1 ? 16 : 0);
                e->dir = bk == K_BOSS2 ? 0 : 270;
                e->kind = bk; e->weapon = -1; e->idleSprite = -1; e->state = E_CHASE;
                e->hp = bk == K_BOSS1 ? 8 : bk == K_BOSS2 ? 2 : bk == K_GUARD ? 2 : bk == K_BOSS4 ? 3 : 1;
                if (bk == K_PANTHER) e->timer = 1 + 90 * npanther++;
                in->flags |= 0x4000;
                continue;
            }
        }
        if (!strcmp(o->name, "objToken") || !strcmp(o->name, "objSecretMask")) {
            bool tok = o->name[3] == 'T';
            int id = tok ? (in->idx & 15) : (in->idx & 31);
            if (tok ? (g_letters >> id) & 1 : (g_smask >> id) & 1) in->flags |= 0x4000;  // ya recogido
            else if (g_nsec < 16) { g_secInst[g_nsec] = i; g_secId[g_nsec++] = tok ? id : 0x100 + id; }
            if (tok) in->idx = 0;  // el frame se anima al acercarse
            continue;
        }
        switch (in->cls) {
        case C_DOOR: {
            Sprite *s = spr_info(o->sprite);
            Door *d = &g_doors[i];
            if (s && s->h > s->w) { d->rest = 270; d->len = s->h; }
            else { d->rest = 0; d->len = s ? s->w : 32; }
            d->a = d->av = 0;
            break;
        }
        case C_PLAYER:
            if (!strncmp(o->name, "objPlayerMouse", 14) && !spawned) { PL.x = in->x; PL.y = in->y; spawned = true; }
            break;
        case C_ENEMY:
            if (g_nenemies < MAXE) {
                Enemy *e = &E[g_nenemies++];
                memset(e, 0, sizeof *e);
                e->active = true;
                e->x = in->x; e->y = in->y; e->dir = in->ang;
                int esp = in->spr >= 0 ? in->spr : o->sprite;
                int w = weapon_from_enemy_sprite(esp);
                e->idleSprite = -1;
                if (w == -2) {  // enemigo sentado/especial: sprite propio en reposo
                    e->idleSprite = esp;
                    w = -1;
                }
                if (esp == S_EUNARMED) w = -1;
                e->weapon = w;
                e->kind = K_NORMAL;
                e->hp = 1;
                if (strstr(o->name, "Dog")) { e->kind = K_DOG; e->weapon = -1; e->idleSprite = -1; }
                else if (strstr(o->name, "Fat")) { e->kind = K_FAT; e->weapon = -1; e->idleSprite = -1; e->hp = 3; }
                else if (strstr(o->name, "Police") || !strcmp(o->name, "objChief")) {
                    e->kind = K_POLICE;
                    e->idleSprite = -1;
                    const char *sn = esp == S_POLSG ? "sg" : esp == S_POLNS ? "ns" : esp == S_POLUN ? "un" :
                                     esp == S_POLGUN || !strcmp(o->name, "objChief") ? "gun" : "m16";
                    e->weapon = !strcmp(sn, "sg") ? 1 : !strcmp(sn, "ns") ? 16 : !strcmp(sn, "un") ? -1 :
                                !strcmp(sn, "gun") ? 10 : 0;
                    if (strstr(o->name, "Melee") && e->weapon < 0) e->weapon = 16;
                }
                else if (!strcmp(o->name, "objInspector")) { e->weapon = -1; e->idleSprite = -1; }
                bool idle = strstr(o->name, "Idle") || strstr(o->name, "Sit") || strstr(o->name, "Stand") ||
                            strstr(o->name, "Guard") || strstr(o->name, "Stationary") || e->idleSprite >= 0;
                e->state = idle ? E_IDLE : E_PATROL;
            }
            break;
        case C_WEAPON:
            spawn_pickup(in->x, in->y, in->idx < NWEAP ? in->idx : 2,
                         in->idx < NWEAP ? WEAP[in->idx].ammo : 0, 0, 0);
            break;
        }
    }
    nav_build();
    g_story = g_nenemies == 0;
    g_title = !strcmp(name, "rmChapter");
    g_titleTimer = 0;
    dialogs_room_setup(name);
#ifdef HM_AUTOPLAY
    fprintf(stderr, "[f%u] room %s: %d enemigos, jugador %s\n", (unsigned)g_frame, name, g_nenemies, spawned ? "colocado" : "en escalera");
#endif
    if (!spawned) {
        // piso sin jugador colocado (en el original el jugador viene del piso anterior):
        // elegir la zona conectada con mas enemigos y aparecer en su punto mas cercano a la escalera
        int n = g_nw * g_nh;
        s16 *comp = malloc(n * sizeof(s16));
        int *q = (int *)g_navQ;
        for (int i = 0; i < n; i++) comp[i] = -1;
        int ncomp = 0, bestComp = -1, bestCount = -1;
        for (int st = 0; st < n && ncomp < 30000; st++) {
            if (!g_nav[st] || comp[st] >= 0) continue;
            int qh = 0, qt = 0;
            q[qt++] = st; comp[st] = ncomp;
            while (qh < qt) {
                int c = q[qh++], cx = c % g_nw, cy = c / g_nw;
                static const int D4[4][2] = {{1,0},{-1,0},{0,1},{0,-1}};
                for (int k = 0; k < 4; k++) {
                    int xx = cx + D4[k][0], yy = cy + D4[k][1];
                    if (xx < 0 || yy < 0 || xx >= g_nw || yy >= g_nh) continue;
                    int m = yy * g_nw + xx;
                    if (g_nav[m] && comp[m] < 0) { comp[m] = ncomp; q[qt++] = m; }
                }
            }
            int count = 0;
            for (int i = 0; i < g_nenemies; i++) {
                int ex = (int)E[i].x / NAV, ey = (int)E[i].y / NAV, hit = 0;
                for (int dy = -1; dy <= 1 && !hit; dy++)
                    for (int dx = -1; dx <= 1 && !hit; dx++) {
                        int xx = ex + dx, yy = ey + dy;
                        if (xx >= 0 && yy >= 0 && xx < g_nw && yy < g_nh && comp[yy * g_nw + xx] == ncomp) hit = 1;
                    }
                count += hit;
            }
            count *= 100000;
            // rooms de historia: zona con los personajes con dialogo; desempate por tamano
            for (int i = 0; i < g_nrd; i++) {
                if (g_rd[i].inst < 0) continue;
                int ex = g_insts[g_rd[i].inst].x / NAV, ey = g_insts[g_rd[i].inst].y / NAV, hit = 0;
                for (int dy = -3; dy <= 3 && !hit; dy++)
                    for (int dx = -3; dx <= 3 && !hit; dx++) {
                        int xx = ex + dx, yy = ey + dy;
                        if (xx >= 0 && yy >= 0 && xx < g_nw && yy < g_nh && comp[yy * g_nw + xx] == ncomp) hit = 1;
                    }
                count += hit * 10000;
            }
            count += qt < 9999 ? qt : 9999;
            if (count > bestCount) { bestCount = count; bestComp = ncomp; }
            ncomp++;
        }
        float ax = g_rw / 2, ay = g_rh / 2;
        for (int i = 0; i < g_ninsts; i++)
            if (g_insts[i].cls == C_TRANSITION) { ax = g_insts[i].x + 8; ay = g_insts[i].y + 8; break; }
        float bd = 1e9;
        for (int i = 0; i < n && bestComp >= 0; i++) {
            if (comp[i] != bestComp) continue;
            float x = (i % g_nw) * NAV + NAV / 2, y = (i / g_nw) * NAV + NAV / 2;
            float d = point_distance(x, y, ax, ay);
            // no aparecer encima de un enemigo
            for (int k = 0; k < g_nenemies; k++) if (point_distance(x, y, E[k].x, E[k].y) < 48) d += 400;
            if (d < bd) { bd = d; PL.x = x; PL.y = y; spawned = true; }
        }
        free(comp);
        if (!spawned) { PL.x = g_rw / 2; PL.y = g_rh / 2; }
    }
    // jugador colocado sobre un objeto (p. ej. en el coche): moverlo a la celda libre mas cercana
    {
        int c = ((int)PL.y / NAV) * g_nw + (int)PL.x / NAV;
        if (PL.x < 0 || PL.y < 0 || PL.x >= g_nw * NAV || PL.y >= g_nh * NAV || !g_nav[c]) {
            float bd = 1e9, bx = PL.x, by = PL.y;
            for (int i = 0; i < g_nw * g_nh; i++) {
                if (!g_nav[i]) continue;
                float x = (i % g_nw) * NAV + NAV / 2, y = (i / g_nw) * NAV + NAV / 2;
                float d = point_distance(x, y, PL.x, PL.y);
                if (d < bd) { bd = d; bx = x; by = y; }
            }
            PL.x = bx; PL.y = by;
        }
    }
    // enemigos inalcanzables (p. ej. fuera del edificio) no bloquean el final del piso
    for (int i = 0; i < g_nenemies; i++) {
        float nx, ny;
        E[i].required = nav_step(PL.x, PL.y, E[i].x, E[i].y, &nx, &ny) ||
                        point_distance(PL.x, PL.y, E[i].x, E[i].y) < 16;
        // los jefes siempre cuentan: si su sitio queda tras una reja (en el original se abre por script),
        // se le coloca en el punto alcanzable mas cercano
        if (E[i].kind >= K_BOSS1 && !E[i].required) {
            float ax, ay;
            if (nav_nearest_reachable(PL.x, PL.y, E[i].x, E[i].y, &ax, &ay)) { E[i].x = ax; E[i].y = ay; }
            E[i].required = true;
        }
    }
    // salida: transicionador mas cercano, ajustado a un punto alcanzable
    g_hasExit = false;
    {
        float bd = 1e9, tx = 0, ty = 0;
        for (int i = 0; i < g_ninsts; i++) {
            Inst *in = &g_insts[i];
            if (in->cls != C_TRANSITION) continue;
            float cx = in->x + 8 * in->xs / 256, cy = in->y + 8 * in->ys / 256;
            float d = point_distance(PL.x, PL.y, cx, cy);
            if (d < bd) { bd = d; tx = cx; ty = cy; g_hasExit = true; }
        }
        // en las rooms de historia se sale en el coche
        int car = g_story ? find_inst_by_name("objPlayerCarEnter") : -1;
        g_carExit = car >= 0;
        if (car >= 0) { tx = g_insts[car].x; ty = g_insts[car].y; g_hasExit = true; }
        if (g_hasExit) nav_nearest_reachable(PL.x, PL.y, tx, ty, &g_exitX, &g_exitY);
    }
#ifdef HM_AUTOPLAY
    {
        int reach = 0;
        float nx, ny;
        for (int i = 0; i < g_nenemies; i++) if (nav_step(PL.x, PL.y, E[i].x, E[i].y, &nx, &ny)) reach++;
        fprintf(stderr, "   aparece en (%d,%d), enemigos alcanzables %d/%d\n", (int)PL.x, (int)PL.y, reach, g_nenemies);
    }
#endif
    g_exitArmed = false;
    g_clearTimer = 0;
    if (g_story) g_clear = true;
    // efectos de la mascara al empezar cada piso
    {
        int w = mask_weapon(g_mask);
        if (w < 0) w = LOADOUT[g_load].w;  // arma inicial elegida (si la mascara no da otra)
        if (w >= 0) { PL.weapon = w; PL.ammo = WEAP[w].ammo; }
    }
    if (g_mask == 3 || g_mask == 17)
        for (int i = 0; i < MAXP; i++)
            if (P[i].active) {
                static const int GUNS[3] = {0, 1, 6};
                P[i].weapon = g_mask == 3 ? GUNS[irand(3)] : 2 + irand(4);
                P[i].ammo = WEAP[P[i].weapon].ammo;
            }
    g_extraHits = (g_mask == 9 || g_mask == 21) ? 1 : 0;
    g_camx = PL.x - VIEW_W / 2;
    g_camy = PL.y - VIEW_H / 2;
    char m[40];
    snprintf(m, sizeof m, "%s", name + 2);
    msg(m, 120);
}

// ================================================================ combate
static void kill_enemy(Enemy *e, int how, float fromDir) {
    // how: 0 contundente, 1 bala, 2 escopeta, 3 corte
    if (e->state == E_DEAD) return;
#ifdef HM_AUTOPLAY
    if (e->kind >= K_BOSS1) fprintf(stderr, "[f%u] jefe %d abatido\n", (unsigned)g_frame, e->kind);
#endif
    ST.kills++;
    ST.weapons |= 1u << (PL.weapon >= 0 ? PL.weapon : NWEAP);
    if (e->state == E_CHASE) ST.bold++;           // enemigo que ya te habia visto
    if (PL.vx * PL.vx + PL.vy * PL.vy > 1.5f) ST.moving++;  // muerte en movimiento
    if (e->weapon >= 0)
        spawn_pickup(e->x, e->y, e->weapon, WEAP[e->weapon].ammo / 2 + 1,
                     lengthdir_x(2, fromDir + 40 - irand(80)), lengthdir_y(2, fromDir + 40 - irand(80)));
    e->weapon = -1;
    e->state = E_DEAD;
    int spr = how == 1 ? S_EBACKMG : how == 2 ? S_EBACKSG : how == 3 ? S_EBACKCUT : S_EBACK;
    if (e->kind == K_DOG) spr = how == 3 ? S_DOGDEADC : (how == 1 || how == 2) ? S_DOGDEADS : S_DOGDEADB;
    else if (e->kind == K_FAT) spr = S_FATDEAD;
    else if (e->kind == K_POLICE) spr = how == 1 ? S_POLMG : how == 2 ? S_POLSGD : S_POLKO;
    else if (e->kind == K_BOSS1) spr = S_FATDEAD;
    else if (e->kind == K_BOSS2) spr = S_B2CORPSE;
    else if (e->kind == K_PANTHER) spr = S_PANDEAD;
    else if (e->kind == K_GUARD) spr = S_BGKO;
    else if (e->kind == K_BOSS4) spr = S_B4DIE;
    if (spr < 0) spr = S_EBACK;
    e->deadSprite = spr;
    Sprite *s = spr_info(spr);
    e->deadFrame = s ? irand(s->nframes) : 0;
    e->dir = fromDir;
    add_decal(e->x + lengthdir_x(10, fromDir), e->y + lengthdir_y(10, fromDir), S_POOL, 0, irand(360));
    // salpicaduras en la direccion del golpe
    for (int k = 0; k < (how == 2 ? 4 : 2) * (g_mask == 20 ? 3 : 1); k++) {
        int sp = S_SPLAT[irand(3)];
        float d = 14 + irand(how ? 30 : 16);
        if (sp >= 0) add_decal(e->x + lengthdir_x(d, fromDir + irand(50) - 25), e->y + lengthdir_y(d, fromDir + irand(50) - 25), sp, irand(4), irand(360));
    }
    blood_spray(e->x, e->y, fromDir, (how == 2 ? 14 : how == 3 ? 10 : 6) * (g_mask == 20 ? 2 : 1), how == 1 || how == 2 ? 5.0f : 3.5f);
    if (e->kind < K_BOSS1) e->orbit = how == 2 ? 3.5f : how == 1 ? 2.0f : how == 0 ? 2.5f : 1.5f;  // el cuerpo sale despedido
    g_hitstop = how == 1 || how == 2 ? 2 : 4;
    sfx_play(how == 3 ? SND_CUT : how == 0 ? SND_HIT : SND_WEAPONHIT);
    g_combo++;
    g_comboTimer = g_mask == 1 ? 270 : 180;
    if (g_combo > ST.maxCombo) ST.maxCombo = g_combo;
    int pts = 500 * g_combo * (g_mask == 18 ? 2 : 1);
    if (e->kind >= K_BOSS1 && e->kind != K_PANTHER) pts += 5000;  // jefes
    g_score += pts;
    popup(e->x, e->y, pts);
    g_shake = 4;
    g_hudDirty = 1;
}

static void knock_enemy(Enemy *e, float fromDir) {
    if (e->state == E_DEAD || e->state == E_KO) return;
    if (e->kind == K_DOG) { kill_enemy(e, 0, fromDir); return; }
    if (e->kind == K_FAT) {  // no se le puede tumbar; solo se enfada
        if (e->state < E_CHASE) { e->state = E_SEARCH; e->lx = PL.x; e->ly = PL.y; }
        sfx_play(SND_PUNCH);
        return;
    }
    if (e->weapon >= 0)
        spawn_pickup(e->x, e->y, e->weapon, WEAP[e->weapon].ammo / 2 + 1,
                     lengthdir_x(3, fromDir), lengthdir_y(3, fromDir));
    e->weapon = -1;
    e->state = E_KO;
    e->timer = g_mask == 26 ? 480 : 240;
    sfx_play(SND_PUNCH);
    e->dir = fromDir;
    g_score += 100;
    popup(e->x, e->y, 100);
    g_hitstop = 2;
    g_shake = 2;
    g_hudDirty = 1;
}

static void alert_all(float x, float y, float radius) {
    for (int i = 0; i < g_nenemies; i++) {
        Enemy *e = &E[i];
        if (e->state >= E_KO) continue;
        if (point_distance(x, y, e->x, e->y) < radius) {
            e->lx = PL.x; e->ly = PL.y;
            if (e->state != E_CHASE) { e->state = E_SEARCH; e->react = 10; }
        }
    }
}

static void fire(float x, float y, float dir, int w, bool player) {
    const WeaponDef *wd = &WEAP[w];
    for (int k = 0; k < wd->pellets; k++) {
        for (int i = 0; i < MAXB; i++)
            if (B[i].life <= 0) {
                float d = dir + (irand(wd->spread * 2 + 1) - wd->spread);
                float sp = 14 + irand(4);
                B[i] = (Bullet){x + lengthdir_x(14, dir), y + lengthdir_y(14, dir),
                                lengthdir_x(sp, d), lengthdir_y(sp, d), 40, player};
                break;
            }
    }
    if (player && g_mask == 13) alert_all(x, y, 70);
    else if (w != 7) alert_all(x, y, w == 10 ? 400 : 320);
    static const int SHOT[NWEAP] = {SND_M16, SND_SHOTGUN, -1, -1, -1, -1, SND_DBARREL, SND_SILENCER, -1,
                                    SND_UZI, SND_MAGNUM, SND_SCORPION, SND_MP5, -1, -1, -1, -1};
    sfx_play(player ? SHOT[w] : (w == 1 || w == 6 ? SND_SHOTGUN : SND_EM16));
    if (player) g_shake = 3;
}

static void player_die(int how) {
    if (!PL.alive) return;
    if (g_extraHits > 0) { g_extraHits--; g_shake = 6; sfx_play(SND_HIT); msg("Aguantas el golpe!", 60); return; }
#ifdef HM_AUTOPLAY
    if (getenv("HM_GOD")) return;
#endif
    PL.alive = false;
    PL.deadSpr = how ? S_PDEADMG : S_PDEAD;
    add_decal(PL.x, PL.y, S_POOL, 0, irand(360));
    msg("HAS MUERTO - R/A/START: otra vez", 100000);
}

// ================================================================ jugador
static int g_touchAim;

static void save_write(void);
static void secrets_update(void) {
#ifdef HM_AUTOPLAY
    if (getenv("HM_TOK") && g_nsec > 0 && !(g_insts[g_secInst[0]].flags & 0x4000)) {
        PL.x = g_insts[g_secInst[0]].x; PL.y = g_insts[g_secInst[0]].y;  // prueba: ir directo al secreto
    }
#endif
    for (int k = 0; k < g_nsec; k++) {
        Inst *in = &g_insts[g_secInst[k]];
        if (in->flags & 0x4000) continue;
        float d = point_distance(PL.x, PL.y, in->x, in->y);
        bool tok = g_secId[k] < 0x100;
        if (tok) in->idx = d < 48 || g_mask == 1 ? (g_frame / 3) % 15 : 0;  // brilla de cerca (o con Rasmus)
        if (d > 12 || !PL.alive) continue;
        in->flags |= 0x4000;
        sfx_play(SND_PICKUP);
        char m[40];
        if (tok) {
            g_letters |= 1 << g_secId[k];
            int n = 0;
            for (int i = 0; i < 16; i++) n += (g_letters >> i) & 1;
            snprintf(m, sizeof m, n == 16 ? "PUZLE COMPLETO!" : "PIEZA SECRETA %d/16", n);
        } else {
            int mk = g_secId[k] - 0x100;
            g_smask |= 1u << mk;
            snprintf(m, sizeof m, "MASCARA: %.24s", mk < g_nmasks ? g_maskName[mk] : "?");
        }
#ifdef HM_AUTOPLAY
        fprintf(stderr, "   secreto recogido: %s\n", m);
#endif
        msg(m, 150);
        save_write();
    }
}

static void player_update(u32 held, u32 down) {
    if (!PL.alive) return;
    // movimiento con aceleracion (como en el original, se desliza un poco)
    float ax = 0, ay = 0;
    if (held & KEY_LEFT) ax -= 1;
    if (held & KEY_RIGHT) ax += 1;
    if (held & KEY_UP) ay -= 1;
    if (held & KEY_DOWN) ay += 1;
    if (g_execute > 0) { g_execute--; ax = ay = 0; PL.vx *= 0.5f; PL.vy *= 0.5f; }
    float len = sqrtf(ax * ax + ay * ay);
    float speed = g_mask == 11 ? 3.1f : 2.6f;
    if (len > 0) { ax /= len; ay /= len; }
    PL.vx += (ax * speed - PL.vx) * 0.35f;
    PL.vy += (ay * speed - PL.vy) * 0.35f;
    if (fabsf(PL.vx) + fabsf(PL.vy) > 1.5f)
        glass_break_at(PL.x + PL.vx * 3, PL.y + PL.vy * 3, 5);
    move_body(&PL.x, &PL.y, PL.vx, PL.vy, 5);
    float mv = sqrtf(PL.vx * PL.vx + PL.vy * PL.vy);
    if (mv > 0.3f) { PL.legs += mv * 0.12f; PL.anim += mv * 0.08f; }

    // apuntado: stylus (punto del mundo) > ABXY > direccion de movimiento
    touchPosition t;
    if (held & KEY_TOUCH) {
        touchRead(&t);
        float wx = g_camx + t.px * VIEW_W / 256.0f, wy = g_camy + t.py * VIEW_H / 192.0f;
        PL.dir = point_direction(PL.x, PL.y, wx, wy);
        g_touchAim = 30;
    } else {
        int dx = ((held & KEY_A) ? 1 : 0) - ((held & KEY_Y) ? 1 : 0);
        int dy = ((held & KEY_B) ? 1 : 0) - ((held & KEY_X) ? 1 : 0);
        if (dx || dy) { PL.dir = point_direction(0, 0, dx, dy); g_touchAim = 30; }
        else if (g_touchAim > 0) g_touchAim--;
        else if (len > 0 && g_aimTarget < 0) PL.dir += angle_diff(point_direction(0, 0, ax, ay), PL.dir) * 0.25f;
    }
    // apuntado automatico: si no se apunta a mano, mirar al enemigo visible mas cercano
    g_aimTarget = -1;
    if (g_aimMode == AIM_AUTO && g_touchAim == 0) {
        float bd = 230;
        for (int i = 0; i < g_nenemies; i++) {
            Enemy *e = &E[i];
            if (e->state >= E_KO) continue;
            float d = point_distance(PL.x, PL.y, e->x, e->y);
            if (d < bd && line_clear(PL.x, PL.y, e->x, e->y)) { bd = d; g_aimTarget = i; }
        }
        if (g_aimTarget >= 0)
            PL.dir += angle_diff(point_direction(PL.x, PL.y, E[g_aimTarget].x, E[g_aimTarget].y), PL.dir) * 0.5f;
    }

    if (PL.reload > 0) PL.reload--;
    // ataque
    bool trig = (PL.weapon >= 0 && WEAP[PL.weapon].gun) ? (held & KEY_R) : (down & KEY_R);
    if (trig && PL.attack == 0 && PL.reload == 0) {
        // rematar enemigo noqueado bajo los pies
        for (int i = 0; i < g_nenemies; i++) {
            Enemy *e = &E[i];
            if (e->state == E_KO && point_distance(PL.x, PL.y, e->x, e->y) < 26) {
                // remate: el jugador se coloca sobre el enemigo y queda bloqueado un momento (como el original)
                PL.dir = point_direction(PL.x, PL.y, e->x, e->y);
                move_body(&PL.x, &PL.y, (e->x - PL.x) * 0.5f, (e->y - PL.y) * 0.5f, 5);
                kill_enemy(e, PL.weapon >= 0 && !WEAP[PL.weapon].gun ? 3 : PL.weapon >= 0 ? 1 : 0, PL.dir);
                g_execute = PL.weapon >= 0 && WEAP[PL.weapon].gun ? 10 : 22;
                if (g_mask == 5) g_execute /= 2;
                g_shake = 5;
                PL.attack = 20;
                trig = false;
                break;
            }
        }
        if (trig) {
            // ayuda al apuntado (en DS se apunta con 8 direcciones o el stylus):
            // cuerpo a cuerpo -> el enemigo mas cercano delante; armas -> el visible en un cono de 25 grados
            bool gun = PL.weapon >= 0 && WEAP[PL.weapon].gun;
            float best = 1e9, bdir = PL.dir;
            for (int i = 0; i < g_nenemies; i++) {
                Enemy *e = &E[i];
                if (e->state >= E_KO) continue;
                float d = point_distance(PL.x, PL.y, e->x, e->y);
                float dd = point_direction(PL.x, PL.y, e->x, e->y);
                float ad = fabsf(angle_diff(dd, PL.dir));
                bool ok = gun ? (d < 260 && ad < 25) : (d < 36 && ad < 110);
                if (ok && d + ad < best && line_clear(PL.x, PL.y, e->x, e->y)) { best = d + ad; bdir = dd; }
            }
            if (g_aimMode != AIM_OFF) PL.dir = bdir;
            if (gun) {
                if (PL.ammo > 0) {
                    fire(PL.x, PL.y, PL.dir, PL.weapon, true);
                    g_muzzle = 3;
                    {   // casquillo expulsado hacia la derecha del arma
                        int w = PL.weapon;
                        int sh = (w == 1 || w == 6) ? S_SHELL[1] : (w == 9 || w == 11 || w == 12) ? S_SHELL[2] : S_SHELL[0];
                        if (sh >= 0) add_decal(PL.x + lengthdir_x(8 + irand(10), PL.dir - 90 + irand(40) - 20),
                                               PL.y + lengthdir_y(8 + irand(10), PL.dir - 90 + irand(40) - 20), sh, 0, irand(360));
                    }
                    PL.ammo--;
                    PL.reload = WEAP[PL.weapon].delay;
                    PL.attack = 8;
                    g_hudDirty = 1;
                } else if (down & KEY_R) {
                    msg("SIN BALAS: L para lanzar", 60);
                }
            } else {
                PL.attack = 14;
                sfx_play(SND_SWING);
                // golpe cuerpo a cuerpo en arco frontal
                for (int i = 0; i < g_nenemies; i++) {
                    Enemy *e = &E[i];
                    if (e->state >= E_KO) continue;
                    float d = point_distance(PL.x, PL.y, e->x, e->y);
                    float ad = fabsf(angle_diff(point_direction(PL.x, PL.y, e->x, e->y), PL.dir));
                    if (d < 34 && ad < 70 && line_clear(PL.x, PL.y, e->x, e->y)) {
                        if (e->kind >= K_BOSS1) boss_hit(e, 0, PL.dir);
                        else if (PL.weapon < 0 && g_mask != 2) knock_enemy(e, PL.dir);
                        else if (PL.weapon < 0) kill_enemy(e, 0, PL.dir);
                        else if (e->kind == K_FAT && --e->hp > 0) { sfx_play(SND_HIT); g_shake = 3; }
                        else kill_enemy(e, (PL.weapon == 5 || PL.weapon == 8 || PL.weapon == 14 || PL.weapon == 15) ? 3 : 0, PL.dir);
                    }
                }
                alert_all(PL.x, PL.y, 60);
            }
        }
    }
    if (PL.attack > 0) PL.attack--;

    // recoger / lanzar arma
    if (down & KEY_L) {
        // con arma y otra en el suelo a los pies: cambiarlas
        int near = -1;
        float nd = 16;
        for (int i = 0; i < MAXP && PL.weapon >= 0; i++)
            if (P[i].active && !P[i].flying) {
                float d = point_distance(PL.x, PL.y, P[i].x, P[i].y);
                if (d < nd) { nd = d; near = i; }
            }
        if (near >= 0) {
            int w = P[near].weapon, a = P[near].ammo;
            P[near].weapon = PL.weapon; P[near].ammo = PL.ammo; P[near].rot = irand(360);
            PL.weapon = w; PL.ammo = a;
            sfx_play(SND_PICKUP);
        } else if (PL.weapon >= 0) {
            spawn_pickup(PL.x + lengthdir_x(8, PL.dir), PL.y + lengthdir_y(8, PL.dir), PL.weapon,
                         PL.ammo, lengthdir_x(9, PL.dir), lengthdir_y(9, PL.dir));
            PL.weapon = -1;
            PL.ammo = 0;
            sfx_play(SND_THROW);
        } else {
            int best = -1;
            float bd = 26;
            for (int i = 0; i < MAXP; i++)
                if (P[i].active && !P[i].flying) {
                    float d = point_distance(PL.x, PL.y, P[i].x, P[i].y);
                    if (d < bd) { bd = d; best = i; }
                }
            if (best >= 0) {
                PL.weapon = P[best].weapon;
                PL.ammo = P[best].ammo;
                if (g_mask == 8 && WEAP[PL.weapon].gun) PL.ammo += PL.ammo / 2;
                P[best].active = false;
                sfx_play(SND_PICKUP);
            }
        }
        g_hudDirty = 1;
    }
}

// ================================================================ enemigos
static bool enemy_sees(Enemy *e) {
    if (!PL.alive) return false;
    float dx = PL.x - e->x, dy = PL.y - e->y;
    float range = g_mask == 22 ? 160 : 260;
    if (dx * dx + dy * dy > range * range) return false;
    float d = sqrtf(dx * dx + dy * dy);
    float ad = fabsf(angle_diff(point_direction(e->x, e->y, PL.x, PL.y), e->dir));
    if (ad > 80 && d > 40) return false;
    return line_clear(e->x, e->y, PL.x, PL.y);
}

// ================================================================ jefes
static inline void shadow(int id, int frame, int x, int y, int xs, int ys, int ang);
// Comportamientos propios de este port (inspirados en los del original):
//  K_BOSS1   bruto: aparece al despejar el piso; los golpes solo le hacen gracia, cae a balazos
//  K_BOSS2   cuchillo: espera en el ordenador, luego te rodea y embiste; vulnerable tras embestir
//  K_PANTHER panteras: sentadas hasta verte; caminan y luego corren hacia ti
//  K_GUARD   guardaespaldas: carga cuando no quedan panteras; dos golpes lo noquean
//  K_BOSS4   jefe final: con las panteras y el guardaespaldas muertos, dispara rafagas; vulnerable al recargar
static bool others_alive(Enemy *self, int kindMask) {
    for (int i = 0; i < g_nenemies; i++) {
        Enemy *o = &E[i];
        if (o == self || o->state == E_DEAD || o->state == E_KO) continue;
        if (kindMask ? (kindMask & (1 << o->kind)) : o->kind < K_BOSS1) return true;
    }
    return false;
}

// avanza hacia el jugador: en linea recta si lo ve, si no por la rejilla de navegacion
static void boss_chase(Enemy *e, float speed) {
    float tx = PL.x, ty = PL.y;
    if (!line_clear(e->x, e->y, PL.x, PL.y)) {
        float nx, ny;
        if (nav_step(e->x, e->y, PL.x, PL.y, &nx, &ny)) { tx = nx; ty = ny; }
    }
    float d = point_direction(e->x, e->y, tx, ty);
    e->dir += angle_diff(d, e->dir) * 0.3f;
    move_body(&e->x, &e->y, lengthdir_x(speed, e->dir), lengthdir_y(speed, e->dir), 6);
    e->anim += speed * 0.12f;
    e->legs += speed * 0.2f;
}

static void boss_update(Enemy *e) {
    if (e->state == E_DEAD) return;
    float dist = point_distance(e->x, e->y, PL.x, PL.y);
    float pdir = point_direction(e->x, e->y, PL.x, PL.y);
    if (e->stun > 0) e->stun--;
    switch (e->kind) {
    case K_BOSS1:
        if (e->phase == 0) {  // escondido hasta despejar el piso
            if (!others_alive(e, 0)) {
#ifdef HM_AUTOPLAY
                fprintf(stderr, "[f%u] aparece el jefe 1\n", (unsigned)g_frame);
#endif
                e->phase = 1; e->timer = 50; g_shake = 8; msg("Algo se acerca...", 120); sfx_play(SND_DOOROPEN); }
            return;
        }
        if (e->timer > 0) { e->timer--; e->dir = pdir; return; }
        if (!PL.alive || e->stun > 0) return;
        if (e->attack > 0) {
            if (--e->attack == 9 && dist < 24) player_die(0);
            return;
        }
        if (dist < 18) { e->attack = 19; e->dir = pdir; sfx_play(SND_SWING); return; }
        boss_chase(e, 2.3f);
        return;
    case K_BOSS2:
        if (e->phase == 0) {  // en el ordenador hasta ver al jugador
            e->anim += 0.25f;
            if (dist < 220 && line_clear(e->x, e->y, PL.x, PL.y)) {
                e->phase = 1; e->timer = 200; e->orbit = point_direction(PL.x, PL.y, e->x, e->y);
                msg("Cuidado con el cuchillo", 120);
            }
            return;
        }
        if (!PL.alive) return;
        if (e->stun > 0) return;  // esquivando o recuperandose
        if (e->phase == 2) {      // embestida
            e->dir += angle_diff(pdir, e->dir) * 0.08f;
            move_body(&e->x, &e->y, lengthdir_x(4.2f, e->dir), lengthdir_y(4.2f, e->dir), 6);
            e->legs += 0.8f;
            if (dist < 18) player_die(0);
            if (--e->timer <= 0 || dist < 18) { e->phase = 3; e->timer = 55; }
            return;
        }
        if (e->phase == 3) { if (--e->timer <= 0) { e->phase = 1; e->timer = 160 + irand(80); } return; }  // vulnerable
        // rodear al jugador a ~70 px
        e->orbit += 1.4f;
        float tx = PL.x + lengthdir_x(70, e->orbit), ty = PL.y + lengthdir_y(70, e->orbit);
        float td = point_distance(e->x, e->y, tx, ty);
        float sp = td * 0.1f > 3 ? 3 : td * 0.1f;
        float md = point_direction(e->x, e->y, tx, ty);
        move_body(&e->x, &e->y, lengthdir_x(sp, md), lengthdir_y(sp, md), 6);
        e->legs += sp * 0.2f;
        e->dir = pdir;
        if (--e->timer <= 0) { e->phase = 2; e->timer = 40; sfx_play(SND_SWING); }
        return;
    case K_PANTHER:
        if (e->phase == 0) {
            e->anim += 0.08f;
            if (dist < 190 && line_clear(e->x, e->y, PL.x, PL.y) && --e->timer <= 0) { e->phase = 1; e->timer = 90; }
            return;
        }
        if (!PL.alive) return;
        if (e->phase == 1 && --e->timer <= 0) e->phase = 2;  // de caminar a correr
        boss_chase(e, e->phase == 1 ? 1.2f : 4.2f);
        if (dist < 13) player_die(0);
        return;
    case K_GUARD:
        if (e->state == E_KO) return;  // queda noqueado hasta que lo rematen
        if (e->phase == 0) {
            if (!others_alive(e, 1 << K_PANTHER)) { e->phase = 1; e->timer = 60; msg("El guardaespaldas va a por ti", 120); }
            return;
        }
        if (e->timer > 0) { e->timer--; e->dir = pdir; return; }
        if (!PL.alive || e->stun > 0) return;
        if (e->attack > 0) { if (--e->attack == 8 && dist < 34) player_die(0); return; }
        if (dist < 28) { e->attack = 16; e->dir = pdir; sfx_play(SND_SWING); return; }
        boss_chase(e, 3.2f);
        return;
    case K_BOSS4:
        if (e->phase == 0) {  // espera a que caigan sus mascotas y su guardaespaldas
            e->anim += 0.1f;
            if (!others_alive(e, (1 << K_PANTHER) | (1 << K_GUARD))) { e->phase = 1; e->timer = 90; msg("Ultima oportunidad", 120); }
            return;
        }
        if (e->phase == 1) { e->anim += 0.12f; if (--e->timer <= 0) { e->phase = 2; e->timer = 40; } return; }  // coge las armas
        if (!PL.alive) return;
        e->dir += angle_diff(pdir, e->dir) * (e->phase == 2 ? 0.05f : 0.02f);
        if (e->phase == 2) {  // rafaga
            e->anim += 0.5f;
            if ((e->timer & 3) == 0) fire(e->x + lengthdir_x(10, e->dir + 90 * ((e->timer >> 2) & 1 ? 1 : -1)),
                                         e->y + lengthdir_y(10, e->dir + 90 * ((e->timer >> 2) & 1 ? 1 : -1)),
                                         e->dir + irand(9) - 4, 12, false);
            if (--e->timer <= 0) { e->phase = 3; e->timer = 110; msg("Recargando!", 60); }
        } else if (e->phase == 3) {  // recarga: vulnerable
            if (--e->timer <= 0) { e->phase = 2; e->timer = 44; }
        }
        return;
    }
}

// impacto sobre un jefe (how: 0 cuerpo a cuerpo, 1 bala, 2 puerta/arma lanzada); true si lo absorbe
static bool boss_hit(Enemy *e, int how, float fromDir) {
    if (e->state == E_DEAD) return false;
    switch (e->kind) {
    case K_BOSS1:
        if (e->phase == 0) return false;
        if (how == 1) {
            e->stun = 6; e->hp--;
            if (e->hp <= 0) kill_enemy(e, 2, fromDir);
            else { g_shake = 3; sfx_play(SND_HIT); }
        } else {
            // se rie de los golpes; al tercero cae de espaldas y queda muy tocado
            e->stun = 40; e->hits++;
            sfx_play(SND_PUNCH);
            if (e->hits % 3 == 0) { e->hp -= 4; move_body(&e->x, &e->y, lengthdir_x(14, fromDir), lengthdir_y(14, fromDir), 6); }
            if (e->hp <= 0) kill_enemy(e, 0, fromDir);
            else if (e->hits % 3) msg("Ni lo ha notado...", 60);
        }
        return true;
    case K_BOSS2:
        if (e->phase == 0) { e->phase = 3; e->timer = 30; }
        // vulnerable tras embestir, al contraatacar durante la embestida, a balazos, o si se le acosa
        // (esquiva dos golpes seguidos como mucho)
        if (how == 1 || e->phase == 3 || e->phase == 2 || ++e->hits >= 3) {
            e->hits = 0;
            e->hp--;
            e->stun = 30; e->phase = 1; e->timer = 200;
            move_body(&e->x, &e->y, lengthdir_x(16, fromDir), lengthdir_y(16, fromDir), 6);
            if (e->hp <= 0) kill_enemy(e, how == 1 ? 1 : 3, fromDir);
            else { sfx_play(SND_HIT); g_shake = 4; msg("Esta herido!", 60); }
        } else {  // esquiva
            e->stun = 18;
            move_body(&e->x, &e->y, lengthdir_x(22, fromDir), lengthdir_y(22, fromDir), 6);
            sfx_play(SND_SWING);
        }
        return true;
    case K_PANTHER:
        kill_enemy(e, how == 1 ? 1 : 0, fromDir);
        return true;
    case K_GUARD:
        if (e->state == E_KO) return false;
        e->hp--;
        e->stun = how == 1 ? 15 : 45;
        move_body(&e->x, &e->y, lengthdir_x(10, fromDir), lengthdir_y(10, fromDir), 6);
        sfx_play(SND_HIT);
        g_shake = 4;
        if (e->hp <= 0) { e->state = E_KO; e->dir = fromDir; msg("Noqueado: R para rematar", 120); }
        return true;
    case K_BOSS4:
        if (e->phase < 2) return true;  // detras del escritorio, aun sin armas
        if (how == 1 || e->phase == 3) {
            e->hp -= how == 1 ? 1 : 3;
            sfx_play(SND_HIT);
            if (e->hp <= 0) kill_enemy(e, how == 1 ? 1 : 0, fromDir);
        }
        return true;
    }
    return false;
}

static void boss_draw(Enemy *e) {
    int body = -1, frame = (int)e->anim, legs = -1, ang = (int)e->dir;
    switch (e->kind) {
    case K_BOSS1:
        if (e->phase == 0) return;
        legs = S_FATLEGS2;
        body = e->stun > 0 ? S_B1TAUNT : e->attack > 0 ? S_B1ATT : S_B1WALK;
        if (e->stun > 0) frame = (40 - e->stun) / 8;
        if (e->attack > 0) frame = (19 - e->attack) / 3;
        break;
    case K_BOSS2:
        if (e->phase == 0) { body = S_B2COMP; ang = 0; break; }
        legs = S_BIKERLEGS;
        body = e->stun > 0 ? S_B2DODGE : e->phase == 2 ? S_B2ATT : e->phase == 1 && e->timer < 30 ? S_B2WALKC : S_B2WALK;
        frame = e->phase == 2 ? (40 - e->timer) / 4 : (int)e->legs;
        break;
    case K_PANTHER:
        body = e->phase == 0 ? S_PANSIT : e->phase == 1 ? S_PANWALK : S_PANRUN;
        frame = e->phase == 0 ? (int)e->anim : (int)e->legs;
        ang = (int)e->dir + 90;
        break;
    case K_GUARD:
        if (e->state == E_KO) { body = S_BGKO; frame = 0; break; }
        legs = e->phase > 0 && e->timer == 0 ? S_BGLEGS : -1;
        body = S_BGATT;
        frame = e->attack > 0 ? (16 - e->attack) / 3 : 0;
        break;
    case K_BOSS4:
        body = e->phase <= 0 ? S_B4IDLE : e->phase == 1 ? S_B4GUNS : e->phase == 2 ? S_B4SHOOT : S_B4RELOAD;
        if (e->phase == 1) frame = (90 - e->timer) / 10;
        ang = (int)e->dir + 90;
        if (e->phase == 0) ang = 0;
        break;
    }
    if (body < 0) return;
    if (legs >= 0) draw_sprite(legs, (int)e->legs, e->x, e->y, 256, 256, (int)e->dir, 0, 31, 0x7FFF);
    shadow(body, frame, e->x, e->y, 256, 256, ang);
    draw_sprite(body, frame, e->x, e->y, 256, 256, ang, 1, 31, e->stun > 0 && (g_frame & 2) ? RGB15(31, 20, 20) : 0x7FFF);
}

static void enemy_update(Enemy *e) {
    if (e->kind >= K_BOSS1) { boss_update(e); return; }
    if (e->state == E_DEAD) {
        if (e->orbit > 0.2f) {  // cuerpo deslizando: deja un rastro de sangre
            float nx = e->x + lengthdir_x(e->orbit, e->dir), ny = e->y + lengthdir_y(e->orbit, e->dir);
            if (box_free(nx, ny, 4)) { e->x = nx; e->y = ny; if (irand(2)) add_decal(e->x, e->y, -3, 0, 0); }
            else e->orbit = 0;
            e->orbit *= 0.82f;
        }
        return;
    }
    if (e->state == E_KO) {
        if (--e->timer <= 0) { e->state = E_SEARCH; e->lx = PL.x; e->ly = PL.y; }
        return;
    }
    // la linea de vision es cara: cerca se calcula siempre, lejos cada 3 frames (escalonado)
    bool sees;
    float pdx = PL.x - e->x, pdy = PL.y - e->y;
    if (pdx * pdx + pdy * pdy < 70 * 70 || ((g_frame + (e - E)) % 3) == 0) e->seesCache = enemy_sees(e);
    sees = e->seesCache;
    if (sees) {
        if (e->state != E_CHASE) {
            e->react = (e->weapon >= 0 && WEAP[e->weapon].gun ? 18 : 6) * (g_mask == 10 ? 2 : 1);
            if (e->state == E_IDLE && e->idleSprite >= 0) e->react += 14;  // distraido (fumando, bebiendo...): tarda mas
            else if (e->state == E_IDLE) e->react += 4;
        }
        e->state = E_CHASE;
        e->lx = PL.x; e->ly = PL.y;
    }
    float speed = 0;
    switch (e->state) {
    case E_IDLE:
        if (e->idleSprite >= 0) e->anim += 0.12f;  // animacion propia (fumar, beber, telefono...)
        else if (e->timer > 0) {  // guardia mirando alrededor
            e->dir += angle_diff(e->lx, e->dir) * 0.05f;
            e->timer--;
        } else if (irand(400) == 0 && e->kind == K_NORMAL) { e->lx = e->dir + (irand(2) ? 35 : -35); e->timer = 90; }
        break;
    case E_PATROL: {
        speed = 0.9f;
        float nx = e->x + lengthdir_x(10, e->dir), ny = e->y + lengthdir_y(10, e->dir);
        if (!box_free(nx, ny, 5)) e->dir += irand(2) ? 90 : -90;
        if (irand(240) == 0) e->dir += irand(2) ? 90 : -90;
        break;
    }
    case E_CHASE: {
        float pd = point_direction(e->x, e->y, PL.x, PL.y);
        e->dir += angle_diff(pd, e->dir) * 0.3f;
        float dist = point_distance(e->x, e->y, PL.x, PL.y);
        if (!sees) { e->state = E_SEARCH; break; }
        if (e->react > 0) { e->react--; break; }
        if (e->weapon >= 0 && WEAP[e->weapon].gun) {
            speed = dist > 90 ? 1.2f : 0;
            if (e->reload > 0) e->reload--;
            else if (PL.alive) {
                fire(e->x, e->y, e->dir, e->weapon, false);
                e->reload = WEAP[e->weapon].delay * 2 + 4;
                e->attack = 8;
            }
        } else if (e->weapon < 0 && (e->kind == K_NORMAL || e->kind == K_POLICE)) {
            // desarmado: ir a por el arma mas cercana (como en el original)
            int best = -1;
            float bd = 200;
            for (int i = 0; i < MAXP; i++)
                if (P[i].active && !P[i].flying) {
                    float d = point_distance(e->x, e->y, P[i].x, P[i].y);
                    if (d < bd && line_clear(e->x, e->y, P[i].x, P[i].y)) { bd = d; best = i; }
                }
            if (best >= 0) {
                e->dir = point_direction(e->x, e->y, P[best].x, P[best].y);
                speed = 2.0f;
                if (bd < 10) {
                    e->weapon = P[best].weapon;
                    P[best].active = false;
                    e->react = 15;
                }
            } else {
                speed = dist > 16 ? 2.0f : 0;
            }
        } else {
            speed = e->kind == K_DOG ? 3.1f : e->kind == K_FAT ? 1.4f : 2.1f;
            // si un mueble se interpone, rodearlo por la rejilla de navegacion
            if (dist > 20 && ((g_frame + (e - E)) % 8) == 0) {
                float nx, ny;
                e->hasWp = !move_clear(e->x, e->y, PL.x, PL.y) && nav_step(e->x, e->y, PL.x, PL.y, &nx, &ny);
                if (e->hasWp) { e->wx = nx; e->wy = ny; }
            }
            if (e->hasWp && dist > 20) e->dir = point_direction(e->x, e->y, e->wx, e->wy);
            if (dist < 20 && e->attack == 0) {
                e->attack = 18;
            }
        }
        break;
    }
    case E_SEARCH: {
        float d = point_distance(e->x, e->y, e->lx, e->ly);
        // recalcular la ruta cada 12 frames (escalonado entre enemigos)
        if (((g_frame + (e - E)) % 12) == 0) {
            float nx, ny;
            if (nav_step(e->x, e->y, e->lx, e->ly, &nx, &ny)) { e->wx = nx; e->wy = ny; e->hasWp = true; }
            else e->hasWp = false;
        }
        float tx = e->hasWp ? e->wx : e->lx, ty = e->hasWp ? e->wy : e->ly;
        e->dir += angle_diff(point_direction(e->x, e->y, tx, ty), e->dir) * 0.35f;
        speed = 1.8f;
        if (d < 10 || ++e->timer > 900) { e->state = E_PATROL; e->timer = 0; e->hasWp = false; }
        break;
    }
    }
    if (e->attack > 0) {
        e->attack--;
        // golpe cuerpo a cuerpo en mitad de la animacion
        if (e->attack == 9 && ((e->weapon >= 0 && !WEAP[e->weapon].gun) || e->kind == K_DOG || e->kind == K_FAT) &&
            point_distance(e->x, e->y, PL.x, PL.y) < 26 &&
            fabsf(angle_diff(point_direction(e->x, e->y, PL.x, PL.y), e->dir)) < 70 &&
            !(e->kind == K_DOG && g_mask == 12))
            player_die(0);
        if (e->weapon < 0 || !WEAP[e->weapon].gun) speed *= 0.3f;
    }
    if (speed > 0) {
        float ox = e->x, oy = e->y;
        move_body(&e->x, &e->y, lengthdir_x(speed, e->dir), lengthdir_y(speed, e->dir), 5);
        float m = point_distance(ox, oy, e->x, e->y);
        e->legs += m * 0.12f;
        e->anim += m * 0.08f;
        if (m < speed * 0.3f) e->stuck++; else if (e->stuck > 0) e->stuck -= 2;
        if (e->stuck > 10) {
            // atascado (esquina de pasillo, marco de puerta): deslizarse de lado y pedir ruta nueva
            float side = (e->stuck / 16) & 1 ? 90 : -90;
            move_body(&e->x, &e->y, lengthdir_x(1.5f, e->dir + side), lengthdir_y(1.5f, e->dir + side), 5);
            float tx = e->state == E_CHASE ? PL.x : e->lx, ty = e->state == E_CHASE ? PL.y : e->ly, nx, ny;
            if (e->state >= E_CHASE && nav_step(e->x, e->y, tx, ty, &nx, &ny)) {
                e->wx = nx; e->wy = ny; e->hasWp = true;
                e->dir = point_direction(e->x, e->y, nx, ny);
            } else if (e->state == E_PATROL || e->state == E_SEARCH) e->dir += irand(2) ? 90 : -90;
            if (e->stuck > 70) {  // no hay manera: dar media vuelta y volver a buscar
                e->dir += 180;
                if (e->state == E_CHASE) { e->state = E_SEARCH; e->lx = PL.x; e->ly = PL.y; e->timer = 0; }
                e->stuck = 0;
            }
        }
    } else if (e->stuck > 0) e->stuck--;
}

// ================================================================ puertas
static void doors_update(void) {
    for (int di = 0; di < g_ndoorList; di++) {
        int i = g_doorList[di];
        if (g_insts[i].cls != C_DOOR) continue;
        Inst *in = &g_insts[i];
        Door *d = &g_doors[i];
        float ang = d->rest + d->a;
        float hx = in->x, hy = in->y;
        float ex = hx + lengthdir_x(d->len, ang), ey = hy + lengthdir_y(d->len, ang);
        // empuje por cuerpos (jugador y enemigos activos)
        for (int k = -1; k < g_nenemies; k++) {
            float bx, by;
            bool isP = k < 0;
            if (isP) { if (!PL.alive) continue; bx = PL.x; by = PL.y; }
            else { if (E[k].state >= E_KO) continue; bx = E[k].x; by = E[k].y; }
            float vx = ex - hx, vy = ey - hy;
            float t = ((bx - hx) * vx + (by - hy) * vy) / (vx * vx + vy * vy);
            if (t < 0.15f || t > 1) continue;
            float px = hx + vx * t, py = hy + vy * t;
            float dist = point_distance(bx, by, px, py);
            if (dist < 8) {
                float cross = vx * (by - hy) - vy * (bx - hx);
                // la puerta gira alejandose del cuerpo
                float push = (cross > 0 ? -1 : 1) * (isP ? 9 : 5);
                if (fabsf(d->av) < 1 && fabsf(d->a) < 5) sfx_play(SND_DOOROPEN);
                if (fabsf(d->av) < fabsf(push)) d->av = push;
            }
        }
        // golpe de puerta: noquea enemigos en su barrido
        if (fabsf(d->av) > 4) {
            for (int k = 0; k < g_nenemies; k++) {
                Enemy *e = &E[k];
                if (e->state >= E_KO) continue;
                for (float t = 0.4f; t <= 1.0f; t += 0.2f) {
                    float px = hx + (ex - hx) * t, py = hy + (ey - hy) * t;
                    if (point_distance(px, py, e->x, e->y) < 8) {
                        if (e->kind >= K_BOSS1) boss_hit(e, 2, point_direction(hx, hy, e->x, e->y));
                        else if (g_mask == 4) kill_enemy(e, 0, point_direction(hx, hy, e->x, e->y));
                        else knock_enemy(e, point_direction(hx, hy, e->x, e->y));
                        sfx_play(SND_DOORHIT);
                        g_shake = 3;
                        break;
                    }
                }
            }
        }
        d->a += d->av;
        d->av *= 0.86f;
        if (d->a > 100) { d->a = 100; d->av = -d->av * 0.3f; }
        if (d->a < -100) { d->a = -100; d->av = -d->av * 0.3f; }
    }
}

// ================================================================ proyectiles
static void bullets_update(void) {
    for (int i = 0; i < MAXB; i++) {
        Bullet *b = &B[i];
        if (b->life <= 0) continue;
        b->life--;
        for (int s = 0; s < 4 && b->life > 0; s++) {
            b->x += b->dx / 4;
            b->y += b->dy / 4;
            if (gcell((int)b->x, (int)b->y) & 1) { b->life = 0; break; }
            if ((gcell((int)b->x, (int)b->y) & 2) && glass_break_at(b->x, b->y, 1)) continue;
            if (b->player) {
                for (int k = 0; k < g_nenemies; k++) {
                    Enemy *e = &E[k];
                    if (e->state == E_DEAD) continue;
                    if (fabsf(e->x - b->x) < (e->kind >= K_BOSS1 ? 10 : 7) && fabsf(e->y - b->y) < (e->kind >= K_BOSS1 ? 10 : 7)) {
                        if (e->kind >= K_BOSS1) { if (!boss_hit(e, 1, point_direction(0, 0, b->dx, b->dy))) continue; }
                        else kill_enemy(e, 1, point_direction(0, 0, b->dx, b->dy));
                        b->life = 0;
                        break;
                    }
                }
            } else if (PL.alive && fabsf(PL.x - b->x) < 6 && fabsf(PL.y - b->y) < 6) {
                player_die(1);
                b->life = 0;
            }
        }
    }
    for (int i = 0; i < MAXP; i++) {
        Pickup *p = &P[i];
        if (!p->active || !p->flying) continue;
        float nx = p->x + p->dx, ny = p->y + p->dy;
        if (gcell((int)nx, (int)ny) & 2) { p->dx = -p->dx * 0.3f; p->dy = -p->dy * 0.3f; }
        else { p->x = nx; p->y = ny; }
        p->rot += 25;
        float sp = sqrtf(p->dx * p->dx + p->dy * p->dy);
        if (sp > 4) {
            for (int k = 0; k < g_nenemies; k++)
                if (E[k].state < E_KO && point_distance(p->x, p->y, E[k].x, E[k].y) < 10) {
                    if (E[k].kind >= K_BOSS1) boss_hit(&E[k], 2, point_direction(0, 0, p->dx, p->dy));
                    else if (g_mask == 14) kill_enemy(&E[k], 0, point_direction(0, 0, p->dx, p->dy));
                    else knock_enemy(&E[k], point_direction(0, 0, p->dx, p->dy));
                    p->dx *= -0.2f; p->dy *= -0.2f;
                }
        }
        p->dx *= 0.92f; p->dy *= 0.92f;
        if (sp < 0.3f) p->flying = false;
    }
}

// ================================================================ dibujo
static inline bool onscreen(int x, int y, int m) {
    return x > g_camx - m && x < g_camx + VIEW_W + m && y > g_camy - m && y < g_camy + VIEW_H + m;
}

static int zdepth(int depth) {
    if (depth > 3000) depth = 3000;
    if (depth < -3000) depth = -3000;
    return -depth;
}


// texto con la fuente propia; (sx, sy) en coordenadas de vista (0..VIEW_W, 0..VIEW_H)
static void draw_text(int sx, int sy, const char *t, int scale, u16 color, u16 shadow, int z, bool world) {
    if (S_FONT < 0) return;
    int adv = 11 * scale / 256;
    int ox = world ? 0 : (int)g_camx, oy = world ? 0 : (int)g_camy;
    for (int i = 0; t[i]; i++) {
        int c = t[i];
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c < 32 || c > 95 || c == ' ') continue;
        int wob = (int)(sinf((g_frame + i * 9) * 0.12f) * 1.5f);
        int x = ox + sx + i * adv, y = oy + sy + wob;
        draw_sprite(S_FONT, c - 32, x + 2, y + 2, scale, scale, 0, z, 31, shadow);
        draw_sprite(S_FONT, c - 32, x, y, scale, scale, 0, z + 1, 31, color);
    }
}

// sombra de un sprite (como el original): copia negra translucida desplazada
static inline void shadow(int id, int frame, int x, int y, int xs, int ys, int ang) {
    draw_sprite(id, frame, x + 3, y + 3, xs, ys, ang, -3300, 9, 0);
}

static int tile_cmp(const void *a, const void *b) { return ((const Tile *)a)->y - ((const Tile *)b)->y; }

static void draw_world(void) {
    // fondo: degradado animado magenta/morado fuera de las paredes
    {
        float t = g_frame * 0.01f;
        int r0 = 24 + (int)(sinf(t) * 6), b0 = 14 + (int)(sinf(t * 0.7f) * 6);
        u16 ctop = RGB15(r0, 2, b0), cbot = RGB15(r0 / 3, 0, b0 / 2 + 6);
        draw_gradient((int)g_camx - 80, (int)g_camy - 80, VIEW_W + 160, VIEW_H + 160, -4095, ctop, cbot);
    }
    // tiles (suelo y capas)
    // tiles ordenados por y: empezar en la primera fila visible
    int lo = 0, hi = g_ntiles, y0 = (int)g_camy - 48;
    while (lo < hi) { int m = (lo + hi) / 2; if (g_tiles[m].y < y0) lo = m + 1; else hi = m; }
    for (int i = lo; i < g_ntiles; i++) {
        Tile *t = &g_tiles[i];
        if (t->y > g_camy + VIEW_H + 48) break;
        if (t->x < g_camx - 32 || t->x > g_camx + VIEW_W + 16 || t->y < g_camy - 32 || t->y > g_camy + VIEW_H + 16)
            continue;
        int z = t->z >= 30000 ? -4000 + (t->z - 30000) : zdepth(t->z);
        tiles_draw_quad(t->x, t->y, t->cell, z);
    }
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE);
    glColor(RGB15(31, 31, 31));
    // manchas de sangre / charcos
    int nd = g_ndecals < MAXD ? g_ndecals : MAXD;
    for (int i = 0; i < nd; i++)
        if (onscreen(D[i].x, D[i].y, 48)) {
            if (D[i].spr == -2) draw_rect(D[i].x, D[i].y, 2, 2, -3490, RGB15(24, 31, 31), 24);
            else if (D[i].spr == -3) draw_rect(D[i].x, D[i].y, 2 + (D[i].x & 1), 2 + (D[i].y & 1), -3495, RGB15(16, 0, 0), 28);
            else draw_sprite(D[i].spr, D[i].frame, D[i].x, D[i].y, 256, 256, D[i].ang, -3500, 31, 0x7FFF);
        }
    drops_draw();
    // instancias estaticas
    for (int i = 0; i < g_ninsts; i++) {
        Inst *in = &g_insts[i];
        if (in->cls != C_DECOR && in->cls != C_WALL && in->cls != C_SOLID && in->cls != C_DOOR &&
            in->cls != C_GLASS)
            continue;
        const ObjDef *o = &g_objs[in->obj];
        if (o->sprite < 0 || !(o->flags & 2) || (in->flags & 0x4000)) continue;
        int m = 64 + (abs(in->xs) + abs(in->ys)) / 8;
        if (!onscreen(in->x, in->y, m)) continue;
        if (in->flags & 0x8000) {
            draw_sprite(o->sprite, in->idx, in->x, in->y, in->xs, in->ys, in->ang, -3400, 10, 0);
            continue;
        }
        int ang = in->ang;
        if (in->cls == C_DOOR) ang = (int)g_doors[i].a + ang;
        if (in->cls != C_WALL && in->cls != C_GLASS) shadow(o->sprite, in->idx, in->x, in->y, in->xs, in->ys, ang);
        draw_sprite(o->sprite, in->idx, in->x, in->y, in->xs, in->ys, ang, zdepth(o->depth), 31, 0x7FFF);
    }
    // armas en el suelo
    for (int i = 0; i < MAXP; i++)
        if (P[i].active && onscreen(P[i].x, P[i].y, 40)) {
            shadow(S_WEAPONS, P[i].weapon, P[i].x, P[i].y, 256, 256, (int)P[i].rot);
            draw_sprite(S_WEAPONS, P[i].weapon, P[i].x, P[i].y, 256, 256, (int)P[i].rot, -1, 31, 0x7FFF);
        }
    // enemigos
    for (int i = 0; i < g_nenemies; i++) {
        Enemy *e = &E[i];
        if (!onscreen(e->x, e->y, 48)) continue;
        if (e->state == E_DEAD) {
            draw_sprite(e->deadSprite, e->deadFrame, e->x, e->y, 256, 256, (int)e->dir, -5, 31, 0x7FFF);
        } else if (e->kind >= K_BOSS1) {
            boss_draw(e);
        } else if (e->state == E_KO) {
            draw_sprite(e->kind == K_POLICE ? S_POLKO : S_EBACK, 0, e->x, e->y, 256, 256, (int)e->dir, -4, 31, 0x7FFF);
        } else if (e->state == E_IDLE && e->idleSprite >= 0) {
            draw_sprite(e->idleSprite, (int)e->anim, e->x, e->y, 256, 256, (int)e->dir, 1, 31, 0x7FFF);
        } else {
            int body = e->weapon >= 0 ? SPW[e->weapon][2] : S_EUNARMED;
            int attack = e->weapon >= 0 ? SPW[e->weapon][3] : -1;
            int legs = S_ELEGS;
            if (e->kind == K_DOG) { body = e->state == E_CHASE ? S_DOGRUN : S_DOGWALK; attack = -1; legs = -1; }
            else if (e->kind == K_FAT) { body = S_FATWALK; attack = S_FATATT; legs = S_FATLEGS; }
            else if (e->kind == K_POLICE) {
                int w = e->weapon;
                body = w < 0 ? S_POLUN : w == 0 ? S_POLM16 : (w == 1 || w == 6) ? S_POLSG :
                       WEAP[w].gun ? S_POLGUN : S_POLNS;
                attack = (w >= 0 && !WEAP[w].gun) ? S_POLATTNS : -1;
                legs = S_POLLEGS;
            }
            int frame = (int)e->anim;
            if (e->attack > 0 && attack >= 0) {
                body = attack;
                Sprite *s = spr_info(body);
                int n = s ? s->nframes : 1;
                frame = n - 1 - e->attack * n / 19;
            }
            if (e->state != E_IDLE && legs >= 0)
                draw_sprite(legs, (int)e->legs, e->x, e->y, 256, 256, (int)e->dir, 0, 31, 0x7FFF);
            shadow(body, frame, e->x, e->y, 256, 256, (int)e->dir);
            draw_sprite(body, frame, e->x, e->y, 256, 256, (int)e->dir, 1, 31, 0x7FFF);
        }
    }
    // jugador
    if (PL.alive) {
        float mv = sqrtf(PL.vx * PL.vx + PL.vy * PL.vy);
        if (mv > 0.3f)
            draw_sprite(S_LEGS, (int)PL.legs, PL.x, PL.y, 256, 256,
                        (int)point_direction(0, 0, PL.vx, PL.vy), 1, 31, 0x7FFF);
        int body, frame;
        if (PL.attack > 0) {
            body = PL.weapon >= 0 ? SPW[PL.weapon][1] : S_PUNCHA;
            Sprite *s = spr_info(body);
            int n = s ? s->nframes : 1;
            int dur = PL.weapon >= 0 && WEAP[PL.weapon].gun ? 9 : 15;
            frame = (dur - PL.attack) * n / dur;
        } else {
            body = PL.weapon >= 0 ? SPW[PL.weapon][0] : S_PUNCHW;
            frame = (int)PL.anim;
        }
        shadow(body, frame, PL.x, PL.y, 256, 256, (int)PL.dir);
        draw_sprite(body, frame, PL.x, PL.y, 256, 256, (int)PL.dir, 2, 31, 0x7FFF);
    } else {
        draw_sprite(PL.deadSpr, 0, PL.x, PL.y, 256, 256, (int)PL.dir, -4, 31, 0x7FFF);
    }
    // destello del disparo
    if (g_muzzle > 0 && PL.alive) {
        g_muzzle--;
        float mx = PL.x + lengthdir_x(18, PL.dir), my = PL.y + lengthdir_y(18, PL.dir);
        draw_rect((int)mx - 4, (int)my - 4, 8, 8, 44, RGB15(31, 31, 12), 26);
        draw_rect((int)mx - 2, (int)my - 2, 4, 4, 45, RGB15(31, 31, 31), 31);
    }
    // marca del objetivo del apuntado automatico
    if (g_aimTarget >= 0 && PL.alive) {
        Enemy *e = &E[g_aimTarget];
        int r = 11 + ((g_frame >> 2) & 1);
        u16 c = RGB15(31, 6, 22);
        draw_rect((int)e->x - r, (int)e->y - r, 5, 2, 42, c, 31); draw_rect((int)e->x - r, (int)e->y - r, 2, 5, 42, c, 31);
        draw_rect((int)e->x + r - 5, (int)e->y - r, 5, 2, 42, c, 31); draw_rect((int)e->x + r - 2, (int)e->y - r, 2, 5, 42, c, 31);
        draw_rect((int)e->x - r, (int)e->y + r - 2, 5, 2, 42, c, 31); draw_rect((int)e->x - r, (int)e->y + r - 5, 2, 5, 42, c, 31);
        draw_rect((int)e->x + r - 5, (int)e->y + r - 2, 5, 2, 42, c, 31); draw_rect((int)e->x + r - 2, (int)e->y + r - 5, 2, 5, 42, c, 31);
    }
    // indicador de salida cuando el piso esta despejado
    if (g_clear && g_hasExit && (g_frame & 16)) {
        draw_rect((int)g_exitX - 6, (int)g_exitY - 6, 12, 12, 40, RGB15(31, 31, 8), 20);
        draw_rect((int)g_exitX - 3, (int)g_exitY - 3, 6, 6, 41, RGB15(31, 8, 20), 31);
    }
    // balas
    for (int i = 0; i < MAXB; i++)
        if (B[i].life > 0)
            draw_sprite(S_BULLET, 0, B[i].x, B[i].y, 256, 256,
                        (int)point_direction(0, 0, B[i].dx, B[i].dy), 5, 31, 0x7FFF);
    // textos flotantes de puntos
    for (int i = 0; i < 8; i++) {
        Popup *p = &g_pop[i];
        if (p->t <= 0) continue;
        p->t--;
        char b[16];
        snprintf(b, sizeof b, "+%dPTS", p->val);
        draw_text((int)p->x - 20, (int)p->y - 30 - (70 - p->t) / 4, b, 200, RGB15(31, 10, 28), RGB15(10, 0, 12), 3990, true);
    }
}

// HUD de la pantalla superior (puntos, municion, combo), como en el original
static void draw_top_hud(void) {
    if (g_title) return;
    char b[24];
    snprintf(b, sizeof b, "%dPTS", g_score);
    int n = strlen(b);
    draw_rect((int)g_camx + VIEW_W - n * 11 - 16, (int)g_camy + 6, n * 11 + 20, 24, 3980, 0, 22);
    draw_text(VIEW_W - n * 11 - 8, 10, b, 256, RGB15(31, 27, 22), RGB15(26, 4, 24), 3990, false);
    if (g_combo > 1) {
        snprintf(b, sizeof b, "%dX COMBO", g_combo);
        draw_text(VIEW_W - (int)strlen(b) * 10 - 8, 36, b, 230, RGB15(31, 31, 10), RGB15(26, 4, 24), 3990, false);
    }
    if (PL.alive && PL.weapon >= 0 && WEAP[PL.weapon].gun) {
        snprintf(b, sizeof b, "%d/%dRNDS", PL.ammo, WEAP[PL.weapon].ammo);
        n = strlen(b);
        draw_rect((int)g_camx + 4, (int)g_camy + VIEW_H - 30, n * 11 + 16, 24, 3980, 0, 22);
        draw_text(12, VIEW_H - 26, b, 256, RGB15(10, 31, 28), RGB15(4, 6, 20), 3990, false);
    }
}

// ================================================================ HUD (pantalla inferior)
static const char *WNAME[NWEAP] = {"M16", "ESCOPETA", "PORRA", "TUBERIA", "BATE", "CUCHILLO",
                                   "DOBLE CANON", "SILENCIADOR", "KATANA", "UZI", "MAGNUM", "SCORPION",
                                   "MP5", "TACO", "TACO ROTO", "HACHA", "PORRA POLICIA"};

static void hud_draw(void) {
    if (!g_hudDirty) return;
    g_hudDirty = 0;
    int key = 1000 + (PL.weapon + 1) + g_mask * 32;
    if (key != g_subKey) {
        g_subKey = key;
        sub_bg("HOTLINE MIAMI DS");
        sub_rect(0, 132, 256, 60, 0, 20);
        sub_rect(0, 132, 256, 1, C_PINK, 31);
        sub_rect(176, 24, 72, 44, 0, 18); sub_frame(176, 24, 72, 44, C_CYAN);
        if (PL.weapon >= 0) sub_sprite_fit(S_WEAPONS, PL.weapon, 180, 28, 64, 36, 768);
        sub_rect(176, 76, 72, 48, 0, 18); sub_frame(176, 76, 72, 48, C_PINK);
        if (g_nmasks) sub_sprite_fit(S_MASKS, g_mask, 180, 80, 64, 40, 640);
        sub_flush();
    }
    iprintf("\x1b[2J");
    iprintf("\x1b[2;1H%.20s", g_chName[g_chapter]);
    iprintf("\x1b[3;1HPiso %d de %d", g_room - g_chStart[g_chapter] + 1, g_chCount[g_chapter]);
    int alive = 0;
    for (int i = 0; i < g_nenemies; i++) if (E[i].state != E_DEAD && E[i].required) alive++;
    iprintf("\x1b[5;1HARMA");
    iprintf("\x1b[6;1H%.20s", PL.weapon >= 0 ? WNAME[PL.weapon] : "PUNOS");
    if (PL.weapon >= 0 && WEAP[PL.weapon].gun) iprintf("\x1b[7;1H%d balas", PL.ammo);
    if (g_nmasks) { iprintf("\x1b[9;1HMASCARA"); iprintf("\x1b[10;1H%.20s", g_maskName[g_mask]); }
    if (!g_story) iprintf("\x1b[12;1HEnemigos: %d", alive);
    iprintf("\x1b[13;1HPuntos: %d", g_score);
    if (g_combo > 1) iprintf("\x1b[14;1HCOMBO x%d", g_combo);
    if (g_msgTimer > 0) iprintf("\x1b[15;1H%.30s", g_msg);
    iprintf("\x1b[17;0H Cruceta: mover  Stylus: apuntar");
    iprintf("\x1b[18;0H Apuntar: %s%s%s%s (arr/abj/izq/der)", BTN_NAME[g_keys[ACT_AIMUP]], BTN_NAME[g_keys[ACT_AIMDOWN]],
            BTN_NAME[g_keys[ACT_AIMLEFT]], BTN_NAME[g_keys[ACT_AIMRIGHT]]);
    iprintf("\x1b[19;0H %s: atacar    %s: recoger/lanzar", BTN_NAME[g_keys[ACT_ATTACK]], BTN_NAME[g_keys[ACT_PICK]]);
    iprintf("\x1b[20;0H Apuntado: %s", g_aimMode == AIM_AUTO ? "automatico" : g_aimMode == AIM_ASSIST ? "ayuda" : "manual");
    iprintf("\x1b[22;0H START: reiniciar  SELECT: menu");
}

#ifdef HM_AUTOPLAY
// Piloto automatico SOLO para pruebas en PC: juega los pisos para verificar
// aparicion, colisiones, combate, limpieza y transiciones de todas las rooms.
static int g_apStuck, g_apTarget = -1;
static float g_apLx, g_apLy;
static void autopilot(u32 *held, u32 *down) {
    *held = 0; *down = 0;
    if (!PL.alive) { *down = KEY_START; return; }
    float tx = -1, ty = -1;
    int best = -1;
    float bd = 1e9;
    for (int i = 0; i < g_nenemies; i++) {
        if (E[i].state == E_DEAD || !E[i].required) continue;
        float d = point_distance(PL.x, PL.y, E[i].x, E[i].y) - (E[i].state == E_KO ? 60 : 0);
        if (d < bd) { bd = d; best = i; }
    }
    if (g_curDlg >= 0) { if ((g_frame % 10) == 0) *down = KEY_A; return; }
    int need = -1;
    for (int i = 0; i < g_nrd && best < 0; i++)
        if (!g_rd[i].seen && g_rd[i].inst >= 0 && g_rd[i].required && g_rd[i].hasApp) need = i;
    if (best >= 0) { tx = E[best].x; ty = E[best].y; }
    else if (need >= 0) { tx = g_rd[need].ax; ty = g_rd[need].ay; }
    else {
        if (g_hasExit) { tx = g_exitX; ty = g_exitY; }
        // salir primero de la zona de la escalera para armar la salida
        if (!g_exitArmed) { tx = g_rw / 2; ty = g_rh / 2; }
    }
    if (tx < 0) return;
    float nx = tx, ny = ty;
    if (!move_clear(PL.x, PL.y, tx, ty)) nav_step(PL.x, PL.y, tx, ty, &nx, &ny);
    float dir = point_direction(PL.x, PL.y, nx, ny);
    float dist = point_distance(PL.x, PL.y, tx, ty);
    // atascado contra una esquina: moverse en otra direccion un momento
    static int unstick, unstickDir;
    if (g_apStuck > 45 && unstick == 0) { unstick = 25; unstickDir = irand(8) * 45; }
    if (unstick > 0) { unstick--; dir = unstickDir; }
    if (!(best >= 0 && dist < 14 && E[best].state != E_KO)) {
        int oct = ((int)(dir + 22.5f) / 45) % 8;
        static const u32 K[8] = {KEY_RIGHT, KEY_RIGHT | KEY_UP, KEY_UP, KEY_UP | KEY_LEFT, KEY_LEFT,
                                 KEY_LEFT | KEY_DOWN, KEY_DOWN, KEY_DOWN | KEY_RIGHT};
        *held |= K[oct];
    }
    if (best >= 0) {
        // apuntar con ABXY hacia el enemigo
        float ad = point_direction(PL.x, PL.y, tx, ty);
        int oct = ((int)(ad + 22.5f) / 45) % 8;
        static const u32 A[8] = {KEY_A, KEY_A | KEY_X, KEY_X, KEY_X | KEY_Y, KEY_Y, KEY_Y | KEY_B, KEY_B, KEY_B | KEY_A};
        *held |= A[oct];
        bool gun = PL.weapon >= 0 && WEAP[PL.weapon].gun && PL.ammo > 0;
        if ((dist < 26 || (gun && dist < 200 && line_clear(PL.x, PL.y, tx, ty))) && (g_frame & 7) == 0)
            *down |= KEY_R, *held |= KEY_R;
        if (PL.weapon >= 0 && WEAP[PL.weapon].gun && PL.ammo == 0 && (g_frame & 15) == 0) *down |= KEY_L;
    }
    if (PL.weapon < 0 && (g_frame % 20) == 0) *down |= KEY_L;  // recoger armas cercanas
    // atasco
    if (point_distance(PL.x, PL.y, g_apLx, g_apLy) < 0.5f) g_apStuck++; else if (g_apStuck > 0) g_apStuck--;
    g_apLx = PL.x; g_apLy = PL.y;
    if (getenv("HM_DUMP") && g_frame == (u32)atoi(getenv("HM_DUMP"))) {
        fprintf(stderr, "  [dump] jugador (%d,%d) objetivo (%d,%d)\n", (int)PL.x, (int)PL.y, (int)tx, (int)ty);
        for (int i = 0; i < g_nenemies; i++)
            if (E[i].state != E_DEAD)
                fprintf(stderr, "  [dump] enemigo %d (%d,%d) estado %d tipo %d arma %d req %d\n", i, (int)E[i].x,
                        (int)E[i].y, E[i].state, E[i].kind, E[i].weapon, E[i].required);
    }
    if (g_story && (g_frame % 600) == 0) {
        fprintf(stderr, "  [story] %s exit=%d armed=%d (%d,%d) pl(%d,%d) curDlg=%d\n", g_roomNames[g_room], g_hasExit, g_exitArmed, (int)g_exitX, (int)g_exitY, (int)PL.x, (int)PL.y, g_curDlg);
        for (int i = 0; i < g_nrd; i++) fprintf(stderr, "    dlg %s inst %d seen %d req %d auto %d\n", g_dlg[g_rd[i].def].trig, g_rd[i].inst, g_rd[i].seen, g_rd[i].required, g_rd[i].autoplay);
    }
    if (g_apStuck == 300) {
        fprintf(stderr, "  [diag] libre R%d L%d U%d D%d aqui%d held=%x nav=%d\n", box_free(PL.x + 2, PL.y, 5), box_free(PL.x - 2, PL.y, 5),
                box_free(PL.x, PL.y - 2, 5), box_free(PL.x, PL.y + 2, 5), box_free(PL.x, PL.y, 5), (unsigned)*held,
                g_nav[((int)PL.y / NAV) * g_nw + (int)PL.x / NAV]);
    }
    if (g_apStuck > 600 && best < 0) {
        fprintf(stderr, "  [auto f%u] salida inalcanzable en %s, jugador (%d,%d)\n", (unsigned)g_frame, g_roomNames[g_room], (int)PL.x, (int)PL.y);
        PL.x = tx; PL.y = ty; g_apStuck = 0;
    }
    if (g_apStuck > 600 && best >= 0) { E[best].state = E_DEAD; g_apStuck = 0; fprintf(stderr, "  [auto f%u] enemigo inalcanzable en %s (%d,%d) jugador (%d,%d)\n", (unsigned)g_frame, g_roomNames[g_room], (int)E[best].x, (int)E[best].y, (int)PL.x, (int)PL.y); }
    (void)g_apTarget;
}
#endif

// ================================================================ capitulos y guardado
static void read_chapters(void) {
    FILE *f = fopen("nitro:/chapters.txt", "rb");
    char line[96];
    g_nch = 0;
    while (f && fgets(line, sizeof line, f) && g_nch < MAXCH) {
        char *a = strchr(line, '|');
        if (!a) continue;
        *a = 0;
        snprintf(g_chName[g_nch], sizeof g_chName[0], "%s", line);
        sscanf(a + 1, "%d|%d", &g_chStart[g_nch], &g_chCount[g_nch]);
        char *m = strchr(a + 1, '|');
        m = m ? strchr(m + 1, '|') : NULL;
        g_chMusic[g_nch][0] = 0;
        if (m) { snprintf(g_chMusic[g_nch], sizeof g_chMusic[0], "%s", m + 1); g_chMusic[g_nch][strcspn(g_chMusic[g_nch], "\r\n")] = 0; }
        g_nch++;
    }
    if (f) fclose(f);
    if (!g_nch) {  // sin capitulos: uno con todas las rooms
        strcpy(g_chName[0], "Rooms");
        g_chStart[0] = 0; g_chCount[0] = g_nrooms; g_nch = 1;
    }
}

static void read_masks(void) {
    FILE *f = fopen("nitro:/masks.txt", "rb");
    char line[64];
    g_nmasks = 0;
    while (f && fgets(line, sizeof line, f) && g_nmasks < MAXMASK) {
        int idx, ch;
        char name[32];
        if (sscanf(line, "%d|%31[^|]|%d", &idx, name, &ch) == 3 && idx == g_nmasks) {
            snprintf(g_maskName[idx], sizeof g_maskName[0], "%s", name);
            g_maskUnlock[idx] = ch;
            g_nmasks++;
        }
    }
    if (f) fclose(f);
}

// efectos de las mascaras (propios de este port, inspirados en el original)
static const char *mask_effect(int m) {
    static const char *FX[] = {
        "Sin efecto", "Combos duran mas", "Los punetazos matan", "Armas del suelo: de fuego",
        "Las puertas matan", "Remates rapidos", "Empiezas con cuchillo", "Empiezas con bate",
        "Mas municion", "Aguantas un golpe", "Enemigos lentos de reflejos", "Corres mas rapido",
        "Los perros no atacan", "Disparos silenciosos", "Armas lanzadas matan", "Empiezas con espada",
        "Empiezas con escopeta", "Armas del suelo: cuerpo a cuerpo", "Puntos de combo x2", "Empiezas con hacha",
        "Mas sangre", "Aguantas un golpe", "Enemigos ven menos", "Empiezas con tuberia",
        "Empiezas con magnum", "Empiezas con uzi", "Noqueados tardan mas"};
    return m >= 0 && m < (int)(sizeof FX / sizeof *FX) ? FX[m] : "Sin efecto";
}

static struct { char magic[4]; int unlocked; int best[MAXCH]; int aim; u8 keys[8]; u8 grade[MAXCH];
                u8 volMus, volSfx, volOk; s8 weapon; u16 letters; u32 smask; } SAVE;

static long total_best(void) {
    long t = 0;
    for (int i = 0; i < MAXCH; i++) t += SAVE.best[i];
    return t;
}
static bool load_unlocked(int i) { return total_best() >= LOADOUT[i].pts || g_letters == 0xFFFF; }  // puzle completo: todas
static const char *SAVE_PATH = "/hmds.sav";
static bool g_fat;

static void save_load(void) {
    memset(&SAVE, 0, sizeof SAVE);
    SAVE.unlocked = 1;
    FILE *f = g_fat ? fopen(SAVE_PATH, "rb") : NULL;
    SAVE.aim = AIM_ASSIST;
    if (f) {
        size_t n = fread(&SAVE, 1, sizeof SAVE, f);
        fclose(f);
        if (memcmp(SAVE.magic, "HMDS", 4)) { memset(&SAVE, 0, sizeof SAVE); SAVE.unlocked = 1; }
        // partidas guardadas antes de existir las opciones
        if (n < offsetof(typeof(SAVE), keys) || SAVE.aim < 0 || SAVE.aim > AIM_AUTO) SAVE.aim = AIM_ASSIST;
        // botones: validar que es una permutacion; si no, los de por defecto
        u8 used = 0;
        bool ok = n >= offsetof(typeof(SAVE), keys) + NACT;  // partidas sin 'grade' siguen valiendo
        for (int a = 0; a < NACT && ok; a++) { if (SAVE.keys[a] > 5 || (used & (1 << SAVE.keys[a]))) ok = false; else used |= 1 << SAVE.keys[a]; }
        if (!ok) memcpy(SAVE.keys, KEYS_DEFAULT, NACT);
    } else memcpy(SAVE.keys, KEYS_DEFAULT, NACT);
    memcpy(g_keys, SAVE.keys, NACT);
    g_aimMode = SAVE.aim;
    if (!f || SAVE.volOk != 1 || SAVE.volMus > 10 || SAVE.volSfx > 10) { SAVE.volMus = 8; SAVE.volSfx = 10; SAVE.volOk = 1; SAVE.weapon = 0; }
    audio_set_volume(SAVE.volMus, SAVE.volSfx);
    g_letters = SAVE.letters; g_smask = SAVE.smask;
    g_load = SAVE.weapon >= 0 && SAVE.weapon < NLOAD && load_unlocked(SAVE.weapon) ? SAVE.weapon : 0;
}

static void save_write(void) {
    memcpy(SAVE.magic, "HMDS", 4);
    SAVE.letters = g_letters; SAVE.smask = g_smask;
    FILE *f = g_fat ? fopen(SAVE_PATH, "wb") : NULL;
    if (f) { fwrite(&SAVE, sizeof SAVE, 1, f); fclose(f); }
}

// ================================================================ bucle
static int resolve(const char *n) { return spr_find(n); }

// dibuja la room actual de fondo (menus) con la camara moviendose despacio
static void synth_draw(void);
static void draw_backdrop_synth(void) {
    g_camx = g_camy = 0;
    gfx_begin_frame(0, 0, 0, 0);
    synth_draw();
    gfx_end_frame();
}
static void draw_backdrop(void) {
    float t = g_frame * 0.004f;
    int cx = (int)(g_rw / 2 - VIEW_W / 2 + cosf(t) * g_rw / 4);
    int cy = (int)(g_rh / 2 - VIEW_H / 2 + sinf(t * 1.3f) * g_rh / 4);
    g_camx = cx; g_camy = cy;
    gfx_begin_frame(cx, cy, (int)(sinf(t * 2) * 4), g_bgcol);
    draw_world();
    gfx_end_frame();
}

// opciones (pantalla inferior): por ahora, el modo de apuntado
// configurar botones: elegir accion y pulsar el boton nuevo (si ya lo usaba otra accion, se intercambian)
static void controls_menu(void) {
    static const char *ACT_NAME[NACT] = {"Atacar / rematar", "Recoger / lanzar", "Apuntar arriba",
                                         "Apuntar abajo", "Apuntar izquierda", "Apuntar derecha"};
    const int ROWS = NACT + 2;  // + restaurar + volver
    int sel = 0, waiting = 0, redraw = 1;
    while (1) {
        g_frame++;
        scanKeys();
        u32 down = keysDown();
        if (waiting) {
            // esperando el boton nuevo para la accion 'sel'
            for (int bi = 0; bi < 6; bi++) {
                if (!(down & BTN[bi])) continue;
                for (int a = 0; a < NACT; a++) if (g_keys[a] == bi) g_keys[a] = g_keys[sel];  // intercambio
                g_keys[sel] = bi;
                waiting = 0; redraw = 1;
                sfx_play(SND_MENUACCEPT);
                break;
            }
            if (down & (KEY_START | KEY_SELECT)) { waiting = 0; redraw = 1; }
        } else {
            bool act = down & KEY_A;
            if (down & KEY_UP) { sel = (sel + ROWS - 1) % ROWS; redraw = 1; sfx_play(SND_MENUUP); }
            if (down & KEY_DOWN) { sel = (sel + 1) % ROWS; redraw = 1; sfx_play(SND_MENUUP); }
            if (down & KEY_TOUCH) {
                touchPosition t;
                touchRead(&t);
                int r = (t.py - 24) / 16;
                if (t.py >= 24 && r >= 0 && r < ROWS) { if (r == sel) act = true; else { sel = r; redraw = 1; } }
            }
            if (down & (KEY_B | KEY_START)) sel = ROWS - 1, act = true;
            if (act) {
                sfx_play(SND_MENUACCEPT);
                if (sel < NACT) { waiting = 1; redraw = 1; }
                else if (sel == NACT) { memcpy(g_keys, KEYS_DEFAULT, NACT); redraw = 1; }
                else {
                    memcpy(SAVE.keys, g_keys, NACT);
                    save_write();
                    g_subKey = -1;
                    return;
                }
            }
        }
        if (redraw) {
            redraw = 0;
            g_subKey = 9;
            sub_bg("CONTROLES");
            for (int r = 0; r < ROWS; r++) {
                if (r == sel) { sub_rect(0, 24 + r * 16, 256, 14, waiting ? C_CYAN : C_PINK, 26); }
                else sub_rect(0, 24 + r * 16, 256, 14, 0, 12);
            }
            sub_rect(0, 160, 256, 32, 0, 22);
            sub_rect(0, 160, 256, 1, C_CYAN, 31);
            sub_flush();
            iprintf("\x1b[2J");
            for (int r = 0; r < NACT; r++)
                iprintf("\x1b[%d;1H%-20s %s", 3 + r * 2, ACT_NAME[r], waiting && r == sel ? "..." : BTN_NAME[g_keys[r]]);
            iprintf("\x1b[%d;1HRestaurar por defecto", 3 + NACT * 2);
            iprintf("\x1b[%d;1HGuardar y volver", 3 + (NACT + 1) * 2);
            if (waiting) {
                iprintf("\x1b[21;1HPulsa el boton nuevo");
                iprintf("\x1b[22;1H(A B X Y L R)  START: cancelar");
            } else {
                iprintf("\x1b[21;1HA o toca: cambiar el boton");
                iprintf("\x1b[22;1HB: guardar y volver");
            }
            iprintf("\x1b[23;1HCruceta: mover, Stylus: apuntar");
        }
        draw_backdrop_synth();
        music_update();
        swiWaitForVBlank();
    }
}

// opciones: modo de apuntado y botones
static void options_menu(void) {
    static const char *NAMES[3] = {"DESACTIVADO", "AYUDA AL ATACAR", "AUTOMATICO"};
    static const char *DESC[3][2] = {
        {"Apuntas tu con el stylus o", "los botones, sin ayuda."},
        {"Al atacar te giras hacia el", "enemigo mas cercano delante."},
        {"Miras solo al enemigo visible", "mas cercano (marca rosa)."}};
    // filas: 0 apuntado, 1 musica, 2 efectos, 3 botones, 4 volver (y de la caja, alto)
    static const int BY[5] = {24, 84, 108, 132, 156}, BH[5] = {32, 18, 18, 18, 18};
    int sel = 0, shown = -1;
    while (1) {
        g_frame++;
        scanKeys();
        u32 down = keysDown();
        int dir = 0;
        bool act = false, back = down & (KEY_B | KEY_START | KEY_SELECT);
        if (down & KEY_UP) { sel = (sel + 4) % 5; sfx_play(SND_MENUUP); }
        if (down & KEY_DOWN) { sel = (sel + 1) % 5; sfx_play(SND_MENUUP); }
        if (down & KEY_LEFT) dir = -1;
        if (down & KEY_RIGHT) dir = 1;
        if (down & KEY_A) { if (sel == 0) dir = 1; else act = true; }
        if (down & KEY_TOUCH) {
            touchPosition t;
            touchRead(&t);
            for (int i = 0; i < 5; i++)
                if (t.py >= BY[i] && t.py < BY[i] + BH[i]) {
                    sel = i;
                    if (i <= 2) dir = t.px < 128 ? -1 : 1; else act = true;
                }
        }
        if (dir && sel == 0) { g_aimMode = (g_aimMode + 3 + dir) % 3; sfx_play(SND_MENUUP); }
        if (dir && (sel == 1 || sel == 2)) {
            u8 *v = sel == 1 ? &SAVE.volMus : &SAVE.volSfx;
            int n = *v + dir;
            if (n >= 0 && n <= 10) { *v = n; audio_set_volume(SAVE.volMus, SAVE.volSfx); }
            sfx_play(SND_MENUUP);  // se oye al volumen nuevo
        }
        if (act && sel == 3) { sfx_play(SND_MENUACCEPT); controls_menu(); shown = -1; continue; }
        if (act && sel == 4) back = true;
        if (back) {
            SAVE.aim = g_aimMode;
            save_write();
            sfx_play(SND_MENUACCEPT);
            g_subKey = -1;
            return;
        }
        int key = ((g_aimMode * 5 + sel) * 11 + SAVE.volMus) * 11 + SAVE.volSfx;
        if (shown != key) {
            shown = key;
            g_subKey = 7;
            sub_bg("OPCIONES");
            for (int i = 0; i < 5; i++) {
                sub_rect(0, BY[i], 256, BH[i], sel == i ? C_PINK : 0, sel == i ? 22 : 12);
                if (sel == i) sub_frame(0, BY[i], 256, BH[i], C_CYAN);
            }
            // barras de volumen: 10 segmentos
            for (int r = 0; r < 2; r++) {
                int v = r ? SAVE.volSfx : SAVE.volMus, y = BY[1 + r] + 15;
                for (int k = 0; k < 10; k++) {
                    int h = 3 + k;  // escalera creciente
                    sub_rect(112 + k * 11, y - h, 8, h, k < v ? (k < 7 ? C_CYAN : C_PINK) : 0, k < v ? 31 : 18);
                }
            }
            sub_flush();
            iprintf("\x1b[2J");
            iprintf("\x1b[3;1HApuntado:");
            char b[32];
            snprintf(b, sizeof b, "<  %s  >", NAMES[g_aimMode]);
            cprint(5, b);
            iprintf("\x1b[7;1H%s", DESC[g_aimMode][0]);
            iprintf("\x1b[8;1H%s", DESC[g_aimMode][1]);
            iprintf("\x1b[11;1HMusica  <\x1b[11;28H>%2d", SAVE.volMus);
            iprintf("\x1b[14;1HEfectos <\x1b[14;28H>%2d", SAVE.volSfx);
            cprint(17, "CAMBIAR BOTONES");
            cprint(20, "VOLVER");
            iprintf("\x1b[22;1HCruceta/toca: elegir y cambiar");
            iprintf("\x1b[23;1HA: aceptar   B: volver");
        }
        draw_backdrop_synth();
        music_update();
        swiWaitForVBlank();
    }
}

// ================================================================ pantalla de titulo
// Reimplementacion del menu principal del original (objTitle): fondo de color cambiante,
// palmeras que nacen en el centro y crecen hacia los lados, logo con contorno y vista oscilando.
static int S_PALM = -1;
static inline u16 mixc(u16 a, u16 b, float t) {
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    int r = (a & 31) + (int)(((b & 31) - (a & 31)) * t);
    int g = ((a >> 5) & 31) + (int)((((b >> 5) & 31) - ((a >> 5) & 31)) * t);
    int bl = ((a >> 10) & 31) + (int)((((b >> 10) & 31) - ((a >> 10) & 31)) * t);
    return r | g << 5 | bl << 10;
}
// paisaje synthwave del menu (cielo de color cambiante como objTitle, sol, rejilla, palmeras)
static struct { float amount; int frame; bool on; } sy_palm[10];
static int sy_palmTimer;
static float sy_dir = 1234, sy_coldir;
static void synth_draw(void) {
    static const u16 FUCHSIA = RGB15(31, 0, 31), AQUA = RGB15(0, 31, 31), RED = RGB15(31, 0, 0),
                     BLUE = RGB15(0, 0, 31), YELLOW = RGB15(31, 31, 0), WHITE = RGB15(31, 31, 31);
    // colores (como objTitle: color1 = fondo, color3 = palmeras)
    sy_dir += 0.25f;
    if (sy_coldir < 180) sy_coldir += sy_coldir < 90 ? 5 : 2;
    float a = sy_dir * 3.12f, b = sy_dir * 1.73f;
    u16 c1 = mixc(0, mixc(mixc(FUCHSIA, AQUA, 0.5f + lengthdir_x(0.5f, a)), RED, 0.125f + lengthdir_y(0.125f, b)),
                  0.75f + lengthdir_y(0.25f, b));
    u16 c3 = mixc(mixc(mixc(BLUE, RED, 0.5f + lengthdir_x(0.5f, a)), YELLOW, 0.125f + lengthdir_y(0.125f, b)),
                  mixc(WHITE, FUCHSIA, 0.5f + lengthdir_x(0.3f, sy_dir)), 0.5f + lengthdir_x(0.5f, sy_dir * 2.33f));
    // palmeras: una nueva cada 45 frames; crecen un 1% por frame
    if (--sy_palmTimer <= 0) {
        sy_palmTimer = 45;
        for (int i = 0; i < 10; i++) if (!sy_palm[i].on) { sy_palm[i].on = true; sy_palm[i].amount = 10; sy_palm[i].frame = irand(8); break; }
    }
    draw_gradient(-60, -60, VIEW_W + 120, VIEW_H + 120, -4000, c1, RGB15(6, 0, 10));
    // sol synthwave con franjas que se ensanchan hacia el horizonte
    const int HZ = 168, SR = 64, SCX = VIEW_W / 2;
    for (int y = HZ - SR; y < HZ; y += 4) {
        int dy = HZ - y, dyc = dy - 2;
        int hw = (int)sqrtf((float)(SR * SR - dyc * dyc));
        int gap = dy < 40 ? (40 - dy) / 8 : 0;   // hueco de la franja
        u16 col = mixc(RGB15(31, 28, 6), RGB15(31, 4, 18), (float)(SR - dy) / SR);
        draw_rect(SCX - hw, y, hw * 2, 4 - (gap > 3 ? 3 : gap), -3900, col, 31);
    }
    // suelo con rejilla de neon que avanza hacia la camara
    draw_rect(-60, HZ, VIEW_W + 120, VIEW_H - HZ + 60, -3800, RGB15(3, 0, 7), 31);
    draw_rect(-60, HZ - 1, VIEW_W + 120, 2, -3700, RGB15(31, 10, 26), 31);
    {
        float ph = (g_frame % 30) / 30.0f;
        for (int k = 0; k < 7; k++) {
            float t = (k + ph) / 7.0f;
            int y = HZ + (int)(t * t * (VIEW_H - HZ + 8));
            draw_rect(-60, y, VIEW_W + 120, 1 + (int)(t * 2), -3700, RGB15(4, 22, 31), 10 + (int)(t * 16));
        }
        for (int k = -9; k <= 9; k++) {
            int x0 = SCX + k * 12, x1 = SCX + k * 90, y1 = VIEW_H + 20;
            float dx = x1 - x0, dy = y1 - HZ;
            int ang = (int)(atan2f(-dy, dx) * 57.29578f);
            draw_bar(x0, HZ, (int)sqrtf(dx * dx + dy * dy), 2, ang, -3700, RGB15(31, 6, 24), 18);
        }
    }
    // escala de la room del original (480x270) a la vista (320x240)
    const float SX = VIEW_W / 480.0f, SY = VIEW_H / 270.0f;
    u16 sil = mixc(c3, RGB15(2, 0, 5), 0.8f);
    for (int i = 0; i < 10; i++) {
        if (!sy_palm[i].on) continue;
        float am = sy_palm[i].amount;
        sy_palm[i].amount *= 1.01f;
        if (sy_palm[i].amount > 240) { sy_palm[i].on = false; continue; }
        int xs = (int)(am / 240 * 256 * SX), ys = (int)(am / 120 * 256 * SY);
        int y = (int)((270 * 0.7f - 320 * (am / 240)) * SY);
        int zx = -3000 + (int)am;
        int xr = (int)((240 + am) * SX), xl = (int)((240 - am) * SX);
        draw_sprite(S_PALM, sy_palm[i].frame, xr, y, xs, ys, 0, zx, 31, sil);
        draw_sprite(S_PALM, sy_palm[i].frame, xl, y, -xs, ys, 0, zx, 31, sil);
    }
}

// piezas del puzle y mascaras escondidas encontradas
static int S_LETTERS, S_TOKEN;
static void secrets_menu(void) {
    // pieza -> frame de sprLetters (scrCreateLetters del original)
    static const u8 LET[16] = {0, 1, 2, 3, 4, 5, 6, 7, 0, 7, 8, 9, 10, 11, 3, 2};
    int nl = 0, nm = 0, tm = 0;
    for (int i = 0; i < 16; i++) nl += (g_letters >> i) & 1;
    for (int i = 0; i < g_nmasks; i++) { nm += (g_smask >> i) & 1; tm += g_maskUnlock[i] == 99; }
    g_subKey = 11;
    sub_bg("SECRETOS");
    sub_rect(0, 24, 256, 120, 0, 14);
    sub_flush();
    iprintf("\x1b[2J");
    char b[40];
    snprintf(b, sizeof b, "Piezas del puzle: %d / 16", nl);
    cprint(5, b);
    snprintf(b, sizeof b, "Mascaras escondidas: %d", nm);
    cprint(8, b);
    if (nl == 16) { cprint(12, "PUZLE COMPLETO"); cprint(13, "Todas las armas iniciales"); cprint(14, "desbloqueadas"); }
    else { cprint(12, "Busca destellos en el suelo:"); cprint(13, "cada pieza brilla al acercarte"); }
    cprint(23, "B / toca: volver");
    (void)tm;
    while (1) {
        g_frame++;
        scanKeys();
        if (keysDown() & (KEY_A | KEY_B | KEY_START | KEY_TOUCH)) { sfx_play(SND_MENUACCEPT); g_subKey = -1; return; }
        g_camx = g_camy = 0;
        gfx_begin_frame(0, 0, 0, 0);
        synth_draw();
        draw_rect(-60, -60, VIEW_W + 120, VIEW_H + 120, 2000, 0, 12);
        // 2 filas de 8 casillas
        for (int i = 0; i < 16; i++) {
            int cx = VIEW_W / 2 - 4 * 28 + (i & 7) * 28 + 14, cy = 60 + (i >> 3) * 40;
            bool have = (g_letters >> i) & 1;
            draw_rect(cx - 12, cy - 12, 24, 24, 2100, have ? RGB15(31, 0, 20) : 0, have ? 14 : 18);
            if (have) draw_sprite(S_LETTERS, LET[i], cx, cy + (int)(sinf(g_frame * 0.08f + i) * 2), 256, 256, 0, 2200, 31, 0x7FFF);
            else draw_sprite(S_TOKEN, (g_frame / 4 + i) % 15, cx, cy, 256, 256, 0, 2200, 10, 0x7FFF);
        }
        gfx_end_frame();
        music_update();
        swiWaitForVBlank();
    }
}

enum { T_NEW, T_CONTINUE, T_CHAPTERS, T_OPTIONS, T_SECRETS };

static int title_menu(void) {
    setBrightness(1, 0); g_fadeIn = 0;
    static const u16 FUCHSIA = RGB15(31, 0, 31), AQUA = RGB15(0, 31, 31), RED = RGB15(31, 0, 0),
                     BLUE = RGB15(0, 0, 31), YELLOW = RGB15(31, 31, 0), WHITE = RGB15(31, 31, 31);
    const char *label[5];
    int act[5], n = 0;
    if (SAVE.unlocked > 1) { label[n] = "CONTINUAR"; act[n++] = T_CONTINUE; }
    label[n] = "NUEVA PARTIDA"; act[n++] = T_NEW;
    label[n] = "CAPITULOS"; act[n++] = T_CHAPTERS;
    if (g_letters || g_smask) { label[n] = "SECRETOS"; act[n++] = T_SECRETS; }
    label[n] = "OPCIONES"; act[n++] = T_OPTIONS;
    int sel = 0, shown = -1, y0 = n > 4 ? 62 : 72;
    // musica del menu: una de las del original al azar
    static const char *SONGS[5] = {"Knock", "InnerAnimal", "Hotline", "Hydrogen", "Crystals"};
    music_play(SONGS[irand(5)]);
    g_hudDirty = 1;
    while (1) {
        g_frame++;
        scanKeys();
        u32 down = keysDown();
        bool go = down & (KEY_A | KEY_START);
        if (down & KEY_UP) { sel = (sel + n - 1) % n; sfx_play(SND_MENUUP); }
        if (down & KEY_DOWN) { sel = (sel + 1) % n; sfx_play(SND_MENUUP); }
        if (down & KEY_TOUCH) {
            touchPosition t;
            touchRead(&t);
            int i = (t.py - y0) / 24;
            if (t.py >= y0 && i >= 0 && i < n) { if (i == sel) go = true; else { sel = i; sfx_play(SND_MENUUP); } }
        }
        if (go) { sfx_play(SND_MENUACCEPT); g_subKey = -1; return act[sel]; }

        // pantalla inferior (solo al cambiar la seleccion)
        if (shown != sel) {
            shown = sel;
            g_subKey = 8;
            sub_bg("HOTLINE MIAMI DS");
            sub_text(S_FONT, 128 - sub_text_width("PORT NO OFICIAL PARA DSI", 150) / 2, 30,
                     "PORT NO OFICIAL PARA DSI", 150, RGB15(0, 31, 31), 0);
            for (int i = 0; i < n; i++) {
                int y = y0 + i * 24, sc = i == sel ? 256 : 210, w = sub_text_width(label[i], sc);
                if (i == sel) {
                    sub_rect(16, y, 224, 20, C_PINK, 24);
                    sub_frame(16, y, 224, 20, C_CYAN);
                    for (int k = 0; k < 7; k++) {  // flechas
                        sub_rect(24 + k, y + 3 + k, 1, 14 - 2 * k, 0x7FFF, 31);
                        sub_rect(231 - k, y + 3 + k, 1, 14 - 2 * k, 0x7FFF, 31);
                    }
                } else sub_rect(16, y, 224, 20, 0, 14);
                sub_text(S_FONT, 128 - w / 2, y + 10 - 8 * sc / 256, label[i], sc,
                         i == sel ? RGB15(31, 31, 31) : RGB15(24, 20, 28), i == sel ? RGB15(10, 0, 14) : 0);
            }
            sub_flush();
            iprintf("\x1b[2J");
            iprintf("\x1b[23;0H Cruceta/toca: elegir  A: acepta");
        }

        g_camx = g_camy = 0;
        gfx_begin_frame(0, 0, (int)lengthdir_y(3, sy_dir * 3.33f), 0);
        synth_draw();
        // titulo: texto grande con sombra de color (el original usa una fuente, no un sprite)
        {
            static const char *T1 = "HOTLINE", *T2 = "MIAMI";
            u16 sh = mixc(FUCHSIA, AQUA, 0.5f + 0.5f * sinf(g_frame * 0.04f));
            int s1 = 560 + (int)(sinf(g_frame * 0.05f) * 20), s2 = 470 + (int)(sinf(g_frame * 0.05f + 1) * 16);
            int w1 = 7 * 11 * s1 / 256, w2 = 5 * 11 * s2 / 256;
            draw_text(VIEW_W / 2 - w1 / 2 - 2, 14, T1, s1, sh, 0, 3000, false);
            draw_text(VIEW_W / 2 - w1 / 2, 12, T1, s1, WHITE, 0, 3002, false);
            draw_text(VIEW_W / 2 - w2 / 2 - 2, 60, T2, s2, sh, 0, 3000, false);
            draw_text(VIEW_W / 2 - w2 / 2, 58, T2, s2, WHITE, 0, 3002, false);
            draw_text(VIEW_W / 2 - 11, 100, "DS", 256, YELLOW, 0, 3002, false);
        }
        // opciones
        for (int i = 0; i < n; i++) {
            int len = strlen(label[i]);
            int scl = i == sel ? 256 : 210;
            int w = len * 11 * scl / 256;
            u16 col = i == sel ? mixc(FUCHSIA, AQUA, 0.5f + 0.5f * sinf(g_frame * 0.1f)) : RGB15(31, 31, 31);
            int oy = 128 + i * 24;
            if (i == sel) {
                draw_rect(VIEW_W / 2 - w / 2 - 26, oy - 3, w + 52, 22, 3050, RGB15(10, 0, 14), 20);
                draw_rect(VIEW_W / 2 - w / 2 - 26, oy + 19, w + 52, 1, 3060, RGB15(0, 31, 31), 31);
                int bob = (int)(sinf(g_frame * 0.2f) * 3);
                draw_text(VIEW_W / 2 - w / 2 - 20 - bob, oy, ">", 256, WHITE, 0, 3100, false);
                draw_text(VIEW_W / 2 + w / 2 + 8 + bob, oy, "<", 256, WHITE, 0, 3100, false);
            }
            draw_text(VIEW_W / 2 - w / 2, oy, label[i], scl, col, 0, 3100, false);
        }
        gfx_end_frame();
        music_update();
        swiWaitForVBlank();
    }
}

// menu de seleccion de capitulo (pantalla inferior, tactil); devuelve el capitulo elegido
static int menu(int sel) {
    if (sel >= SAVE.unlocked) sel = SAVE.unlocked - 1;
    int shown = -1;
    const int FIRSTROW = 3, ROWS = 16;
    while (1) {
        g_frame++;
        scanKeys();
        u32 down = keysDown();
        int first = sel > ROWS / 2 ? sel - ROWS / 2 : 0;
        if (first > g_nch - ROWS) first = g_nch - ROWS > 0 ? g_nch - ROWS : 0;
        if (down & KEY_UP) { sel = (sel + SAVE.unlocked - 1) % SAVE.unlocked; sfx_play(SND_MENUUP); }
        if (down & KEY_DOWN) { sel = (sel + 1) % SAVE.unlocked; sfx_play(SND_MENUUP); }
        if (down & (KEY_A | KEY_START)) { sfx_play(SND_MENUACCEPT); g_subKey = -1; return sel; }
        bool opts = down & (KEY_X | KEY_SELECT);
#ifndef HM_AUTOPLAY
        if (down & KEY_B) { sfx_play(SND_MENUUP); g_subKey = -1; return -1; }
#endif
        if (down & KEY_TOUCH) {
            touchPosition t;
            touchRead(&t);
            if (t.py >= 160) opts = true;
            int i = first + t.py / 8 - FIRSTROW;
            if (t.py / 8 >= FIRSTROW && i < g_nch && i < first + ROWS && i < SAVE.unlocked) {
                if (i == sel) { sfx_play(SND_MENUACCEPT); g_subKey = -1; return sel; }
                sel = i; sfx_play(SND_MENUUP);
            }
        }
        if (opts) { sfx_play(SND_MENUACCEPT); options_menu(); shown = -1; continue; }
        if (sel != shown) {
            shown = sel;
            room_load(g_chStart[sel]);
            PL.alive = true;
            first = sel > ROWS / 2 ? sel - ROWS / 2 : 0;
            if (first > g_nch - ROWS) first = g_nch - ROWS > 0 ? g_nch - ROWS : 0;
            g_subKey = 3;
            sub_bg("CAPITULOS");
            sub_rect(0, (FIRSTROW + sel - first) * 8, 256, 8, C_PINK, 26);
            sub_rect(0, 168, 256, 24, 0, 20);
            sub_rect(0, 168, 256, 1, C_CYAN, 31);
            sub_flush();
            iprintf("\x1b[2J");
            iprintf("\x1b[2;1HCAPITULO               RECORD");
            for (int i = first; i < g_nch && i < first + ROWS; i++) {
                bool lock = i >= SAVE.unlocked;
                iprintf("\x1b[%d;0H %2d %-18.18s", FIRSTROW + i - first, i + 1, lock ? "????????" : g_chName[i]);
                if (!lock && SAVE.best[i]) iprintf("%7d %-2s", SAVE.best[i], GRADE_NAME[SAVE.grade[i]]);
            }
            iprintf("\x1b[21;1HToca o cruceta: elegir capitulo");
            iprintf("\x1b[22;1HA / tocar otra vez: jugar");
            iprintf("\x1b[23;1HX/toca aqui: OPCIONES  B: volver");
        }
        draw_backdrop();
        music_update();
        swiWaitForVBlank();
    }
}

static bool mask_unlocked(int m) {
    int u = g_maskUnlock[m];
    if (u < 0 || ((g_smask >> m) & 1)) return true;
    if (u == 99) return SAVE.unlocked >= g_nch;  // secretas: al completar todo
    return SAVE.unlocked > u + 1 || (u + 1 >= g_nch && SAVE.unlocked >= g_nch);
}

// selector de mascara antes de cada capitulo (izquierda/derecha o tactil)
static void mask_menu(void) {
    if (!g_nmasks) return;
    if (!mask_unlocked(g_mask)) g_mask = 0;
    if (!load_unlocked(g_load)) g_load = 0;
    int shown = -1, nload = 0;
    for (int i = 0; i < NLOAD; i++) nload += load_unlocked(i);
    while (1) {
        g_frame++;
        scanKeys();
        u32 down = keysDown();
        int dir = 0, wdir = 0;
        if (down & KEY_LEFT) dir = -1;
        if (down & KEY_RIGHT) dir = 1;
        if (down & KEY_UP) wdir = -1;
        if (down & KEY_DOWN) wdir = 1;
        bool go = down & (KEY_A | KEY_START);
        if (down & KEY_TOUCH) {
            touchPosition t;
            touchRead(&t);
            if (t.py >= 150 && t.py < 178) wdir = t.px < 128 ? -1 : 1;
            else if (t.py < 136 && t.px < 64) dir = -1;
            else if (t.py < 136 && t.px >= 192) dir = 1;
            else go = true;
        }
        if (dir) {
            do g_mask = (g_mask + g_nmasks + dir) % g_nmasks; while (!mask_unlocked(g_mask));
            sfx_play(SND_MENUUP);
        }
        if (wdir) {
            do g_load = (g_load + NLOAD + wdir) % NLOAD; while (!load_unlocked(g_load));
            sfx_play(SND_MENUUP);
        }
        if (go) {
            sfx_play(SND_MENUACCEPT);
            if (SAVE.weapon != g_load) { SAVE.weapon = g_load; save_write(); }
            g_subKey = -1;
            return;
        }
        if (g_mask * 32 + g_load != shown) {
            shown = g_mask * 32 + g_load;
            int have = 0;
            for (int i = 0; i < g_nmasks; i++) have += mask_unlocked(i);
            g_subKey = 4;
            sub_bg("ELIGE TU MASCARA");
            sub_rect(64, 20, 128, 100, 0, 16);
            sub_frame(64, 20, 128, 100, C_CYAN);
            sub_sprite_fit(S_MASKSBIG, g_mask, 68, 24, 120, 92, 256);
            // flechas
            for (int k = 0; k < 16; k++) {
                sub_rect(24 + k, 70 - k / 2 - 2, 1, k + 4, C_PINK, 31);   // flecha izquierda
                sub_rect(231 - k, 70 - k / 2 - 2, 1, k + 4, C_PINK, 31);  // flecha derecha
            }
            sub_rect(0, 122, 256, 70, 0, 20);
            sub_rect(0, 122, 256, 1, C_PINK, 31);
            // arma inicial: caja con el icono
            sub_rect(8, 150, 240, 28, C_PINK, 10);
            sub_frame(8, 150, 240, 28, C_CYAN);
            int w = LOADOUT[g_load].w;
            // sprWeapons es 60x60 con el arma en las filas 19..32: a 2x se centra en la caja
            if (w >= 0) sub_sprite_fit(S_WEAPONS, w, 142, 113, 120, 120, 512);
            sub_flush();
            iprintf("\x1b[2J");
            cprint(16, g_maskName[g_mask]);
            cprint(17, mask_effect(g_mask));
            char b[40];
            snprintf(b, sizeof b, "%d de %d mascaras", have, g_nmasks);
            cprint(18, b);
            iprintf("\x1b[19;2H^ v  ARMA:");
            int mw = mask_weapon(g_mask);
            iprintf("\x1b[20;2H%-12s", w >= 0 ? WNAME[w] : "PUNOS");
            if (mw >= 0 && mw != w) iprintf("\x1b[21;2H(la mascara da %s)", WNAME[mw]);
            else {
                // siguiente arma por desbloquear
                int nx = -1;
                for (int i = 0; i < NLOAD; i++) if (!load_unlocked(i)) { nx = i; break; }
                if (nx >= 0) iprintf("\x1b[21;2HSig. arma: %ld pts", (long)LOADOUT[nx].pts - total_best());
                else iprintf("\x1b[21;2HTodas las armas (%d)", nload);
            }
            cprint(23, "<> mascara  A: empezar");
        }
        draw_backdrop_synth();
        music_update();
        swiWaitForVBlank();
    }
}

// ================================================================ pausa
// 0 continuar, 1 reiniciar piso, 2 salir al menu
static int pause_menu(void) {
    static const char *L[4] = {"CONTINUAR", "REINICIAR PISO", "OPCIONES", "SALIR AL MENU"};
    int sel = 0, shown = -1;
    sfx_play(SND_MENUACCEPT);
    while (1) {
        g_frame++;
        scanKeys();
        u32 down = keysDown();
        bool go = down & KEY_A;
        if (down & (KEY_START | KEY_B)) { sfx_play(SND_MENUUP); g_subKey = -1; return 0; }
        if (down & KEY_UP) { sel = (sel + 3) % 4; sfx_play(SND_MENUUP); }
        if (down & KEY_DOWN) { sel = (sel + 1) % 4; sfx_play(SND_MENUUP); }
        if (down & KEY_TOUCH) {
            touchPosition tp;
            touchRead(&tp);
            int i = (tp.py - 40) / 30;
            if (tp.py >= 40 && i >= 0 && i < 4) { if (i == sel) go = true; else { sel = i; sfx_play(SND_MENUUP); } }
        }
        if (go) {
            sfx_play(SND_MENUACCEPT);
            if (sel == 2) { options_menu(); shown = -1; continue; }
            g_subKey = -1;
            return sel == 0 ? 0 : sel == 1 ? 1 : 2;
        }
        if (shown != sel) {
            shown = sel;
            g_subKey = 10;
            sub_bg("PAUSA");
            for (int i = 0; i < 4; i++) {
                int y = 40 + i * 30, sc = i == sel ? 240 : 200, w = sub_text_width(L[i], sc);
                if (i == sel) { sub_rect(16, y, 224, 24, C_PINK, 24); sub_frame(16, y, 224, 24, C_CYAN); }
                else sub_rect(16, y, 224, 24, 0, 14);
                sub_text(S_FONT, 128 - w / 2, y + 12 - 8 * sc / 256, L[i], sc,
                         i == sel ? RGB15(31, 31, 31) : RGB15(24, 20, 28), i == sel ? RGB15(10, 0, 14) : 0);
            }
            sub_flush();
            iprintf("\x1b[2J");
            char b[40];
            snprintf(b, sizeof b, "%.24s - piso %d", g_chName[g_chapter], g_room - g_chStart[g_chapter] + 1);
            cprint(20, b);
            iprintf("\x1b[23;0H START/B: seguir  A/toca: elegir");
        }
        // arriba: la partida congelada y oscurecida
        gfx_begin_frame((int)g_camx, (int)g_camy, 0, g_bgcol);
        draw_world();
        draw_rect((int)g_camx - 40, (int)g_camy - 40, VIEW_W + 80, VIEW_H + 80, 3500, RGB15(4, 0, 8), 20);
        draw_text(VIEW_W / 2 - 46, VIEW_H / 2 - 20, "PAUSA", 384, RGB15(31, 31, 31), RGB15(31, 0, 20), 3600, false);
        gfx_end_frame();
        music_update();
        swiWaitForVBlank();
    }
}

// ================================================================ resultados del capitulo
static int grade_of(int total, int kills) {
    if (kills <= 0) return 0;
    int ppk = total / (kills + 2);
    return ppk >= 4500 ? 6 : ppk >= 3500 ? 5 : ppk >= 2600 ? 4 : ppk >= 1900 ? 3 : ppk >= 1300 ? 2 : 1;
}

static void chapter_end(int ch, int score) {
    setBrightness(1, 0); g_fadeIn = 0;
    // bonificaciones
    int sec = ST.frames / 60, par = ST.enemies * 8 + 30;  // margen para una persona (el piloto automatico va mas rapido)
    int nw = 0;
    for (int i = 0; i <= NWEAP; i++) nw += (ST.weapons >> i) & 1;
    struct { const char *name; int pts; } row[6] = {
        {"Muertes", score},
        {"Combo maximo", ST.maxCombo > 1 ? ST.maxCombo * 400 : 0},
        {"Rapidez", ST.kills && sec < par ? (par - sec) * 60 : 0},
        {"Variedad", ST.kills ? nw * 500 : 0},
        {"Audacia", ST.bold * 150},
        {"Movilidad", ST.moving * 100},
    };
    int total = 0;
    for (int i = 0; i < 6; i++) total += row[i].pts;
    int grade = grade_of(total, ST.kills);
#ifdef HM_AUTOPLAY
    fprintf(stderr, "[f%u] CAPITULO %s COMPLETADO, puntos %d total %d nota %s (muertes %d combo %d %ds/%ds armas %d)\n",
            (unsigned)g_frame, g_chName[ch], score, total, GRADE_NAME[grade], ST.kills, ST.maxCombo, sec, par, nw);
#endif
    long before = total_best();
    if (total > SAVE.best[ch]) SAVE.best[ch] = total;
    int newW = -1;  // ultima arma inicial desbloqueada con este record
    for (int i = 1; i < NLOAD; i++)
        if (LOADOUT[i].pts > before && LOADOUT[i].pts <= total_best()) newW = LOADOUT[i].w;
#ifdef HM_AUTOPLAY
    if (newW >= 0) fprintf(stderr, "   arma inicial desbloqueada: %s\n", WNAME[newW]);
#endif
    if (grade > SAVE.grade[ch]) SAVE.grade[ch] = grade;
    if (ch + 1 < g_nch && SAVE.unlocked < ch + 2) SAVE.unlocked = ch + 2;
    save_write();
    music_play(NULL);
    sfx_play(SND_COMPLETE);
    int shownRows = -1, count = 0, stampT = 0;
    for (int t = 0;; t++) {
        g_frame++;
        scanKeys();
        u32 down = keysDown();
        int rows = t < 30 ? 0 : (t - 30) / 20 + 1;
        if (rows > 6) rows = 6;
        bool finished = rows == 6 && count >= total;
        if (down & (KEY_A | KEY_START | KEY_TOUCH)) {
            if (finished && t > 60) break;
            rows = 6; count = total; t = 30 + 6 * 20;  // saltar la animacion
        }
        int target = 0;
        for (int i = 0; i < rows; i++) target += row[i].pts;
        if (count < target) { count += (target - count + 7) / 8; if (count > target) count = target; }
        if (rows != shownRows) {
            if (rows > 0 && rows != shownRows) sfx_play(SND_MENUUP);
            shownRows = rows;
            g_subKey = 5;
            sub_bg("RESULTADOS");
            int w = sub_text_width(g_chName[ch], 180);
            sub_text(S_FONT, 128 - w / 2 < 4 ? 4 : 128 - w / 2, 22, g_chName[ch], 180, C_CYAN, 0);
            sub_rect(0, 44, 256, 8 * 6 + 8, 0, 16);
            for (int i = 0; i < rows; i++) sub_rect(0, 48 + i * 8, 256, 1, C_PINK, 6);
            sub_rect(0, 108, 256, 1, C_PINK, 31);
            sub_flush();
            iprintf("\x1b[2J");
            for (int i = 0; i < rows; i++) iprintf("\x1b[%d;2H%-16s%11d", 6 + i, row[i].name, row[i].pts);
            if (rows == 6) {
                char b[32];
                snprintf(b, sizeof b, "Record %d", SAVE.best[ch]);
                cprint(17, b);
                if (newW >= 0) {
                    snprintf(b, sizeof b, "NUEVA ARMA: %s", WNAME[newW]);
                    cprint(19, b);
                    sub_rect(0, 148, 256, 16, C_PINK, 20);
                    sub_flush_rect(0, 148, 256, 16);
                }
                cprint(22, "Pulsa A o toca la pantalla");
            }
        }
        if (rows == 6) iprintf("\x1b[14;2H%-16s%11d", "TOTAL", count);
        // pantalla superior: nota grande con efecto de sello
        g_camx = g_camy = 0;
        gfx_begin_frame(0, 0, 0, 0);
        synth_draw();
        draw_rect(-60, -60, VIEW_W + 120, VIEW_H + 120, 2000, 0, 14);
        draw_text(VIEW_W / 2 - 66, 16, "CAPITULO", 256, RGB15(31, 31, 31), RGB15(31, 0, 20), 3000, false);
        draw_text(VIEW_W / 2 - 74, 40, "COMPLETADO", 256, RGB15(31, 31, 31), RGB15(31, 0, 20), 3000, false);
        if (finished) {
            if (count == total && stampT == 0) { stampT = 1; sfx_play(SND_MENUACCEPT); g_shake = 6; }
            int sc = 900 + (stampT < 12 ? (12 - stampT) * 80 : 0);
            stampT++;
            const char *gn = GRADE_NAME[grade];
            int gw = (int)strlen(gn) * 11 * sc / 256;
            draw_text(VIEW_W / 2 - 60, 100, "NOTA", 256, RGB15(0, 31, 31), 0, 3000, false);
            draw_text(VIEW_W / 2 + 20 - gw / 2, 150 - 8 * sc / 256, gn, sc,
                      grade >= 5 ? RGB15(31, 28, 4) : RGB15(31, 31, 31), RGB15(31, 0, 20), 3100, false);
        }
        gfx_end_frame();
        music_update();
        swiWaitForVBlank();
    }
}

void game_main(void) {
    for (int i = 0; i < NWEAP; i++) {
        SPW[i][0] = resolve(WEAP[i].pwalk);
        SPW[i][1] = resolve(WEAP[i].pattack);
        SPW[i][2] = resolve(WEAP[i].ewalk);
        SPW[i][3] = resolve(WEAP[i].eattack);
    }
    S_PUNCHW = resolve("sprPWalkUnarmed");
    S_PUNCHA = resolve("sprPAttackPunch");
    S_LEGS = resolve("sprLegs");
    S_ELEGS = resolve("sprELegs");
    S_WEAPONS = resolve("sprWeapons");
    S_MASKSBIG = resolve("sprMasksBig");
    S_PALM = resolve("sprPalmTrees");
    S_SHELL[0] = resolve("sprM16Shell"); S_SHELL[1] = resolve("sprShotgunShell"); S_SHELL[2] = resolve("sprUziShell");
    S_SPLAT[0] = resolve("sprBloodSplat"); S_SPLAT[1] = resolve("sprBloodSplat2"); S_SPLAT[2] = resolve("sprBloodSplatSmall");
    S_FONT = spr_find("__font");
    S_B1WALK = resolve("sprBoss1Walk"); S_B1ATT = resolve("sprBoss1Attack"); S_B1TAUNT = resolve("sprBoss1Taunt");
    S_FATLEGS2 = resolve("sprEFatLegs"); S_B2WALK = resolve("sprBoss2Walk"); S_B2WALKC = resolve("sprBoss2WalkCleaver");
    S_B2ATT = resolve("sprBoss2AttackCleaver"); S_B2COMP = resolve("sprBoss2Computer"); S_B2DODGE = resolve("sprBoss2Dodge");
    S_BIKERLEGS = resolve("sprBikerLegs"); S_B2CORPSE = resolve("sprBoss2Corpse"); S_B4IDLE = resolve("sprBoss4Idle");
    S_B4SHOOT = resolve("sprBoss4Shoot1"); S_B4GUNS = resolve("sprBoss4GetGuns"); S_B4DIE = resolve("sprBoss4Die");
    S_B4RELOAD = resolve("sprBoss4Reload1"); S_BGATT = resolve("sprBodyguardAttack"); S_BGLEGS = resolve("sprBodyguardLegs");
    S_BGKO = resolve("sprBodyguardKnockedOut"); S_PANWALK = resolve("sprPantherWalk"); S_PANRUN = resolve("sprPantherRun");
    S_PANSIT = resolve("sprPantherSit"); S_PANDEAD = resolve("sprPantherDead");
    S_MASKS = resolve("sprMasks");
    S_BULLET = resolve("sprBullet");
    S_EUNARMED = resolve("sprEWalkUnarmed");
    S_EBACK = resolve("sprEBackBlunt");
    S_EFRONT = resolve("sprEFrontBlunt");
    S_EBACKMG = resolve("sprEBackMachinegun");
    S_EBACKSG = resolve("sprEBackShotgun");
    S_EBACKCUT = resolve("sprEBackCut");
    S_PDEAD = resolve("sprPBackBlunt");
    S_PDEADMG = resolve("sprPBackMachinegun");
    S_POOL = resolve("sprBloodPool");
    S_DOGWALK = resolve("sprDogWalk"); S_DOGRUN = resolve("sprDogRun");
    S_DOGDEADB = resolve("sprDogDeadBlunt"); S_DOGDEADC = resolve("sprDogDeadCut"); S_DOGDEADS = resolve("sprDogDeadShot");
    S_FATWALK = resolve("sprEFatWalk"); S_FATLEGS = resolve("sprEFatLegs"); S_FATATT = resolve("sprEFatAttack");
    S_FATDEAD = resolve("sprEFatDead");
    S_LETTERS = resolve("sprLetters"); S_TOKEN = resolve("sprToken");
    S_POLM16 = resolve("sprPoliceWalkM16"); S_POLSG = resolve("sprPoliceWalkShotgun"); S_POLGUN = resolve("sprPoliceWalkGun");
    S_POLNS = resolve("sprPoliceWalkNightStick"); S_POLUN = resolve("sprPoliceWalkUnarmed");
    S_POLATTNS = resolve("sprPoliceAttackNightStick"); S_POLLEGS = resolve("sprPoliceLegs");
    S_POLKO = resolve("sprPoliceBackBlunt"); S_POLMG = resolve("sprPoliceBackMachinegun"); S_POLSGD = resolve("sprPoliceBackShotgun");

    read_rooms_list();
    if (!g_nrooms) { iprintf("No hay rooms en nitrofs\n"); while (1) swiWaitForVBlank(); }
    read_chapters();
    read_masks();
    read_dialogs();
    g_fat = fatInitDefault();
    audio_init();
    save_load();

    int ch = SAVE.unlocked - 1;
#ifdef HM_AUTOPLAY
    if (getenv("HM_CH")) { SAVE.unlocked = g_nch; ch = atoi(getenv("HM_CH")); }
    if (getenv("HM_AIM")) g_aimMode = atoi(getenv("HM_AIM"));
#endif
    while (1) {
#ifdef HM_AUTOPLAY
        int choice = T_CHAPTERS;
#else
        int choice = title_menu();
#endif
        if (choice == T_OPTIONS) { options_menu(); continue; }
        if (choice == T_SECRETS) { secrets_menu(); continue; }
        if (choice == T_NEW) ch = 0;
        else if (choice == T_CONTINUE) ch = SAVE.unlocked - 1;
        else ch = menu(ch);
        if (ch < 0) continue;  // volver desde el menu de capitulos
        mask_menu();
        g_chapter = ch;
        g_score = 0;
        memset(&ST, 0, sizeof ST);
        g_sewerRet = -1;
        room_change(g_chStart[ch]);
        music_play(g_chMusic[ch]);
        int roomScore = 0;  // puntos al entrar al piso (se restauran al reiniciar)
        bool done = false;
        while (!done) {
            g_frame++;
            if (g_fadeIn > 0) { g_fadeIn--; setBrightness(1, -g_fadeIn * 2); }
            if (!g_title && !g_story && PL.alive) ST.frames++;
            scanKeys();
            u32 held = remap_keys(keysHeld()), down = remap_keys(keysDown());
            if ((down & (KEY_START | KEY_SELECT)) && !g_title) {
                int r = pause_menu();
                g_hudDirty = 1;
                if (r == 1) { g_score = roomScore; room_load(g_room); continue; }
                if (r == 2) { music_play(NULL); break; }  // volver al menu
                continue;
            }

#ifdef HM_AUTOPLAY
            autopilot(&held, &down);
            if (down & KEY_START) { g_score = roomScore; room_load(g_room); continue; }
#endif
            if (g_title) {
                // pantalla de titulo del capitulo
                if (g_titleTimer++ == 0) {
                    g_subKey = 6;
                    sub_gradient(0, 192, RGB15(0, 0, 4), C_PURP);
                    sub_rect(0, 64, 256, 56, C_PINK, 20);
                    sub_rect(0, 64, 256, 2, C_CYAN, 31);
                    sub_rect(0, 118, 256, 2, C_CYAN, 31);
                    sub_flush();
                    iprintf("\x1b[2J");
                    char b[32];
                    snprintf(b, sizeof b, "CAPITULO %d", ch);
                    cprint(10, b);
                    cprint(12, g_chName[ch]);
                }
                gfx_begin_frame(0, 0, 0, 0);
                gfx_end_frame();
                music_update();
                swiWaitForVBlank();
                if (g_titleTimer > 150 || (g_titleTimer > 20 && (down & (KEY_A | KEY_START | KEY_TOUCH)))) {
                    g_hudDirty = 1; g_subKey = -1;
                    if (room_next(ch) < 0) { done = true; ch = ch + 1 < g_nch ? ch + 1 : ch; }
                    else room_change(room_next(ch));
                }
                continue;
            }
            // muerto: R, A o START reinician al instante (como en el original)
            if (!PL.alive && (down & (KEY_R | KEY_A))) { g_score = roomScore; room_load(g_room); continue; }
            bool talking = dialogs_update(down);
            if (g_hitstop > 0) { g_hitstop--; talking = true; }  // congelar la accion (no los dialogos)
            if (!talking) {
                player_update(held, down);
                secrets_update();
                for (int i = 0; i < g_nenemies; i++) enemy_update(&E[i]);
                doors_update();
                bullets_update();
                drops_update();
            }

            if (!g_clear && PL.alive) {
                int alive = 0;
                for (int i = 0; i < g_nenemies; i++) if (E[i].state != E_DEAD && E[i].required) alive++;
                if (alive == 0) {
                    g_clear = true;
                    bool last = room_next(ch) < 0;
                    msg(last ? "DESPEJADO - vuelve a la salida" : "DESPEJADO - sube/baja de piso", 300);
                }
            }
            // salida: el punto alcanzable junto a la escalera (o el propio transicionador)
            bool onExit = false;
            if (g_hasExit) {
                float d = point_distance(PL.x, PL.y, g_exitX, g_exitY);
                if (d < 20) onExit = true;
                if (d > 48) g_exitArmed = true;
            }
            for (int i = 0; i < g_ninsts && !onExit && !g_carExit; i++) {
                Inst *in = &g_insts[i];
                if (in->cls != C_TRANSITION) continue;
                int x0 = in->x, y0 = in->y, x1 = in->x + 16 * in->xs / 256, y1 = in->y + 16 * in->ys / 256;
                if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
                if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
                if (PL.x > x0 - 8 && PL.x < x1 + 8 && PL.y > y0 - 8 && PL.y < y1 + 8) onExit = true;
            }
            // pisos sin salida (el original los cierra con scripts propios): avanzar tras 3 s
            bool pend = dialogs_pending_required();
            if (g_clear && !g_hasExit && PL.alive && !pend && ++g_clearTimer > 180) onExit = g_exitArmed = true;
            // alcantarilla secreta: no se sale hasta coger la mascara
            if (room_is_secret(g_room)) {
                bool left = false;
                for (int k = 0; k < g_nsec; k++) if (!(g_insts[g_secInst[k]].flags & 0x4000)) left = true;
                if (left) onExit = false;
            }
            // tapa de la alcantarilla (piso despejado): RECOGER para bajar
            if (g_manhole >= 0 && g_clear && PL.alive && !pend) {
                Inst *mh = &g_insts[g_manhole];
#ifdef HM_AUTOPLAY
                if (getenv("HM_SEWER")) { PL.x = mh->x + 8; PL.y = mh->y + 8; down |= KEY_L; }
#endif
                if (point_distance(PL.x, PL.y, mh->x + 8, mh->y + 8) < 22) {
                    if (g_msgTimer <= 0) { char m[40]; snprintf(m, sizeof m, "%s: bajar por la tapa", BTN_NAME[g_keys[ACT_PICK]]); msg(m, 60); }
                    int sr = -1;
                    for (int r = 0; r < g_nrooms; r++) if (!strcmp(g_roomNames[r], "rmSecretSewer")) sr = r;
                    if ((down & KEY_L) && sr >= 0) {
                        g_sewerRet = room_next(ch);
                        sfx_play(SND_DOOROPEN);
                        roomScore = g_score;
                        room_change(sr);
                        continue;
                    }
                }
            }
            if (onExit && g_exitArmed && g_clear && PL.alive && !pend) {
                if (room_next(ch) < 0) {
                    chapter_end(ch, g_score);
                    ch = ch + 1 < g_nch ? ch + 1 : ch;
                    done = true;
                    continue;
                }
                roomScore = g_score;
                int nr = room_next(ch);
                if (room_is_secret(g_room)) g_sewerRet = -1;
                room_change(nr);
                continue;
            }
            if (g_comboTimer > 0 && --g_comboTimer == 0) { g_combo = 0; g_hudDirty = 1; }
            if (g_msgTimer > 0 && --g_msgTimer == 0) g_hudDirty = 1;

            // camara: adelantada hacia donde se apunta
            // con el stylus la camara se adelanta hacia el punto tocado (mirar lejos)
            float lx = 0, ly = 0;
            if (held & KEY_TOUCH) {
                touchPosition tp;
                touchRead(&tp);
                lx = (tp.px - 128) * 0.6f; ly = (tp.py - 96) * 0.6f;
            }
            g_lookx += (lx - g_lookx) * 0.08f; g_looky += (ly - g_looky) * 0.08f;
            float tx = PL.x + lengthdir_x(40, PL.dir) + g_lookx - VIEW_W / 2;
            float ty = PL.y + lengthdir_y(40, PL.dir) + g_looky - VIEW_H / 2;
            g_camx += (tx - g_camx) * 0.1f;
            g_camy += (ty - g_camy) * 0.1f;
            int sx = 0, sy = 0;
            if (g_shake > 0) { sx = irand(g_shake * 2 + 1) - g_shake; sy = irand(g_shake * 2 + 1) - g_shake; g_shake--; }
            // ligera inclinacion de la vista segun la posicion (como el original)
            float vd = point_distance(PL.x, PL.y, g_rw / 2, g_rh / 2);
            float vdir = point_direction(g_rw / 2, g_rh / 2, PL.x, PL.y);
            int tilt = (int)lengthdir_y(vd / 160.0f, vdir * 2);

            gfx_begin_frame((int)g_camx + sx, (int)g_camy + sy, tilt, g_bgcol);
            draw_world();
            if (g_curDlg < 0) draw_top_hud();
            dialog_draw();
            gfx_end_frame();
            if (g_curDlg >= 0) dialog_hud();
            else if ((g_frame & 7) == 0) hud_draw();
            music_update();
            swiWaitForVBlank();
        }
    }
}
