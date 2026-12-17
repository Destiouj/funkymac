#!/usr/bin/env python3
"""Build FunkyMac's full-game self-extracting installer for Mac OS 9 (Milla/Aura SEA format).

Usage:
  tools/make-sea.py DISTFOLDER OUT.sea.bin --stub FunkyMacSEA.bin [--hqx OUT.hqx] [--version VER] [--date SEC]
  tools/make-sea.py --list OUT.sea.bin

Packs the entire FunkyMac folder (FunkyMac.bin decoded as dual-fork MacBinary app +
Data/ + Mods/ + README-Install.txt) into a FnkySEA1 archive, patches the stub's
'cfrg' (0) length to the exact PowerPC PEF length, and writes both MacBinary II
(.sea.bin) and streaming BinHex 4.0 (.hqx).
"""
import argparse
import binascii
import hashlib
import os
import re
import struct
import sys
import time
import unicodedata
import zlib

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
MAGIC = b"FnkySEA1"
ENTRY = 0x466D456E  # 'FmEn'
MAC_EPOCH = 2082844800
HAS_BEEN_INITED = 0x0100
MAX_PATH = 240
_HQX_TABLE = b'!"#$%&\'()*+,-012345689@ABCDEFGHIJKLMNPQRSTUVXYZ[`abcdefhijklmpqr'


class Error(Exception):
    pass


def crc16(data, init=0):
    return binascii.crc_hqx(bytes(data), init)


def read_version():
    with open(os.path.join(ROOT, "src", "macos9", "version.h"), encoding="utf-8") as f:
        m = re.search(r'^#define FUNKYMAC_VERSION "([^"]*)"', f.read(), re.M)
    if not m:
        raise Error("no FUNKYMAC_VERSION in src/macos9/version.h")
    return m.group(1)


# ---- MacBinary -----------------------------------------------------------

def macbinary_read(b, path):
    if len(b) < 128 or b[0] != 0 or b[74] != 0 or not 1 <= b[1] <= 63:
        raise Error("%s: not a MacBinary file" % path)
    if crc16(b[:124]) != struct.unpack(">H", b[124:126])[0]:
        raise Error("%s: MacBinary header CRC does not match" % path)
    dlen, rlen = struct.unpack(">II", b[83:91])
    dpad = (dlen + 127) // 128 * 128
    if len(b) < 128 + dpad + rlen:
        raise Error("%s: shorter than its header says" % path)
    return {
        "name": bytes(b[2 : 2 + b[1]]),
        "type": bytes(b[65:69]),
        "creator": bytes(b[69:73]),
        "flags": b[73] << 8 | b[101],
        "data": bytes(b[128 : 128 + dlen]),
        "rsrc": bytes(b[128 + dpad : 128 + dpad + rlen]),
    }


def macbinary_write(name, ftype, creator, flags, data, rsrc, date):
    h = bytearray(128)
    h[1] = len(name)
    h[2 : 2 + len(name)] = name
    h[65:69], h[69:73] = ftype, creator
    h[73], h[101] = flags >> 8, flags & 0xFF
    h[83:99] = struct.pack(">IIII", len(data), len(rsrc), date, date)
    h[122], h[123] = 129, 129
    h[124:126] = struct.pack(">H", crc16(h[:124]))
    return bytes(h) + data + bytes(-len(data) % 128) + rsrc + bytes(-len(rsrc) % 128)


# ---- Fast streaming BinHex 4.0 -------------------------------------------

def _rle90_chunk(data: bytes) -> bytes:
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


def write_binhex(out_path, name, ftype, creator, flags, data, rsrc):
    hdr = bytearray()
    hdr.append(len(name))
    hdr.extend(name)
    hdr.append(0)
    hdr.extend(ftype[:4])
    hdr.extend(creator[:4])
    hdr.extend(struct.pack(">HII", flags, len(data), len(rsrc)))
    hdr.extend(struct.pack(">H", crc16(hdr)))

    dcrc = crc16(data)
    rcrc = crc16(rsrc)

    with open(out_path, "wb") as fout:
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
        for pos in range(0, len(data), 256 * 1024):
            emit(data[pos : pos + 256 * 1024])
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


# ---- Packing folder entries ----------------------------------------------

def mac_text(b):
    text = b.decode("utf-8", "replace").replace("\r\n", "\n")
    out = bytearray()
    for ch in text:
        if ch == "\n":
            out.append(13)
            continue
        try:
            out += ch.encode("mac_roman")
        except UnicodeEncodeError:
            base = unicodedata.normalize("NFKD", ch).encode("ascii", "ignore")
            out += base or b"?"
    return bytes(out)


def mac_name(name, path):
    try:
        b = name.encode("mac_roman")
    except UnicodeEncodeError:
        raise Error("%s: the name has characters Mac Roman lacks" % path)
    if not 1 <= len(b) <= 31 or b":" in b:
        raise Error("%s: a Mac name has 1 to 31 characters and no colon" % path)
    return b


