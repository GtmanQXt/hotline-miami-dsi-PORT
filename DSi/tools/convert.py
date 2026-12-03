#!/usr/bin/env python3
"""Convierte el proyecto GameMaker Studio 1.4 de Hotline Miami a datos para DS.

Uso: python3 convert.py <dir_proyecto_gms> <dir_salida_nitrofiles> [rooms...]

Genera en la salida:
  objects.bin       tabla de objetos (clase, sprite, depth, flags)
  sprites.txt       nombre de cada sprite exportado (indice = id)
  spr/<id>.spr      sprite: cabecera + paleta 256 + frames 8bpp
  rooms.txt         lista de rooms exportadas (orden de juego)
  rm/<nombre>.rm    room: tiles + instancias
  rm/<nombre>.til   atlas de tiles de la room (8bpp + paleta)
"""
import html
import os
import re
import struct
import sys
import xml.etree.ElementTree as ET

from PIL import Image

# ---------------------------------------------------------------- clases
C_NONE, C_DECOR, C_WALL, C_SOLID, C_DOOR, C_ENEMY, C_WEAPON, C_PLAYER, \
    C_TRANSITION, C_GLASS = range(10)

# Sprites que el motor usa siempre (jugador, enemigos, efectos)
ENGINE_SPRITES = """
sprLetters sprToken sprMaskDropFront
sprBoss1Walk sprBoss1Attack sprBoss1Taunt sprEFatLegs sprBoss2Walk sprBoss2WalkCleaver sprBoss2AttackCleaver
sprBoss2Computer sprBoss2Dodge sprBikerLegs sprBoss2Corpse sprBoss4Idle sprBoss4Shoot1 sprBoss4GetGuns sprBoss4Die
sprBoss4Reload1 sprBodyguardAttack sprBodyguardLegs sprBodyguardKnockedOut sprPantherWalk sprPantherRun
sprPantherSit sprPantherDead
sprPalmTrees sprMasksBig sprMasks sprM16Shell sprShotgunShell sprUziShell sprBloodSplat sprBloodSplat2 sprBloodSplatSmall
sprPWalkUnarmed sprPWalkM16 sprPWalkShotgun sprPWalkClub sprPWalkPipe sprPWalkBat
sprPWalkKnife sprPWalkDoubleBarrel sprPWalkSilencer sprPWalkNightStick sprPWalkUzi
sprPWalkMagnum sprPWalkMP5 sprPWalkAxe sprPWalkSword sprPWalkScorpion sprPWalkPool sprPWalkPoolBroke
sprPAttackPunch sprPAttackM16 sprPAttackShotgun sprPAttackClub sprPAttackPipe
sprPAttackBat sprPAttackKnife sprPAttackDoubleBarrel1 sprPAttackSilencer
sprPAttackNightStick sprPAttackUzi sprPAttackMagnum sprPAttackMP5 sprPAttackAxe sprPAttackSword
sprPAttackScorpion sprPAttackPool sprPAttackPoolBroke
sprLegs sprELegs sprWeapons sprBullet sprMask
sprEWalkM16 sprEWalkClub sprEWalkShotgun sprEWalkPipe sprEWalkBat sprEWalkKnife
sprEWalkUnarmed sprEWalkDoubleBarrel sprEWalkSilencer
sprEAttackClub sprEAttackPipe sprEAttackBat sprEAttackKnife sprEAttackM16 sprEAttackShotgun
sprEBackBlunt sprEFrontBlunt sprEBackMachinegun sprEFrontMachinegun sprEBackShotgun
sprEFrontShotgun sprEBackCut sprEDeadBackPool sprEDeadFrontPool
sprPBackBlunt sprPFrontBlunt sprPBackMachinegun sprPFrontMachinegun sprPBackShotgun sprPFrontShotgun
sprBloodSplat sprBloodSplat2 sprBloodPool sprBloodSplatSmall
sprDogWalk sprDogRun sprDogDeadBlunt sprDogDeadCut sprDogDeadShot
sprEFatWalk sprEFatLegs sprEFatAttack sprEFatDead
sprPoliceWalkM16 sprPoliceWalkShotgun sprPoliceWalkGun sprPoliceWalkNightStick sprPoliceWalkUnarmed
sprPoliceAttackNightStick sprPoliceLegs sprPoliceBackBlunt sprPoliceBackMachinegun sprPoliceBackShotgun
""".split()

