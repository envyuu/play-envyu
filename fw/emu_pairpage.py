#!/usr/bin/env python3
'''11.12.: Paarseite (pairpage.c) und Ebene je Knob (wave.c) im Emulator. Echt: StepParamView-Fuellen FUN_0002FD54 (Formatter,
Seite+200-Reset), wv_view_hook, pp_take/pp_draw, Widget-Manager, EVE-Modell. Bilder: screens/40_paar_*.png'''
import os, sys, struct
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_flow import Flow, check, T, VIEW, WV, SCREENS, ED
import emu_flow
from emu_display import syms, load_ppf
from eve_emu import save_png
import numpy as np
PP = 0x1FFFB954
def main():
    nm = syms(); img = load_ppf(sys.argv[1] if len(sys.argv) > 1 else 'PolyendPlay_v1.6.0_mod.ppf')
    f = Flow(img, nm); e = f.e
    f.d.rig.set_mode(T, 0)                                 # normale Spur
    e.w32(0x1FFF4518, 0)                                   # keine Spur gewaehlt: Vorlage
    def pp_on(): return e.uc.mem_read(PP + 0x0B, 1)[0]
    def pp(): b = bytes(e.uc.mem_read(PP, 32)); return dict(i0=struct.unpack('b', b[12:13])[0], i1=struct.unpack('b', b[13:14])[0], foc=b[14], mem=struct.unpack('<H', b[4:6])[0], kind=b[0x18], rz_type=b[0x19], rz_max=b[0x1A], on=b[0x0B])
    def white(fr, y0, y1, x0, x1): p = fr[y0:y1, x0:x1]; return int(((p[:, :, 0] > 200) & (p[:, :, 1] > 200) & (p[:, :, 2] > 200)).sum())
    def show(i0, i1, v0, v1, name):
        f.view(False)
        f.step_page(i0, i1, v0, v1)
        fr = f.tick(); save_png(fr, os.path.join(SCREENS, f'40_paar_{name}.png')); return fr
    print('A) Paare zeichnen')
    cases = [(0, 1, 7600, -3000, 'volume_pan'), (6, 12, 64, 2500, 'note_tune'), (2, 3, -4000, 6000, 'cutoff_reso'),
             (8, 7, 3000, 6000, 'reverb_delay'), (5, 4, 4000, 6, 'drive_bits'), (18, 19, 10, 3, 'chance_action'),
             (16, 17, 4, 2, 'repeat_grid'), (21, 20, 3, -5, 'move_micro')]
    for i0, i1, v0, v1, n in cases:
        fr = show(i0, i1, v0, v1, n)
        st = pp()
        check(pp_on() == 1 and st['i0'] == i0 and st['i1'] == i1, f'{n}: Paarseite an, oben {st["i0"]} unten {st["i1"]}')
        check(white(fr, 28, 120, 0, 10) > 40 and white(fr, 118, 200, 0, 10) == 0, f'{n}: Fokusstrich am oberen Block')
        check(white(fr, 50, 100, 14, 198) > (60 if n == 'move_micro' else 150), f'{n}: grosser Wert oben weiss ({white(fr, 50, 100, 14, 198)} px)')
        check(white(fr, 28, 200, 206, 320) > 20, f'{n}: Grafik/Liste rechts ({white(fr, 28, 200, 206, 320)} px)')
    print('R) 15.12. Bild stand beim Drehen: Neuzeichnen nur, wenn der Widget-Manager sein Bild fertig hat')
    f.view(False); f.step_page(0, 1, 7600, -3000); f.tick(); f.tick()
    MGRA = 0x1FFF42CC; RQS, RQT = WV + 0x88 + 60, WV + 0x88 + 56
    check(pp_on() == 1 and e.r32(RQS) == 0, f'Paarseite an, nichts gemerkt (pp_on {pp_on()}, wv.on {e.uc.mem_read(WV + 8, 1)[0]}, slot {e.r32(WV + 0x10)}, gemerkt {e.r32(RQS):#x})')
    q0 = e.r32(MGRA + 0x20)
    e.uc.mem_write(MGRA + 0x15, b'\x01')                 # Commit offen (Manager setzt gerade ein Bild zusammen)
    e.call(nm['wv_redraw'] | 1); e.call(nm['wv_redraw'] | 1); e.call(nm['wv_redraw'] | 1)
    check(e.r32(RQS) != 0 and e.r32(MGRA + 0x20) == q0, f'Manager beschaeftigt: 3 Anforderungen gemerkt, nicht eingereiht (Schreibindex {q0} → {e.r32(MGRA + 0x20)})')
    e.call(nm['wv_poll'] | 1)
    check(e.r32(RQS) != 0, 'weiter beschaeftigt (< 100 ms): wartet')
    e.uc.mem_write(MGRA + 0x15, b'\x00'); e.call(nm['wv_poll'] | 1)
    check(e.r32(RQS) == 0 and e.r32(MGRA + 0x20) != q0, f'Manager fertig: einmal eingereiht (Schreibindex {e.r32(MGRA + 0x20)})')
    f.d.pump(); f.tick()
    e.uc.mem_write(MGRA + 0x15, b'\x01'); e.call(nm['wv_redraw'] | 1); q1 = e.r32(MGRA + 0x20)
    e.w32(0x20000D7C, e.r32(0x20000D7C) + 120); e.call(nm['wv_poll'] | 1)
    check(e.r32(RQS) == 0 and e.r32(MGRA + 0x20) != q1, 'dauerhaft beschaeftigt: nach 100 ms trotzdem eingereiht')
    e.uc.mem_write(MGRA + 0x15, b'\x00'); f.d.pump(); f.tick()
    e.w32(0x20000D7C, e.r32(0x20000D7C) + 25)             # 16.12.: hoechstens 50 Bilder/s – letztes Bild liegt > 20 ms zurueck
    q2 = e.r32(MGRA + 0x20); e.call(nm['wv_redraw'] | 1)
    check(e.r32(RQS) == 0 and e.r32(MGRA + 0x20) != q2, 'Manager frei: sofort eingereiht (keine Verzoegerung)')
    print('B) Ebene unten (linke Taste), Ebene je Knob merken')
    f.view(False); f.step_page(0, 1, 7600, -3000); f.tick()
    e.w32(VIEW + 200, 1); fr = f.tick(); save_png(fr, os.path.join(SCREENS, '40_paar_volume_pan_unten.png'))
    check(pp()['foc'] == 1, f'Taste unten: Fokus Pan ({pp()["foc"]})')
    check(white(fr, 118, 200, 0, 10) > 40 and white(fr, 28, 110, 0, 10) == 0, 'Fokusstrich wandert nach unten')
    check(pp()['mem'] & (1 << 6), f'Knob 6 merkt "unten" ({pp()["mem"]:#x})')
    f.step_page(8, 7, 3000, 6000); f.tick()
    check(e.r32(VIEW + 200) == 0 and pp()['foc'] == 0, 'anderer Knob: oben (nie umgeschaltet)')
    f.step_page(0, 1, 7600, -3000); f.tick()
    check(e.r32(VIEW + 200) == 1 and pp()['foc'] == 1, f'zurueck zu Volume/Pan: wieder unten (Seite+200 = {e.r32(VIEW + 200)})')
    e.w32(VIEW + 200, 0); f.tick()
    f.step_page(8, 7, 3000, 6000); f.tick(); f.step_page(0, 1, 7600, -3000); f.tick()
    check(e.r32(VIEW + 200) == 0, 'oben gemerkt nach Rueckschalten')
    print('B2) Review: vertauschtes Paar, leerer Block, fremde Tabelle')
    e.w32(VIEW + 200, 1); f.tick()                       # Volume/Pan: unten merken
    f.step_page(8, 7, 3000, 6000); f.tick()
    f.step_page(1, 0, -3000, 7600); f.tick()               # Firmware liefert das Paar vertauscht
    check(pp()['foc'] == 1 and pp()['i0'] == 0, f'vertauschtes Paar: Pan bleibt im Fokus (foc {pp()["foc"]}, Seite+200 {e.r32(VIEW + 200)})')
    m0 = pp()['mem']; e.uc.mem_write(0x2002F000, bytes(e.uc.mem_read(0x1FFF7918, 22 * 0x20))); e.w32(VIEW + 0x10C, 0x2002F000)   # andere Parametertabelle (wie MIDI), gueltige Kopie
    f.step_page(8, 7, 3000, 6000); f.tick()
    check(pp_on() == 0 and pp()['mem'] == m0, f'fremde Tabelle: keine Paarseite, Merkliste unveraendert ({pp()["mem"]:#x})')
    e.w32(VIEW + 0x10C, 0x1FFF7918)
    e.w32(VIEW + 200, 0); f.tick()
    print('C) Sample-Paare (Nutzer 12.12.): Start/End, Attack/Decay, Sample/Folder – Werte links, Waveform rechts')
    f.step_page(10, 11, 4000, 20000); fr = f.tick(); fr = f.tick(); save_png(fr, os.path.join(SCREENS, '41_start_end.png'))
    st = pp(); check(pp_on() == 1 and st['kind'] == 3, f'Start/End: Sample-Paar (pp_on {pp_on()}, kind {st["kind"]})')
    up = int((fr[32:108, 208:312, 0] > 200).sum()); dn = int((fr[120:196, 208:312, 0] > 200).sum())
    check(up > 150 and dn > 100, f'Start/End: Uebersicht oben ({up} px) und Zoom unten ({dn} px)')
    check(white(fr, 50, 100, 14, 198) > 150, 'Start/End: Wert gross links')
    nw = len(f.d.eve.last_dl); check(nw < 1024, f'Start/End: Display-Liste {nw} Worte (< 4 KB)')
    f.alt(1); f.step_page(10, 11, 4000, 20000); fr2 = f.tick(); save_png(fr2, os.path.join(SCREENS, '41_start_end_fokus_end.png'))
    check(pp()['foc'] == 1 and not np.array_equal(fr2[120:196, 208:312], fr[120:196, 208:312]), 'Fokus End: Zoom zeigt den End-Marker')
    f.alt(0)
    f.d.rig.write_step({9: 7, 10: 4000, 11: 20000, 13: 2000, 14: 3000}); f._show(13, 14, 2000, 3000); fr = f.tick(); save_png(fr, os.path.join(SCREENS, '41_attack_decay.png'))
    st = pp(); big = int((fr[32:196, 208:312, 0] > 200).sum())
    nw = len(f.d.eve.last_dl); check(nw < 1024, f'Attack/Decay: Display-Liste {nw} Worte (< 4 KB)')
    check(pp_on() == 1 and st['kind'] == 3 and big > 300, f'Attack/Decay: Sample-Paar mit geformter Waveform ({big} px)')
    f._show(9, 15, 7, 0); fr = f.tick(); save_png(fr, os.path.join(SCREENS, '41_sample_folder.png'))
    st = pp(); big = int((fr[32:196, 208:312, 0] > 200).sum())
    check(pp_on() == 1 and st['kind'] == 3 and big > 300, f'Sample/Folder: Sample-Paar mit Waveform ({big} px)')
    print('C2) Slicer-Step: volle Breite im neuen Stil; Granular-Step: Paar Position/Size (Nutzer 12.12.: keine dritte Darstellung)')
    f.alt(0); f.d.rig.set_mode(T, 4); f.d.rig.write_step({9: 7, 10: 3 << 6, 11: 0x4000, 13: 2000, 14: 3000})
    f.step_page(10, 11, 3 << 6, 0x4000); fr = f.tick(); fr = f.tick(); fr = f.tick(); save_png(fr, os.path.join(SCREENS, '41_slicer_start_gate.png'))
    st = pp(); wl = int((fr[106:226, 8:312, 0] > 200).sum())
    check(pp_on() == 1 and st['kind'] == 4 and wl > 100, f'Slicer Start/Gate: volle Breite (kind {st["kind"]}, Waveform {wl} px)')
    check(white(fr, 26, 84, 14, 312) > 100, 'Slicer: Wert des gewaehlten Parameters gross (Ebene je Knob gemerkt)')
    f.d.rig.write_step({9: 7, 10: 3 << 6, 11: 0x4000, 13: 2000, 14: 3000}); f._show(13, 14, 2000, 3000); fr = f.tick(); save_png(fr, os.path.join(SCREENS, '41_slicer_attack_decay.png'))
    check(pp()['kind'] == 4, 'Slicer Attack/Decay: volle Breite')
    f.d.rig.set_mode(T, 9); f.d.rig.write_step({9: 7, 10: 0x3000, 11: 0x2000})
    f.step_page(10, 11, 0x3000, 0x2000); fr = f.tick(); fr = f.tick(); save_png(fr, os.path.join(SCREENS, '41_granular_pos_size.png'))
    st = pp(); up = int((fr[32:108, 208:312, 0] > 200).sum()); dn = int((fr[120:196, 208:312, 0] > 200).sum())
    check(pp_on() == 1 and st['kind'] == 3 and up > 60 and dn > 60, f'Granular Position/Size: Paar, Uebersicht ({up} px) + Grain ({dn} px)')
    f.d.rig.set_mode(T, 0)
    print('D) View ohne gehaltenen Step, Spur gewaehlt: Vorlage absolut (kein "+0.0%")')
    e.w32(0x1FFF4518, 1 << T); f.view(True)
    f._show(10, 11, 0, 0, rel=1); f.tick()
    t6 = [f.t0(), f.i0(), f.t1(), f.i1()]
    check(all('+' not in x and '~' not in x for x in t6) and t6[0].endswith('ms'), f'View + Spur: absolute Werte der Vorlage {t6}')
    f._show(0, 1, 0, 0, rel=1); fr = f.tick(); save_png(fr, os.path.join(SCREENS, '40_paar_view_vorlage.png'))
    check(pp_on() == 1, 'View + Spur: Volume/Pan als Paarseite')
    print('E) Randomize-Seite als Liste (FUN_00038D74 echt, rz_view_hook)')
    RZ, SUB = 0x2002FC00, 0x2002FD00
    e.uc.mem_write(RZ, bytes(0x40)); e.uc.mem_write(SUB, bytes(0x100))
    e.w32(RZ + 4, SUB); e.w32(RZ + 0xC, 4); e.uc.mem_write(RZ + 0x30, struct.pack('<f', 0.35))
    e.w32(VIEW + 200, 0)
    e.call(0x38D75, RZ, VIEW); fr = f.tick(); save_png(fr, os.path.join(SCREENS, '42_randomize_audio.png'))
    st = pp()
    check(pp_on() == 1 and st['kind'] == 1 and st['rz_type'] == 4 and st['rz_max'] == 17, f'Audio: Liste an (kind {st["kind"]}, Typ {st["rz_type"]}, max {st["rz_max"]})')
    check(white(fr, 50, 100, 14, 198) > 150, f'Amount gross oben ({white(fr, 50, 100, 14, 198)} px)')
    lit = int((fr[28:200, 206:320, 0] > 110).sum())
    check(lit > 80 and white(fr, 28, 200, 206, 320) < 20, f'Typenliste rechts, grau solange Amount den Knob hat ({lit} px)')
    check(white(fr, 28, 120, 0, 10) > 40, 'Fokus Amount (oben)')
    e.w32(VIEW + 200, 1); fr = f.tick(); save_png(fr, os.path.join(SCREENS, '42_randomize_typ.png'))
    check(pp()['foc'] == 1 and white(fr, 118, 200, 0, 10) > 40 and white(fr, 28, 110, 0, 10) == 0, 'linke Taste unten: Fokus Typ')
    e.w32(RZ + 0xC, 5); e.call(0x38D75, RZ, VIEW); f.tick()
    check(pp()['rz_type'] == 5, f'Typ gedreht: Liste folgt ({pp()["rz_type"]})')
    e.uc.mem_write(SUB + 0x84, b'\x01'); e.w32(RZ + 0xC, 2); e.w32(VIEW + 200, 0)
    e.call(0x38D75, RZ, VIEW); fr = f.tick(); save_png(fr, os.path.join(SCREENS, '42_randomize_midi.png'))
    check(pp()['rz_max'] == 14 and pp()['kind'] == 1, f'MIDI: eigene Liste (max {pp()["rz_max"]})')
    e.w32(0x1FFF4518, 0); f.view(False); f.step_page(0, 1, 7600, -3000); f.tick()
    check(pp()['kind'] == 0 and pp_on() == 1, 'zurueck zur Step-Seite: Paarseite (kind 0)')
    print('F) Funktions-Popup (Hook 0x20664 wie aus FUN_000204D4 aufgerufen)')
    A = 0x2002FE00
    def fp(n0, v0, n1, v1, p0, m0, p1, m1, sel=0, name='x'):
        e.uc.mem_write(A, bytes(0x180))
        e.uc.mem_write(A + 0x40, n0.encode() + b'\0'); e.uc.mem_write(A + 0x60, n1.encode() + b'\0')
        e.uc.mem_write(A + 0x80, v0.encode() + b'\0'); e.uc.mem_write(A + 0xA0, v1.encode() + b'\0')
        e.uc.mem_write(A, struct.pack('<II', A + 0x40, A + 0x60))            # Namen
        e.uc.mem_write(A + 8, struct.pack('<II', A + 0x80, A + 0xA0))        # Werte
        e.uc.mem_write(A + 0x10, struct.pack('<ii', p0, p1)); e.uc.mem_write(A + 0x18, struct.pack('<ii', m0, m1))
        e.uc.mem_write(A + 0x20, bytes([1, 1, 0, 0])); e.uc.mem_write(A + 0x28, bytes(e.uc.mem_read(0x9DC54 + 20, 8)))
        e.w32(VIEW + 200, sel)
        f.d.call6(nm['fp_view_hook'] | 1, VIEW, A, A + 8, A + 0x10, A + 0x18, A + 0x20) if False else None
        e.uc.mem_write(e.sp, struct.pack('<III', A + 0x18, A + 0x20, A + 0x28))
        e.call(nm['fp_view_hook'] | 1, VIEW, A, A + 8, A + 0x10)
        fr = f.tick()
        if name != 'tmp': save_png(fr, os.path.join(SCREENS, f'44_func_{name}.png'))
        return fr
    for args, name in ((('Tempo', '120 BPM', 'Track Swing', '62%', 120, 300, 62, 75), 'tempo_swing'),
                       (('Master Volume', '-3.0 dB', 'Limiter', '-6 dB', 70, 100, 40, 100), 'master_limiter'),
                       (('Track Length', '48', 'Play Mode', 'Go Go', 48, 64, 3, 34), 'length_mode'),
                       (('Track Speed', '1/2', 'Track Swing', '50%', 3, 8, 50, 75), 'speed')):
        fr = fp(*args, name=name); st = pp()
        check(pp_on() == 1 and st['kind'] == 2, f'{name}: Popup im neuen Stil (kind {st["kind"]})')
        check(white(fr, 50, 100, 14, 198) > 150 and white(fr, 28, 120, 0, 10) > 40, f'{name}: Wert gross, Fokus oben')
        lit = int((fr[28:200, 206:320, 0] > 110).sum())
        check(lit > 60, f'{name}: Grafik rechts ({lit} px)')
    fr = fp('Track Length', '48', 'Play Mode', 'Go Go', 48, 64, 3, 34, sel=1, name='mode_liste')
    check(pp()['foc'] == 1 and white(fr, 28, 200, 206, 320) > 30, 'Play Mode im Fokus: Liste rechts')
    e.w32(VIEW + 200, 0); fr = f.tick()
    check(pp()['foc'] == 0, 'linke Taste oben: Fokus folgt ohne neues Fuellen')
    print('G) Move: Zaehler der Firmware, nicht der Step')
    e.w32(0x1FFF4518, 0); f.view(False)
    f.d.rig.write_step({9: 7, 21: 0, 20: 0}); f._show(21, 20, 0, 0); fa = f.tick()
    f._show(21, 20, 7, 0); fb = f.tick(); save_png(fb, os.path.join(SCREENS, '40_paar_move_zaehler.png'))
    check(white(fb, 50, 100, 14, 198) != white(fa, 50, 100, 14, 198), f'Move 7 (Step 0): Anzeige folgt dem Zaehler ({white(fa, 50, 100, 14, 198)} → {white(fb, 50, 100, 14, 198)} px)')
    print('H) Randomize: "Save to apply" nur bei laufender Vorschau')
    e.uc.mem_write(SUB + 0x84, b'\x00'); e.w32(RZ + 0xC, 4)
    e.uc.mem_write(RZ + 0x30, struct.pack('<f', 0.0)); e.call(0x38D75, RZ, VIEW); f0 = f.tick()
    e.uc.mem_write(RZ + 0x30, struct.pack('<f', 0.4)); e.call(0x38D75, RZ, VIEW); f1 = f.tick(); save_png(f1, os.path.join(SCREENS, '42_randomize_save.png'))
    red = lambda fr: int(((fr[:, :, 0] > 180) & (fr[:, :, 1] < 40)).sum())
    check(red(f0) == 0 and red(f1) > 10 and white(f1, 186, 210, 14, 198) > white(f0, 186, 210, 14, 198) + 30, f'Hinweis nur mit Amount > 0 (rot {red(f0)} → {red(f1)})')
    print('I) neue Widgets beim Zeigen des Popups: uebernehmen statt abschalten')
    ids = [e.r32(VIEW + 0xDC + 4 * i) for i in range(6)]
    for i in range(6): e.w32(VIEW + 0xDC + 4 * i, ids[(i + 1) % 6])
    f.tick()
    check(pp_on() == 1, f'Widgets getauscht: Seite bleibt neu (pp_on {pp_on()})')
    for i in range(6): e.w32(VIEW + 0xDC + 4 * i, ids[i])
    f.tick()
    print('J) echter Ablauf: Popup gefuellt, gezeigt erst eine Hauptschleife spaeter (0x307C4) – erster Druck schon neue Seite')
    from emu_flow import S8
    for nm_, args in (('Tempo', ('Tempo', '120 BPM', 'Track Swing', '62%', 120, 300, 62, 75)),
                      ('Track Length', ('Track Length', '48', 'Play Mode', 'Go Go', 48, 64, 3, 34)), ('Randomize', None)):
        e.w32(S8 + 0x2FC, 0); e.call(0x2F14D, VIEW)          # Seite abgebaut (Widget-Nummern −1), anderer Bildschirm aktiv
        f.view(True)                                         # Hauptseite in View will die Anzeige zurueck (wv_kb)
        if args: fp(*args, name='tmp')
        else: e.call(0x38D75, RZ, VIEW); f.tick()            # Randomize echt (FUN_00038D74)
        check(pp()['on'] == 1, f'{nm_}: wartet auf das Zeigen (nicht abgeschaltet, pp.on {pp()["on"]})')
        e.call(0x307C5, S8, VIEW)                             # Firmware zeigt das Popup: neue Widgets, ParamView_redraw
        fr = f.tick(); fr = f.tick()
        lit = int((fr[28:200, 206:320, 0] > 110).sum())
        check(pp_on() == 1 and lit > 60, f'{nm_}: erster Druck → neue Seite (pp_on {pp_on()}, Grafik {lit} px)')
        e.call(0x2F14D, VIEW); e.w32(S8 + 0x2FC, 0); f.tick()   # Popup zu
        check(pp()['on'] == 0, f'{nm_}: nach dem Schliessen aus')
    print(f'{emu_flow.checks} Pruefungen, {emu_flow.fails} Fehler'); sys.exit(1 if emu_flow.fails else 0)
if __name__ == '__main__': main()