def mac_file(path):
    base = os.path.basename(path)
    with open(path, "rb") as f:
        b = f.read()
    low = base.lower()
    if low.endswith(".bin"):
        m = macbinary_read(b, path)
        return (
            mac_name(m["name"].decode("mac_roman"), path),
            m["type"],
            m["creator"],
            m["flags"] & ~HAS_BEEN_INITED,
            m["data"],
            m["rsrc"],
        )
    name = mac_name(base, path)
    if base.startswith(("LICENSE", "README")) or low.endswith((".txt", ".md")):
        return name, b"TEXT", b"ttxt", 0, mac_text(b), b""
    return name, b"BINA", b"FMAC", 0, b, b""


def deflate(b):
    if not b:
        return b""
    z = zlib.compressobj(6, zlib.DEFLATED, -15)
    return z.compress(b) + z.flush()


def make_entry(kind, path, ftype, creator, flags, date, data, rsrc):
    if not 1 <= len(path) <= MAX_PATH:
        raise Error("%r: path longer than %d bytes" % (path, MAX_PATH))
    cdata, crsrc = deflate(data), deflate(rsrc)
    head = struct.pack(">IBBH4s4sHHII", ENTRY, kind, 0, len(path), ftype, creator, flags, 0, date, date)
    head += struct.pack(">III", len(data), len(cdata), zlib.crc32(data) & 0xFFFFFFFF)
    head += struct.pack(">III", len(rsrc), len(crsrc), zlib.crc32(rsrc) & 0xFFFFFFFF)
    head += path
    return head + struct.pack(">I", zlib.crc32(head) & 0xFFFFFFFF) + cdata + crsrc


def pack(folder, name, date):
    entries = []
    total = 0

    def walk(host, prefix):
        nonlocal total
        names = sorted(n for n in os.listdir(host) if not n.startswith("."))
        seen = set()
        for n in names:
            p = os.path.join(host, n)
            if os.path.isdir(p):
                mname = mac_name(n, p)
                entries.append(make_entry(0, prefix + mname, b"\0" * 4, b"\0" * 4, 0, date, b"", b""))
                walk(p, prefix + mname + b":")
            else:
                mname, ftype, creator, flags, data, rsrc = mac_file(p)
                entries.append(make_entry(1, prefix + mname, ftype, creator, flags, date, data, rsrc))
                total += len(data) + len(rsrc)
            if mname.lower() in seen:
                raise Error("%s: two items named %r" % (host, mname))
            seen.add(mname.lower())

    walk(folder, b"")
    if not entries:
        raise Error("%s: nothing to pack" % folder)
    head = MAGIC + struct.pack(">II", len(entries), total) + bytes((len(name),)) + name + bytes(31 - len(name))
    return head + b"".join(entries)


def set_cfrg_length(rsrc, length):
    r = bytearray(rsrc)
    data_off, map_off = struct.unpack(">II", r[:8])
    types = map_off + struct.unpack(">H", r[map_off + 24 : map_off + 26])[0]
    count = struct.unpack(">H", r[types : types + 2])[0] + 1
    for i in range(count):
        rtype, n, refs = struct.unpack(">4sHH", r[types + 2 + 8 * i : types + 10 + 8 * i])
        if rtype != b"cfrg":
            continue
        for j in range(n + 1):
            ref = types + refs + 12 * j
            if struct.unpack(">h", r[ref : ref + 2])[0] != 0:
                continue
            at = data_off + int.from_bytes(r[ref + 5 : ref + 8], "big") + 4
            members = struct.unpack(">I", r[at + 28 : at + 32])[0]
            m = at + 32
            arch, usage, where, offset, old = struct.unpack(">4s18xBBII", r[m : m + 32])
            if members != 1 or arch != b"pwpc" or where != 1 or offset != 0 or old not in (0, length):
                raise Error(
                    "unexpected cfrg: %d member(s), %r, where %d, offset %d, length %d"
                    % (members, arch, where, offset, old)
                )
            r[m + 28 : m + 32] = struct.pack(">I", length)
            return bytes(r)
    raise Error("stub has no 'cfrg' (0) resource")


