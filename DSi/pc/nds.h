// Shim minimo de libnds para compilar el motor en PC (pruebas sin emulador).
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32;
#define RGB15(r,g,b) ((r)|((g)<<5)|((b)<<10))
enum { KEY_A=1<<0, KEY_B=1<<1, KEY_SELECT=1<<2, KEY_START=1<<3, KEY_RIGHT=1<<4, KEY_LEFT=1<<5,
       KEY_UP=1<<6, KEY_DOWN=1<<7, KEY_R=1<<8, KEY_L=1<<9, KEY_X=1<<10, KEY_Y=1<<11, KEY_TOUCH=1<<12 };
typedef struct { u16 px, py; } touchPosition;
void scanKeys(void); u32 keysHeld(void); u32 keysDown(void);
void touchRead(touchPosition *t);
void swiWaitForVBlank(void);
int pc_iprintf(const char *fmt, ...);
#define iprintf pc_iprintf
FILE *pc_fopen(const char *p, const char *m);
#define fopen pc_fopen
#define degreesToAngle(d) ((d) * 32768 / 360)
#define glPolyFmt(x) ((void)0)
#define glColor(x) ((void)0)
#define POLY_ALPHA(x) 0
#define POLY_CULL_NONE 0
static inline bool fatInitDefault(void) { return true; }
static inline void setBrightness(int s, int l) { (void)s; (void)l; }
