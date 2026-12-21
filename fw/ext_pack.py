#!/usr/bin/env python3
"""052: ext-Image fertig machen und in Haupt-Binary bzw. .ppf eintragen.
  ext_pack.py image ext.bin fx.bin <EXT_EXPECT-Adresse hex>   → ext.bin polstern (0xFF, Vielfaches von 32), Kopf (Länge,
                                                                CRC Rest) schreiben, EXT_EXPECT in fx.bin eintragen
  ext_pack.py trailer ext.bin <ppf>                          → Anhang ;ENVYEXT … hinter das letzte Ende der .ppf"""
import sys, struct, zlib
MAGIC = 0x58564E45
def crc(b): return zlib.crc32(b) & 0xFFFFFFFF
if sys.argv[1] == "image":
    ext, fx, adr = sys.argv[2], sys.argv[3], int(sys.argv[4], 16)
    d = bytearray(open(ext, "rb").read())
    assert len(d) >= 16 and struct.unpack_from("<I", d, 0)[0] == MAGIC, "ext.bin beginnt nicht mit EXT_HDR"
    while len(d) % 32: d.append(0xFF)
    struct.pack_into("<II", d, 4, len(d), crc(bytes(d[16:])))
    full = crc(bytes(d))
    open(ext, "wb").write(d)
    f = bytearray(open(fx, "rb").read()); o = adr - 0xB069C
    assert struct.unpack_from("<I", f, o)[0] == MAGIC, "EXT_EXPECT nicht gefunden"
    struct.pack_into("<IIII", f, o, MAGIC, len(d), crc(bytes(d[16:])), full)
    open(fx, "wb").write(f)
    print(f"ext: {len(d)} Byte ab 0xC3000 (bis {0xC3000 + len(d):#x}), CRC Rest {crc(bytes(d[16:])):08X}, CRC ganz {full:08X}")
elif sys.argv[1] == "trailer":
    d = open(sys.argv[2], "rb").read(); p = sys.argv[3]
    raw = open(p, "rb").read()
    assert raw.endswith(b":00000001FF\r\n") and len(d) % 32 == 0
    lines = [b";ENVYEXT 1 %08X %08X" % (len(d), crc(d))] + [b";" + d[i:i + 32].hex().upper().encode() for i in range(0, len(d), 32)]
    t = b"\r\n".join(lines) + b"\r\n"
    assert len(t) == 30 + 67 * (len(d) // 32)
    open(p, "wb").write(raw + t)
    print(f"{p}: Anhang {len(t)} Byte, Datei {len(raw) + len(t)} Byte")
