#!/usr/bin/env python3
'''0.3: Granular liest das Sample als nahtlose Schleife (Nutzer 08.12.: „zwischen Ende und Anfang nicht seamless“).
Echter Code gr_render/grain_run im Emulator. Sample = Sinus, dessen Ende NICHT zum Anfang passt (Sprung am Übergang).
Geprüft: Grains, die über das Ende laufen, liefern weiter Signal (früher Stille) und ohne harten Sprung.'''
import os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_slicer import Rig, syms, load_ppf
import numpy as np
checks = fails = 0
def check(c, m):
    global checks, fails
    checks += 1
    if not c: fails += 1; print('  FEHLER', m)
    else: print('  ok   ', m)
P = 0x20030100; G = 0x20030400; OUT = 0x20031000; DATA = 0x70000000

def main():
    nm = syms(); img = load_ppf(sys.argv[1])
    r = Rig(img, True, nm, track=2); e = r.e
    try: e.uc.mem_map(DATA, 0x200000)
    except Exception: pass
    N = 44100
    sig = (np.sin(np.arange(N) * 2 * np.pi * 220.5 / 44100 + 0.3) * 12000).astype('<i2')
    # 220,5 Perioden: das Ende hat die Gegenphase des Anfangs → Naht von ~7000 beim harten Uebergang
    e.uc.mem_write(DATA, sig.tobytes())
    xf = min(N // 8, 2205); L = N - xf
    def run(pos_frac, xf_, L_, blocks=60, scan=None):
        e.uc.mem_write(P, bytes(0x40)); e.uc.mem_write(G, bytes(0x300))
        e.w32(P, DATA); e.w32(P + 4, L_)
        e.call(nm['gr_params'] | 1, P, int(pos_frac * 0x7FFF), 0x2000, 5000, 0, 0)
        e.w32(P + 8, 1 << 16)                         # inc 1.0
        e.call(nm['gr_set_count'] | 1, P, 4)
        e.w32(P + 0x30, xf_)
        e.call(nm['gr_reset'] | 1, G, 1234)
        out = []
        for b in range(blocks):
            e.call(nm['gr_render'] | 1, G, P, OUT, 128)
            out.append(np.frombuffer(bytes(e.uc.mem_read(OUT, 256)), '<i2').copy())
        return np.concatenate(out).astype(np.int32)
    offs = {k: i for i, k in enumerate(['data', 'len', 'inc', 'center', 'glen', 'fade', 'spray', 'dirmode', 'n', 'pspray', 'gain', 'rate', 'xf'])}
    assert offs['xf'] * 4 == 0x30
    glen_ms = None
    a = run(0.995, xf, L)
    rms = lambda x: float(np.sqrt(np.mean(x.astype(np.float64) ** 2)))
    tail = a[len(a) // 2:]
    check(rms(tail) > 3000, f'Position am Ende: Grains laufen ueber das Ende weiter (RMS {rms(tail):.0f}, vorher Stille)')
    jump = int(np.max(np.abs(np.diff(a))))
    check(jump < 1500, f'kein harter Sprung am Uebergang (max. Differenz {jump}; Sinus allein ~{int(12000 * 2 * np.pi * 220.5 / 44100)})')
    b = run(0.995, 0, N - 1)
    jb = int(np.max(np.abs(np.diff(b))))
    check(jb > jump, f'Gegenprobe ohne Ueberblendung: Sprung sichtbar ({jb} > {jump})')
    c = run(0.4, xf, L)
    check(rms(c) > 1500, f'Mitte: normal ({rms(c):.0f})')
    print(f'{checks} Pruefungen, {fails} Fehler')
    sys.exit(1 if fails else 0)

if __name__ == '__main__':
    main()
