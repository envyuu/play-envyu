#!/usr/bin/env python3
'''13.12. Detektiv: blitzt die alte Firmware-Seite fuer ein Bild auf?
Reihenfolge der Hauptschleife (0xBD68): Hal_update (0x371C → WidgetMgr_process = Bild) → loop_ext (wv_poll) → App->update
(Tasten/Knobs). Alles, was die Firmware in App->update sichtbar macht und nicht durch unsere Hooks laeuft, steht im naechsten
Bild, bevor wv_poll es verbirgt. Hier: Firmware-Aufruf, dann SOFORT rendern (wie Hal_update), dann erst unsere Schleife.
Mit Fix (wv_guard vor Hal_update in loop_boot) muss das erste Bild schon die neue Seite zeigen.'''
import os, sys, struct
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_flow import Flow, check, T, VIEW, WV, SCREENS, S8
import emu_flow
from emu_display import syms, load_ppf, MGR
from eve_emu import save_png
PP = 0x1FFFB954

def main():
    nm = syms(); img = load_ppf(sys.argv[1] if len(sys.argv) > 1 else 'PolyendPlay_v1.6.0_mod.ppf')
    f = Flow(img, nm); e = f.e
    guard = nm.get('wv_guard')
    def fw_vis():                                          # sichtbare Firmware-Widgets der Seite (Bit 0 in obj+0x0C)
        tab = e.r32(MGR + 8); n = 0
        for i in range(6):
            wid = e.r32(VIEW + 0xDC + 4 * i)
            if wid < 50:
                o = e.r32(tab + 4 * wid)
                if o and e.r32(o + 0x0C) & 1: n += 1
        return n
    def frame_after_fw():                                   # Hal_update der naechsten Runde: erst wv_guard (Fix), dann Bild
        if guard: e.call(guard | 1)
        vis = fw_vis(); f.d.pump(); return vis, f.d.eve.frames[-1]
    def white(fr, y0, y1, x0, x1): p = fr[y0:y1, x0:x1]; return int(((p[:, :, 0] > 200) & (p[:, :, 1] > 200) & (p[:, :, 2] > 200)).sum())
    print(f'wv_guard im Build: {"ja" if guard else "NEIN"}')
    f.d.rig.set_mode(T, 0); e.w32(0x1FFF4518, 0); f.view(False)
    if not e.r32(VIEW + 0xC):                                # Zeitgeber der Seite (FUN_0002F2D4 liest ihn am Ende)
        e.stub(0xFFEA0, ret=0); e.w32(0x20020400, 0x20020404); e.w32(0x20020404, 0xFFEA1); e.w32(VIEW + 0xC, 0x20020400)
    print('A) linke Taste (FUN_0002F2D4 → ParamView_redraw) auf einer Paarseite')
    for i0, i1, v0, v1, n in ((0, 1, 7600, -3000, 'volume_pan'), (2, 3, -4000, 6000, 'cutoff_reso'), (10, 11, 4000, 20000, 'start_end'), (16, 17, 4, 2, 'repeat')):
        e.w32(VIEW + 200, 0); f.step_page(i0, i1, v0, v1); f.tick(); f.tick()
        check(fw_vis() == 0, f'{n}: nach dem Fuellen keine Firmware-Felder sichtbar')
        e.call(0x2F2D5, VIEW, 3, 0)                         # Taste unten druecken (App->update)
        vis, fr = frame_after_fw(); save_png(fr, os.path.join(SCREENS, f'45_blitz_{n}.png'))
        check(vis == 0, f'{n}: linke Taste – erstes Bild ohne alte Felder ({vis} sichtbar)')
        f.tick(); e.call(0x2F2D5, VIEW, 0, 0); frame_after_fw(); f.tick()
    print('B) Popup erscheint (0x307C4 legt neue Widgets an und zeigt sie)')
    RZ, SUB = 0x2002FC00, 0x2002FD00
    e.uc.mem_write(RZ, bytes(0x40)); e.uc.mem_write(SUB, bytes(0x100))
    e.w32(RZ + 4, SUB); e.w32(RZ + 0xC, 4); e.uc.mem_write(RZ + 0x30, struct.pack('<f', 0.35))
    e.w32(S8 + 0x2FC, 0); e.call(0x2F14D, VIEW)
    e.call(0x38D75, RZ, VIEW); f.tick()                     # Randomize gefuellt
    e.call(0x307C5, S8, VIEW)                               # gezeigt (App->update)
    vis, fr = frame_after_fw(); save_png(fr, os.path.join(SCREENS, '45_blitz_popup.png'))
    check(vis == 0, f'Randomize: erstes Bild nach dem Zeigen ohne alte Felder ({vis} sichtbar)')
    f.tick(); e.call(0x2F14D, VIEW); e.w32(S8 + 0x2FC, 0); f.tick()
    print('C) Werte leeren (FUN_0002F418)')
    f.view(False); f.step_page(0, 1, 7600, -3000); f.tick(); f.tick()
    e.call(0x2F419, VIEW); vis, fr = frame_after_fw()
    check(vis == 0, f'Werte leeren: erstes Bild ohne alte Felder ({vis} sichtbar)')
    print(f'{emu_flow.checks} Pruefungen, {emu_flow.fails} Fehler'); sys.exit(1 if emu_flow.fails else 0)
if __name__ == '__main__': main()