MAX_TEX = 256  # lado maximo de textura por frame


def gm_color_to_rgb15(c):
    c = int(c) & 0xFFFFFF  # GM: BGR
    r, g, b = c & 0xFF, (c >> 8) & 0xFF, (c >> 16) & 0xFF
    return (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10)


def rgb15(r, g, b):
    return (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10) | 0x8000


def pow2(n):
    p = 8
    while p < n:
        p *= 2
    return p


def log2tex(n):  # 8->0 ... 1024->7 (formato TEXTURE_SIZE_x de libnds)
    return {8: 0, 16: 1, 32: 2, 64: 3, 128: 4, 256: 5, 512: 6, 1024: 7}[n]


def quantize(images):
    """Cuantiza una lista de RGBA a una paleta comun: idx 0 = transparente."""
    total_w = sum(im.width for im in images)
    max_h = max(im.height for im in images)
    sheet = Image.new("RGBA", (max(total_w, 1), max(max_h, 1)), (0, 0, 0, 0))
    x = 0
    for im in images:
        sheet.paste(im, (x, 0))
        x += im.width
    alpha = sheet.getchannel("A")
    rgb = sheet.convert("RGB")
    # numero de colores opacos
    q = rgb.quantize(colors=255, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    pal = q.getpalette()[:255 * 3]
    qd = q.load()
    ad = alpha.load()
    out = []
    x = 0
    for im in images:
        buf = bytearray(im.width * im.height)
        for yy in range(im.height):
            for xx in range(im.width):
                if ad[x + xx, yy] >= 128:
                    buf[yy * im.width + xx] = qd[x + xx, yy] + 1
        out.append(buf)
        x += im.width
    palette = [0] + [rgb15(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2]) for i in range(len(pal) // 3)]
    # compactar: solo los indices usados, seguidos (permite 4 bpp si son <= 15)
    used = sorted(set().union(*[set(b) for b in out]) - {0})
    remap = bytearray(256)
    newpal = [0]
    for i, u in enumerate(used):
        remap[u] = i + 1
        newpal.append(palette[u])
    out = [bytearray(b.translate(remap)) for b in out]
    newpal += [0] * (256 - len(newpal))
    return newpal, out


class Project:
    def __init__(self, root):
        self.root = root
        self.objects = {}  # nombre -> dict
        self.sprites = {}  # nombre -> dict (lazy)
        self.sprite_ids = {}
        self.sprite_order = []
        for fn in os.listdir(os.path.join(root, "objects")):
            if fn.endswith(".object.gmx"):
                self._load_object(fn[:-11])
        self.object_order = sorted(self.objects)
        self.object_ids = {n: i for i, n in enumerate(self.object_order)}
        proj = open(os.path.join(root, "HotlineMiami.project.gmx"), encoding="utf-8").read()
        self.room_order = [r.split("\\")[-1] for r in re.findall(r"<room>([^<]+)</room>", proj)]
        # capitulos: carpetas Levels/<acto>/<capitulo> del arbol de rooms
        self.room_folder = {}
        self.chapter_rooms = {}
        a = proj.index('<rooms name="rooms">')
        path = []
        for m in re.finditer(r'<rooms name="([^"]*)">|</rooms>|<room>rooms\\(\w+)</room>', proj[a:]):
            if m.group(1) is not None:
                path.append(html.unescape(m.group(1)))
            elif m.group(2):
                self.room_folder[m.group(2)] = path[2:]
                if len(path) >= 5 and path[2] == "Levels":
                    self.chapter_rooms.setdefault(path[4], []).append(m.group(2))
            else:
                path.pop()
                if not path:
                    break

    def _load_object(self, name):
        t = ET.parse(os.path.join(self.root, "objects", name + ".object.gmx")).getroot()

        def g(tag, d=""):
            e = t.find(tag)
            return e.text if e is not None and e.text is not None else d
        spr = g("spriteName")
        mask = g("maskName")
        par = g("parentName")
        self.objects[name] = dict(
            sprite=None if spr == "<undefined>" else spr,
            mask=None if mask == "<undefined>" else mask,
            parent=None if par == "<undefined>" else par,
            depth=int(float(g("depth", "0"))),
            solid=g("solid") == "-1",
            visible=g("visible", "-1") == "-1",
        )

    def ancestors(self, name):
        out = []
        while name and name in self.objects and name not in out:
            out.append(name)
            name = self.objects[name]["parent"]
        return out

    def classify(self, name):
        a = self.ancestors(name)
        if name in ("objPlayerMouse",) or "objPlayer" in a:
            return C_PLAYER
        if "objTransitioner" in a:
            return C_TRANSITION
        if "objEnemy" in a and "objEnemyIdle" not in a:
            return C_ENEMY
        if "objEnemyIdle" in a:
            return C_ENEMY
        if "objWeapon" in a:
            return C_WEAPON
        if "objDoorV" in a:
            return C_DOOR
        if name.startswith("objGlassPanel") and "Broken" not in name:
            return C_GLASS
        if "objWall" in a:
            return C_WALL
        if "objSolid" in a or self.objects[name]["solid"]:
            return C_SOLID
        o = self.objects[name]
        if o["sprite"] and o["visible"]:
            return C_DECOR
        return C_NONE

    def sprite_info(self, name):
        if name in self.sprites:
            return self.sprites[name]
        path = os.path.join(self.root, "sprites", name + ".sprite.gmx")
        if not os.path.exists(path):
            self.sprites[name] = None
            return None
        t = ET.parse(path).getroot()

        def gi(tag):
            return int(float(t.find(tag).text))
        frames = [f.text.split("\\")[-1] for f in t.find("frames")]
        info = dict(xorig=gi("xorig"), yorig=gi("yorigin"), w=gi("width"), h=gi("height"),
                    bbox=(gi("bbox_left"), gi("bbox_top"), gi("bbox_right"), gi("bbox_bottom")),
                    frames=frames)
        self.sprites[name] = info
        return info

    def sprite_id(self, name):
        if not name or self.sprite_info(name) is None:
            return -1
        if name not in self.sprite_ids:
            self.sprite_ids[name] = len(self.sprite_order)
            self.sprite_order.append(name)
        return self.sprite_ids[name]


# ---------------------------------------------------------------- sprites
def write_font(path):
    """Fuente propia para textos del HUD superior: ASCII 32..95, celdas 16x16, 4 bpp
    (relleno blanco tintable + contorno negro). Se rasteriza de una fuente libre del sistema."""
    from PIL import ImageDraw, ImageFont
    font = None
    for cand in ("/usr/share/fonts/opentype/inter/Inter-Black.otf",
                 "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"):
        if os.path.exists(cand):
            font = ImageFont.truetype(cand, 15)
            break
    if font is None:
        font = ImageFont.load_default()
    frames = []
    for c in range(32, 96):
        im = Image.new("L", (16, 16), 0)
        d = ImageDraw.Draw(im)
        ch = chr(c)
        bx = d.textbbox((0, 0), ch, font=font)
        x = (16 - (bx[2] - bx[0])) // 2 - bx[0]
        y = (16 - (bx[3] - bx[1])) // 2 - bx[1]
        d.text((x, y), ch, fill=255, font=font)
        frames.append(im)
    with open(path, "wb") as f:
        f.write(b"SPR1")
        f.write(struct.pack("<HHHhhBBBBhhhhxx", len(frames), 16, 16, 0, 0, 1, 1, 1, 4, 0, 0, 15, 15))
        pal = [0, rgb15(255, 255, 255), rgb15(0, 0, 0)] + [0] * 253
        f.write(struct.pack("<256H", *pal))
        for im in frames:
            px = im.load()
            buf = bytearray(256)
            for yy in range(16):
                for xx in range(16):
                    if px[xx, yy] >= 110:
                        buf[yy * 16 + xx] = 1
            # contorno de 1 px
            out = bytearray(buf)
            for yy in range(16):
                for xx in range(16):
                    if buf[yy * 16 + xx]:
                        continue
                    for dy in (-1, 0, 1):
                        for dx in (-1, 0, 1):
                            X, Y = xx + dx, yy + dy
                            if 0 <= X < 16 and 0 <= Y < 16 and buf[Y * 16 + X] == 1:
                                out[yy * 16 + xx] = 2
            f.write(bytes(out[i] | (out[i + 1] << 4) for i in range(0, 256, 2)))


def write_sprite(proj, name, path):
    info = proj.sprite_info(name)
    w, h = info["w"], info["h"]
    scale = 1
    while (w + scale - 1) // scale > MAX_TEX or (h + scale - 1) // scale > MAX_TEX:
        scale *= 2
    ims = []
    for fr in info["frames"]:
        im = Image.open(os.path.join(proj.root, "sprites", "images", fr)).convert("RGBA")
        if scale > 1:
            im = im.resize((max(1, im.width // scale), max(1, im.height // scale)), Image.NEAREST)
        ims.append(im)
    fw, fh = ims[0].width, ims[0].height
    tw, th = pow2(fw), pow2(fh)
    pal, bufs = quantize(ims)
    with open(path, "wb") as f:
        bb = info["bbox"]
        f.write(b"SPR1")
        # 16 colores (incl. transparente) -> 4 bpp: paleta de 32 bytes y la mitad de VRAM
        bpp = 4 if max(max(bb2) if len(bb2) else 0 for bb2 in bufs) <= 15 else 8
        f.write(struct.pack("<HHHhhBBBBhhhhxx", len(ims), w, h, info["xorig"], info["yorig"],
                            log2tex(tw), log2tex(th), scale, bpp, *bb))
        f.write(struct.pack("<256H", *pal))
        for im, buf in zip(ims, bufs):
            tex = bytearray(tw * th)
            for yy in range(im.height):
                tex[yy * tw: yy * tw + im.width] = buf[yy * im.width:(yy + 1) * im.width]
            if bpp == 4:
                tex = bytes(tex[i] | (tex[i + 1] << 4) for i in range(0, len(tex), 2))
            f.write(tex)


# ---------------------------------------------------------------- rooms
NUM_RE = re.compile(r"^\s*([A-Za-z_]+)\s*=\s*\+?(-?[0-9.]+)(\s*/\s*([0-9.]+))?\s*$")


def parse_inst_code(code):
    vals = {}
    for line in html.unescape(code).splitlines():
        m = NUM_RE.match(line)
        if m:
            v = float(m.group(2))
            if m.group(4):
                v /= float(m.group(4))
            vals[m.group(1)] = v
        elif re.match(r"^\s*sprite_index\s*=\s*(spr\w+)\s*$", line):
            vals["sprite_index"] = re.match(r"^\s*sprite_index\s*=\s*(spr\w+)", line).group(1)
        elif "random(" in line and "image_angle" in line:
            vals["image_angle"] = -1  # aleatorio: lo resuelve el motor
    return vals


def convert_room(proj, name, outdir, tilesets):
    t = ET.parse(os.path.join(proj.root, "rooms", name + ".room.gmx")).getroot()
    W = int(t.find("width").text)
    H = int(t.find("height").text)
    col = gm_color_to_rgb15(int(t.find("colour").text))
    # ---- tiles: se trocean en celdas 16x16 y se deduplican en un atlas
    cells = {}
    cell_imgs = []
    tiles = []
    for e in (t.find("tiles") if t.find("tiles") is not None else []):
        a = e.attrib
        bg = a["bgName"]
        if bg not in tilesets:
            p = os.path.join(proj.root, "background", "images", bg + ".png")
            tilesets[bg] = Image.open(p).convert("RGBA") if os.path.exists(p) else None
        img = tilesets[bg]
        if img is None:
            continue
        x, y, w, h = int(a["x"]), int(a["y"]), int(a["w"]), int(a["h"])
        xo, yo = int(a["xo"]), int(a["yo"])
        depth = int(float(a["depth"]))
        for cy in range(0, h, 16):
            for cx in range(0, w, 16):
                key = (bg, xo + cx, yo + cy, min(16, w - cx), min(16, h - cy))
                if key not in cells:
                    piece = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
                    piece.paste(img.crop((key[1], key[2], key[1] + key[3], key[2] + key[4])), (0, 0))
                    cells[key] = len(cell_imgs)
                    cell_imgs.append(piece)
                tiles.append((depth, x + cx, y + cy, cells[key]))
    tiles.sort(key=lambda v: -v[0])
    layers = sorted({d for d, _, _, _ in tiles}, reverse=True)
    lrank = {d: i for i, d in enumerate(layers)}  # 0 = capa mas profunda
    ncells = max(1, len(cell_imgs))
    cols = 16
    rows = (ncells + cols - 1) // cols
    ah = pow2(rows * 16)
    if ah > 1024:
        print(f"  ! {name}: demasiados tiles ({ncells}), se recortan")
        ah = 1024
    pal, bufs = quantize(cell_imgs or [Image.new("RGBA", (16, 16))])
    atlas = bytearray(256 * ah)
    for i, buf in enumerate(bufs):
        ax, ay = (i % cols) * 16, (i // cols) * 16
        if ay + 16 > ah:
            break
        for yy in range(16):
            atlas[(ay + yy) * 256 + ax: (ay + yy) * 256 + ax + 16] = buf[yy * 16:(yy + 1) * 16]
    with open(os.path.join(outdir, name + ".til"), "wb") as f:
        f.write(b"TIL1" + struct.pack("<HH", 256, ah))
        f.write(struct.pack("<256H", *pal))
        f.write(atlas)
    # ---- instancias
    insts = []
    for e in (t.find("instances") if t.find("instances") is not None else []):
        a = e.attrib
        on = html.unescape(a.get("objName", ""))
        if on not in proj.objects:
            continue
        cls = proj.classify(on)
        if cls == C_NONE:
            continue
        code = parse_inst_code(a.get("code", ""))
        xs = float(a.get("scaleX", 1)) * code.get("image_xscale", 1)
        ys = float(a.get("scaleY", 1)) * code.get("image_yscale", 1)
        ang = code.get("image_angle", float(a.get("rotation", 0)))
        if "direction" in code and cls in (C_ENEMY,):
            ang = code["direction"]
        idx = int(code.get("image_index", 0))
        if on == "objToken":
            idx = int(code.get("letter", 0))  # pieza secreta: su numero
        flags = 1 if code.get("solid", 0) else 0
        o = proj.objects[on]
        proj.sprite_id(o["sprite"])
        spr_over = proj.sprite_id(code["sprite_index"]) if "sprite_index" in code else -1
        insts.append((proj.object_ids[on], int(float(a["x"])), int(float(a["y"])),
                      int(xs * 256), int(ys * 256), int(ang) if ang >= 0 else -1, idx, flags, spr_over))
    with open(os.path.join(outdir, name + ".rm"), "wb") as f:
        f.write(b"ROM2" + struct.pack("<HHHHH", W, H, col, len(tiles), len(insts)))
        for d, x, y, c in tiles:
            f.write(struct.pack("<hhHh", x, y, c, 30000 + lrank[d] if d > 1000 else max(-29000, min(29000, d))))
        for i in insts:
            f.write(struct.pack("<HhhhhhHHh", *i))
    return len(tiles), ncells, len(insts)


# ---------------------------------------------------------------- audio
# efectos que usa el motor (el orden define los ids de source/audio.h)
SFX = ["sndPunch", "sndSwing1", "sndHit", "sndM16", "sndShotgun", "sndDoubleBarrel", "sndSilencer",
       "sndEM16", "sndDoorHit", "sndDoorOpen", "sndPickupWeapon", "sndThrow", "sndCut1", "sndComplete",
       "sndMenuUp", "sndMenuAccept", "sndWeaponHit", "sndGlass1", "sndHitWall",
       "sndUzi", "sndMagnum", "sndScorpion", "sndMP5"]


def ffmpeg_pcm8(src, dst, rate):
    import subprocess
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", src, "-ac", "1", "-ar", str(rate), "-f", "s8", dst],
                   check=True)


def chapter_songs(proj):
    """cancion de cada room de inicio de capitulo, segun scripts/scrGetSong.gml"""
    p = os.path.join(proj.root, "scripts", "scrGetSong.gml")
    songs = {}
    if not os.path.exists(p):
        return songs
    for line in open(p, encoding="utf-8", errors="replace"):
        m = re.search(r"argument0\s*=\s*(rm\w+)\s+return.*?\\(\w+)\.mp3", line)
        if m and m.group(1) not in songs:
            songs[m.group(1)] = m.group(2)
    return songs


def convert_audio(proj, out, chapters):
    import shutil
    if not shutil.which("ffmpeg"):
        print("  ! ffmpeg no encontrado: se omite el audio")
        return {}
    os.makedirs(os.path.join(out, "snd"), exist_ok=True)
    for i, name in enumerate(SFX):
        src = os.path.join(proj.root, "sound", "audio", name + ".wav")
        if os.path.exists(src):
            ffmpeg_pcm8(src, os.path.join(out, "snd", f"{i}.raw"), 16000)
    # musica: una pista por capitulo (la de su room de secuencia)
    songs = chapter_songs(proj)
    ch_music = {}
    for name, _ in chapters:
        for r in proj.chapter_rooms.get(name, []):
            if r in songs:
                ch_music[name] = songs[r]
                break
    os.makedirs(os.path.join(out, "mus"), exist_ok=True)
    for track in sorted(set(ch_music.values())):
        src = os.path.join(proj.root, "datafiles", track + ".ogg")
        dst = os.path.join(out, "mus", track + ".raw")
        if os.path.exists(src) and not os.path.exists(dst):
            ffmpeg_pcm8(src, dst, 11025)
    return ch_music


def convert_masks(proj, out):
    """masks.txt: indice|nombre|capitulo que la desbloquea (-1 = desde el inicio)"""
    names, unlock = {}, {}
    p = os.path.join(proj.root, "scripts", "scrMaskGetName.gml")
    if os.path.exists(p):
        for m in re.finditer(r'argument0\s*=\s*(\d+)\s+return\s+"([^"]*)"', open(p, encoding="utf-8").read()):
            names[int(m.group(1))] = m.group(2)
    p = os.path.join(proj.root, "scripts", "scrLevelGetMask.gml")
    if os.path.exists(p):
        for m in re.finditer(r'argument0\s*=\s*(\d+)\s+return\s+(\d+)', open(p, encoding="utf-8").read()):
            unlock.setdefault(int(m.group(2)), int(m.group(1)))
    with open(os.path.join(out, "masks.txt"), "w") as f:
        for i in sorted(names):
            f.write(f"{i}|{names[i]}|{unlock.get(i, -1 if i == 0 else 99)}\n")
    return len(names)


# ---------------------------------------------------------------- historia
def ascii_text(t):
    import unicodedata
    t = unicodedata.normalize("NFKD", t)
    return "".join(c for c in t if 32 <= ord(c) < 127).replace("|", "/")


def ds_buttons(t):
    """Adapta los nombres de botones del mando del original a los controles del port en DS."""
    # {ATK}/{PICK}: el juego pone el boton asignado a atacar / recoger (configurable)
    for a, b in (("Right trigger", "{ATK}"), ("right trigger", "{ATK}"), ("Left trigger", "{PICK}"),
                 ("left trigger", "{PICK}"), ("[A] button", "[{ATK}] button"), ("right stick", "stylus"),
                 ("button to look", "stylus to look")):
        t = t.replace(a, b)
    return t


def parse_dialogs(proj):
    """Lee scripts/scrGetMessage.gml: {room: {trigger: (sprite, [(l1, l2), ...])}}"""
    p = os.path.join(proj.root, "scripts", "scrGetMessage.gml")
    out = {}
    if not os.path.exists(p):
        return out
    room = trig = None
    lines = {}
    sprite = ""

    def flush():
        if room and trig is not None and lines:
            n = max(lines) + 1
            pages = [(ds_buttons(lines.get(i, ("", ""))[0]), ds_buttons(lines.get(i, ("", ""))[1])) for i in range(n)]
            groups = out.setdefault(room, {}).setdefault(trig, [])
            # el original repite cada mensaje en ramas alternativas (mando / teclado, etc.):
            # se queda solo la primera version de cada disparador
            if not groups:
                groups.append((sprite, pages))

    depth = 0
    for raw in open(p, encoding="utf-8", errors="replace"):
        l = raw.strip()
        m = re.match(r"if room\s*=\s*(rm\w+)", l)
        if m:
            flush(); trig = None; lines = {}
            room = m.group(1)
            continue
        m = re.match(r"if argument0\s*=\s*(\w+)", l)
        if m and room:
            flush(); lines = {}; sprite = ""
            trig = m.group(1)
            continue
        m = re.match(r"my_id\.sprite\s*=\s*(spr\w+)", l)
        if m:
            sprite = m.group(1)
            continue
        m = re.match(r"my_id\.line([12])\[(\d+)\]\s*=\s*(.*)$", l)
        if m and trig is not None:
            parts = re.findall(r'"([^"]*)"', m.group(3))
            txt = " ".join(parts)
            if "+" in m.group(3) and "key" in m.group(3):
                txt = parts[0] + "la cruceta" + (parts[-1] if len(parts) > 1 else "")
            i = int(m.group(2))
            cur = list(lines.get(i, ("", "")))
            cur[int(m.group(1)) - 1] = ascii_text(txt)
            lines[i] = tuple(cur)
    flush()
    return out


def dialog_bindings(proj):
    """objeto -> indices que pasa a scrGetMessage(N)"""
    b = {}
    for n in proj.objects:
        t = open(os.path.join(proj.root, "objects", n + ".object.gmx"), encoding="utf-8", errors="replace").read()
        for m in re.findall(r"scrGetMessage\((\d+)\)", t):
            b.setdefault(n, set()).add(m)
    return b


def write_dialogs(proj, out, rooms):
    dl = parse_dialogs(proj)
    binds = dialog_bindings(proj)
    n = 0
    with open(os.path.join(out, "dialogs.txt"), "w") as f:
        for r in rooms:
            if r not in dl:
                continue
            txt = open(os.path.join(proj.root, "rooms", r + ".room.gmx"), encoding="utf-8").read()
            present = set(html.unescape(x) for x in re.findall(r'objName="([^"]+)"', txt))
            for trig, groups in dl[r].items():
                # objeto que lo dispara: el propio objeto, o los objetos de la room que llaman scrGetMessage(N)
                if trig.startswith("obj"):
                    alias = {"objOpenedBox": "objBox"}
                    owners = [o for o in (trig, alias.get(trig)) if o and o in present]
                else:
                    owners = sorted(o for o in present if trig in binds.get(o, ()))
                for sprite, pages in groups:
                    proj.sprite_id(sprite) if sprite else None
                    f.write(f"D|{r}|{trig}|{sprite}|{','.join(owners)}\n")
                    for a, b2 in pages:
                        f.write(f"P|{a}|{b2}\n")
                    n += 1
    return n


def main():
    root, out = sys.argv[1], sys.argv[2]
    want = sys.argv[3:]
    proj = Project(root)
    os.makedirs(os.path.join(out, "rm"), exist_ok=True)
    os.makedirs(os.path.join(out, "spr"), exist_ok=True)
    for s in ENGINE_SPRITES:
        proj.sprite_id(s)
    # rooms jugables: las de Levels/<acto>/<capitulo> que contienen al jugador controlable
    rooms = []
    chapters = []  # (nombre, [rooms])
    story_rooms = set(parse_dialogs(proj))
    for r in proj.room_order:
        if want and r not in want:
            continue
        folder = proj.room_folder.get(r, [])
        if not want and not (len(folder) >= 3 and folder[0] == "Levels"):
            continue
        p = os.path.join(root, "rooms", r + ".room.gmx")
        txt = open(p, encoding="utf-8").read() if os.path.exists(p) else ""
        story = bool(re.match(r"rm(MC)?(Sequence|Dream|Chapter|Store|PizzaHut|VideoStore|Bar|NoodleShop|Rewind)", r)) or r in story_rooms
        has_enemy = any(proj.classify(html.unescape(n)) == C_ENEMY
                        for n in set(re.findall(r'objName="([^"]+)"', txt)) if html.unescape(n) in proj.objects)
        # pisos de jefe sin jugador colocado (se llega por la escalera)
        has_boss = any(n in txt for n in ('objName="objBoss1Spawn"', 'objName="objBoss2"', 'objName="objBoss4"'))
        secret = r in ("rmSecretSewer",)  # sala secreta (se entra por la tapa de rmHouse2Downstairs)
        if txt and (want or 'objName="objPlayerMouse"' in txt or has_enemy or story or has_boss or secret):
            if r not in rooms:
                rooms.append(r)
                ch = folder[2] if len(folder) >= 3 else "Test"
                if not chapters or chapters[-1][0] != ch:
                    chapters.append((ch, []))
                chapters[-1][1].append(r)
    tilesets = {}
    for r in rooms:
        nt, nc, ni = convert_room(proj, r, os.path.join(out, "rm"), tilesets)
        print(f"room {r}: {nt} tiles ({nc} celdas), {ni} instancias")
    with open(os.path.join(out, "rooms.txt"), "w") as f:
        f.write("\n".join(rooms) + "\n")
    print(f"{convert_masks(proj, out)} mascaras, {write_dialogs(proj, out, rooms)} dialogos")
    ch_music = {} if os.environ.get("HM_NOAUDIO") else convert_audio(proj, out, chapters)
    with open(os.path.join(out, "chapters.txt"), "w") as f:
        i = 0
        for name, rs in chapters:
            f.write(f"{name}|{i}|{len(rs)}|{ch_music.get(name, '')}\n")
            i += len(rs)
    # objetos: sus sprites tambien
    for n in proj.object_order:
        o = proj.objects[n]
        if proj.classify(n) in (C_DECOR, C_WALL, C_SOLID, C_DOOR, C_GLASS):
            pass
    with open(os.path.join(out, "objects.bin"), "wb") as f:
        f.write(b"OBJ1" + struct.pack("<H", len(proj.object_order)))
        for n in proj.object_order:
            o = proj.objects[n]
            sid = proj.sprite_ids.get(o["sprite"], -1)
            mid = proj.sprite_ids.get(o["mask"], -1) if o["mask"] else -1
            if o["mask"] and mid < 0:
                mid = proj.sprite_id(o["mask"])
            flags = (1 if o["solid"] else 0) | (2 if o["visible"] else 0)
            f.write(struct.pack("<BBhhh", proj.classify(n), flags, sid, mid,
                                max(-32768, min(32767, o["depth"]))))
            f.write(n.encode()[:31].ljust(32, b"\0"))
    proj.sprite_order.append("__font")
    for i, s in enumerate(proj.sprite_order):
        if s == "__font":
            write_font(os.path.join(out, "spr", f"{i}.spr"))
            continue
        write_sprite(proj, s, os.path.join(out, "spr", f"{i}.spr"))
    # comprimir paleta + pixeles con zlib (cabecera[26] = 1, luego u32 tamano comprimido)
    import zlib
    for i in range(len(proj.sprite_order)):
        p = os.path.join(out, "spr", f"{i}.spr")
        if not os.path.exists(p):
            continue
        d = bytearray(open(p, "rb").read())
        if len(d) <= 28 or d[26] == 1:
            continue
        c = zlib.compress(bytes(d[28:]), 9)
        d[26] = 1
        open(p, "wb").write(bytes(d[:28]) + struct.pack("<I", len(c)) + c)
    with open(os.path.join(out, "sprites.txt"), "w") as f:
        f.write("\n".join(proj.sprite_order) + "\n")
    print(f"{len(rooms)} rooms, {len(proj.sprite_order)} sprites, {len(proj.object_order)} objetos")


if __name__ == "__main__":
    main()
