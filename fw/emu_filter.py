#!/usr/bin/env python3
'''11.12.: Filtertypen je Spur (filter.c) im Emulator. Echt: flt_proc (ext, Gleitkomma), Original-SVF FUN_00017514, Heap (fx_t, ft_t),
Paarseite + Encoder (sv_enc_hook → pp_enc), engines.cfg-Zeile. Attrappe: Filterobjekt im RAM (Felder wie TrackNode+0x140).
Prueft Frequenzgang je Typ, Typ 0 bitgleich mit dem Original, Ueberblendung, Stabilitaet bei voller Resonanz, Rechenzeit.
Bilder: screens/43_filter_*.png'''
import os, sys, struct, math
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_flow import Flow, check, T, VIEW, UI, SCREENS
import emu_flow
from emu_display import syms, load_ppf
from eve_emu import save_png
from unicorn import UC_HOOK_CODE
import numpy as np

FS = 44100.0
NODE = 0x2002E000; FILT = NODE + 0x140; FILT2 = 0x2002E800
IN = 0x2002F400; OUT = 0x2002F600; OUT2 = 0x2002F800

def main():
    nm = syms(); img = load_ppf(sys.argv[1] if len(sys.argv) > 1 else 'PolyendPlay_v1.6.0_mod.ppf')
    f = Flow(img, nm); e = f.e
    f.d.rig.set_mode(T, 0)
    saved_node = e.r32(0x1FFF9800 + 0xAC + 4 * T)
    e.uc.mem_write(NODE, bytes(0x200))
    e.w32(0x1FFF9800 + 0xAC + 4 * T, NODE)                # Spurknoten T → unser Filterobjekt

    def setf(obj, fc, q, mode, prev=None):
        fv = int(math.sin(math.pi * fc / (2 * FS)) * 2147483647); dv = int((1 << 30) / q)
        e.w32(obj + 0x18, fv); e.w32(obj + 0x20, fv); e.w32(obj + 0x1C, dv); e.w32(obj + 0x24, dv)
        e.uc.mem_write(obj + 0x3C, bytes([mode, mode if prev is None else prev, 1]))
    def run(obj, x, fn=None):
        y = np.zeros(len(x), dtype=np.int16)
        for b in range(0, len(x), 128):
            e.uc.mem_write(IN, x[b:b + 128].astype('<i2').tobytes())
            e.uc.mem_write(e.sp, struct.pack('<I', 0))   # 5. Argument: Kanal 0
            e.call((fn if fn else nm['flt_proc']) | 1, obj, IN, OUT, 128)
            y[b:b + 128] = np.frombuffer(bytes(e.uc.mem_read(OUT, 256)), dtype='<i2')
            e.uc.mem_write(obj + 0x3D, bytes([e.uc.mem_read(obj + 0x3C, 1)[0]]))   # wie FUN_000177E4 nach dem Block
        return y
    def sine(fr, n=128 * 40, amp=8000): return (np.sin(2 * np.pi * fr * np.arange(n) / FS) * amp).astype(np.int16)
    def gain(fc, q, mode, fr):
        e.uc.mem_write(FILT + 0x28, bytes(16)); setf(FILT, fc, q, mode)
        x = sine(fr); y = run(FILT, x)
        a = x[-2048:].astype(float); b = y[-2048:].astype(float)
        return 20 * math.log10(max(1e-9, np.sqrt((b * b).mean())) / np.sqrt((a * a).mean()))
    def typ(k): e.call(nm['flt_set'] | 1, T, k)

    print('A) Typ 0 (Classic) = Original bitgleich')
    typ(0)
    x = (np.random.RandomState(3).randn(128 * 8) * 5000).clip(-32000, 32000).astype(np.int16)
    e.uc.mem_write(FILT2, bytes(0x80)); setf(FILT, 800, 2.0, 1); setf(FILT2, 800, 2.0, 1)
    e.uc.mem_write(FILT + 0x28, bytes(16))
    y1 = run(FILT, x); y2 = run(FILT2, x, 0x17514)
    check(np.array_equal(y1, y2), f'Classic: Ausgabe identisch mit FUN_00017514 ({int(np.abs(y1.astype(int) - y2).max())})')

    print('B) Frequenzgang (fc 1 kHz, Q 0.7)')
    res = {}
    for k, nm_ in ((0, 'Classic'), (1, 'Steep'), (2, 'Ladder'), (3, 'Band'), (4, 'MS-20'), (5, 'Vowel')):
        typ(k)
        res[k] = {m: [gain(1000, 0.7, m, fr) for fr in (125, 250, 1000, 4000, 8000)] for m in (1, 2)}
        print(f'   {nm_:8s} LP ' + ' '.join(f'{g:6.1f}' for g in res[k][1]) + '   HP ' + ' '.join(f'{g:6.1f}' for g in res[k][2]))
    c, s, l, b = res[0], res[1], res[2], res[3]
    check(abs(s[1][0]) < 1.5 and s[1][3] < c[1][3] - 9, f'Steep LP: Durchlass flach ({s[1][0]:.1f} dB), bei 4 kHz steiler als Classic ({s[1][3]:.1f} / {c[1][3]:.1f})')
    check(abs(s[2][4]) < 1.5 and s[2][1] < c[2][1] - 9, f'Steep HP: oben flach ({s[2][4]:.1f}), bei 250 Hz steiler ({s[2][1]:.1f} / {c[2][1]:.1f})')
    check(abs(l[1][0]) < 3 and l[1][4] < -40, f'Ladder LP: Durchlass ({l[1][0]:.1f} dB), 8 kHz < −40 ({l[1][4]:.1f})')
    check(abs(l[2][4]) < 3 and l[2][0] < -40, f'Ladder HP: oben ({l[2][4]:.1f}), 125 Hz < −40 ({l[2][0]:.1f})')
    check(abs(b[1][2]) < 1.5 and b[1][0] < -9 and b[1][4] < -9, f'Bandpass: Mitte 0 dB ({b[1][2]:.1f}), aussen gedaempft ({b[1][0]:.1f} / {b[1][4]:.1f})')
    m = res[4]
    check(abs(m[1][0]) < 1.5 and m[1][3] < -20 and abs(m[2][4]) < 1.5 and m[2][0] < -12, f'MS-20: LP {m[1][0]:.1f}/{m[1][3]:.1f}, HP {m[2][4]:.1f}/{m[2][0]:.1f}')
    typ(4); pk = gain(1000, 4.5, 1, 1000); check(pk > 6, f'MS-20 Resonanz: Spitze bei fc {pk:.1f} dB')
    typ(5); va = gain(5, 0.7, 1, 800); vi = gain(400, 0.7, 1, 800)   # Regler tief = A (F1 800 Hz), weiter oben = I (F1 270)
    check(va > vi + 6, f'Vowel: A hat 800 Hz, I nicht ({va:.1f} / {vi:.1f} dB)')
    typ(3)
    gn = gain(1000, 0.7, 2, 1000); gf = gain(1000, 0.7, 2, 125)
    check(gn < -20 and abs(gf) < 2, f'Notch: Mitte < −20 dB ({gn:.1f}), weit weg 0 dB ({gf:.1f})')

    print('C) volle Resonanz: stabil, begrenzt')
    for k in (1, 2, 3, 4, 5):
        typ(k); e.uc.mem_write(FILT + 0x28, bytes(16)); setf(FILT, 600, 5.0, 1)
        x = (np.random.RandomState(k).randn(128 * 30) * 9000).clip(-32000, 32000).astype(np.int16)
        y = run(FILT, x).astype(float)
        rms = np.sqrt((y[-1024:] ** 2).mean())
        check(200 < rms < 30000, f'Typ {k}: Q 5, Rauschen → Ausgang begrenzt (RMS {rms:.0f})')
    typ(2); setf(FILT, 400, 5.0, 1); y = run(FILT, np.zeros(128 * 20, dtype=np.int16))
    check(np.abs(y[-512:]).max() < 32000, f'Ladder Q 5 ohne Eingang: kein Haengen am Anschlag ({np.abs(y[-512:]).max()})')

    print('D) Moduswechsel LP → HP: Ueberblendung ohne Sprung')
    typ(2); setf(FILT, 1000, 0.7, 1); x = sine(300, 128 * 10); run(FILT, x)
    setf(FILT, 1000, 0.7, 2, prev=1); y = run(FILT, sine(300, 256))
    check(np.abs(np.diff(y[:128].astype(int))).max() < 2000, f'Block mit Ueberblendung: groesster Schritt {np.abs(np.diff(y[:128].astype(int))).max()}')

    print('E) Rechenzeit je Block (Befehle, 128 Werte)')
    cnt = [0]
    h = e.uc.hook_add(UC_HOOK_CODE, lambda uc, a, s, u: cnt.__setitem__(0, cnt[0] + 1))
    for k in (1, 2, 3, 4, 5):
        typ(k); setf(FILT, 1000, 2.0, 1); cnt[0] = 0; run(FILT, sine(500, 128))
        print(f'   Typ {k}: {cnt[0]} Befehle/Block ({cnt[0] / 128:.0f} je Wert)'); check(cnt[0] < 128 * 110, f'Typ {k}: zu langsam')
    typ(0); cnt[0] = 0; run(FILT, sine(500, 128)); print(f'   Classic: {cnt[0]} Befehle/Block')
    e.uc.hook_del(h)

    print('F) engines.cfg: F=Spur:Typ')
    typ(2); buf = 0x2002FA00; e.uc.mem_write(buf, bytes(64))
    n = e.call(nm['flt_cfg_write'] | 1, buf, 0, 64); line = bytes(e.uc.mem_read(buf, n)).decode()
    check(line == f'F={T + 1}:2\n', f'Zeile {line!r}')
    e.call(nm['flt_cfg_reset'] | 1); check(e.call(nm['flt_type'] | 1, T) == 0, 'Reset → Classic')
    e.uc.mem_write(buf, b'F=2:3,5:1'); e.call(nm['flt_cfg_line'] | 1, buf, 9)
    check(e.call(nm['flt_type'] | 1, 1) == 3 and e.call(nm['flt_type'] | 1, 4) == 1, 'Zeile gelesen: Spur 2 Band, Spur 5 Steep')
    e.call(nm['flt_cfg_reset'] | 1)

    print('G) Filter-Paarseite: Encoder waehlt den Typ, Anzeige')
    e.w32(0x1FFF9800 + 0xAC + 4 * T, saved_node)
    e.w32(0x1FFF4518, 0); f.view(False)
    f.step_page(2, 3, -4000, 6000); f.tick()
    names = ['classic', 'steep', 'ladder', 'band', 'ms20', 'vowel']
    for k in range(6):
        if k: e.call(nm['sv_enc_hook'] | 1, UI, 0, 1); fr = f.tick()
        else: fr = f.tick()
        save_png(fr, os.path.join(SCREENS, f'43_filter_{names[k]}.png'))
        check(e.call(nm['flt_type'] | 1, T) == k, f'Encoder +{k}: Typ {e.call(nm["flt_type"] | 1, T)}')
    e.call(nm['sv_enc_hook'] | 1, UI, 0, 1); f.tick()
    check(e.call(nm['flt_type'] | 1, T) == 5, 'am Ende stehen bleiben')
    f.step_page(2, 3, 4000, 6000); fr = f.tick(); save_png(fr, os.path.join(SCREENS, '43_filter_notch.png'))
    e.call(nm['sv_enc_hook'] | 1, UI, 0, -1); f.tick()
    check(e.call(nm['flt_type'] | 1, T) == 4, 'Encoder −: eine Raste zurueck')
    dirty = e.r32(nm['sv_dirty_flag'] and e.call(nm['sv_dirty_flag'] | 1))
    check(dirty != 0, f'Speichern angestossen (sv dirty {dirty})')
    f.step_page(0, 1, 7600, -3000); f.tick()
    e.call(nm['sv_enc_hook'] | 1, UI, 0, 1); f.tick()
    check(e.call(nm['flt_type'] | 1, T) == 4, 'andere Seite (Volume/Pan): Encoder aendert den Filtertyp nicht')
    print(f'{emu_flow.checks} Pruefungen, {emu_flow.fails} Fehler'); sys.exit(1 if emu_flow.fails else 0)
if __name__ == '__main__': main()
