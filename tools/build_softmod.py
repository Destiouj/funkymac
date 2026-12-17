#!/usr/bin/env python3
"""Converts Friday Night Funkin': Soft Mod (mattsodes1031/Softmod-Public)
into a complete FunkyMac Mods/ override pack for PowerPC Mac OS 9.

Converts:
  - All 19 Soft Mod story songs (57 Easy/Normal/Hard charts -> .CHT)
  - All 19 Inst.ogg + Voices.ogg tracks (+ freakyMenu.ogg) -> PS1 SPU-ADPCM .VAG
  - All 12 Soft Mod character Sparrow XML+PNG sheets -> PS1 .TIM / .ARC / .CHR
  - Mods/MOD.TXT overriding Story Mode week titles & Freeplay song names
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from PIL import Image


# Exact Soft Mod StoryMenuState.hx -> FunkyMac (week, song) mapping
SONGS = [
    # (funkymac_week, funkymac_song, softmod_slug, display_name)
    (1, 4, "starcrossed",     "STARCROSSED"),
    (1, 1, "fresh",           "FRESH"),
    (1, 2, "dadbattle",       "DADBATTLE"),
    (1, 3, "no-cigar",        "NO-CIGAR"),
    (2, 1, "spookeez",        "SPOOKEEZ"),
    (2, 2, "south",           "SOUTH"),
    (2, 3, "repressed",       "REPRESSED"),
    (3, 1, "playdate",        "PLAYDATE"),
    (3, 2, "stay",            "STAY"),
    (3, 3, "its-complicated", "ITS-COMPLICATED"),
    (4, 1, "high",            "HIGH"),
    (4, 2, "milf",            "MILF"),
    (4, 3, "spotlight",       "SPOTLIGHT"),
    (5, 1, "eggnog",          "EGGNOG"),
    (5, 2, "hope",            "HOPE"),
    (5, 3, "genesis",         "GENESIS"),
    (6, 1, "diplopia",        "DIPLOPIA"),
    (6, 2, "in-fighting",     "IN-FIGHTING"),
    (6, 3, "envy",            "ENVY"),
]

WEEK_NAMES = [
    "PREFACE",
    "FATHER FAIREST",
    "HAIR-RAISING HIDEOUT",
    "A CHILDHOOD FRIEND",
    "MOTHER KNOWS BEST",
    "IN THE PRESENT",
    "ALTERNATIVE NIGHTMARE",
    "ALTERNATIVE NIGHTMARE",
]


def run(cmd, cwd=None):
    res = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if res.returncode != 0:
        print(f"CMD FAILED ({res.returncode}): {' '.join(str(x) for x in cmd)}")
        print(res.stdout)
        sys.exit(1)
    return res.stdout


def build_tools(psx_dir: Path, bin_dir: Path):
    bin_dir.mkdir(parents=True, exist_ok=True)
    tools = psx_dir / "tools"
    cc = os.environ.get("CC", "gcc")
    cxx = os.environ.get("CXX", "g++")
    specs = [
        ("funkinarcpak", [cc, "-O2", "-std=c11", str(tools / "funkinarcpak/funkinarcpak.c"), "-o", str(bin_dir / "funkinarcpak")]),
        ("funkintimconv", [cc, "-O2", "-std=c11", str(tools / "funkintimconv/funkintimconv.c"), "-o", str(bin_dir / "funkintimconv"), "-lm"]),
        ("funkinchartpak", [cxx, "-O2", "-std=c++17", str(tools / "funkinchartpak/funkinchartpak.cpp"), "-o", str(bin_dir / "funkinchartpak")]),
        ("funkinchrpak", [cxx, "-O2", "-std=c++17", str(tools / "funkinchrpak/funkinchrpak.cpp"), "-o", str(bin_dir / "funkinchrpak")]),
        ("funkinvagpak", [cxx, "-O2", "-std=c++17", "-pthread", str(tools / "funkinvagpak/funkinvagpak.cpp"),
                          str(tools / "funkinvagpak/adpcm.cpp"), "-o", str(bin_dir / "funkinvagpak"), "-lm"]),
    ]
    for name, cmd in specs:
        exe = bin_dir / name
        if not exe.exists():
            print(f"[tool] compiling {name}...")
            run(cmd)


def normalize_chart(src_json: Path, dst_json: Path):
    """Sanitize Kade/SoftMod chart JSON so funkinchartpak handles every note cleanly."""
    data = json.loads(src_json.read_text(encoding="utf-8", errors="ignore"))
    song = data.get("song", data)
    if isinstance(song, str):
        song = data
    bpm = float(song.get("bpm", 120) or 120)
    speed = float(song.get("speed", 1.5) or 1.5)
    notes_in = song.get("notes") or []
    notes_out = []
    for sec in notes_in:
        if not isinstance(sec, dict):
            continue
        clean_notes = []
        for n in sec.get("sectionNotes") or []:
            if not isinstance(n, list) or len(n) < 3:
                continue
            try:
                t = float(n[0])
                lane = int(n[1])
                sus = float(n[2]) if isinstance(n[2], (int, float)) else 0.0
            except (TypeError, ValueError):
                continue
            if lane < 0 or lane > 7:
                continue
            clean_notes.append([t, lane, sus])
        nsec = {
            "lengthInSteps": int(sec.get("lengthInSteps", 16) or 16),
            "mustHitSection": bool(sec.get("mustHitSection", False)),
            "sectionNotes": clean_notes,
            "altAnim": bool(sec.get("altAnim", False)),
        }
        if sec.get("changeBPM") and sec.get("bpm"):
            nsec["changeBPM"] = True
            nsec["bpm"] = float(sec["bpm"])
        notes_out.append(nsec)
    out = {
        "song": {
            "song": str(song.get("song", src_json.stem)),
            "bpm": bpm,
            "speed": speed,
            "needsVoices": bool(song.get("needsVoices", True)),
            "notes": notes_out,
        }
    }
    dst_json.parent.mkdir(parents=True, exist_ok=True)
    dst_json.write_text(json.dumps(out), encoding="utf-8")


# ---- Sparrow XML + PNG -> PS1 TIM/ARC/CHR converter ----

def parse_sparrow(xml_path: Path):
    root = ET.parse(xml_path).getroot()
    groups = {}
    for st in root.findall("SubTexture"):
        name = st.attrib["name"]
        pref = re.sub(r"\d+$", "", name).strip()
        groups.setdefault(pref, []).append({
            "name": name,
            "x": int(st.attrib["x"]),
            "y": int(st.attrib["y"]),
            "w": int(st.attrib["width"]),
            "h": int(st.attrib["height"]),
            "fx": int(st.attrib.get("frameX", 0)),
            "fy": int(st.attrib.get("frameY", 0)),
            "fw": int(st.attrib.get("frameWidth", st.attrib["width"])),
            "fh": int(st.attrib.get("frameHeight", st.attrib["height"])),
            "rot": st.attrib.get("rotated", "false").lower() == "true",
        })
    return groups


def pick_group(groups, candidates):
    for cand in candidates:
        for k in groups:
            if k.lower() == cand.lower():
                return groups[k]
    for cand in candidates:
        for k in groups:
            if cand.lower() in k.lower():
                return groups[k]
    # Fallback: first available group
    return next(iter(groups.values()))


def crop_subtex(sheet: Image.Image, st: dict) -> Image.Image:
    im = sheet.crop((st["x"], st["y"], st["x"] + st["w"], st["y"] + st["h"]))
    if st["rot"]:
        im = im.rotate(90, expand=True)
    # Trim pure-transparent borders
    bbox = im.getbbox()
    if bbox:
        im = im.crop(bbox)
    return im


def quantize_for_psx(canvas: Image.Image, bpp: int) -> Image.Image:
    """Quantize RGBA 256x256 sheet to <= (2^bpp - 1) opaque colors + transparent."""
    max_colors = 15 if bpp == 4 else 200
    rgba = canvas.convert("RGBA")
    w, h = rgba.size
    alpha = rgba.getchannel("A")
    # Build RGB image for quantization (replace transparent pixels with magenta key so they don't pollute palette)
    rgb = Image.new("RGB", (w, h), (255, 0, 255))
    rgb.paste(rgba, mask=alpha.point(lambda a: 255 if a >= 128 else 0))
    q = rgb.quantize(colors=max_colors, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE).convert("RGB")
    qpx = q.load()
    apx = alpha.load()
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    opx = out.load()
    for y in range(h):
        for x in range(w):
            if apx[x, y] < 128:
                continue
            r, g, b = qpx[x, y]
            # PS1 BGR555 treats (0,0,0) as transparent; lift pure black to (8,8,8)
            if r < 8 and g < 8 and b < 8:
                r, g, b = 8, 8, 8
            opx[x, y] = (r, g, b, 255)
    return out


def sample_frames(seq, count):
    if not seq:
        return []
    if len(seq) <= count:
        return [seq[i % len(seq)] for i in range(count)]
    if count == 2:
        # Pick the 2 peak energetic pose frames near the start (not the idle-like settle tail)
        return [seq[0], seq[min(2, len(seq) - 1)]]
    # 4-frame idle: spread across first ~10 frames for crisp bounce
    span = min(len(seq) - 1, 10)
    return [seq[(i * span) // max(1, count - 1)] for i in range(count)]


def build_stage_bgs(soft_dir: Path, work_dir: Path, mods_dir: Path, timconv: str):
    """Composite Soft Mod's custom stage layers into 256x256 8-bit Mods/WEEK*/MODBG.TIM."""
    assets = soft_dir / "assets"
    stage_layers = {
        1: [
            assets / "week1/alleybg.png",
            assets / "week1/alleyfloor.png",
            assets / "week1/floor_shits.png",
        ],
        2: [
            assets / "week2/images/softW2-background.png",
        ],
        3: [
            assets / "week3/images/philly/bg_week_3full.png",
        ],
        4: [
            assets / "week4/images/limo/limoSunsetfull.png",
            assets / "week4/images/limo/bgLimo.png",
        ],
        5: [
            assets / "week5/images/christmas/bgWalls.png",
            assets / "week5/images/christmas/christmasTree.png",
            assets / "week5/images/christmas/fgSnow.png",
        ],
        6: [
            assets / "week6/images/stageback.png",
            assets / "week6/images/stagefront.png",
            assets / "week6/images/stagecurtains.png",
        ],
    }
    bg_work = work_dir / "stage_bgs"
    bg_work.mkdir(parents=True, exist_ok=True)
    for week, layers in stage_layers.items():
        existing = [p for p in layers if p.exists()]
        if not existing:
            continue
        base = Image.open(existing[0]).convert("RGBA")
        canvas = base.resize((256, 256), Image.Resampling.LANCZOS)
        for lp in existing[1:]:
            ov = Image.open(lp).convert("RGBA").resize((256, 256), Image.Resampling.LANCZOS)
            canvas.alpha_composite(ov)
        # Flatten onto dark backdrop & quantize to 200 opaque colors (8-bit PS1 TIM)
        flat = Image.new("RGB", (256, 256), (12, 12, 20))
        flat.paste(canvas, mask=canvas.getchannel("A"))
        q = flat.quantize(colors=200, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE).convert("RGBA")
        # Lift pure (0,0,0) to (8,8,8) so PS1 colorkey never punches holes in dark shadows
        qpx = q.load()
        for y in range(256):
            for x in range(256):
                r, g, b, _ = qpx[x, y]
                if r < 8 and g < 8 and b < 8:
                    qpx[x, y] = (8, 8, 8, 255)
        p_png = bg_work / f"week{week}_bg.png"
        p_txt = bg_work / f"week{week}_bg.png.txt"
        q.save(p_png)
        p_txt.write_text("576 256 0 482 8\n", encoding="utf-8")
        out_tim = mods_dir / f"WEEK{week}" / "MODBG.TIM"
        out_tim.parent.mkdir(parents=True, exist_ok=True)
        run([timconv, str(out_tim), str(p_png)])
        print(f"[stage] built WEEK{week}/MODBG.TIM from {[p.name for p in existing]}")


