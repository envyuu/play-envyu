#!/usr/bin/env python3
'''13.12. Detektiv: Wer zeigt was? Alle Knob-Paare × Engine × View an/aus × Step gehalten × Ebene oben/unten, dazu Uebergaenge
(View an → aus, Step loslassen). Erwartung (Nutzer): ausserhalb von View nie eine View-Seite, nirgends die alte Firmware-Seite
oder die alte Waveform-Darstellung. Ausgabe: Tabelle der Abweichungen.'''
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_flow import Flow, check, T, VIEW, WV, S8, UI, SV
import emu_flow
from emu_display import syms, load_ppf, MGR
PP = 0x1FFFB954
KN_TOP = [-1, 6, 9, 8, 18, -1, 0, 10, 5, -1, -1, 2, 13, 16, 21]
KN_BOT = [-1, 12, 15, 7, 19, -1, 1, 11, 4, -1, -1, 3, 14, 17, 20]
NAMES = {0: 'Volume', 6: 'Note', 9: 'Sample', 8: 'Reverb', 18: 'Chance', 10: 'Start', 5: 'Overdrive', 2: 'Filter', 13: 'Attack', 16: 'Repeat', 21: 'Move'}
VAL = {0: 7600, 1: -3000, 2: -4000, 3: 6000, 4: 6, 5: 4000, 6: 64, 7: 6000, 8: 3000, 9: 7, 10: 4000, 11: 20000, 12: 2500, 13: 2000,
       14: 3000, 15: 0, 16: 4, 17: 2, 18: 10, 19: 3, 20: -5, 21: 3}
ENG = ((0, 'Normal'), (12, 'Fixed'), (4, 'Slicer16'), (9, 'Granular'))

def main():
    nm = syms(); img = load_ppf(sys.argv[1] if len(sys.argv) > 1 else 'PolyendPlay_v1.6.0_mod.ppf')
    f = Flow(img, nm); e = f.e
    gp_active = nm.get('gp_active')
    e.w32(SV + 0x64, UI)                                    # Geraet: UI-Objekt bekannt, sobald ein Knob/eine Taste benutzt wurde
    def fw_vis():
        tab = e.r32(MGR + 8); n = 0
        for i in range(6):
            wid = e.r32(VIEW + 0xDC + 4 * i)
            if wid < 50:
                o = e.r32(tab + 4 * wid)
                if o and e.r32(o + 0x0C) & 1: n += 1
        return n
    def who():
        won = f.won(); wv = f.wview(); pp = bytes(e.uc.mem_read(PP, 32))
        if won and wv == 1:
            if gp_active and e.call(gp_active | 1): return 'VIEW:granular'
            return 'VIEW:slicer' if e.r32(WV + 0x5C) or True else 'VIEW'
        if won and wv != 1:
            if pp[0x0B] and e.r32(PP + 0x10) == wv: return f'neu:{pp[0x18]}'
            return 'ALT-Waveform'
        return 'FIRMWARE' if fw_vis() else 'leer'
    bad = []; rows = 0
    def expect(state, view_on, mode):
        if not view_on: return state.startswith('neu')
        if mode in (4, 9): return state.startswith('VIEW')
        return state.startswith('neu')
    for mode, en in ENG:
        f.d.rig.set_mode(T, mode)
        for view_on in (False, True):
            for hold in (False, True):
                for k in range(15):
                    a, b = KN_TOP[k], KN_BOT[k]
                    if a < 0: continue
                    for layer in (0, 1):
                        f.view(view_on); f.hold(hold); e.w32(VIEW + 200, layer)
                        f.step_page(a, b, VAL[a], VAL[b]); f.tick(); f.tick(); f.tick()
                        st = who(); rows += 1
                        if not expect(st, view_on, mode):
                            bad.append(f'{en:9s} View {"an " if view_on else "aus"} {"Step gehalten" if hold else "ohne Halten  "} {NAMES.get(a, a):9s} {"unten" if layer else "oben "} → {st}')
        f.hold(False)
        # Uebergang: View an (Seite steht) → View aus, ohne neuen Knob: darf keine View-Seite bleiben
        f.view(True); f.step_page(10, 11, 4000, 20000); f.tick(); f.tick()
        e.w32(S8 + 0x2FC, VIEW)                               # Geraet: aktiver Bildschirm = Step-Seite (sv_fw_screen)
        f.view(False); f.tick(); f.tick(); st = who(); rows += 1; e.w32(S8 + 0x2FC, 0)
        if st.startswith('VIEW') or st == 'FIRMWARE' or st == 'ALT-Waveform':
            bad.append(f'{en:9s} Uebergang View an → aus (Start/End stand) → {st}')
        # Uebergang: View aus, Step gehalten → loslassen
        f.hold(True); f.step_page(0, 1, 7600, -3000); f.tick(); f.hold(False); f.tick(); f.tick(); st = who(); rows += 1
        if st.startswith('VIEW') or st == 'ALT-Waveform' or st == 'FIRMWARE':
            bad.append(f'{en:9s} Uebergang Step loslassen (View aus, Volume) → {st}')
    # 13.12.: Kaltstart – View aus, bevor je ein Knob benutzt wurde (SV->ui leer, nur der UI-Zuhoerer der Firmware ist bekannt)
    f.d.rig.set_mode(T, 4); e.w32(SV + 0x64, 0)
    CTL = 0x2002F600; e.w32(0x200004A0, CTL); e.w32(CTL + 0xB80, UI)
    f.view(True); f.step_page(10, 11, 4000, 20000); f.tick(); f.tick()
    e.w32(S8 + 0x2FC, VIEW); f.view(False); f.tick(); f.tick(); st = who(); rows += 1; e.w32(S8 + 0x2FC, 0)
    if not st.startswith('neu'): bad.append(f'Kaltstart (SV->ui leer): View an → aus → {st}')
    e.w32(SV + 0x64, UI)
    print(f'{rows} Faelle, {len(bad)} Abweichungen')
    for x in bad: print('  ' + x)
    check(not bad, 'keine falsche Seite')
    print(f'{emu_flow.checks} Pruefungen, {emu_flow.fails} Fehler'); sys.exit(1 if emu_flow.fails else 0)
if __name__ == '__main__': main()
