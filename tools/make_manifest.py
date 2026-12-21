#!/usr/bin/env python3
"""Create a release manifest from the stock firmware and a locally built patched .ppf.

usage: make_manifest.py STOCK.ppf BUILT.ppf PAYLOAD.bin OUT.json --version V [--ext EXT.bin]

With --ext (format 2), BUILT.ppf must end with the ext trailer (";ENVYEXT …" lines after the last end record):
code that the mod itself copies to 0xC3000+ on first start. The trailer is rebuilt from EXT.bin and compared.

The manifest holds only our compiled code and the bytes we overwrite. It holds no stock
firmware beyond those replacement bytes, and fails if image 2 differs in any way.
"""
import argparse
import base64
import hashlib
import json
import zlib

FIRMWARE_VERSION = "1.6.0"
PAYLOAD_ADDR = 0xB069C


def images(path):
    """Return one {address: byte} dict per Intel-HEX image in the file."""
    result, current, base = [], {}, 0
    for line in open(path, "rb").read().split(b"\n"):
        body = line.rstrip(b"\r")
        if not body.startswith(b":"):
            continue
        rec = bytes.fromhex(body[1:].decode())
        n, addr, typ = rec[0], (rec[1] << 8) | rec[2], rec[3]
        if typ == 0:
            for k in range(n):
                current[base + addr + k] = rec[4 + k]
        elif typ == 2:
            base = int.from_bytes(rec[4:6], "big") << 4
        elif typ == 4:
            base = int.from_bytes(rec[4:6], "big") << 16
        elif typ == 1:
            result.append(current)
            current, base = {}, 0
    return result


def ext_trailer(ext):
    """Same bytes as ext_pack.py trailer: header line, then 32 data bytes per line, CRLF."""
    assert len(ext) % 32 == 0, "ext image must be a multiple of 32 bytes"
    lines = [b";ENVYEXT 1 %08X %08X" % (len(ext), zlib.crc32(ext) & 0xFFFFFFFF)]
    lines += [b";" + ext[i:i + 32].hex().upper().encode() for i in range(0, len(ext), 32)]
    return b"\r\n".join(lines) + b"\r\n"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stock")
    ap.add_argument("built")
    ap.add_argument("payload")
    ap.add_argument("out")
    ap.add_argument("--version", required=True)
    ap.add_argument("--ext", help="ext image appended as trailer (two-stage build, 0.3+)")
    a = ap.parse_args()
    ext = open(a.ext, "rb").read() if a.ext else None
    if ext is not None:
        raw = open(a.built, "rb").read()
        assert raw.endswith(ext_trailer(ext)), "built .ppf does not end with the trailer of this ext image"
        assert raw[:-len(ext_trailer(ext))].endswith(b":00000001FF\r\n"), "trailer must follow the last end record"

    stock, built = images(a.stock), images(a.built)
    assert len(stock) == len(built) == 2, "expected two images"
    assert stock[1] == built[1], "image 2 (Rev B) must stay untouched"

    payload = open(a.payload, "rb").read()
    new = {x: v for x, v in built[0].items() if x not in stock[0]}
    assert sorted(new) == list(range(PAYLOAD_ADDR, PAYLOAD_ADDR + len(payload))), "unexpected appended range"
    assert bytes(new[x] for x in sorted(new)) == payload, "appended data differs from payload"
    assert set(stock[0]) <= set(built[0]), "stock bytes disappeared"

    changed = sorted(x for x, v in stock[0].items() if built[0][x] != v)
    patches, start = [], None
    for i, x in enumerate(changed):
        if start is None:
            start = x
        if i + 1 == len(changed) or changed[i + 1] != x + 1:
            patches.append({"addr": f"{start:x}", "bytes": bytes(built[0][y] for y in range(start, x + 1)).hex()})
            start = None

    manifest = {
        "format": 2 if ext is not None else 1,
        "mod_version": a.version,
        "firmware_version": FIRMWARE_VERSION,
        "target": "Rev A (Kinetis K66), image 1 of the .ppf",
        "stock_sha256": hashlib.sha256(open(a.stock, "rb").read()).hexdigest(),
        "output_sha256": hashlib.sha256(open(a.built, "rb").read()).hexdigest(),
        "payload_addr": f"{PAYLOAD_ADDR:x}",
        "payload_base64": base64.b64encode(payload).decode(),
        "patches": patches,
    }
    if ext is not None:
        manifest["ext_base64"] = base64.b64encode(ext).decode()
    with open(a.out, "w") as f:
        json.dump(manifest, f, indent=1)
        f.write("\n")
    print(f"{a.out}: {len(payload)} payload bytes, {len(patches)} patch sites, {len(changed)} changed bytes"
          + (f", ext {len(ext)} bytes" if ext is not None else ""))


if __name__ == "__main__":
    main()
