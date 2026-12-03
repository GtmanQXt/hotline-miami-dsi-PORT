# Plan de ejecución: port de Hotline Miami (GMS 1.4) a Nintendo DSi

> Uso no comercial, según el README del repositorio. Este directorio **no contiene
> assets del juego**: se generan en tiempo de compilación a partir de
> `Source/GameMaker Studio 1.4/` con `tools/convert.py`.

## 1. Punto de partida

| Elemento del proyecto GMS | Cantidad | Tamaño |
|---|---|---|
| Objetos (`objects/*.gmx`, lógica en GML) | 861 | ~98k líneas XML |
| Scripts GML | 425 | ~9.6k líneas |
| Rooms (niveles, menús, cinemáticas) | 159 | 23 MB |
| Sprites (frames PNG) | 1504 sprites / ~9.6k frames | 45 MB |
| Tilesets | 4 | 100 KB |
| SFX (WAV) | ~150 | 14 MB |
| Música (OGG) | ~40 pistas | ~190 MB |

Hardware destino (DSi en modo DSi / TWL): ARM9 a 133 MHz, 16 MB RAM, 2 pantallas
256×192, GPU 3D (2048 quads/frame, texturas paletizadas), 656 KB de VRAM,
16 canales de audio, sin coma flotante por hardware.

## 2. Decisiones de arquitectura

1. **No hay runner de GameMaker para DS** → se reescribe el runtime en C
   (devkitARM + libnds + NitroFS). La lógica GML se porta a mano, objeto por
   objeto, priorizando los que aparecen en los niveles jugables.
2. **Render con el motor 3D en proyección ortográfica**: HM rota y escala
   sprites constantemente; el 3D del DS lo hace gratis (los sprites 2D OAM
   solo permiten 32 matrices afines). Cada sprite/tile es un quad texturizado.
3. **Resolución**: la vista original es 480×270. En DS se muestra una ventana
   de ~320×240 unidades de mundo escalada a 256×192 (factor 0.8), con la
   cámara adelantada hacia donde apunta el jugador.
4. **Pantalla inferior**: HUD (arma, munición, puntos, combo) y zona táctil de
   apuntado (estilo "joystick" con el stylus). Alternativa: apuntar con ABXY.
5. **Assets convertidos offline** (Python + Pillow):
   - Rooms → binario compacto (tiles, instancias, color de fondo, tamaño).
   - Tiles → por room, solo los tiles 16×16 realmente usados, empaquetados en
     un atlas de 256 colores.
   - Sprites → texturas 8bpp (256 colores, paleta por sprite) con origen y
     frames; se cargan bajo demanda por room desde NitroFS.
   - SFX → PCM 8-bit mono 16 kHz. Música → IMA-ADPCM 22 kHz en streaming
     (~40 MB → cabe en una SD; en NitroFS con la ROM final).
6. **Clases de objeto**: el conversor clasifica cada objeto GMS siguiendo su
   cadena de `parentName` (muro, sólido, puerta, enemigo, arma, jugador,
   decoración, controlador). Toda decoración con sprite se dibuja
   automáticamente; así cada nivel se ve completo desde el primer día.
7. **Matemáticas**: `float` por software es aceptable para decenas de
   instancias a 60 FPS en el ARM9 a 133 MHz; las rutas calientes (colisión,
   render) usan enteros/punto fijo.

## 3. Fases

| Fase | Contenido | Estado |
|---|---|---|
| 0 | Toolchain (devkitARM en Docker) | ✅ |
| 0b | Pruebas: el DeSmuME 0.9.11 de Ubuntu no arranca builds del libnds actual → build de pruebas en PC (`pc/`) con renderer por software, entradas guionizadas y piloto automático | ✅ |
| 1 | Pipeline de assets: rooms, tiles, sprites, capítulos, audio → NitroFS | ✅ |
| 2 | Motor base: carga de rooms, render 3D, cámara, caché de texturas, colisión, navegación BFS | ✅ (verificado en PC) |
| 3 | Jugabilidad base: jugador, puñetazo/remate, 17 armas (las del original), cristales rompibles, máscaras con ventajas, enemigos normales/estacionarios/perros/gordos/policías, recoger/lanzar, enemigos (patrulla, persecución con rutas, disparo, cuerpo a cuerpo, desarmados buscan arma), puertas que noquean | ✅ (verificado en PC) |
| 4 | 17 capítulos jugables (43 pisos) con progresión, menú de capítulos y de máscaras, puntuación, récords, guardado en SD, salida señalizada al despejar | ✅ los 17 se completan en la prueba automática |
| 5 | Audio: 19 efectos + música de cada capítulo en streaming | ✅ compila · sin oír en hardware |
| 6a | Historia: diálogos extraídos de `scrGetMessage` (109 conversaciones con retrato), apartamento con contestador y caja, sueños, títulos de capítulo, tiendas/pizzería/videoclub/bar, salida en coche, capítulos Trauma, Showdown, Safehouse, Fun & Games, Prankcall y Resolution | ✅ 20 capítulos se completan en la prueba automática |
| 6b | Pendiente: lógica propia de jefes (combates scriptados), ventajas del resto de máscaras, efectos de cinemáticas (luces, rebobinado), textos en pantalla superior | ⏳ |
| 7a | Optimización: ARM9 a 134 MHz en modo DSi, código en modo ARM con `-ffast-math`, búsquedas de rutas sin borrar la rejilla (marcas de generación), tiles ordenados con búsqueda binaria, visión enemiga escalonada, listas de puertas/cristales, caché de retratos, presupuesto de polígonos (máx. medido 1142/2048), sprites de 16 colores en 4 bpp, paletas propias | ✅ |
| 7b | Pruebas en DSi real (TWiLight Menu++) | ⏳ |

## 4. Riesgos

- **Volumen de lógica GML** (861 objetos): es la parte más larga; se aborda
  por orden de aparición en los capítulos.
- **VRAM**: 384 KB para texturas. Algunas rooms usan muchos sprites
  distintos; el caché descarta lo que no se ha dibujado recientemente.
- **Música**: 190 MB de OGG no caben recomprimidos en ROM tal cual; ADPCM a
  22 kHz mono deja ~45 MB (válido para tarjeta SD / flashcart).
- **Shaders/surfaces** del original (efectos de color, distorsión) no existen
  en DS: se aproximan con color de vértice y la paleta.

## 5. Cómo compilar

```bash
# 1) Convertir assets (necesita Python 3 + Pillow)
python3 tools/convert.py "../Source/GameMaker Studio 1.4" nitrofiles
# 2) Compilar (Docker con devkitARM)
docker run --rm -v "$PWD":/src -w /src devkitpro/devkitarm make
# Resultado: HotlineMiamiDS.nds (funciona en DS y DSi; en DSi usa 16 MB)
```

Controles actuales: cruceta mover · stylus (tocar el punto del mundo al que
mirar) o ABXY apuntar · R atacar/disparar/rematar · L recoger/lanzar arma ·
START reiniciar room · SELECT volver al menú. Diálogos: se activan al acercarse
al personaje u objeto (contestador, caja, dependiente…); A o tocar la pantalla
avanza el texto.

Pantalla inferior (`source/sub.c`): fondo de mapa de bits 16 bpp (BG3 del motor
secundario, VRAM C) bajo la consola de texto (BG0). Muestra el retrato grande y el
texto de los diálogos, el menú de capítulos (táctil), el selector de máscara con la
máscara grande (flechas táctiles), el HUD con iconos de arma y máscara, los títulos
de capítulo y la pantalla de capítulo completado.