def build_character(cfg: dict, soft_chars: Path, work_dir: Path, mods_dir: Path, timconv: str, arcpak: str, chrpak: str):
    out_name = cfg["out_name"]
    xml_path = soft_chars / cfg["xml"]
    png_path = xml_path.with_suffix(".png")
    if not xml_path.exists() or not png_path.exists():
        print(f"[char] WARNING: missing {xml_path}, skipping {out_name}")
        return

    print(f"[char] converting {cfg['xml']} -> CHAR/{out_name}.CHR + .ARC...")
    cwork = work_dir / "chars" / out_name.lower()
    cwork.mkdir(parents=True, exist_ok=True)

    sheet = Image.open(png_path).convert("RGBA")
    groups = parse_sparrow(xml_path)

    idle_seq = pick_group(groups, cfg["idle"])
    # Determine consistent scale from idle frame 0 height
    idle0 = crop_subtex(sheet, idle_seq[0])
    scale = cfg["target_h"] / max(1, idle0.height)

    def prep_pose(candidates, nframes):
        seq = pick_group(groups, candidates)
        imgs = []
        for st in sample_frames(seq, nframes):
            im = crop_subtex(sheet, st)
            nw = max(4, int(round(im.width * scale)))
            nh = max(4, int(round(im.height * scale)))
            # Fit cleanly inside 126x240 half-page
            cap = min(126.0 / nw, 240.0 / nh, 1.0)
            nw = max(4, int(round(nw * cap)))
            nh = max(4, int(round(nh * cap)))
            im = im.resize((nw, nh), Image.Resampling.LANCZOS)
            if cfg.get("flip_x"):
                im = im.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
            imgs.append(im)
        return imgs

    is_player = cfg["spec"] == "CHAR_SPEC_MISSANIM"
    is_gf = cfg["spec"] == "CHAR_SPEC_GIRLFRIEND"

    # Build 2-frame sheets (each 256x256)
    pages = []  # list of (page_key, [im0, im1])
    if is_gf:
        # GF uses 4-frame idle bounce
        idle_imgs = prep_pose(cfg["idle"], 4)
        pages.append(("idle0", idle_imgs[0:2]))
        pages.append(("idle1", idle_imgs[2:4]))
    else:
        idle_imgs = prep_pose(cfg["idle"], 4)
        left_imgs = prep_pose(cfg["left"], 2)
        down_imgs = prep_pose(cfg["down"], 2)
        up_imgs = prep_pose(cfg["up"], 2)
        right_imgs = prep_pose(cfg["right"], 2)
        pages.extend([
            ("idle0", idle_imgs[0:2]),
            ("idle1", idle_imgs[2:4]),
            ("left", left_imgs),
            ("down", down_imgs),
            ("up", up_imgs),
            ("right", right_imgs),
        ])
        if is_player:
            lmiss = prep_pose(cfg.get("left_miss", cfg["left"]), 2)
            dmiss = prep_pose(cfg.get("down_miss", cfg["down"]), 2)
            umiss = prep_pose(cfg.get("up_miss", cfg["up"]), 2)
            rmiss = prep_pose(cfg.get("right_miss", cfg["right"]), 2)
            pages.extend([
                ("lmiss", lmiss),
                ("dmiss", dmiss),
                ("umiss", umiss),
                ("rmiss", rmiss),
            ])

    struct_names = []
    tex_names = []
    frames_json = []
    tim_paths = []
    vram_txt = cfg["vram"]
    bpp = int(vram_txt.split()[-1])

    for pkey, pair in pages:
        sname = f"{out_name}_{pkey}"
        struct_names.append(sname)
        tex_names.append(f"{pkey}.tim")

        canvas = Image.new("RGBA", (256, 256), (0, 0, 0, 0))
        x_cursor = 0
        for idx, im in enumerate(pair):
            px = 0 if idx == 0 else 128
            canvas.paste(im, (px, 0))
            ox = im.width // 2
            oy = im.height - 4
            frames_json.append([sname, [px, 0, im.width, im.height], [ox, oy]])

        qimg = quantize_for_psx(canvas, bpp)
        p_png = cwork / f"{pkey}.png"
        p_txt = cwork / f"{pkey}.png.txt"
        p_tim = cwork / f"{pkey}.tim"
        qimg.save(p_png)
        p_txt.write_text(vram_txt + "\n", encoding="utf-8")
        run([timconv, str(p_tim), str(p_png)])
        tim_paths.append(str(p_tim))

    # Build animation table
    if is_gf:
        anims = [
            [1, [0, 1, 2, 3, "ASCR_BACK", 1]],
            [0, ["ASCR_CHGANI", "CharAnim_Idle"]],
            [0, ["ASCR_CHGANI", "CharAnim_Idle"]],
            [0, ["ASCR_CHGANI", "CharAnim_Idle"]],
            [0, ["ASCR_CHGANI", "CharAnim_Idle"]],
            [0, ["ASCR_CHGANI", "CharAnim_Idle"]],
            [0, ["ASCR_CHGANI", "CharAnim_Idle"]],
            [0, ["ASCR_CHGANI", "CharAnim_Idle"]],
            [0, ["ASCR_CHGANI", "CharAnim_Idle"]],
        ]
    else:
        anims = [
            [2, [0, 1, 2, 3, "ASCR_BACK", 1]],        # Idle
            [2, [4, 5, "ASCR_BACK", 1]],              # Left
            [0, ["ASCR_CHGANI", "CharAnim_Idle"]],    # LeftAlt
            [2, [6, 7, "ASCR_BACK", 1]],              # Down
            [0, ["ASCR_CHGANI", "CharAnim_Idle"]],    # DownAlt
            [2, [8, 9, "ASCR_BACK", 1]],              # Up
            [0, ["ASCR_CHGANI", "CharAnim_Idle"]],    # UpAlt
            [2, [10, 11, "ASCR_BACK", 1]],            # Right
            [0, ["ASCR_CHGANI", "CharAnim_Idle"]],    # RightAlt
        ]
        if is_player:
            anims.extend([
                [1, [12, 13, "ASCR_BACK", 1]],        # LeftMiss
                [1, [14, 15, "ASCR_BACK", 1]],        # DownMiss
                [1, [16, 17, "ASCR_BACK", 1]],        # UpMiss
                [1, [18, 19, "ASCR_BACK", 1]],        # RightMiss
                [2, [0, 1, 2, "ASCR_BACK", 1]],       # Peace
                [2, [0, 1, 2, 3, "ASCR_REPEAT"]],     # Sweat
                [5, [12, 13, "ASCR_CHGANI", "PlayerAnim_Dead1"]],
                [5, [13, "ASCR_REPEAT"]],
                [3, [14, 15, "ASCR_CHGANI", "PlayerAnim_Dead3"]],
                [3, [15, "ASCR_REPEAT"]],
                [3, [16, 17, 15, "ASCR_CHGANI", "PlayerAnim_Dead3"]],
                [3, [18, 19, 15, "ASCR_CHGANI", "PlayerAnim_Dead3"]],
                [10, [15, 15, "ASCR_BACK", 1]],
                [3, [18, 19, 15, "ASCR_REPEAT"]],
            ])

    char_dir = mods_dir / "CHAR"
    char_dir.mkdir(parents=True, exist_ok=True)
    arc_out = char_dir / f"{out_name}.ARC"
    chr_out = char_dir / f"{out_name}.CHR"

    run([arcpak, str(arc_out)] + tim_paths)

    chr_obj = {
        "spec": cfg["spec"],
        "health_i": cfg["health_i"],
        "health_bar": cfg["health_bar"],
        "focus": cfg["focus"],
        "scale": [1, 1],
        "struct": struct_names,
        "frames": frames_json,
        "animation": anims,
        "archive": f"\\CHAR\\{out_name}.ARC;1",
        "textures": tex_names,
    }
    chr_json = cwork / f"{out_name}.json"
    chr_json.write_text(json.dumps(chr_obj, indent=2), encoding="utf-8")
    run([chrpak, str(chr_out), str(chr_json)])

    # Optional aliases (e.g. BFWEEB = BF, SENPAIM/SPIRIT = SENPAI)
    for alias in cfg.get("aliases", []):
        shutil.copy2(chr_out, char_dir / f"{alias}.CHR")


