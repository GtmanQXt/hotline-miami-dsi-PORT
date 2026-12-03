// Hotline Miami DS - punto de entrada.
#include "hm.h"
#include <filesystem.h>
#include <stdlib.h>

void game_main(void);

int main(int argc, char **argv) {
    if (isDSiMode()) setCpuClock(true);  // DSi: ARM9 a 134 MHz (el doble que en DS)
    sub_init();         // pantalla inferior: bitmap + consola de texto
    gfx_init();         // pantalla superior: motor 3D
    lcdMainOnTop();
    iprintf("Hotline Miami DS\nCargando NitroFS...\n");
    if (!nitroFSInit(NULL)) {
        iprintf("Error: NitroFS no disponible.\nUsa un loader con soporte\n(TWiLight Menu++, nds-bootstrap)\n");
        while (1) swiWaitForVBlank();
    }
    srand(1234);
    gfx_load_tables();
    iprintf("%d objetos, %d sprites\n", g_nobjs, g_nsprites);
    game_main();
    return 0;
}
