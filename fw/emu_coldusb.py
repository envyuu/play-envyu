#!/usr/bin/env python3
"""054 (27.11.2026) – Kaltstart: "bl usb_init" bei 0x13810 läuft VOR sn_guard (ResetHandler → _init_Teensyduino_internal_).
Am Gerät (053) fehlten nach dem Einschalten USB und die Menüs USB Audio/envyu Settings/Norns Mode, nach Software-Neustart nicht.
Geprüft wird der echte Befehl an 0x13810 mit beliebigem RAM (Merker, um_t):
  1. ext gültig  → Merker GOOD, usbinit_hook (→ um_early_init: UM-Magic gesetzt, am Ende usb_init)
  2. ext fehlt / ein Bit falsch → Merker BAD, Original usb_init 0x13528, usbinit_hook nicht
  3. danach sn_guard wie bisher (GOOD + sl_init bzw. BAD + Original-Init)
usage: emu_coldusb.py PolyendPlay_v1.6.0_mod.ppf
"""
import os, random, struct, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_nis import Emu, load_ppf  # noqa: E402
FLAG, BAD, GOOD, UM, UM_MAGIC = 0x1FFF9A38, 0xA5A5A5A5, 0x5A5A5A5A, 0x1FFFD300, 0x55AEC017
fails = checks = 0
def check(c, m):
    global fails, checks
    checks += 1; print(("  ok    " if c else "  FEHLER ") + m)
    if not c: fails += 1
def syms():
    out = subprocess.run(["arm-none-eabi-nm", os.path.join(HERE, "fx.elf")], capture_output=True, text=True, check=True).stdout
    return {p[2]: int(p[0], 16) for p in (l.split() for l in out.splitlines()) if len(p) == 3}
def bl_target(img, a):
    h1, h2 = struct.unpack_from("<HH", img, a)
    S = (h1 >> 10) & 1; J1 = (h2 >> 13) & 1; J2 = (h2 >> 11) & 1
    off = (S << 24) | ((1 - (J1 ^ S)) << 23) | ((1 - (J2 ^ S)) << 22) | ((h1 & 0x3FF) << 12) | ((h2 & 0x7FF) << 1)
    if S: off -= 1 << 25
    return a + 4 + off
def main():
    nm = syms(); img = load_ppf(sys.argv[1]); noext = load_ppf(sys.argv[1], ext=False)
    flip = bytearray(img); flip[0xC3000 + 7777] ^= 0x10
    check(bl_target(img, 0x13810) == nm["usbinit_boot"] & ~1, f"0x13810 bl → usbinit_boot {nm['usbinit_boot']:#x} direkt (keine Weiche, im Kopf < 0xC3000)")
    check(nm["usbinit_boot"] < nm["__head_end"], "usbinit_boot liegt im Kopf (vom Bootloader geschrieben)")
    rnd = random.Random(27)
    def run(image, flag):
        e = Emu(image); c = {"orig": 0, "hook": 0, "sl": 0, "pinit": 0}
        e.uc.mem_write(FLAG, struct.pack("<I", flag))
        e.uc.mem_write(UM, bytes(rnd.randrange(256) for _ in range(0x300)))   # um_t: Zufall wie nach dem Einschalten
        e.stub(0x13528, cb=lambda em: c.__setitem__("orig", c["orig"] + 1))
        e.stub(nm["ua_init"] & ~1); e.stub(nm["mt_init"] & ~1)          # nur um_early_init echt laufen lassen
        e.stub(nm["sl_init"] & ~1, cb=lambda em: c.__setitem__("sl", c["sl"] + 1))
        e.stub(0x271D0, cb=lambda em: c.__setitem__("pinit", c["pinit"] + 1))
        e.call(bl_target(image, 0x13810) | 1, limit=50_000_000)   # Ziel des echten bl an 0x13810
        f1, um = e.r32(FLAG), e.r32(UM)
        e.call(nm["sn_guard"] | 1, limit=50_000_000)
        return f1, um, e.r32(FLAG), c
    for flag in (0x00000000, 0xFFFFFFFF, 0x12345678, BAD, GOOD):
        f1, um, f2, c = run(img, flag)
        check(f1 == GOOD and um == UM_MAGIC and c["orig"] == 1 and f2 == GOOD and c["sl"] == 1 and c["pinit"] == 0,
              f"ext gültig, Merker vorher {flag:#010x}: GOOD, um_early_init (UM {um:#x}), usb_init am Ende des Hooks, sn_guard → sl_init")
    for name, im in (("ext fehlt", noext), ("ext ein Bit falsch", flip)):
        for flag in (GOOD, 0x12345678):
            f1, um, f2, c = run(im, flag)
            check(f1 == BAD and c["orig"] == 1 and um != UM_MAGIC and f2 == BAD and c["pinit"] == 1 and c["sl"] == 0,
                  f"{name}, Merker vorher {flag:#010x}: BAD, Original usb_init, danach Original-Modus")
    print(("OK" if not fails else "FEHLER") + f": emu_coldusb {checks} Pruefungen, {fails} Fehler")
    return 1 if fails else 0
if __name__ == "__main__":
    sys.exit(main())
