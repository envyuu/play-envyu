#!/usr/bin/env python3
"""0.3: Hauptseite (mainpage.c) im echten View-Weg: sv_poll -> mp_view -> wv_kb -> wv_draw -> mp_draw.
Normale Spur und Slicer, 2 Reiter = obere/untere Knob-Belegung (alt_focus), Werte der Vorlage bzw. des gehaltenen Steps,
Funktions-Knobs (Master/Tempo/Random/Track Length) → Firmware-Anzeige, Lesekopf, kein Dauer-Neuzeichnen, Granular unberuehrt.
Bilder screens/50_main_*.png."""
import os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_display import Disp, syms, load_ppf, SDRAM, WV, ARGS, RECS, VIEW, SCREENS
from emu_slicer import PAT0
from klick_mess import render
from eve_emu import save_png, rom_width
import numpy as np
checks = fails = 0
def check(c, m):
    global checks, fails
    checks += 1
    if not c: fails += 1; print('  FEHLER', m)
    else: print('  ok   ', m)
ED = 0x20024000; UI = 0x20024400; S8 = 0x20024800; SEQ = 0x20025000; SCR = 0x20028000; SEL = 0x1FFF450C; SL = 0x1FFF9800; T = 1
BUF = 0x2002B000; DEFSTEP = 0x2002BA00; SV = 0x1FFFB940; MS = 0x20000D7C; MP = SV + 0x14
TOP = ['Note', 'Sample', 'Reverb', 'Chance', 'Volume', 'Start', 'Drive', 'Cutoff', 'Attack', 'Repeat', 'Move']
BOT = ['Tune', 'Folder', 'Delay', 'Action', 'Pan', 'End', 'Bits', 'Reso', 'Decay', 'Rpt Grid', 'Micro']
def main():
    nm = syms(); img = load_ppf(sys.argv[1]); d = Disp(img, True, nm); e = d.e
    assert e.heap <= BUF, hex(e.heap); e.heap = 0x2002BD00
    L = 88200
    sig = np.zeros(L)
    for k in range(8):
        s0 = k * L // 8; n = L // 8; sig[s0:s0 + n] = np.exp(-np.arange(n) / 2500) * np.sin(np.arange(n) * 0.05)
    e.uc.mem_write(SDRAM, np.clip(sig * 30000, -32767, 32767).astype('<i2').tobytes())
    d.set_sample(7, SDRAM, L); e.uc.mem_write(RECS + 0x38 * 7 + 0x14, b'Loop 01\0')
    d.rig.track = T; d.rig.step = PAT0 + 0x10 + T * 0xBA8 + 0x128 + 42 * 5
    d.rig.set_mode(T, 0)                                       # normale Spur
    full0 = {0: 7600, 1: 0, 2: 0, 3: 0, 4: 16, 5: 0, 6: 60, 7: 0, 8: 0, 9: 7, 10: 0x1000, 11: 0x6000, 12: 0, 13: 1500, 14: 3000}
    d.rig.write_step(dict(full0))
    e.uc.mem_write(DEFSTEP, bytes(e.uc.mem_read(d.rig.step, 42)))
    keep = d.rig.step
    def setdef(**kw):
        d.rig.step = DEFSTEP; v = dict(full0); v.update({int(k[1:]): x for k, x in kw.items()}); d.rig.write_step(v); d.rig.step = keep
    setdef()
    for a in (0x20AC0, 0x210E8, 0x1F180, 0x2073C, 0x208C0, 0x2141C, 0x20B34, 0x20F54, 0x2A74C): e.stub(a)
    e.stub(0x3B088); e.stub(0x2FF2C); e.stub(0x2CF5C, ret=0)
    e.call(0x22035)
    e.w32(0x1FFF6994, ED); e.w32(ED, 0xA5A54); e.w32(ED + 4, 0x20024C00); e.w32(ED + 8, SEL); e.uc.mem_write(ED + 0x18, b'\x01')
    e.w32(UI + 8, S8); e.w32(S8 + 0x2FC, 0); e.w32(UI + 0xC, SEQ); e.w32(SEQ + 0x24B4, ED); e.w32(SEQ + 0x24B8, 0x1FFF7918); e.w32(SEQ + 0xC, SCR)
    e.w32(SCR, VIEW); e.w32(SCR + 4, VIEW + 4); e.w32(SCR + 0xBF * 4, VIEW); e.w32(SCR + 0xC0 * 4, VIEW)
    e.w32(SEL + 4, BUF); e.w32(BUF + 0x800, 0); e.w32(SEL + 0xC, 1 << T); e.w32(SEL + 0x7C, DEFSTEP); e.w32(SEL + 0x5C, 0)
    e.uc.mem_write(SEL + 0x84, b'\x00'); e.w32(SEL + 0x130, 0x1FFF7918); e.w32(SEL + 0x60, ARGS + 0x400); e.w32(ARGS + 0x400, VIEW)
    MVT = 0x2002B900; e.w32(SEL + 0x64, MVT - 0x40); e.w32(MVT - 0x40, MVT); e.w32(MVT + 8, 0xFFE91); e.stub(0xFFE90, ret=0)
    e.w32(MS, 100000)
    tr = PAT0 + 0x10 + T * 0xBA8; e.w32(tr + 0x88, d.rig.node); e.w32(tr + 0x8C, 0x20020300); e.w32(tr + 0x90, T)
    e.w32(0x20020300, 0x20020380); e.w32(0x20020380 + 0x10, 0xFFE81); e.stub(0xFFE80, ret=0x200203C0)
    e.uc.mem_write(0x200203C0, bytes(16))
    e.w32(SL + 0xAC + 4 * T, d.rig.node)                      # Stimme der Spur bekannt (Lesekopf)
    CTL = 0x2002A280; e.w32(CTL + 0xB80, UI); e.w32(0x200004A0, CTL)   # g_controls → UI-Zuhoerer (alt_focus vor dem ersten Knob)
    def knob(k, dl=1): e.call(nm['sv_knob_hook'] | 1, UI, k, dl & 0xFFFFFFFF)
    def tick(ms=25):
        e.w32(MS, e.r32(MS) + ms)
        e.call(nm['sv_poll'] | 1)
        for _ in range(300):
            e.call(nm['wv_poll'] | 1)
            if e.r32(WV + 0x0C) == 0: break
        d.pump(); return d.eve.frames[-1]
    wide = []
    def texts(ms=200):
        e.w32(MS, e.r32(MS) + ms); e.call(nm['wv_redraw'] | 1)
        n_ = len(d.eve.romtext); fr = tick()
        for r in d.eve.romtext[n_:]:                           # 10.12.: Felder mit echter Fontbreite (Feld 59 px)
            x, y, f, o, tx_ = r
            if f in (26, 27) and not (60 <= y <= 126) and x > 24 and rom_width(f, tx_) > 58: wide.append((tx_, f, rom_width(f, tx_)))
        return fr, [r[4] for r in d.eve.romtext[n_:]]
    act = lambda: e.call(nm['mp_active'] | 1)
    alt = lambda a: e.w32(VIEW + 200, a)
    frames = lambda: e.r32(MP + 16)

    print('A) Normale Spur in View: Hauptseite, Reiter MAIN = obere Belegung')
    tick(4000); fr, tx = texts()
    check(act() == 1, 'mp_active auf normaler Spur in View')
    check(all(n in tx for n in TOP), f'alle 11 Felder MAIN ({[n for n in TOP if n not in tx]} fehlen)')
    check('MAIN'[0] in tx and 'ALT'[0] in tx, 'Reiter-Buchstaben links')
    check('Loop 01' in ' '.join(tx) or any('Loop' in x for x in tx), f'Sample-Feld zeigt den Namen ({[x for x in tx if "Loop" in x]})')
    e.uc.mem_write(RECS + 0x38 * 7 + 0x14, b'Amen Break Full 170bpm\0'); setdef(i13=1501); _, tl = texts()
    check('Amen Break Full 170bpm' in tl, f'10.12.: langer Sample-Name voll in der Mitte ({[x for x in tl if "Amen" in x]})')
    check(any(x.startswith('Amen') and x.endswith('..') for x in tl), f'Sample-Feld gekuerzt mit ".." ({[x for x in tl if "Amen" in x]})')
    fl, _ = texts(); save_png(fl, os.path.join(SCREENS, '50_main_g_langer_name.png'))
    e.uc.mem_write(RECS + 0x38 * 7 + 0x14, b'Loop 01\0'); setdef()
    save_png(fr, os.path.join(SCREENS, '50_main_a.png'))
    z = fr[66:122, 30:314].astype(int); grey = (abs(z[:, :, 0] - z[:, :, 1]) < 4) & (z[:, :, 0] > 0x10)
    check(grey.sum() > 500, f'Waveform in der Mitte ({int(grey.sum())} Px)')
    hi_ = ((z[:, :, 0] > 0x70) & (z[:, :, 0] < 0xA0) & (abs(z[:, :, 0] - z[:, :, 2]) < 4)).sum(axis=0)
    xs = [i for i in range(len(hi_)) if hi_[i] > 2]
    x0e, x1e = 0x1000 * 288 // 0x7FFF - 2, 0x6000 * 288 // 0x7FFF - 2
    check(xs and abs(xs[0] - x0e) < 6 and xs[-1] <= x1e + 3 and xs[-1] > x1e - 40, f'gespielter Bereich Start…End hell ({xs[:1]}…{xs[-1:]}, erwartet {x0e}…{x1e})')
    print('B) Reiter ALT = untere Belegung (linke Taste unten = alt_focus der Firmware)')
    alt(1); fr2, tx2 = texts()
    check(all(n in tx2 for n in BOT), f'alle 11 Felder ALT ({[n for n in BOT if n not in tx2]} fehlen)')
    check('Note' not in tx2, 'obere Belegung weg')
    save_png(fr2, os.path.join(SCREENS, '50_main_b_alt.png')); alt(0)
    print('C) Werte folgen der Vorlage (Knobs in View aendern sie) und dem gehaltenen Step')
    _, t0 = texts(); setdef(i13=6000, i2=-5000); _, t1 = texts()
    check(t0 != t1, 'Attack/Cutoff der Vorlage geaendert → Anzeige neu')
    f0 = frames(); [tick() for _ in range(20)]; f1 = frames()
    check(f1 - f0 <= 1, f'Ruhe: kein Dauer-Neuzeichnen ({f1 - f0} Bilder in 20 Durchlaeufen)')
    a_before = struct.unpack('<h', e.uc.mem_read(DEFSTEP + 4 + d.rig.offs[13], 2))[0]
    tick(); knob(12, 3); a_after = struct.unpack('<h', e.uc.mem_read(DEFSTEP + 4 + d.rig.offs[13], 2))[0]
    st_a = struct.unpack('<h', e.uc.mem_read(keep + 4 + d.rig.offs[13], 2))[0]
    check(a_after > a_before and st_a == 1500, f'Regel 05.11.: Knob in View aendert nur die Vorlage (Attack {a_before} → {a_after}), gesetzter Step bleibt ({st_a})')
    check(e.uc.mem_read(MP + 2, 1)[0] == 13, f'Fokus auf Knob 12 ({e.uc.mem_read(MP + 2, 1)[0]})')
    fr3, _ = texts(); save_png(fr3, os.path.join(SCREENS, '50_main_c_fokus.png'))
    print('C2) Gehaltener Step: Seite zeigt dessen Werte')
    d.rig.step = keep; v_ = dict(full0); v_[13] = 9000; d.rig.write_step(v_)
    PROXY = 0x2002F000; e.uc.mem_write(PROXY, bytes(e.uc.mem_read(keep, 42)))
    e.w32(ED + 0x88, 1 << (16 * (T & 1) + 5)); e.uc.mem_write(SEL + 0x84, b'\x01'); e.w32(SEL + 0x80, PROXY)
    e.stub(0x2C37C, ret=keep)
    _, th = texts()
    check('90.0%' in th, f'Attack des gehaltenen Steps 90 % ({[x for x in th if x.endswith("%")]})')
    e.w32(ED + 0x88, 0); e.uc.mem_write(SEL + 0x84, b'\x00'); _, tn = texts()
    check('90.0%' not in tn, 'losgelassen: wieder die Vorlage')
    print('D) Funktions-Knobs: Tempo → Firmware-Anzeige, naechster Knob → Seite zurueck')
    knob(5, 1); tick(); tick(300); tick()
    check(act() == 0, 'Tempo gedreht: Seite weicht der Firmware-Anzeige')
    knob(6, 1)
    check(e.uc.mem_read(MP + 2, 1)[0] == 7, f'Review 10.12.: Fokus folgt dem Knob auch waehrend der Firmware-Anzeige ({e.uc.mem_read(MP + 2, 1)[0]})')
    tick(300); tick()
    check(act() == 1, 'anderer Knob: Seite wieder da')
    print('E) Lesekopf beim Abspielen')
    d.rig.trigger(dict(full0)); render(d.rig, 30); fr4 = tick(40); fr4 = tick(40)
    px = e.r32(MP + 24)
    check(px > 0, f'Lesekopf-Pixel gesetzt ({px})')
    col = fr4[82:122, 28 + px - 1]
    check(int(((col[:, 0] > 0xF0) & (col[:, 1] > 0xF0)).sum()) > 30, 'weisse Linie am Lesekopf')
    save_png(fr4, os.path.join(SCREENS, '50_main_d_play.png'))
    f0 = frames()
    for _ in range(6): render(d.rig, 4); tick(40)
    f1 = frames()
    check(f1 - f0 >= 2, f'beim Abspielen laufend neu ({f1 - f0} Bilder)')
    print('E2) 15.12. (Geraet: Lesekopf stand beim Drehen lange): Lesekopf laeuft auch waehrend gedreht wird')
    d.rig.trigger(dict(full0)); render(d.rig, 4); tick(40)
    pxs = []
    for i in range(40):
        render(d.rig, 2); knob(12, 1 if i % 2 == 0 else -1); tick(20); pxs.append(e.r32(MP + 24))
    moves = sum(1 for a_, b_ in zip(pxs, pxs[1:]) if a_ != b_)
    check(moves >= 12, f'Lesekopf bewegt sich beim Drehen ({moves} Schritte in 40 Durchlaeufen à 20 ms, Pixel {pxs[0]}…{pxs[-1]})')
    d.rig.e.uc.mem_write(d.rig.node + 0xD8 + 0x18, b'\x00'); tick(40); tick(40)
    print('F) Slicer-Spur: Slices, eigene Feldbedeutungen')
    d.rig.set_mode(T, 4); setdef(); tick(300)
    for ev in (0, 1): e.call(nm['sv_kb_hook'] | 1, ED, 1, 3, ev)   # Pad 4 → Slice 4
    tick(300); fr5, tx5 = texts()
    check(act() == 1, 'mp_active auf Slicer-Spur')
    check('Slices' in tx5 and 'Offset' in tx5 and 'Start' in tx5, f'Slicer-Felder MAIN: Slices/Offset/Start ({[x for x in tx5 if x in ("Slices", "Offset", "Start", "Cut")]})')
    z5 = fr5[80:86, 28:316].astype(int); ticks = int(((abs(z5[:, :, 0] - 0x4A) < 6)).any(axis=0).sum())
    check(ticks >= 8, f'Slice-Grenzen oben ({ticks} Spalten)')
    check('4/16' in tx5, f'Review 10.12.: Slice-Nummer 4/16 sichtbar ({[x for x in tx5 if "/" in x]})')
    sl4 = fr5[86:118, 28 + 3 * 288 // 16 + 2: 28 + 4 * 288 // 16 - 2].astype(int); sl1 = fr5[86:118, 30:28 + 288 // 16 - 2].astype(int)
    check(sl4[:, :, 0].max() > sl1[:, :, 0].max(), f'gewaehlter Slice heller als Slice 1 ({sl4[:, :, 0].max()} > {sl1[:, :, 0].max()})')
    save_png(fr5, os.path.join(SCREENS, '50_main_e_slicer.png'))
    alt(1); fr6, tx6 = texts()
    check('Gate' in tx6 and 'Mode' in tx6 and 'Grid' in tx6, f'Slicer ALT: Gate/Mode/Grid ({[x for x in tx6 if x in ("Gate", "Mode", "Grid")]})')
    save_png(fr6, os.path.join(SCREENS, '50_main_f_slicer_alt.png')); alt(0)
    import unicorn.arm_const as A
    thr = [0x4000]; e.stub(nm['sv_beat_thr'] & ~1, cb=lambda em: em.uc.reg_write(A.UC_ARM_REG_R0, thr[0]))
    e.uc.mem_write(MP + 2, bytes([11])); fr7, _ = texts()   # Fokus Sensitivity (Knob 10 oben), Beat-Modus mit Schwelle
    wl = [int((fr7[y, 40:300, 0] >= 0xF0).sum()) for y in range(64, 124)]
    check(max(wl) > 200, f'Beat: Schwelle als Linie im Bild ({max(wl)} px)')
    save_png(fr7, os.path.join(SCREENS, '50_main_h_schwelle.png'))
    e.uc.mem_write(MP + 2, bytes([0])); thr[0] = 0; fr8, _ = texts()
    check(max(int((fr8[y, 40:300, 0] >= 0xF0).sum()) for y in range(64, 124)) < 200, 'ohne Fokus keine Schwellenlinie')
    print('G) Granular-Spur: Granular-Seite, nicht die Hauptseite')
    d.rig.set_mode(T, 9); e.call(nm['fx_poll'] | 1); tick(300); tick()
    check(act() == 0, 'Granular: Hauptseite aus')
    check(e.call(nm['gp_active'] | 1) == 1, 'Granular-Seite aktiv')
    d.rig.set_mode(T, 0); tick(300); tick()
    check(act() == 1, 'zurueck auf Normal: Hauptseite wieder')
    print('I) Infozeile (Nutzer 10.12.): angefasster Knob ausgeschrieben + Partner der anderen Ebene, bleibt stehen')
    def line(k=None):
        if k is not None: e.call(nm['sv_touch_hook'] | 1, UI, k, 0)
        e.w32(MS, e.r32(MS) + 200); e.call(nm['wv_redraw'] | 1); n_ = len(d.eve.romtext); fr = tick()
        return fr, [r[4] for r in d.eve.romtext[n_:] if 64 <= r[1] <= 78 and r[0] > 26]
    fi, li = line(4)
    check('Chance' in li and 'Action' in li, f'Chance-Knob: Chance + Action ({li})')
    save_png(fi, os.path.join(SCREENS, '50_main_j_info_chance.png'))
    e.w32(MS, e.r32(MS) + 10 * 60 * 1000); _, li2 = line()
    check(li2 == li, f'nach 10 min unveraendert, kein Zeitablauf ({li2})')
    fr_, li = line(13)
    check('Repeat' in li and 'Repeat Grid' in li, f'Repeat-Knob: Repeat + Repeat Grid ausgeschrieben ({li})')
    save_png(fr_, os.path.join(SCREENS, '50_main_k_info_repeat.png'))
    alt(1); fa, la = line(); alt(0)
    check(la and la[0] == 'Repeat Grid', f'ALT-Reiter: Repeat Grid zuerst ({la})')
    save_png(fa, os.path.join(SCREENS, '50_main_l_info_alt.png'))
    _, li = line(2)
    check(any('Loop' in x for x in li), f'Sample-Knob: Sample-Name ({li})')
    fz, lz = line(12)
    check('Attack' in lz and 'Decay' in lz, f'Attack-Knob: Attack + Decay ({lz})')
    setdef(i9=40); tick(300); fr9, tx9 = texts()
    check('No Sample' in tx9 or '...' in tx9, f'Review 10.12.: leeres Sample → "No Sample" ({[x for x in tx9 if "Sample" in x or x == "..."]})')
    save_png(fr9, os.path.join(SCREENS, '50_main_i_kein_sample.png'))
    setdef(); tick(300); tick()
    check(not wide, f'10.12.: kein Feldtext breiter als 58 px (echte ROM-Fontbreiten) ({sorted(set(wide))[:6]})')
    print('H) Rechenzeit Zeichnen')
    import unicorn as U
    ic = [0]
    h = e.uc.hook_add(U.UC_HOOK_CODE, lambda uc, a, sz, ud: ic.__setitem__(0, ic[0] + 1), begin=0, end=0xFFFFFFFF)
    e.w32(MS, e.r32(MS) + 200); e.call(nm['wv_redraw'] | 1); e.call(nm['sv_poll'] | 1); e.uc.hook_del(h)
    print(f'   sv_poll mit Neuzeichnen-Anforderung: {ic[0]} Befehle')
    check(ic[0] < 400000, f'sv_poll < 400k Befehle ({ic[0]})')
    print(f'{checks} Pruefungen, {fails} Fehler'); sys.exit(1 if fails else 0)
if __name__ == '__main__': main()
