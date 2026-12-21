#!/usr/bin/env python3
"""0.3 F22 (15.12.2026): CPU-Anzeige im Kopfzeilen-Balken. Echter Code: Widget-Manager + Text-/Balken-Klasse 0x9B510 (Zeichnen 0xB448),
cm_poll/cm_draw (cpu.c). Balken-Objekt = Abbild vom Geraet (Platz 12, 14.12. per PEEK), Stil 0x1FFF6DBC wie am Geraet.
Aufruf: emu_cpu.py PPF FIRMWARE"""
import os, sys, struct
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_display import Disp, MGR, SCREENS
from emu_slicer import syms, load_ppf
from eve_emu import save_png
import numpy as np

checks = fails = 0
def check(c, m):
    global checks, fails
    checks += 1
    if not c: fails += 1; print("  FEHLER", m)
    else: print("  ok   ", m)

BAR = "0009b510 00000001 00000024 00006001 00000000 0009a924 00000000 00000002 fffffffa 0000013c 0000001d 00000004 1fff6dbc 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000059 0009b510 00000001"
CM = 0x1FFFAFE0; OBJ = 0x2003A000; STY = 0x1FFF6DB0

def main():
    nm = syms(); img = load_ppf(sys.argv[1])
    d = Disp(img, True, nm); e = d.e; uc = e.uc
    uc.mem_write(STY, struct.pack("<12I", 0, 0, 0, 0, 0xFFFFFF, 0, 0, 0x666666, 0xFFFFFF, 0, 0, 0xFF5540))
    uc.mem_write(OBJ, b"".join(struct.pack("<I", int(w, 16)) for w in BAR.split()) + bytes(0x40))
    arr = e.r32(MGR + 8); k = next(i for i in range(50) if e.r32(arr + 4 * i) == 0)
    e.w32(arr + 4 * k, OBJ)
    def frame(name):
        mvt = e.r32(MGR); e.call(e.r32(mvt + 8), MGR, k); e.call(e.r32(mvt + 0xC), MGR, 0); d.pump()
        f = d.eve.frames[-1]; save_png(f, os.path.join(SCREENS, name)); return f
    f0 = frame("50_cpu_aus.png")
    # Zustand wie usbmenu.c um_early_init, dann zwei Fenster
    uc.mem_write(CM, struct.pack("<I3i4I", 0x43505530, 1, 1, 1, 0, 0, 0, 0))
    def win(t, avg_us, peak_us, n=172):
        s, c = e.r32(0x1FFF43C0), e.r32(0x1FFF43C4)
        e.w32(0x1FFF43C0, s + avg_us * n); e.w32(0x1FFF43C4, c + n); e.w32(0x1FFF43CC, peak_us); e.w32(0x20000D7C, t)
        e.call(nm["cm_poll"] | 1)
    win(1000, 0, 0); win(1600, 972, 2077)
    check(e.r32(OBJ) != 0x9B510, f"Balken bekommt eigene vtable ({e.r32(OBJ):#x})")
    dv = e.r32(CM + 0x1C)
    check((dv >> 16) // 16 == 33 and dv & 0xFF == 1, f"Mittel 33 % (Geraetewert 14.12.), unter 40 % → Balken leer → disp {dv:#x}")
    check(e.r32(0x1FFF43CC) == 0, "Spitze der Firmware nach dem Fenster zurueckgesetzt")
    f1 = frame("50_cpu_33.png")
    hdr = f1[0:18, 100:220].astype(int); dark = (hdr.sum(axis=2) < 300).sum()
    trk = ((hdr[:, :, 0] > 190) & (hdr[:, :, 0] < 225) & (abs(hdr[:, :, 0] - hdr[:, :, 2]) < 8)).sum()
    check(dark == 0 and trk > 100, f"15.12.: nur der leere Balken, kein Text/keine Zahl ({dark} dunkle, {trk} graue Pixel)")
    check(np.array_equal(f1[0:24, 0:120], f0[0:24, 0:120]) and np.array_equal(f1[0:24, 200:], f0[0:24, 200:]), "Kopfzeile ausserhalb der Mitte pixelgleich zum Original")
    check(np.array_equal(f1[24:], f0[24:]), "unterhalb der Kopfzeile nichts veraendert")
    t = 2200; seen = []; ch = 0; last = e.r32(CM + 0x1C) & 0x7FFF
    for i in range(40):
        win(t, 2500, 2700); t += 500
        cur = e.r32(CM + 0x1C) & 0x7FFF; seen.append((e.r32(CM + 0x1C) >> 16) // 16)
        if cur != last: ch += 1; last = cur
    check(seen[0] < 45, f"ruhig: ein Fenster mit 86 % hebt den Mittelwert nur wenig ({seen[0]} %)")
    check(ch <= 20, f"Anzeige aendert sich hoechstens jedes 2. Fenster (1×/s): {ch} Wechsel in 40 Fenstern")
    f2 = frame("50_cpu_86.png"); red = ((f2[0:18, 120:200, 0] > 180) & (f2[0:18, 120:200, 1] < 60)).sum()
    check(red > 10, f"anhaltend 86 % → rot ({red} rote Pixel, Mittel {seen[-1]} %)")
    for i in range(40): win(t, 2200, 2300); t += 500
    f3 = frame("50_cpu_76.png")
    yel = ((f3[0:18, 120:200, 0] > 150) & (f3[0:18, 120:200, 1] > 90) & (f3[0:18, 120:200, 1] < 160) & (f3[0:18, 120:200, 2] < 60)).sum()
    check(yel > 10, f"anhaltend 76 % → Bernstein ({yel} Pixel)")
    e.w32(CM + 4, 0); e.call(nm["cm_poll"] | 1)
    check(e.r32(OBJ) == 0x9B510, "CPU Meter Off: Original-vtable zurueck")
    f4 = frame("50_cpu_off.png")
    check(np.array_equal(f4[0:22], f0[0:22]), "Off: Kopfzeile wie ohne Anzeige")
    print(f"{checks - fails}/{checks} ok"); sys.exit(1 if fails else 0)

if __name__ == "__main__": main()
