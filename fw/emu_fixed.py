#!/usr/bin/env python3
'''056: Engine „Fixed“ im echten Firmware-Code (Audio-Steps vt 0xAA338, Pattern vt 0xAA500, Spuren vt 0xA9D90).
Abläufe: Menü (einheitlich / gemischt mit Anzahl), Auswahl, neuer Step, Sample an einem Step ändern → alle,
Randomize mit verschiedenen Samples → Spur-Sample gewinnt, Wiedergabe, Pattern-Wechsel, Modus bleibt (Klemme).'''
import os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_slicer import Rig, syms, load_ppf, PAT0, CTX, EV
checks = fails = 0
def check(c, m):
    global checks, fails
    checks += 1
    if not c: fails += 1; print('  FEHLER', m)
    else: print('  ok   ', m)
SEL = 0x1FFF450C; SL = 0x1FFF9800; SV = 0x1FFFB940; PAT1 = 0x2000E060; DEFSTEP = 0x2002A000
T = 2

def main():
    nm = syms(); img = load_ppf(sys.argv[1])
    r = Rig(img, True, nm, track=T); e = r.e
    e.heap = max(e.heap, 0x2002B000)   # fx_t (~3 KB) nicht ueber den Standard-Step
    for p in (PAT0, PAT1):
        e.w32(p, 0xAA500)
        for t in range(8): e.w32(p + 0x10 + t * 0xBA8, 0xA9D90)
    for p in (PAT0, PAT1):                                # alle 64 Steps leer wie am Geraet
        for i in range(64):
            a = p + 0x10 + T * 0xBA8 + 0x128 + 42 * i; e.uc.mem_write(a, bytes(42)); e.w32(a, 0xAA338)
    e.w32(SEL + 0x5C, PAT0)
    def stp(i, pat=PAT0, t=T): return pat + 0x10 + t * 0xBA8 + 0x128 + 42 * i
    def put(i, smp, pat=PAT0, extra=None):
        r.step = stp(i, pat); v = {9: smp, 6: 60, 0: 7600}
        if extra: v.update(extra)
        r.write_step(v)
    def smp(i, pat=PAT0):
        a = stp(i, pat); return struct.unpack('<h', e.uc.mem_read(a + 4 + r.offs[9], 2))[0] if r.offs[9] != 255 else None
    def on(i, pat=PAT0): return (e.uc.mem_read(stp(i, pat) + 0x29, 1)[0] & 0x80) != 0
    # Vorlage (Standard-Step): Sample 9
    keep = r.step; r.step = DEFSTEP; r.write_step({9: 9, 6: 60}); r.step = keep
    e.w32(SEL + 0x7C, DEFSTEP)
    if e.r32(SV) == 0: e.call(nm['sv_poll'] | 1)
    print('sv magic', hex(e.r32(SV)))
    sv_smp = lambda t=T: struct.unpack('<h', e.uc.mem_read(SV + 0x34 + 2 * t, 2))[0] - 1
    names = lambda lst, n: [e.uc.mem_read(e.r32(lst + 4 * k), 40).split(b'\0')[0].decode() for k in range(n)]
    OUT = 0x20030000; CUR = 0x20030010; NK = 0x20030020
    GRAN = 'sl_is_granular' in nm and e.call(nm['sl_is_granular'] | 1, 9) == 1
    KINDS = ['Normal', 'Slicer'] + (['Granular'] if GRAN else []); NB = len(KINDS)
    BASE = 0x20030080
    for k, nm_ in enumerate(KINDS): e.uc.mem_write(NK + 12 * k, nm_.encode() + b'\0'); e.w32(BASE + 4 * k, NK + 12 * k)
    def menu(t=T, cur=0):
        e.w32(CUR, cur)
        n = e.call(nm['fx_menu'] | 1, t, BASE, NB, OUT, CUR)
        return names(e.r32(OUT), n)

    print('A) Menue Engines')
    for i in (0, 4, 8): put(i, 7)
    l = menu()
    check(l == KINDS + ['Fixed'], f'einheitlich (3× Sample 7): ein Eintrag „Fixed“ ({l})')
    put(12, 3)
    l = menu()
    check(len(l) == NB + 2 and l[NB] == 'Fixed Sample 8 (3)' and l[NB + 1] == 'Fixed Sample 4 (1)',
          f'gemischt: „Fixed <Name> (Anzahl)“, haeufigste zuerst ({l})')

    print('B) Auswahl (zweiter Eintrag = Sample der Minderheit)')
    MK = 0x1FFFB840
    for t in range(8): e.w32(MK + 4 * t, 0)
    e.w32(MK + 4 * T, NB + 1); e.call(nm['sl_kind_apply'] | 1)
    check(e.r32(SL + 4 + 4 * T) == 12, f'Modus Fixed (12) ({e.r32(SL + 4 + 4 * T)})')
    e.w32(MK + 4 * 5, 7); e.call(nm['sl_kind_apply'] | 1)
    check(e.r32(SL + 4 + 4 * 5) == 0, 'Menuewert ohne gebaute Liste (Spur 6) wird ignoriert'); e.w32(MK + 4 * 5, 0)
    check([smp(i) for i in (0, 4, 8, 12)] == [3, 3, 3, 3] and sv_smp() == 3, f'alle Steps + Spur = Sample 3 ({[smp(i) for i in (0, 4, 8, 12)]}, {sv_smp()})')
    e.call(nm['sl_kind_apply'] | 1)
    put(4, 5); e.call(nm['sl_kind_apply'] | 1)
    check(smp(4) == 5, 'Menue-Callback einer anderen Spur wendet die Auswahl nicht erneut an')
    put(4, 3)
    l = menu(cur=NB)
    check(l == KINDS + ['Fixed'], f'schon Fixed: nur „Fixed“ ({l})')
    e.w32(MK + 4 * T, NB); e.call(nm['sl_kind_apply'] | 1)

    print('C) Hauptschleife')
    poll = lambda: e.call(nm['fx_poll'] | 1)
    poll()
    put(20, 9); poll()
    check(smp(20) == 3 and sv_smp() == 3, f'neuer Step mit Vorlagen-Sample 9 → Spur-Sample 3 ({smp(20)})')
    e.uc.mem_write(stp(8) + 4 + r.offs[9], struct.pack('<h', 5)); poll()
    check([smp(i) for i in (0, 4, 8, 12, 20)] == [5] * 5 and sv_smp() == 5, f'Sample an einem Step → alle 5 ({[smp(i) for i in (0, 4, 8, 12, 20)]}, Spur {sv_smp()})')
    e.uc.mem_write(stp(0) + 4 + r.offs[9], struct.pack('<h', 1)); e.uc.mem_write(stp(4) + 4 + r.offs[9], struct.pack('<h', 2)); poll()
    check([smp(i) for i in (0, 4, 8)] == [5] * 3 and sv_smp() == 5, f'Randomize (verschiedene) → Spur-Sample bleibt ({[smp(i) for i in (0, 4, 8)]})')
    e.uc.mem_write(stp(0) + 4 + r.offs[9], struct.pack('<h', 6)); e.uc.mem_write(stp(4) + 4 + r.offs[9], struct.pack('<h', 6)); poll()
    check([smp(i) for i in (0, 4, 8, 12)] == [6] * 4 and sv_smp() == 6, 'zwei gehaltene Steps auf dasselbe Sample → alle')
    e.uc.mem_write(stp(30) + 0x29, b'\x00'); poll()
    check(smp(0) == 6, 'aus/leer: keine Aenderung')

    print('D) Wiedergabe')
    e.uc.mem_write(stp(8) + 4 + r.offs[9], struct.pack('<h', 9))   # vor dem naechsten poll
    v = e.call(nm['sl_param_hook'] | 1, stp(8), 9, CTX, EV)
    check(v == 6, f'Parameter 9 beim Abspielen = Spur-Sample ({v})')
    e.w32(SL + 4 + 4 * T, 0)
    v = e.call(nm['sl_param_hook'] | 1, stp(8), 9, CTX, EV)
    check(v == 9, f'Normal: Step-Sample ({v})')
    e.w32(SL + 4 + 4 * T, 12)
    e.uc.mem_write(stp(8) + 4 + r.offs[9], struct.pack('<h', 6))

    print('E) Pattern-Wechsel, Klemme')
    for i in (1, 2): put(i, 8, pat=PAT1)
    e.w32(SEL + 0x5C, PAT1); poll()
    check(smp(1, PAT1) == 6 and smp(2, PAT1) == 6 and sv_smp() == 6, f'anderes Pattern: angeglichen ({smp(1, PAT1)}, {smp(2, PAT1)})')
    e.w32(SEL + 0x5C, PAT0)
    e.call(nm['sl_poll'] | 1)
    check(e.r32(SL + 4 + 4 * T) == 12, 'sl_poll klemmt Fixed nicht weg')
    print(f'{checks} Pruefungen, {fails} Fehler')
    sys.exit(1 if fails else 0)

if __name__ == '__main__':
    main()