def unpack(data):
    if len(data) < 68 or data[-20:-12] != MAGIC:
        raise Error("no archive at the end of the data fork")
    offset, length, want = struct.unpack(">III", data[-12:])
    if offset + length + 20 != len(data) or length < 48:
        raise Error("trailer does not match fork length")
    a = data[offset : offset + length]
    if a[:8] != MAGIC or (zlib.crc32(a[:48]) & 0xFFFFFFFF) != want:
        raise Error("archive header is damaged")
    count, total = struct.unpack(">II", a[8:16])
    name = a[17 : 17 + a[16]]
    pos = 48
    out = []
    seen = 0
    for _ in range(count):
        (
            magic,
            kind,
            _,
            plen,
            ftype,
            creator,
            flags,
            _,
            created,
            modified,
            dlen,
            dclen,
            dcrc,
            rlen,
            rclen,
            rcrc,
        ) = struct.unpack(">IBBH4s4sHHIIIIIIII", a[pos : pos + 52])
        if magic != ENTRY or kind > 1 or not 1 <= plen <= MAX_PATH:
            raise Error("entry %d is damaged" % len(out))
        path = a[pos + 52 : pos + 52 + plen]
        end = pos + 52 + plen
        if (zlib.crc32(a[pos:end]) & 0xFFFFFFFF) != struct.unpack(">I", a[end : end + 4])[0]:
            raise Error("%r: entry CRC mismatch" % path)
        pos = end + 4
        df = zlib.decompress(a[pos : pos + dclen], -15) if dclen else b""
        pos += dclen
        rf = zlib.decompress(a[pos : pos + rclen], -15) if rclen else b""
        pos += rclen
        if len(df) != dlen or (zlib.crc32(df) & 0xFFFFFFFF) != dcrc:
            raise Error("%r: data fork CRC mismatch" % path)
        if len(rf) != rlen or (zlib.crc32(rf) & 0xFFFFFFFF) != rcrc:
            raise Error("%r: resource fork CRC mismatch" % path)
        seen += dlen + rlen
        out.append((kind, path, ftype, creator, flags, created, df, rf))
    if pos != len(a) or seen != total:
        raise Error("archive trailing bytes or total mismatch")
    return name, out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("folder", nargs="?")
    ap.add_argument("out", nargs="?")
    ap.add_argument("--stub", default=os.path.join(ROOT, "build", "ppc", "FunkyMacSEA.bin"))
    ap.add_argument("--hqx", default="", help="Also write BinHex 4.0 (.hqx) directly")
    ap.add_argument("--version", default="", help="Version label for Mac filename")
    ap.add_argument("--folder-name", default="FunkyMac", help="Extracted folder name on Mac OS 9 (<=31 chars)")
    ap.add_argument("--installer-name", default="", help="Mac filename of installer app (<=31 chars)")
    ap.add_argument("--date", type=int, default=int(os.environ.get("SOURCE_DATE_EPOCH") or time.time()))
    ap.add_argument("--list", metavar="FILE", help="Verify and list an existing .sea.bin")
    args = ap.parse_args()

    if args.list:
        with open(args.list, "rb") as f:
            m = macbinary_read(f.read(), args.list)
        folder_name, items = unpack(m["data"])
        h = hashlib.sha256()
        total = 0
        for kind, path, ftype, creator, flags, _, df, rf in items:
            h.update(path + df + rf)
            total += len(df) + len(rf)
        print(
            f"[ok] {m['name'].decode('mac_roman')}: folder={folder_name.decode('mac_roman')!r}, "
            f"{len(items)} entries, {total / (1024*1024):.1f} MB uncompressed, sha256={h.hexdigest()[:16]}"
        )
        return

    if not args.folder or not args.out:
        ap.error("folder and out are required unless --list is given")

    ver = args.version or read_version()
    mac_date = args.date + MAC_EPOCH

    with open(args.stub, "rb") as f:
        stub = macbinary_read(f.read(), args.stub)
    if stub["type"] != b"APPL":
        raise Error("%s: not an application" % args.stub)

    code = stub["data"]
    code += bytes(-len(code) % 4)
    folder_name_b = args.folder_name.encode("mac_roman", errors="replace")[:31]
    print(f"[sea] packing {args.folder} as {folder_name_b.decode('mac_roman')!r} ...")
    archive = pack(args.folder, folder_name_b, mac_date)
    trailer = MAGIC + struct.pack(">III", len(code), len(archive), zlib.crc32(archive[:48]) & 0xFFFFFFFF)
    if args.installer_name:
        name = args.installer_name.encode("mac_roman", errors="replace")[:31]
    else:
        name = ("FunkyMac %s Installer" % ver).encode("mac_roman")
        if len(name) > 31:
            name = b"FunkyMac Installer"

    full_data = code + archive + trailer
    patched_rsrc = set_cfrg_length(stub["rsrc"], len(code))

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "wb") as f:
        f.write(macbinary_write(name, b"APPL", stub["creator"], 0, full_data, patched_rsrc, mac_date))
    print(f"[sea] wrote {args.out} ({os.path.getsize(args.out) / (1024*1024):.1f} MB)")

    if args.hqx:
        os.makedirs(os.path.dirname(os.path.abspath(args.hqx)), exist_ok=True)
        write_binhex(args.hqx, name, b"APPL", stub["creator"], 0, full_data, patched_rsrc)
        print(f"[sea] wrote {args.hqx} ({os.path.getsize(args.hqx) / (1024*1024):.1f} MB)")


if __name__ == "__main__":
    main()
