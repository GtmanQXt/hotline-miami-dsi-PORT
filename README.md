# Hotline Miami DS — port no oficial para Nintendo DSi

Port del código fuente de GameMaker (carpeta `Source/GameMaker Studio 1.4` de este
repositorio) a Nintendo DSi, reescrito en C con libnds. Proyecto de fans, no comercial.

**Este repositorio no incluye la ROM ni gráficos, sonidos o música del juego.** La ROM
se genera a partir de la carpeta `Source` con el conversor de `tools/`.

## Basado en

El port usa como base el proyecto de GameMaker Studio 1.4 del repositorio
[Pi0h1/HotlineMiami.gmx](https://github.com/Pi0h1/HotlineMiami.gmx), en concreto su carpeta
`Source/GameMaker Studio 1.4`. De ahí el conversor saca las salas, sprites, objetos,
diálogos y audio.

### Si tienes el port en otro repositorio

Si la carpeta `DSi` está en un repositorio distinto, primero descarga el repositorio
del código fuente y luego pásale su ruta al conversor:

```bash
git clone https://github.com/Pi0h1/HotlineMiami.gmx
cd DSi/tools
python3 convert.py "/ruta/a/HotlineMiami.gmx/Source/GameMaker Studio 1.4" ../nitrofiles
```

La ruta puede estar en cualquier sitio: el conversor solo necesita la carpeta
`GameMaker Studio 1.4`, que es la que contiene `HotlineMiami.project.gmx`.

## Requisitos

- **Python 3** con **Pillow**: `pip install pillow`
- **ffmpeg** en el PATH, para convertir los efectos y la música. Sin ffmpeg la ROM se
  genera igual, pero sin sonido.
- **devkitARM** (devkitPro) con libnds, libfat y zlib. La forma más fácil es usar Docker
  con la imagen oficial `devkitpro/devkitarm`, que ya trae todo.

## Compilar

Todos los comandos se ejecutan desde la carpeta `DSi`.

### 1. Convertir los datos del juego

Este paso lee las salas, sprites, objetos, diálogos y audio de `Source` y los escribe
en `nitrofiles/`. Tarda unos minutos.

```bash
cd tools
python3 convert.py "../../Source/GameMaker Studio 1.4" ../nitrofiles
cd ..
```

### 2. Compilar la ROM

Con Docker (Linux, macOS o Windows con Docker Desktop):

```bash
docker run --rm -v "$PWD":/src -w /src devkitpro/devkitarm make
```

En Windows con PowerShell, cambia `"$PWD"` por `"${PWD}"`.

Con devkitPro instalado en tu sistema (y la variable `DEVKITARM` definida):

```bash
make
```

El resultado es `HotlineMiamiDS.nds`, de unos 27 MB.

## Jugar

- **DSi con TWiLight Menu++ o Unlaunch:** copia `HotlineMiamiDS.nds` a la tarjeta SD
  y ábrelo desde el menú. La partida se guarda en `hmds.sav`, en la raíz de la SD.
- **Emulador:** funciona en **melonDS** en modo DSi. Para guardar, el emulador tiene
  que tener una SD virtual activada.
- En una DS original arranca con menos memoria para sprites, pero no está optimizado
  para ella.

### Controles por defecto

| Botón | Acción |
|---|---|
| Cruceta | Moverse |
| Stylus | Apuntar |
| R | Atacar / rematar |
| L | Recoger / lanzar arma |
| X B Y A | Apuntar arriba / abajo / izquierda / derecha |
| START / SELECT | Pausa |

Los botones se pueden cambiar en **Opciones → Cambiar botones**.

## Estructura

| Carpeta | Contenido |
|---|---|
| `source/` | Motor del juego en C: render 3D, salas, IA, jefes, menús, audio |
| `tools/convert.py` | Conversor de los datos de GameMaker al formato de la ROM |
| `pc/` | Versión de pruebas para PC, que dibuja por software y no necesita emulador |
| `PLAN.md` | Diseño técnico del port |

## Versión de pruebas en PC (opcional)

Sirve para probar cambios sin emulador. Genera capturas de pantalla en lugar de
abrir una ventana.

```bash
cd tools
HM_NOAUDIO=1 python3 convert.py "../../Source/GameMaker Studio 1.4" /tmp/nfs
cd ../pc
gcc -O2 -DPC_BUILD -DHM_AUTOPLAY -I. -o hmpc pc_main.c gfx_pc.c audio_pc.c ../source/game.c ../source/sub.c -lm -lz
HM_GOD=1 HM_CH=0 ./hmpc /tmp/nfs "every:97:A;shot:600;end:3000" prueba
```

- `HM_CH`: capítulo con el que empieza (0 es el primero).
- `HM_GOD=1`: el jugador no muere.
- `shot:N`: guarda una captura en el frame N (`prueba_00600.ppm`).
- Con `-DHM_AUTOPLAY` el juego se juega solo y escribe en la consola lo que pasa.

## Aviso

Hotline Miami pertenece a sus autores (Dennaton Games) y a su editora (Devolver Digital).
Este proyecto no está afiliado con ellos y no distribuye contenido del juego. No
publiques la ROM generada.
