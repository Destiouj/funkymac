#!/usr/bin/env python3
"""Builds the complete FunkyMac base Data/ asset pack from PSn00bFunkin sources.

Compiles the 5 zero-dependency PSn00bFunkin asset tools (funkinarcpak, funkinchartpak,
funkintimconv, funkinchrpak, funkinvagpak), converts all PNG/JSON/OGG assets, and
lays out the exact Data/ directory tree from funkin.xml (plus an empty Mods/ folder).
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path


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
        print(f"[tool] compiling {name}...")
        run(cmd)


def parse_archives(cmake_path: Path):
    txt = cmake_path.read_text(encoding="utf-8", errors="ignore")
    archives = []
    for m in re.finditer(r"funkin_add_archive\s*\(([^)]+)\)", txt, re.S):
        tokens = [t.strip() for t in m.group(1).split() if t.strip() and not t.strip().startswith("#")]
        if len(tokens) >= 2:
            archives.append((tokens[0], tokens[1:]))
    return archives


MOM_JSON = """{
    "spec": 4,
    "health_i": 4,
    "health_bar": "0xFFD8558E",
    "focus": [[65, 1], [-115, 1], [1, 1]],
    "scale": [1, 1],

    "struct": [
        "Mom_ArcMain_Idle0",
        "Mom_ArcMain_Idle1",
        "Mom_ArcMain_Left",
        "Mom_ArcMain_Down",
        "Mom_ArcMain_Up",
        "Mom_ArcMain_Right"
    ],

    "frames": [
        ["Mom_ArcMain_Idle0", [  0, 0,  83, 177], [41, 173]],
        ["Mom_ArcMain_Idle0", [128, 0,  82, 179], [41, 175]],
        ["Mom_ArcMain_Idle1", [  0, 0,  82, 180], [41, 176]],
        ["Mom_ArcMain_Idle1", [128, 0,  82, 180], [41, 176]],

        ["Mom_ArcMain_Left",  [  0, 0, 127, 166], [63, 162]],
        ["Mom_ArcMain_Left",  [128, 0, 124, 167], [61, 163]],

        ["Mom_ArcMain_Down",  [  0, 0,  97, 113], [48, 109]],
        ["Mom_ArcMain_Down",  [133, 0,  91, 116], [45, 112]],

        ["Mom_ArcMain_Up",    [  0, 0,  71, 200], [35, 196]],
        ["Mom_ArcMain_Up",    [128, 0,  71, 198], [35, 194]],

        ["Mom_ArcMain_Right", [  0, 0, 122, 163], [42, 159]],
        ["Mom_ArcMain_Right", [128, 0, 117, 164], [42, 160]]
    ],

    "animation": [
        [2, [ 1,  2,  3,  0, "ASCR_BACK", 1]],
        [2, [ 4,  5, "ASCR_BACK", 1]],
        [0, ["ASCR_CHGANI", "CharAnim_Idle"]],
        [2, [ 6,  7, "ASCR_BACK", 1]],
        [0, ["ASCR_CHGANI", "CharAnim_Idle"]],
        [2, [ 8,  9, "ASCR_BACK", 1]],
        [0, ["ASCR_CHGANI", "CharAnim_Idle"]],
        [2, [10, 11, "ASCR_BACK", 1]],
        [0, ["ASCR_CHGANI", "CharAnim_Idle"]]
    ],

    "archive": "\\\\CHAR\\\\MOM.ARC;1",

    "textures": [
        "idle0.tim",
        "idle1.tim",
        "left.tim",
        "down.tim",
        "up.tim",
        "right.tim"
    ]
}
"""


def build_hfs_image(out_dir: Path, img_path: Path, vol_name: str = "FunkyMac Data"):
    total_bytes = sum(p.stat().st_size for p in out_dir.rglob("*") if p.is_file())
    # HFS overhead + comfortable headroom, rounded up to whole MB
    size_mb = max(8, int((total_bytes * 1.15) // (1024 * 1024)) + 6)
    img_path.parent.mkdir(parents=True, exist_ok=True)
    if img_path.exists():
        img_path.unlink()
    print(f"[hfs] creating {size_mb} MB native Mac OS 9 HFS image: {img_path}")
    run(["dd", "if=/dev/zero", f"of={img_path}", "bs=1M", f"count={size_mb}"])
    run(["hformat", "-l", vol_name, str(img_path)])
    run(["hmount", str(img_path)])
    try:
        # Create directories first (sorted by depth)
        dirs = sorted((p for p in out_dir.rglob("*") if p.is_dir()), key=lambda p: len(p.parts))
        for d in dirs:
            hfs_dir = ":" + ":".join(d.relative_to(out_dir).parts)
            run(["hmkdir", hfs_dir])
        # Copy files (-t for .txt so Mac CR line endings + TEXT type, -r for binary data fork)
        files = sorted(p for p in out_dir.rglob("*") if p.is_file())
        for f in files:
            hfs_dst = ":" + ":".join(f.relative_to(out_dir).parts)
            mode = "-t" if f.suffix.lower() == ".txt" else "-r"
            run(["hcopy", mode, str(f), hfs_dst])
    finally:
        run(["humount"])
    print(f"[hfs] done ({img_path.stat().st_size / (1024 * 1024):.1f} MB)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--psx-dir", required=True, help="Path to PSn00bFunkin checkout")
    ap.add_argument("--out-dir", required=True, help="Output staging directory (will create Data/ and Mods/)")
    ap.add_argument("--work-dir", required=True, help="Scratch build directory for tools and intermediate files")
    ap.add_argument("--hfs-img", default="", help="Optional output path for native Mac OS 9 HFS .img disk image")
    args = ap.parse_args()

    psx_dir = Path(args.psx_dir).resolve()
    out_dir = Path(args.out_dir).resolve()
    work_dir = Path(args.work_dir).resolve()
    bin_dir = work_dir / "bin"
    build_dir = work_dir / "assets"
    build_dir.mkdir(parents=True, exist_ok=True)

    build_tools(psx_dir, bin_dir)

    timconv = str(bin_dir / "funkintimconv")
    chartpak = str(bin_dir / "funkinchartpak")
    chrpak = str(bin_dir / "funkinchrpak")
    vagpak = str(bin_dir / "funkinvagpak")
    arcpak = str(bin_dir / "funkinarcpak")

    jobs = []

    # 1. PNG -> TIM
    for png in sorted((psx_dir / "iso").rglob("*.png")):
        rel = png.relative_to(psx_dir)
        out = (build_dir / rel).with_suffix(".tim")
        out.parent.mkdir(parents=True, exist_ok=True)
        jobs.append(([timconv, str(out), str(png)], None))

    # 2. Chart JSON -> CHT
    for js in sorted((psx_dir / "iso/chart").rglob("*.json")):
        rel = js.relative_to(psx_dir)
        out = (build_dir / rel).with_suffix(".cht")
        out.parent.mkdir(parents=True, exist_ok=True)
        jobs.append(([chartpak, str(out), str(js)], None))

    # 3. Character JSON -> CHR
    for js in sorted((psx_dir / "iso/characters").rglob("*.json")):
        rel = js.relative_to(psx_dir)
        out = (build_dir / rel).with_suffix(".chr")
        out.parent.mkdir(parents=True, exist_ok=True)
        jobs.append(([chrpak, str(out), str(js)], None))

    # Upstream PSn00bFunkin ships mom/*.png + mom.arc but omitted mom.json — synthesize it
    mom_json_src = psx_dir / "iso/characters/mom/mom.json"
    if not mom_json_src.exists():
        mom_json_gen = work_dir / "mom.json"
        mom_json_gen.write_text(MOM_JSON, encoding="utf-8")
        mom_out = build_dir / "iso/characters/mom/mom.chr"
        mom_out.parent.mkdir(parents=True, exist_ok=True)
        jobs.append(([chrpak, str(mom_out), str(mom_json_gen)], None))

    # 4. Music TXT -> VAG (interleaved SPU-ADPCM)
    for txt in sorted((psx_dir / "iso/music").rglob("*.txt")):
        rel = txt.relative_to(psx_dir)
        out = (build_dir / rel).with_suffix(".vag")
        out.parent.mkdir(parents=True, exist_ok=True)
        jobs.append(([vagpak, str(out), str(txt)], None))

    print(f"[assets] converting {len(jobs)} files (TIM/CHT/CHR/VAG)...")
    with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        futs = [ex.submit(run, cmd, cwd) for cmd, cwd in jobs]
        for f in futs:
            f.result()

    # 5. Pack ARC archives
    archives = parse_archives(psx_dir / "CMakeLists.txt")
    print(f"[assets] packing {len(archives)} .arc archives...")
    for arc_rel, inputs in archives:
        out_arc = build_dir / arc_rel
        out_arc.parent.mkdir(parents=True, exist_ok=True)
        in_paths = [str(build_dir / inp) for inp in inputs]
        run([arcpak, str(out_arc)] + in_paths)

    # 6. Lay out Data/ directory tree from funkin.xml
    data_dir = out_dir / "Data"
    mods_dir = out_dir / "Mods"
    if data_dir.exists():
        shutil.rmtree(data_dir)
    data_dir.mkdir(parents=True, exist_ok=True)
    mods_dir.mkdir(parents=True, exist_ok=True)

    tree = ET.parse(psx_dir / "funkin.xml")
    root = tree.getroot()
    dtree = root.find(".//directory_tree")
    copied = 0

    def walk_dir(elem, rel_dir: Path):
        nonlocal copied
        for child in elem:
            if child.tag == "dir":
                dname = child.attrib["name"]
                if dname.lower() == "str":
                    continue  # skip PS1 MDEC FMV cutscenes
                walk_dir(child, rel_dir / dname.upper())
            elif child.tag == "file":
                fname = child.attrib["name"]
                src_attr = child.attrib["source"]
                if fname.lower() in ("system.cnf", "scus_000.00"):
                    continue
                if src_attr.startswith("${PROJECT_SOURCE_DIR}/"):
                    src_path = psx_dir / src_attr[len("${PROJECT_SOURCE_DIR}/"):]
                else:
                    src_path = build_dir / src_attr
                if not src_path.exists():
                    print(f"WARNING: missing expected asset {src_path}")
                    continue
                dst_path = data_dir / rel_dir / fname.upper()
                dst_path.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(src_path, dst_path)
                copied += 1

    walk_dir(dtree, Path(""))

    # Also include mom.chr if built (some forks reference it)
    mom_chr = build_dir / "iso/characters/mom/mom.chr"
    if mom_chr.exists() and not (data_dir / "CHAR/MOM.CHR").exists():
        shutil.copy2(mom_chr, data_dir / "CHAR/MOM.CHR")
        copied += 1

    (mods_dir / "PUT_MOD_OVERRIDES_HERE.txt").write_text(
        "Drop any FunkyMac mod files here using the same folder names as Data/\n"
        "(e.g. Mods/CHAR/BF.CHR, Mods/WEEK1/1.1H.CHT, Mods/MUSIC/1_1.VAG).\n"
        "FunkyMac always checks Mods/ before Data/!\n",
        encoding="utf-8",
    )

    (out_dir / "README-Install.txt").write_text(
        "FunkyMac - Mac OS 9 Install\n"
        "===========================\n"
        "1. Decode FunkyMac-*.app.bin (StuffIt Expander) to get the FunkyMac application.\n"
        "2. Place the Data/ and Mods/ folders from this zip in the SAME folder as FunkyMac.\n"
        "3. Double-click FunkyMac to play!\n\n"
        "Controls:\n"
        "  Arrow Keys / WASD / A-F-J-K : Notes & Menu\n"
        "  Return / Space / Z          : Confirm\n"
        "  Delete / X                  : Back\n"
        "  Escape / P                  : Pause\n"
        "  Cmd+F                       : Toggle Fullscreen\n"
        "  Cmd+Q                       : Quit\n",
        encoding="utf-8",
    )

    total_mb = sum(p.stat().st_size for p in data_dir.rglob("*") if p.is_file()) / (1024 * 1024)
    print(f"[done] Packaged {copied} files into {data_dir} ({total_mb:.1f} MB)")

    if args.hfs_img:
        build_hfs_image(out_dir, Path(args.hfs_img).resolve())


if __name__ == "__main__":
    main()