CHARACTER_SPECS = [
    {
        "out_name": "BF",
        "aliases": ["BFWEEB"],
        "xml": "softie.xml",
        "spec": "CHAR_SPEC_MISSANIM",
        "health_i": 0,
        "health_bar": "0xFF66B3FF",
        "focus": [[-50, 1], [-85, 1], [1, 1]],
        "target_h": 110,
        "vram": "640 0 0 480 4",
        "idle": ["BF idle dance"],
        "left": ["BF NOTE LEFT"],
        "down": ["BF NOTE DOWN"],
        "up": ["BF NOTE UP"],
        "right": ["BF NOTE RIGHT"],
        "left_miss": ["BF NOTE LEFT MISS"],
        "down_miss": ["BF NOTE DOWN MISS"],
        "up_miss": ["BF NOTE UP MISS"],
        "right_miss": ["BF NOTE RIGHT MISS"],
    },
    {
        "out_name": "BFX",
        "xml": "softie_crimmus.xml",
        "spec": "CHAR_SPEC_MISSANIM",
        "health_i": 0,
        "health_bar": "0xFF66B3FF",
        "focus": [[-50, 1], [-85, 1], [1, 1]],
        "target_h": 110,
        "vram": "640 0 0 480 4",
        "idle": ["BF idle dance"],
        "left": ["BF NOTE LEFT"],
        "down": ["BF NOTE DOWN"],
        "up": ["BF NOTE UP"],
        "right": ["BF NOTE RIGHT"],
        "left_miss": ["BF NOTE LEFT MISS"],
        "down_miss": ["BF NOTE DOWN MISS"],
        "up_miss": ["BF NOTE UP MISS"],
        "right_miss": ["BF NOTE RIGHT MISS"],
    },
    {
        "out_name": "GF",
        "aliases": ["GFWEEB"],
        "xml": "Soft_GF_Assets.xml",
        "spec": "CHAR_SPEC_GIRLFRIEND",
        "health_i": 0,
        "health_bar": "0xFFA5004D",
        "focus": [[0, 1], [-70, 1], [1, 1]],
        "target_h": 132,
        "vram": "512 0 16 480 4",
        "idle": ["Pico Idle Dance"],
    },
    {
        "out_name": "GFX",
        "xml": "gfChristmas.xml",
        "spec": "CHAR_SPEC_GIRLFRIEND",
        "health_i": 0,
        "health_bar": "0xFFA5004D",
        "focus": [[0, 1], [-70, 1], [1, 1]],
        "target_h": 132,
        "vram": "512 0 16 480 4",
        "idle": ["GF Dancing Beat"],
    },
    {
        "out_name": "DAD",
        "xml": "DADDY_DEAREST.xml",
        "spec": 0,
        "health_i": 1,
        "health_bar": "0xFFAD63D6",
        "focus": [[65, 1], [-115, 1], [1, 1]],
        "target_h": 185,
        "vram": "768 0 0 481 8",
        "idle": ["Dad idle dance"],
        "left": ["Dad Sing Note LEFT"],
        "down": ["Dad Sing Note DOWN"],
        "up": ["Dad Sing Note UP"],
        "right": ["Dad Sing Note RIGHT"],
    },
    {
        "out_name": "SPOOK",
        "xml": "spooky_kids_assets.xml",
        "spec": 0,
        "health_i": 2,
        "health_bar": "0xFFD57E00",
        "focus": [[65, 1], [-80, 1], [1, 1]],
        "target_h": 145,
        "vram": "768 0 0 481 8",
        "idle": ["spooky dance idle"],
        "left": ["note sing left"],
        "down": ["spooky DOWN note"],
        "up": ["spooky UP NOTE"],
        "right": ["spooky sing right"],
    },
    {
        "out_name": "MONSTER",
        "xml": "Monster_Assets.xml",
        "spec": 0,
        "health_i": 2,
        "health_bar": "0xFFF3FF6E",
        "focus": [[65, 1], [-110, 1], [1, 1]],
        "target_h": 175,
        "vram": "768 0 0 481 8",
        "idle": ["monster idle"],
        "left": ["Monster left note"],
        "down": ["monster down"],
        "up": ["monster up note"],
        "right": ["Monster Right note"],
    },
    {
        "out_name": "PICO",
        "xml": "softpico.xml",
        "spec": 0,
        "health_i": 3,
        "health_bar": "0xFFE65C8A",
        "focus": [[65, 1], [-90, 1], [1, 1]],
        "target_h": 150,
        "vram": "768 0 0 481 8",
        "idle": ["GF Dancing Beat"],
        "left": ["GF left note"],
        "down": ["GF Down Note"],
        "up": ["Gf Up Note"],
        "right": ["GF Right Note"],
    },
    {
        "out_name": "MOM",
        "xml": "hot_mom_phase_1.xml",
        "spec": 0,
        "health_i": 4,
        "health_bar": "0xFFD8558E",
        "focus": [[65, 1], [-115, 1], [1, 1]],
        "target_h": 185,
        "vram": "768 0 0 481 8",
        "idle": ["Mom Idle"],
        "left": ["Mom Left Pose"],
        "down": ["MOM DOWN POSE"],
        "up": ["Mom Up Pose"],
        "right": ["Mom Pose Left"],
    },
    {
        "out_name": "XMASP",
        "xml": "mom_dad_christmas_assets.xml",
        "spec": 0,
        "health_i": 5,
        "health_bar": "0xFFC45EAE",
        "focus": [[65, 1], [-115, 1], [1, 1]],
        "target_h": 180,
        "vram": "768 0 0 481 8",
        "idle": ["Parent Christmas Idle"],
        "left": ["Parent Left Note Dad"],
        "down": ["Parent Down Note Dad"],
        "up": ["Parent Up Note Dad"],
        "right": ["Parent Right Note Dad"],
    },
    {
        "out_name": "MONSTERX",
        "xml": "monsterChristmas.xml",
        "spec": 0,
        "health_i": 5,
        "health_bar": "0xFFF3FF6E",
        "focus": [[65, 1], [-110, 1], [1, 1]],
        "target_h": 175,
        "vram": "768 0 0 481 8",
        "idle": ["monster idle"],
        "left": ["Monster left note"],
        "down": ["monster down"],
        "up": ["monster up note"],
        "right": ["Monster Right note"],
    },
    {
        "out_name": "SENPAI",
        "aliases": ["SENPAIM", "SPIRIT"],
        "xml": "ogbf.xml",
        "flip_x": True,
        "spec": 0,
        "health_i": 6,
        "health_bar": "0xFF31B0D1",
        "focus": [[55, 1], [-75, 1], [1, 1]],
        "target_h": 120,
        "vram": "768 0 0 481 8",
        "idle": ["BF idle dance"],
        "left": ["BF NOTE LEFT"],
        "down": ["BF NOTE DOWN"],
        "up": ["BF NOTE UP"],
        "right": ["BF NOTE RIGHT"],
    },
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--softmod-dir", required=True, help="Path to mattsodes1031/Softmod-Public checkout")
    ap.add_argument("--psx-dir", required=True, help="Path to PSn00bFunkin checkout (for asset tools)")
    ap.add_argument("--mods-dir", required=True, help="Output Mods/ directory")
    ap.add_argument("--work-dir", required=True, help="Scratch build directory")
    args = ap.parse_args()

    soft_dir = Path(args.softmod_dir).resolve()
    psx_dir = Path(args.psx_dir).resolve()
    mods_dir = Path(args.mods_dir).resolve()
    work_dir = Path(args.work_dir).resolve()
    bin_dir = work_dir / "bin"

    if mods_dir.exists():
        shutil.rmtree(mods_dir)
    mods_dir.mkdir(parents=True, exist_ok=True)
    work_dir.mkdir(parents=True, exist_ok=True)

    build_tools(psx_dir, bin_dir)
    timconv = str(bin_dir / "funkintimconv")
    chartpak = str(bin_dir / "funkinchartpak")
    chrpak = str(bin_dir / "funkinchrpak")
    vagpak = str(bin_dir / "funkinvagpak")
    arcpak = str(bin_dir / "funkinarcpak")

    # 1. Convert all 57 charts (19 songs x Easy/Normal/Hard)
    chart_jobs = []
    for week, song_num, slug, _ in SONGS:
        sdir = soft_dir / "assets/preload/data" / slug
        if not sdir.exists():
            # tutorial folder fallback for starcrossed
            sdir = soft_dir / "assets/preload/data/tutorial"
        out_wdir = mods_dir / f"WEEK{week}"
        out_wdir.mkdir(parents=True, exist_ok=True)
        for suffix, code in [("-easy", "E"), ("", "N"), ("-hard", "H")]:
            cand = sdir / f"{slug}{suffix}.json"
            if not cand.exists():
                cand = sdir / f"{slug}.json"
            norm = work_dir / "charts" / f"{week}.{song_num}{code}.json"
            normalize_chart(cand, norm)
            out_cht = out_wdir / f"{week}.{song_num}{code}.CHT"
            chart_jobs.append(([chartpak, str(out_cht), str(norm)], None))

    # 2. Convert all 19 songs + menu music -> interleaved PS1 .VAG
    music_dir = mods_dir / "MUSIC"
    music_dir.mkdir(parents=True, exist_ok=True)
    vag_jobs = []
    for week, song_num, slug, _ in SONGS:
        sdir = soft_dir / "assets/songs" / slug
        inst = sdir / "Inst.ogg"
        voices = sdir / "Voices.ogg"
        manifest = work_dir / "music" / f"{week}_{song_num}.txt"
        manifest.parent.mkdir(parents=True, exist_ok=True)
        inst_rel = os.path.relpath(inst, manifest.parent)
        lines = [f'"{inst_rel}" 1.0 0.0', f'"{inst_rel}" 0.0 1.0']
        if voices.exists():
            voices_rel = os.path.relpath(voices, manifest.parent)
            lines.append(f'"{voices_rel}" 0.5 0.5')
        manifest.write_text("\n".join(lines) + "\n", encoding="utf-8")
        out_vag = music_dir / f"{week}_{song_num}.VAG"
        vag_jobs.append(([vagpak, str(out_vag), str(manifest)], None))

    freaky = soft_dir / "assets/preload/music/freakyMenu.ogg"
    if freaky.exists():
        fman = work_dir / "music" / "freaky.txt"
        fman.parent.mkdir(parents=True, exist_ok=True)
        frel = os.path.relpath(freaky, fman.parent)
        fman.write_text(f'"{frel}" 1.0 0.0\n"{frel}" 0.0 1.0\n', encoding="utf-8")
        vag_jobs.append(([vagpak, str(music_dir / "FREAKY.VAG"), str(fman)], None))

    print(f"[softmod] converting {len(chart_jobs)} charts and {len(vag_jobs)} audio tracks...")
    with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        futs = [ex.submit(run, cmd, cwd) for cmd, cwd in (chart_jobs + vag_jobs)]
        for f in futs:
            f.result()

    # 3. Convert all 12 Soft Mod character spritesheets
    soft_chars = soft_dir / "assets/shared/images/characters"
    for cfg in CHARACTER_SPECS:
        build_character(cfg, soft_chars, work_dir, mods_dir, timconv, arcpak, chrpak)

    # 4. Build custom Soft Mod stage backgrounds (Mods/WEEK1..WEEK6/MODBG.TIM)
    build_stage_bgs(soft_dir, work_dir, mods_dir, timconv)

    # 5. Write Mods/MOD.TXT so Story Mode & Freeplay display Soft Mod names
    mod_lines = ["# FunkyMac Mod Manifest — Friday Night Funkin': Soft Mod"]
    for idx, wname in enumerate(WEEK_NAMES):
        mod_lines.append(f"week{idx}={wname}")
    for idx, (_, _, _, sname) in enumerate(SONGS):
        mod_lines.append(f"song{idx}={sname}")
    (mods_dir / "MOD.TXT").write_text("\n".join(mod_lines) + "\n", encoding="utf-8")

    total_mb = sum(p.stat().st_size for p in mods_dir.rglob("*") if p.is_file()) / (1024 * 1024)
    nfiles = sum(1 for p in mods_dir.rglob("*") if p.is_file())
    print(f"[done] Built Soft Mod pack: {nfiles} files ({total_mb:.1f} MB) in {mods_dir}")


if __name__ == "__main__":
    main()
