#!/usr/bin/env python3
"""Packages FunkyMac's base Data/ + Mods/ into a native Mac OS 9 self-extracting installer.

Takes Retro68's compiled FunkyMacInstaller.bin (MacBinary II):
  1. Patches 'cfrg' resource ID 0 memberLength = original PEF data fork length so
     Mac OS 9 CFM maps only the ~40 KB executable and ignores our appended archive.
  2. Streams Data/, Mods/, and README-Install.txt through zlib (level 6) in FMPK
     format and appends the compressed stream + 16-byte FMTR trailer to the data fork.
  3. Writes FunkyMac-Data-Installer.app.bin (MacBinary II) and streams
     FunkyMac-Data-Installer.hqx (BinHex 4.0, preserving both data & resource forks).
"""
import argparse
import binascii
import shutil
import struct
import time
import zlib
from pathlib import Path

_HQX_TABLE = b'!"#$%&\'()*+,-012345689@ABCDEFGHIJKLMNPQRSTUVXYZ[`abcdefhijklmpqr'


def crc16(data: bytes, init: int = 0) -> int:
    return binascii.crc_hqx(data, init)


def read_macbinary(path: Path):
    raw = path.read_bytes()
    if len(raw) < 128 or raw[0] != 0 or raw[74] != 0 or not (1 <= raw[1] <= 63):
        raise RuntimeError(f"{path}: not a valid MacBinary file")
    if crc16(raw[:124]) != struct.unpack(">H", raw[124:126])[0]:
        raise RuntimeError(f"{path}: MacBinary header CRC mismatch")
    name = raw[2 : 2 + raw[1]]
    ftype = raw[65:69]
    creator = raw[69:73]
    flags = (raw[73] << 8) | raw[101]
    dlen, rlen, created, modified = struct.unpack(">IIII", raw[83:99])
    dpad = ((dlen + 127) // 128) * 128
    data = raw[128 : 128 + dlen]
    rsrc = raw[128 + dpad : 128 + dpad + rlen]
    return {
        "name": name,
        "type": ftype,
        "creator": creator,
        "flags": flags,
        "data": data,
        "rsrc": rsrc,
        "created": created,
        "modified": modified,
    }


def patch_cfrg_length(rsrc: bytes, pef_len: int) -> bytes:
    """Set 'cfrg' ID 0 member 0 length = pef_len in a Macintosh resource fork."""
    buf = bytearray(rsrc)
    if len(buf) < 16:
        raise RuntimeError("Resource fork too short")
    data_off, map_off, data_len, map_len = struct.unpack_from(">IIII", buf, 0)
    if map_off + 28 > len(buf):
        raise RuntimeError("Resource map out of bounds")
    type_list_off = struct.unpack_from(">H", buf, map_off + 24)[0]
    tlist = map_off + type_list_off
    num_types = (struct.unpack_from(">H", buf, tlist)[0] + 1) & 0xFFFF

    for ti in range(num_types):
        te = tlist + 2 + ti * 8
        rtype = bytes(buf[te : te + 4])
        if rtype != b"cfrg":
            continue
        count = (struct.unpack_from(">H", buf, te + 4)[0] + 1) & 0xFFFF
        ref_off = struct.unpack_from(">H", buf, te + 6)[0]
        rlist = tlist + ref_off
        for ri in range(count):
            re_off = rlist + ri * 12
            res_id = struct.unpack_from(">h", buf, re_off)[0]
            if res_id != 0:
                continue
            rdata_rel = (buf[re_off + 5] << 16) | (buf[re_off + 6] << 8) | buf[re_off + 7]
            entry = data_off + rdata_rel
            res_len = struct.unpack_from(">I", buf, entry)[0]
            cfrg = entry + 4
            if res_len < 64:
                raise RuntimeError(f"cfrg ID 0 too short ({res_len} bytes)")
            version = struct.unpack_from(">I", buf, cfrg + 8)[0]
            member_count = struct.unpack_from(">I", buf, cfrg + 28)[0]
            arch = bytes(buf[cfrg + 32 : cfrg + 36])
            where = buf[cfrg + 55]
            off = struct.unpack_from(">I", buf, cfrg + 56)[0]
            old_len = struct.unpack_from(">I", buf, cfrg + 60)[0]
            if version != 1 or member_count < 1 or arch != b"pwpc" or where != 1 or off != 0:
                raise RuntimeError(
                    f"Unexpected cfrg layout: ver={version} cnt={member_count} arch={arch!r} where={where} off={off}"
                )
            struct.pack_into(">I", buf, cfrg + 60, pef_len)
            print(f"[cfrg] patched member 0 length: {old_len} -> {pef_len} bytes")
            return bytes(buf)
    raise RuntimeError("Could not find 'cfrg' ID 0 in resource fork")


def build_fmpk_zlib(src_dir: Path, out_zlib_path: Path):
    """Stream all files under src_dir into a zlib-compressed FMPK archive."""
    files = sorted(p for p in src_dir.rglob("*") if p.is_file())
    entries = []
    total_uncomp = 0
    for f in files:
        rel_parts = f.relative_to(src_dir).parts
        hfs_rel = ":".join(rel_parts).encode("mac_roman", errors="replace")
        is_text = f.suffix.lower() == ".txt"
        raw = f.read_bytes()
        if is_text:
            raw = raw.replace(b"\r\n", b"\n").replace(b"\n", b"\r")
        entries.append((is_text, hfs_rel, raw))
        total_uncomp += len(raw)

    comp = zlib.compressobj(level=6, method=zlib.DEFLATED, wbits=15)
    comp_bytes = 0
    with open(out_zlib_path, "wb") as fout:
        def feed(chunk: bytes):
            nonlocal comp_bytes
            c = comp.compress(chunk)
            if c:
                fout.write(c)
                comp_bytes += len(c)

        feed(struct.pack(">4sII", b"FMPK", len(entries), total_uncomp))
        for is_text, hfs_rel, raw in entries:
            flags = 1 if is_text else 0
            feed(struct.pack(">BHI", flags, len(hfs_rel), len(raw)))
            feed(hfs_rel)
            # Feed file bytes in 256 KB slices
            for pos in range(0, len(raw), 256 * 1024):
                feed(raw[pos : pos + 256 * 1024])
        tail = comp.flush()
        if tail:
            fout.write(tail)
            comp_bytes += len(tail)

    print(
        f"[fmpk] compressed {len(entries)} files: "
        f"{total_uncomp / (1024 * 1024):.1f} MB -> {comp_bytes / (1024 * 1024):.1f} MB"
    )
    return len(entries), total_uncomp, comp_bytes


def write_macbinary_streaming(out_path: Path, mac_name: bytes, ftype: bytes, creator: bytes, flags: int,
                              data_path: Path, rsrc: bytes):
    dlen = data_path.stat().st_size
    rlen = len(rsrc)
    now_mac = int(time.time()) + 2082844800

    hdr = bytearray(128)
    hdr[0] = 0
    hdr[1] = len(mac_name)
    hdr[2 : 2 + len(mac_name)] = mac_name
    hdr[65:69] = ftype[:4]
    hdr[69:73] = creator[:4]
    hdr[73] = (flags >> 8) & 0xFF
    hdr[101] = flags & 0xFF
    struct.pack_into(">IIII", hdr, 83, dlen, rlen, now_mac, now_mac)
    hdr[122] = 129
    hdr[123] = 129
    struct.pack_into(">H", hdr, 124, crc16(bytes(hdr[:124])))

    out_path.parent.mkdir(parents=True, exist_ok=True)
    with open(out_path, "wb") as fout, open(data_path, "rb") as fin:
        fout.write(hdr)
        shutil.copyfileobj(fin, fout, 1024 * 1024)
        if dlen & 127:
            fout.write(b"\x00" * (128 - (dlen & 127)))
        fout.write(rsrc)
        if rlen & 127:
            fout.write(b"\x00" * (128 - (rlen & 127)))
    print(f"[macbin] wrote {out_path} ({out_path.stat().st_size / (1024 * 1024):.1f} MB)")


def _rle90_chunk(data: bytes) -> bytes:
    """BinHex 4.0 RLE90 chunk encoder (escapes 0x90, compresses zero runs >= 4)."""
    # Fast path when no 0x90 and no 4-zero run exists
    if b"\x90" not in data and b"\x00\x00\x00\x00" not in data:
        return data
    out = bytearray()
    n = len(data)
    i = 0
    while i < n:
        b = data[i]
        if b == 0x90:
            out.append(0x90)
            out.append(0x00)
            i += 1
        elif b == 0 and i + 3 < n and data[i + 1] == 0 and data[i + 2] == 0 and data[i + 3] == 0:
            j = i + 4
            lim = min(n, i + 255)
            while j < lim and data[j] == 0:
                j += 1
            out.append(0x00)
            out.append(0x90)
            out.append(j - i)
            i = j
        else:
            out.append(b)
            i += 1
    return bytes(out)


def write_binhex_streaming(out_path: Path, mac_name: bytes, ftype: bytes, creator: bytes, flags: int,
                           data_path: Path, rsrc: bytes):
    """Streaming BinHex 4.0 encoder supporting both data fork and resource fork."""
    dlen = data_path.stat().st_size
    rlen = len(rsrc)

    hdr = bytearray()
    hdr.append(len(mac_name))
    hdr.extend(mac_name)
    hdr.append(0)
    hdr.extend(ftype[:4])
    hdr.extend(creator[:4])
    hdr.extend(struct.pack(">HII", flags, dlen, rlen))
    hcrc = crc16(bytes(hdr))
    hdr.extend(struct.pack(">H", hcrc))

    dcrc = 0
    with open(data_path, "rb") as fin:
        while True:
            buf = fin.read(1024 * 1024)
            if not buf:
                break
            dcrc = crc16(buf, dcrc)
    rcrc = crc16(rsrc, 0)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    with open(out_path, "wb") as fout, open(data_path, "rb") as fin:
        fout.write(b"(This file must be converted with BinHex 4.0)\r\n\r\n:")
        col = 1
        rem_bytes = b""
        tbl = _HQX_TABLE

        def emit(chunk: bytes):
            nonlocal col, rem_bytes
            rle = rem_bytes + _rle90_chunk(chunk)
            n3 = (len(rle) // 3) * 3
            rem_bytes = rle[n3:]
            if n3 == 0:
                return
            chars = bytearray((n3 // 3) * 4)
            o = 0
            for k in range(0, n3, 3):
                v = (rle[k] << 16) | (rle[k + 1] << 8) | rle[k + 2]
                chars[o] = tbl[(v >> 18) & 63]
                chars[o + 1] = tbl[(v >> 12) & 63]
                chars[o + 2] = tbl[(v >> 6) & 63]
                chars[o + 3] = tbl[v & 63]
                o += 4
            pos = 0
            clen = len(chars)
            while pos < clen:
                take = min(64 - col, clen - pos)
                fout.write(chars[pos : pos + take])
                pos += take
                col += take
                if col == 64:
                    fout.write(b"\r\n")
                    col = 0

        emit(bytes(hdr))
        while True:
            buf = fin.read(256 * 1024)
            if not buf:
                break
            emit(buf)
        emit(struct.pack(">H", dcrc))
        if rsrc:
            emit(rsrc)
        emit(struct.pack(">H", rcrc))

        if rem_bytes:
            if len(rem_bytes) == 1:
                v = rem_bytes[0] << 16
                fin_chars = bytes([tbl[(v >> 18) & 63], tbl[(v >> 12) & 63]])
            else:
                v = (rem_bytes[0] << 16) | (rem_bytes[1] << 8)
                fin_chars = bytes([tbl[(v >> 18) & 63], tbl[(v >> 12) & 63], tbl[(v >> 6) & 63]])
            for ch in fin_chars:
                if col == 64:
                    fout.write(b"\r\n")
                    col = 0
                fout.write(bytes([ch]))
                col += 1
        if col == 64:
            fout.write(b"\r\n")
        fout.write(b":\r\n")

    print(f"[binhex] wrote {out_path} ({out_path.stat().st_size / (1024 * 1024):.1f} MB)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stub-bin", required=True, help="Compiled Retro68 FunkyMacInstaller.bin (MacBinary II)")
    ap.add_argument("--data-dir", required=True, help="Staged directory containing Data/, Mods/, README-Install.txt")
    ap.add_argument("--work-dir", required=True, help="Scratch directory")
    ap.add_argument("--out-bin", required=True, help="Output MacBinary II self-extracting installer (.app.bin)")
    ap.add_argument("--out-hqx", required=True, help="Output BinHex 4.0 self-extracting installer (.hqx)")
    ap.add_argument("--mac-name", default="FunkyMac Data Installer", help="Classic Mac filename inside archive")
    args = ap.parse_args()

    work = Path(args.work_dir).resolve()
    work.mkdir(parents=True, exist_ok=True)

    stub = read_macbinary(Path(args.stub_bin).resolve())
    pef_data = stub["data"]
    pef_len = len(pef_data)
    if pef_data[:8] != b"Joy!peff":
        raise RuntimeError(f"Stub data fork does not start with Joy!peff ({pef_data[:8]!r})")

    patched_rsrc = patch_cfrg_length(stub["rsrc"], pef_len)

    zlib_path = work / "payload.zlib"
    nfiles, total_uncomp, comp_len = build_fmpk_zlib(Path(args.data_dir).resolve(), zlib_path)

    # Assemble final data fork: PEF + pad to 4B + zlib payload + 16B FMTR trailer
    pad_len = (-pef_len) & 3
    payload_off = pef_len + pad_len
    combined_df = work / "installer.df"
    with open(combined_df, "wb") as fout, open(zlib_path, "rb") as fz:
        fout.write(pef_data)
        if pad_len:
            fout.write(b"\x00" * pad_len)
        shutil.copyfileobj(fz, fout, 1024 * 1024)
        fout.write(struct.pack(">4sIII", b"FMTR", payload_off, comp_len, total_uncomp))

    mac_name_b = args.mac_name.encode("mac_roman", errors="replace")[:31]
    write_macbinary_streaming(
        Path(args.out_bin).resolve(), mac_name_b, stub["type"], stub["creator"], stub["flags"], combined_df, patched_rsrc
    )
    write_binhex_streaming(
        Path(args.out_hqx).resolve(), mac_name_b, stub["type"], stub["creator"], stub["flags"], combined_df, patched_rsrc
    )
    print(f"[done] Self-extracting Mac OS 9 installer ready ({nfiles} files, {total_uncomp / (1024*1024):.1f} MB uncompressed)")


if __name__ == "__main__":
    main()
