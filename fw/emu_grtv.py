#!/usr/bin/env python3
'''0.3: Spurwerte auf Granular-Spuren (Nutzerentscheidung 08.12.): Steps tragen nur Start, Position (Sample Start) und Note.
Filter, Resonanz, Volume, Pan, Bit Depth, Overdrive, Delay, Reverb, Size (Sample End), Microtune, Attack, Decay gelten
fuer die ganze Spur. Echter Trigger-Pfad (MidiTrack_triggerStep → resolveEvent → sl_begin / sl_param_hook → Slots).
Nachgestellt: Geraetetest 08.12. – HP nur kurz hoerbar, der naechste Step setzt seinen eigenen Cutoff.'''
import os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_slicer import Rig, syms, load_ppf
checks = fails = 0
def check(c, m):
    global checks, fails
    checks += 1
    if not c: fails += 1; print('  FEHLER', m)
    else: print('  ok   ', m)
SL = 0x1FFF9800
T = 2

def main():
    nm = syms(); img = load_ppf(sys.argv[1])
    r = Rig(img, True, nm, track=T); e = r.e
    e.heap = max(e.heap, 0x2002B000)
    frames = 20000
    r.set_sample(frames, gen=[(i * 37) % 2000 - 1000 for i in range(frames)])
    src1 = lambda slot: struct.unpack('<h', e.uc.mem_read(r.slot(slot) + 2, 2))[0] if hasattr(r, 'slot') else None
    vt = r.vt
    slot = lambda i: e.call(e.r32(vt + 0x18), r.node, i)
    s1 = lambda i: struct.unpack('<h', e.uc.mem_read(slot(i) + 2, 2))[0]
    HAVE = 'gtv_set' in nm

    print('A) Nachstellen: Granular-Spur, Step mit Filter aus, Knob setzt HP (Vorhoeren)')
    r.set_mode(T, 9)
    r.trigger({10: 0x2000, 2: 0, 6: 60})
    check(s1(1) == 0, f'Step: Cutoff-Slot = 0 ({s1(1)})')
    e.call(0x14601, slot(1), 1, 3000)                     # wie sl_preview_params nach Knob-Dreh
    check(s1(1) == 3000, 'Vorhoeren: Cutoff-Slot = 3000 (HP hoerbar)')
    if HAVE: e.call(nm['gtv_set'] | 1, T, 2, 3000)        # 0.3: Knob in View setzt den Spurwert
    r.trigger({10: 0x2000, 2: 0, 6: 60})
    if not HAVE:
        check(s1(1) == 3000, f'naechster Step: HP bleibt ({s1(1)}) – ohne Spurwerte erwartet FEHLER')
    else:
        check(s1(1) == 3000, f'naechster Step mit Cutoff 0: Spurwert 3000 bleibt ({s1(1)})')
        print('B) Spurwerte')
        r.trigger({10: 0x5000, 6: 60})
        check(s1(1) == 3000, f'Step ohne Cutoff: Spurwert ({s1(1)})')
        check(s1(8) == 0x5000, f'Position kommt vom Step ({s1(8):#x})')
        e.call(nm['gtv_set'] | 1, T, 13, 2500)            # Attack
        r.trigger({10: 0x1000, 13: 100, 6: 64})
        check(s1(10) == 2500, f'Attack: Spurwert statt Step ({s1(10)})')
        print('B2) 10.12.: Step-Locks (freie Maskenbits 22…30): gelockte Gruppe kommt vom Step, Rest von der Spur')
        ws = r.write_step
        def trig_lk(vals, lk):
            def w(v):
                ws(v); m = struct.unpack('<I', e.uc.mem_read(r.step + 0x26, 4))[0] | (lk << 22)
                e.uc.mem_write(r.step + 0x26, struct.pack('<I', m))
            r.write_step = w
            try: r.trigger(vals)
            finally: r.write_step = ws
        trig_lk({10: 0x1000, 2: -2000, 13: 100, 6: 60}, 1 << 4)            # Gruppe 1 = Filter gelockt
        check(s1(1) == -2000 and s1(10) == 2500, f'Filter-Lock: Cutoff vom Step ({s1(1)}), Attack weiter Spur ({s1(10)})')
        trig_lk({10: 0x1000, 2: -2000, 13: 100, 6: 60}, 1 << 6)            # Gruppe 3 = Envelope gelockt
        check(s1(1) == 3000 and s1(10) == 100, f'Envelope-Lock: Attack vom Step ({s1(10)}), Cutoff Spur ({s1(1)})')
        trig_lk({10: 0x1000, 2: -2000, 6: 60}, 3)                          # Length-Lock (+1 = 3 → 1/4)
        check(e.uc.mem_read(e.call(nm['gr_cfg'] | 1, T) + 16, 1)[0] == 3 and s1(1) == 3000, 'Length-Lock: sl_begin merkt Length+1 = 3, Klang Spur')
        r.trigger({10: 0x1000, 2: -2000, 6: 60})
        check(e.uc.mem_read(e.call(nm['gr_cfg'] | 1, T) + 16, 1)[0] == 0 and s1(1) == 3000, 'ohne Lock: nichts gemerkt, Spurwerte')
        e.call(nm['gtv_reset'] | 1)
        r.trigger({10: 0x1000, 2: -1500, 6: 60})
        check(s1(1) == -1500, f'ohne Spurwert: erster Step legt ihn fest ({s1(1)})')
        r.trigger({10: 0x1000, 2: 0, 6: 60})
        check(s1(1) == -1500, f'… und er bleibt ({s1(1)})')
        print('C) Normal-Spur unveraendert')
        r.set_mode(T, 0)
        r.trigger({10: 0x1000, 2: 0, 6: 60})
        check(s1(1) == 0, f'Normal: Step-Cutoff ({s1(1)})')
        r.set_mode(T, 9)
        print('D) engines.cfg')
        e.call(nm['gtv_reset'] | 1)
        e.call(nm['gtv_set'] | 1, T, 2, 3000); e.call(nm['gtv_set'] | 1, T, 0, 7000 - 0x10000 + 0x10000)
        B = 0x20031000
        e.uc.mem_write(B, bytes(256))
        n = e.call(nm['gtv_cfg_write'] | 1, B, 0, 256)
        txt = bytes(e.uc.mem_read(B, n)).decode()
        check(txt == 'V3=0:7000,2:3000\n', f'Zeile {txt!r}')
        e.call(nm['gtv_reset'] | 1)
        L = b'V3=0:7000,2:-1200'; e.uc.mem_write(B, L)
        ok = e.call(nm['gtv_cfg_line'] | 1, B, len(L))
        V = 0x20031200
        h = e.call(nm['gtv_has'] | 1, T, 2, V)
        check(ok == 1 and h == 1 and struct.unpack('<i', e.uc.mem_read(V, 4))[0] == -1200, 'Zeile gelesen (-1200)')
        L = b'V9=0:1'; e.uc.mem_write(B, L)
        check(e.call(nm['gtv_cfg_line'] | 1, B, len(L)) == 1 and e.call(nm['gtv_has'] | 1, 8, 0, V) == 0, 'falsche Spur wird verworfen')
        L = b'V3=6:5'; e.uc.mem_write(B, L); e.call(nm['gtv_cfg_line'] | 1, B, len(L))
        check(e.call(nm['gtv_has'] | 1, T, 6, V) == 0, 'Note ist kein Spurwert')
    print(f'{checks} Pruefungen, {fails} Fehler')
    sys.exit(1 if fails else 0)

if __name__ == '__main__':
    main()
