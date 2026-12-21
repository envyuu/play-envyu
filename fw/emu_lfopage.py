#!/usr/bin/env python3
"""055: LFO-Seite im Emulator (aus 047 angepasst). Echter Widget-Manager + EVE-Nachbau (Disp aus emu_display.py),
echter Knoten von MenuItem_ctor 0x3350C (Wurzel + lfo_menu_add), Menue-Bildschirm als Attrappe (vtable 0xA97E0,
+0x2C aktueller Knoten, +0x3C Platz der Liste). Knobs ueber lfo_page_knob (wie aus sv_knob_hook).
Geprueft: Seite nur bei offenem "LFO", Liste ausgeblendet, live (≤ alle 40 ms), Kurve laeuft auch ohne Zuweisung,
Knobs aendern LFO/Form/Rate/Sync/Tiefe/Spur, Texte, Verlassen blendet aus, Kaltstart.
Bilder: screens/08_lfo_page_*.png
usage: emu_lfopage.py PolyendPlay_v1.6.0_mod.ppf
"""
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_nis import load_ppf  # noqa: E402
from emu_slicer import syms  # noqa: E402
from emu_display import Disp, SCREENS, MGR  # noqa: E402
import numpy as np  # noqa: E402
from PIL import Image  # noqa: E402
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1  # noqa: E402
from unicorn import UC_HOOK_CODE  # noqa: E402

MILLIS = 0x20000D7C
LFO = 0x1FFFB6E0
SCR = 0x2003E000; ROOT = 0x2003E200; OTHER = 0x2003E300; NAME_X = 0x2003E400
checks = fails = 0
def check(c, m):
    global checks, fails
    checks += 1
    if not c: fails += 1; print("  FEHLER", m)
    else: print("  ok   ", m)


def main():
    img = load_ppf(sys.argv[1]); nm = syms()
    d = Disp(img, True, nm); e = d.e; uc = e.uc
    OFF = [0]                                             # F19: eingeschobene Testzeit
    def ms(t): e.w32(MILLIS, t + OFF[0])
    def sync(scr=SCR): e.call(nm["lfo_page_sync"] | 1, scr); d.pump()
    def call5(a, a0, a1, a2, a3, a4): e.w32(e.sp, a4); return e.call(a, a0, a1, a2, a3)
    lp = lambda: e.r32(LFO + 8) if e.r32(LFO) == 0x1F0A0570 else 0
    def knob(k, dlt): return e.call(nm["lfo_page_knob"] | 1, k, dlt & 0xFFFFFFFF)
    def texts(n=40): return [c[5] for c in d.eve.cmd_log if c[0] == 0x0C][-n:]

    for k in [k for k in range(50) if d.slot_obj(k) and d.visible(k)]: e.call(e.r32(e.r32(MGR) + 0x28), MGR, k)
    MGRA = e.r32(MGR + 8); lst = next(k for k in range(50) if e.r32(MGRA + 4 * k) == 0)
    LIST = 0x2002E800; NOPF = 0x2002E7F0; uc.mem_write(NOPF, bytes([0x00, 0x20, 0x70, 0x47]))
    uc.mem_write(LIST, bytes(0x60)); uc.mem_write(LIST + 0x40, b"".join((NOPF | 1).to_bytes(4, "little") for _ in range(10)))
    e.w32(LIST, LIST + 0x40); e.w32(LIST + 0xC, 0x0001); e.w32(MGRA + 4 * lst, LIST)
    d.pump()
    check(d.visible(lst), f"Attrappe: Liste auf Platz {lst} sichtbar")

    uc.mem_write(ROOT, bytes(0x5C)); call5(0x3350D, ROOT, ROOT, 0xA490C, 0, 0)
    node = e.call(nm["lfo_node"] | 1)
    check(node and e.r32(node) == 0xA4928 and e.r32(node + 4) == node, f"lfo_node: eigener Knoten 0x{node:08X} (item == parent, wie die Wurzel)")
    check(e.call(nm["lfo_node"] | 1) == node, "lfo_node: beim zweiten Aufruf derselbe Knoten (kein neuer Speicher)")
    check(e.r32(ROOT + 0x28) == e.r32(ROOT + 0x2C), "kein Eintrag \"LFO\" im Hauptmenue")
    uc.mem_write(SCR, bytes(0x100)); e.w32(SCR, 0xA97E0); e.w32(SCR + 4, MGR); e.w32(SCR + 0x30, ROOT)
    e.w32(SCR + 0x3C, lst)

    print("A) Menue offen, aber Wurzel (nicht LFO)")
    e.w32(SCR + 0x2C, ROOT); ms(1000); sync()
    check(lp() == 0 or not e.r32(lp() + 0x70), "keine Seite, Liste bleibt")
    check(knob(6, 1) == 0, "Knobs gehoeren nicht der Seite, solange sie zu ist")

    print("B) LFO offen")
    e.w32(SCR + 0x2C, node); ms(2000); f0 = len(d.eve.frames); sync()
    p = lp()
    check(p and e.r32(p + 0x68) == 0x1F0A0572, f"lp_t auf dem Heap 0x{p:08X}")
    slot = e.r32(p + 0x6C)
    check(slot < 50 and d.visible(slot) and not d.visible(lst), f"eigenes Widget auf Platz {slot}, Liste ausgeblendet")
    check(len(d.eve.frames) > f0, "Bild gezeichnet")
    Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "08_lfo_page_a.png"))
    t = texts()
    want = ["LFO", "1", "Form", "Sine", "Rate", "1.00 Hz", "Clock", "Free", "Restart", "Play", "Volume", "Cutoff", "Reso",
            "Drive", "Bits", "Note", "Fine", "Polarity", "Bi", "Off"]
    check(all(w in t for w in want), f"Texte da (fehlend: {[w for w in want if w not in t]})")

    print("C) live, auch ohne Zuweisung")
    def yellow_x(fr):
        m = (fr[..., 0] > 200) & (fr[..., 1] > 170) & (fr[..., 2] < 60)
        cols = np.where(m[70:125, 30:267].any(axis=0))[0] + 30   # 055j: nur Kurvenbereich (Reiter-Klammer links ist auch gelb)
        return int(np.median(cols)) if len(cols) > 30 - 30 else None
    n0 = e.r32(p + 0x7C)
    ms(2020); e.call(nm["lfo_page_sync"] | 1, SCR)
    check(e.r32(p + 0x7C) == n0, "nach 20 ms nicht neu gezeichnet (Grenze 40 ms)")
    xs = []
    for tt in (2250, 2500, 2750):
        ms(tt); sync(); xs.append(yellow_x(d.eve.frames[-1]))
    check(e.r32(p + 0x7C) == n0 + 3, f"je Aufruf nach >= 40 ms ein Bild ({e.r32(p + 0x7C) - n0})")
    check(all(x is not None for x in xs) and xs[0] < xs[1] < xs[2], f"Playhead wandert ohne Zuweisung: {xs}")
    Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "08_lfo_page_b_live.png"))

    print("D) Knobs")
    check(knob(6, 5) == 1, "Knob 6 (Cutoff) gehoert der Seite")
    ms(2800); sync(); t = texts()
    check("+5" in t, f"Cutoff-Tiefe +5 ({[x for x in t if x.startswith('+')]})")
    check(e.r32(LFO + 0x18) != 0, "Zuweisung → Schnellweg aus (any)")
    UID = 0x2002FE00; uc.mem_write(UID, bytes(0x40))
    if "sv_reset" in nm: e.call(nm["sv_reset"] | 1)
    e.call(nm["sv_set_ui"] | 1, UID)
    def shiftd(on): uc.mem_write(UID + 0x18, bytes([on]))
    shiftd(1); knob(0, 1); shiftd(0)                            # 055d: Shift + LFO-Knob = Spur (statt Knob „Track“)
    knob(1, 1); knob(1, 1); knob(3, 1); knob(2, 1); knob(5, -3); knob(0, 1); knob(0, 1)
    ms(2900); sync(); t = texts()
    check("3 T2" in t and "Off" in t, f"LFO 3 gewaehlt, Spur 2 gezeigt: Tiefen leer ({[x for x in t if 'T' in x and x[0].isdigit()]})")
    knob(0, -1); knob(0, -1); ms(3000); sync(); t = texts()
    check("Ramp Up" in t and "1/4T" in t and "Sync" in t, f"Form Ramp Up, Sync 1/4 → 1/4T ({[x for x in t if '/' in x]})")
    check("1 T2" in t, "Spur 2 gezeigt (im LFO-Feld)")
    knob(12, 1); ms(3050); sync(); t = texts()
    check("Uni" in t, "Knob 12: Polarity Uni")
    knob(12, -1); ms(3090); sync()                              # 055h: Neuzeichnen hoechstens alle 25 ms
    check("Bi" in texts(), "Polarity zurueck auf Bi")
    shiftd(1); knob(0, -1); shiftd(0); ms(3130); sync(); t = texts()
    check("+5" in t, "zurueck auf Spur 1: Cutoff +5 wieder sichtbar")
    for _ in range(30): knob(7, 5)
    ms(3200); sync(); t = texts()
    check("+100" in t, "Tiefe klemmt bei +100")
    Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "08_lfo_page_c_knobs.png"))

    print("F) Shared-Anzeige, Copy / Paste, Reiter, Display-Liste")
    RS = 0x1FFF9A40; UI = 0x2002FE00
    e.w32(RS, 0x52534554); uc.mem_write(UI, bytes(0x40))
    e.call(nm["sv_set_ui"] | 1, UI)
    e.w32(UI + 8, 0x2002FA00); e.w32(0x2002FA00 + 0x2FC, SCR)   # wie am Geraet: ui→+8→+0x2FC = offenes Untermenue (lfo_poll)
    def mode(v): e.w32(RS + 0x10, v)
    def btn(b, ev, sh=1): return e.call(nm["lfo_page_button"] | 1, b, ev, sh)
    def shift(on): uc.mem_write(UI + 0x18, bytes([on])); btn(10, 0 if on else 1, on)
    def draw(t): ms(t); sync()
    def name0(): return [x for x in texts() if x in ("LFO", "Multi")]
    check(e.call(nm["sv_ui"] | 1) in (UI, 0), "ui gesetzt (Attrappe, sv_shift)")
    sv_ok = e.call(nm["sv_ui"] | 1) == UI
    mode(0); draw(6000)
    check("Multi" not in texts(), "Per Track: kein Shared")
    mode(1); draw(6100)
    check("Multi" in texts(), "Page LFO: gewaehlter LFO = Shared")
    mode(3 + 4); draw(6200)                                    # fest LFO 5, gewaehlt LFO 1
    check("Multi" not in texts(), "fest LFO 5, gezeigt LFO 1: kein Shared")
    knob(0, 1); knob(0, 1); knob(0, 1); knob(0, 1); draw(6300)
    check("Multi" in texts() and "5" in texts(), "fest LFO 5, gezeigt LFO 5: Shared")
    fr = d.eve.frames[-1]
    g = (fr[..., 1] > 180) & (fr[..., 0] < 60) & (fr[..., 2] > 60) & (fr[..., 2] < 140)
    check(g[20:40, 24:83].any(), "Shared gruen im LFO-Feld")
    Image.fromarray(fr).save(os.path.join(SCREENS, "08_lfo_page_d_shared.png"))
    mode(0)
    for _ in range(4): knob(0, -1)
    O_FORM, O_SYNC, O_PH, O_MTO, O_MAMT, O_SEL, O_VIEWT = 4, 20, 556, 844, 852, 696, 697
    st = e.r32(LFO + 4)
    rd = lambda a: bytes(uc.mem_read(a, 1))[0]
    print("   Copy-Taste (5): Copy, Shift + Copy = Paste, lang = an alle")
    knob(1, 1); knob(1, 1); knob(1, 1); knob(3, 1)              # LFO 1: Ramp Dn, Sync
    knob(13, 1); knob(13, 1); knob(14, 5); knob(14, 5)          # LFO 1: Mod To LFO 3, Rate Mod +10
    draw(6550); t = texts()
    check("Mod To" in t and "LFO 3" in t and "Rate Mod" in t and "+10" in t, f"Felder Mod To / Rate Mod ({[x for x in t if 'LFO ' in x or x.startswith('+')]})")
    check(btn(5, 0, 0) == 1, "Copy gedrueckt (verbraucht)"); btn(5, 1, 0)
    draw(6600); check(any("Copied LFO1" in x and "Shift+Copy" in x for x in texts()), f"Meldung Copied mit Hinweis ({texts()[-2:]})")
    knob(0, 1); knob(0, 1)                                      # LFO 3
    check(btn(5, 0, 1) == 1, "Shift + Copy gedrueckt"); btn(5, 1, 0)   # kurz, Shift schon los
    fv = rd(st + O_FORM)
    check(fv != 0 and rd(st + O_FORM + 2) == fv and rd(st + O_SYNC + 2) == rd(st + O_SYNC + 0), "kurz: Paste nur auf LFO 3 (Form, Clock)")
    check(rd(st + O_MTO + 2) == 0 and rd(st + O_MAMT + 2) == 10, "Mod To LFO 3 nicht auf LFO 3 selbst, Staerke mit")
    check(rd(st + O_FORM + 4) == 0, "LFO 5 unveraendert")
    e.w32(LFO + 0x18, 0); e.w32(st + 656, 6649); ms(6650); e.call(nm["lfo_page_sync"] | 1, SCR)   # 1 ms Schritt   # Schreiber = Hauptschleife (keine Zuweisung)
    dph = (e.r32(st + O_PH + 8) - e.r32(st + O_PH)) & 0xFFFFFFFF; dph = min(dph, 2**32 - dph)
    check(dph < 0x900000, f"Phase von LFO 3 = LFO 1, danach 1 ms mit eigener Rate (LFO 1 moduliert LFO 3; Abstand {dph:#x} < 1 ms)")
    draw(6700); check("LFO1 pasted to LFO3" in texts(), f"Meldung ({texts()[-2:]})")
    btn(5, 0, 1); ms(6900); e.call(nm["lfo_poll"] | 1)
    check(rd(st + O_FORM + 6) == 0, "200 ms gehalten: noch nichts an alle")
    ms(7000); e.w32(st + 800, 0); draw(7100)                   # Meldung abgelaufen → Hinweis
    check("Hold: paste to all" in texts(), "ab 350 ms: Hinweis \"Hold: paste to all\"")
    ms(7450); btn(5, 2, 1)
    check(all(rd(st + O_FORM + L) == fv for L in range(8)), "700 ms gehalten: an alle (Wiederholungs-Ereignis)")
    btn(5, 1, 1)
    draw(7500); check(any("pasted to all" in x for x in texts()) and not any("pasted to LFO" in x for x in texts()),
                      "Loslassen nach Halten: kein zweites Paste, Meldung an alle")
    check(rd(st + O_MTO) == 3 and rd(st + O_MTO + 2) == 0 and rd(st + O_MTO + 5) == 3, "an alle: Ziel LFO 3 ueberall ausser bei LFO 3")
    for L in range(8): uc.mem_write(st + O_FORM + L, bytes([0]))
    btn(5, 0, 1); ms(8300); e.call(nm["lfo_poll"] | 1); btn(5, 1, 1)
    check(all(rd(st + O_FORM + L) == fv for L in range(8)), "Halten ohne Wiederholungs-Ereignis: Hauptschleife loest aus")
    Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "08_lfo_page_e_mod.png"))
    words = len(d.eve.last_dl)
    print(f"   Display-Liste: {words} Worte (Grenze 2048)")
    check(words < 1700 and words > 300, f"Display-Liste mit Reserve ({words} < 1700, > 300 = Seite gezeichnet)")

    print("   055d: Reiter-Band FX | LFO, Master FX (Shift + View), Back → Ansicht, Encoder-Taster gesperrt")
    APP, CTL, SEQ, FWSCR = 0x2002FA00, 0x2002F900, 0x2002F800, 0x2002F700
    FXN = 0x20001E5C
    uc.mem_write(FWSCR, bytes(0x40)); e.w32(FWSCR, 0xA0888)      # Step-Seite der Firmware (Attrappe)
    e.w32(UI + 0x14, CTL); e.w32(CTL, APP); e.w32(UI + 0xC, SEQ)
    uc.mem_write(FXN, bytes(0x5C)); call5(0x3350D, FXN, FXN, 0xA4914, 0, 0)   # „Master FX“ wie die Firmware (Name aus dem Flash)
    calls = []
    def m_open(em):
        r0, r1 = em.uc.reg_read(UC_ARM_REG_R0), em.uc.reg_read(UC_ARM_REG_R1)
        calls.append(("open", r0, r1)); em.w32(APP + 0x2FC, SCR); em.w32(SCR + 0x2C, r1)
    def m_close(em):
        calls.append(("close", em.uc.reg_read(UC_ARM_REG_R0))); em.w32(APP + 0x2FC, FWSCR)
    e.stub(0x32D70, cb=m_open); e.stub(0x32DBC, cb=m_close)
    def poll(t): ms(t); e.call(nm["lfo_poll"] | 1); d.pump()
    def press(b, sh=0): r = btn(b, 0, sh); btn(b, 1, sh); return r
    def open_fx(t):                                             # wie die Firmware (Shift + View): Menue am Knoten, Liste sichtbar
        e.w32(APP + 0x2FC, SCR); e.w32(SCR + 0x2C, FXN)
        if not d.visible(lst): e.call(e.r32(e.r32(MGR) + 0x24), MGR, lst)
        poll(t)
    O_LAST, O_TABCUR = 883, 881
    e.w32(LIST + 0x1C, 10); e.w32(LIST + 0x20, 28); e.w32(LIST + 0x24, 310); e.w32(LIST + 0x28, 175)   # Masse wie am Geraet (PEEK 07.12.)
    e.w32(APP + 0x2FC, FWSCR); poll(8400)
    check(not e.r32(lp() + 0x70), "Ausgangslage: Ansicht, nichts offen")
    e.w32(0x1FFF4518, 0)
    uc.mem_write(st + O_LAST, bytes([0]))                       # zuletzt FX (die Abschnitte davor hatten LFO offen)
    n0 = len(calls)
    check(btn(11, 0, 1) == 0 and len(calls) == n0, "Ansicht, zuletzt FX: Shift + View bleibt Firmware"); btn(11, 1, 1)
    check(btn(3, 0, 0) == 0 and len(calls) == n0, "Ansicht: links unten bleibt Firmware (kein alter Fokus-Weg)")
    open_fx(8450)
    p = lp()
    check(e.r32(p + 0x70) == 1 and e.r32(p + 0x80) == 2, "Master FX: Reiter-Widget sichtbar (Modus 2)")
    check(d.visible(lst), "Master FX: Firmware-Liste bleibt sichtbar")
    check(e.r32(LIST + 0x1C) == 32 and e.r32(LIST + 0x24) == 288, f"Liste nach rechts gerueckt (x {e.r32(LIST + 0x1C)}, w {e.r32(LIST + 0x24)})")
    check(knob(6, 1) == 0, "Master FX: Knobs gehoeren nicht der LFO-Seite")
    check("FX" in texts(60) or "F" in texts(60), "Reiter-Text gezeichnet")
    Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "08_lfo_tabs_fx.png"))
    n0 = len(calls)
    check(press(0) == 1 and len(calls) == n0, "Master FX: links oben = erster Reiter, verbraucht (kein Encoder-Enter)")
    check(btn(3, 0, 0) == 1 and calls[-1] == ("open", CTL, node), f"Master FX: links unten → LFO-Seite ({calls[-1:]})")
    check(btn(3, 1, 0) == 1, "Loslassen verbraucht")
    check(rd(st + O_TABCUR) == 1 and rd(st + O_TABCUR + 1) == 0, "Band gleitet von FX nach LFO")
    ms(8460); sync(); Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "08_lfo_tabs_anim.png"))
    poll(8700)
    check(e.r32(lp() + 0x70) == 1 and e.r32(lp() + 0x80) == 1 and not d.visible(lst), "LFO-Seite offen (Modus 1), Liste verdeckt")
    check(e.r32(LIST + 0x1C) == 10 and e.r32(LIST + 0x24) == 310, "Liste beim Verlassen von Master FX zurueckgesetzt")
    Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "08_lfo_tabs_lfo.png"))
    n0 = len(calls)
    check(btn(12, 0, 0) == 1 and btn(12, 2, 0) == 1 and btn(12, 1, 0) == 1 and len(calls) == n0, "Encoder-Taster auf der Seite gesperrt (Haenger)")
    check(btn(6, 0, 0) == 1 and btn(6, 2, 0) == 1 and btn(6, 1, 0) == 1 and len(calls) == n0, "Encoder-Druck (Taste 6) auf der Seite nie ans Menue (BusFault)")
    hits = []
    for adr in (0x2A775 & ~1, 0x32E04, 0x1EFA8, 0x2BB34, 0x443A4, 0x44298):
        e.stub(adr, cb=lambda em, adr=adr: hits.append(hex(adr)))
    rr = [e.call(nm["lr_button_hook"] | 1, UI, 12, ev) for ev in (0, 2, 1)]
    check(not hits, f"Encoder-Taster ueber den echten Tasten-Hook: keine Firmware-Funktion erreicht ({hits}, {rr})")
    eh = []
    for adr in (0x2A848, 0x4454C, 0x36834): e.stub(adr, cb=lambda em, adr=adr: eh.append(hex(adr)))
    for dl in (1, -1, 3): e.call(nm["sv_enc_hook"] | 1, UI, 0, dl & 0xFFFFFFFF)
    check(not eh, f"Encoder drehen auf der Seite: nie an das Menue (Haenger: Auswahl −1) ({eh})")
    O_PG = 1604; O_AMT3 = 1632
    check(rd(st + O_PG) == 1, "Encoder rechts: Seite 2 der Ziele")
    e.call(nm["sv_enc_hook"] | 1, UI, 0, -1 & 0xFFFFFFFF)
    check(rd(st + O_PG) == 0, "Encoder links: Seite 1")
    HALF = 0x2002D000; uc.mem_write(HALF, bytes(0xC00))
    old0 = e.r32(0x200004A0); e.w32(0x200004A0, HALF); e.w32(HALF + 0xB80, UI)
    vt0 = e.r32(UI); e.w32(UI, 0xA0158)                          # echte UI-vtable aus dem Flash (vt[1] = lr_button_hook)
    tr = []
    hk = e.uc.hook_add(UC_HOOK_CODE, lambda uc_, a_, s_, ud: tr.append(a_), begin=0x0, end=0xFFFFFFFF)
    e.call(0x4C4D); e.call(0x4C65)                               # Encoder-Taster: druecken, loslassen (wie EncButton_scan)
    e.uc.hook_del(hk)
    fw = sorted({hex(x) for x in tr if x < 0xAF000})
    check(not [x for x in tr if 0x2A774 <= x < 0x2A848 or 0x1EFA8 <= x < 0x1F000 or 0x2BB34 <= x < 0x2BC00], f"echter Druck-Rueckruf (0x4C4C): Ui_onButton-Original nie erreicht ({len(fw)} Firmware-Adressen)")
    e.w32(UI, vt0); e.w32(0x200004A0, old0)
    e.w32(node + 0x54, 0xFFFFFFFF); e.call(nm["sv_enc_hook"] | 1, UI, 0, 1)
    check(e.r32(node + 0x54) == 0, "kaputte Auswahl (−1) des Knotens wird zurueckgesetzt")
    e.call(nm["sv_enc_hook"] | 1, UI, 0, -1 & 0xFFFFFFFF)          # 055h: wieder Seite 1 der Ziele
    check(press(3) == 1 and len(calls) == n0, "links unten auf LFO: letzter Reiter, nichts")
    check(btn(0, 0, 0) == 1 and calls[-1] == ("open", CTL, FXN), f"links oben auf LFO → Master FX ({calls[-1:]})")
    check(btn(0, 1, 0) == 1, "Loslassen verbraucht")
    poll(8800)
    check(e.r32(lp() + 0x80) == 2 and e.r32(LIST + 0x1C) == 32, "wieder Master FX mit Reitern")
    check(d.visible(lst), "LFO → Master FX: von der LFO-Seite verdeckte Liste wieder sichtbar")
    check(btn(11, 0, 1) == 1 and calls[-1] == ("close", CTL), "Master FX: Shift + View → zu"); btn(11, 1, 1)
    poll(8850)
    check(rd(st + O_LAST) == 0 and not e.r32(lp() + 0x70) and e.r32(LIST + 0x1C) == 10, "zu: letzter Reiter FX, Reiter weg, Liste zurueck")
    open_fx(8900); press(3); poll(9000)
    check(btn(7, 0, 0) == 1 and calls[-1] == ("close", CTL), "Back auf LFO → Ansicht (nicht Master FX)"); btn(7, 1, 0)
    poll(9050)
    check(rd(st + O_LAST) == 1, "letzter Reiter LFO")
    n0 = len(calls)
    check(btn(11, 0, 1) == 1 and calls[-1] == ("open", CTL, node), "Ansicht: Shift + View oeffnet direkt die LFO-Seite"); btn(11, 1, 1)
    poll(9100)
    check(e.r32(lp() + 0x80) == 1 and rd(st + O_TABCUR + 1) == 1, "LFO offen, Band ohne Gleiten")
    check(btn(11, 0, 1) == 1 and calls[-1] == ("close", CTL), "LFO: Shift + View → zu"); btn(11, 1, 1)
    poll(9150)
    e.w32(APP + 0x2FC, SCR); e.w32(SCR + 0x2C, ROOT); poll(9200); n0 = len(calls)
    check(btn(3, 0, 0) == 0 and btn(0, 0, 0) == 0 and btn(11, 0, 1) == 0 and len(calls) == n0, "Hauptmenue offen: Tasten bleiben Firmware")
    btn(3, 1, 0); btn(0, 1, 0); btn(11, 1, 1)
    e.w32(0x1FFF4518, 0b100100)                                 # Spuren 3 und 6 gewaehlt, Per Track
    open_fx(9300); press(3)
    check(rd(st + O_SEL) == 2 and rd(st + O_VIEWT) == 8, f"Reiter oeffnet LFO der ersten gewaehlten Spur (LFO {rd(st + O_SEL) + 1})")
    press(0); poll(9400)
    mode(3 + 6); press(3)
    check(rd(st + O_SEL) == 6 and rd(st + O_VIEWT) == 2, f"Multi LFO = LFO 7: LFO 7 auf Spur 3 ({rd(st + O_SEL) + 1}/{rd(st + O_VIEWT)})")
    press(7); mode(0); e.w32(0x1FFF4518, 0); poll(9500)
    print("   055h: Reset per Doppel-Tippen, Neuzeichnen begrenzt")
    e.w32(APP + 0x2FC, SCR); e.w32(SCR + 0x2C, node); poll(9600)
    uc.mem_write(st + O_SEL, bytes([0])); uc.mem_write(st + O_VIEWT, bytes([8]))
    knob(6, 3); poll(9610)
    amt = lambda L, t, k: int.from_bytes(bytes(uc.mem_read(st + 36 + L * 64 + t * 8 + k, 1)), "little", signed=True)
    a0 = amt(0, 0, 1)
    check(a0 != 0, f"Cutoff-Tiefe gesetzt ({a0})")
    def touch(k, ev): return e.call(nm["lfo_page_touch"] | 1, k, ev)
    def tap(k, t, lang=80): ms(t); touch(k, 0); poll(t); poll(t + lang); touch(k, 1)
    tap(6, 9700); poll(10500)
    check(amt(0, 0, 1) == a0, "einmal Tippen: kein Reset")
    tap(6, 10600); poll(10900); tap(6, 10900)
    check(amt(0, 0, 1) == 0 and "Cutoff reset" in texts(), f"Doppel-Tippen: Cutoff → Off, Meldung ({amt(0, 0, 1)}, {[x for x in texts() if 'reset' in x]}, pg {rd(st + 1604)})")
    Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "08_lfo_reset_tap.png"))
    knob(6, 4); knob(7, 2); poll(11000); v = amt(0, 0, 1)
    tap(6, 11100, 600); poll(11750); tap(6, 11750)
    check(v != 0 and amt(0, 0, 1) == v, f"erst gehalten (Feindrehen), dann getippt: kein Reset ({amt(0, 0, 1)})")
    tap(6, 12300); poll(12800); tap(6, 12800)
    check(amt(0, 0, 1) == v, "Pause zu lang (> 350 ms): kein Reset")
    tap(6, 13400); knob(6, 1); v = amt(0, 0, 1); poll(13600); tap(6, 13600)
    check(amt(0, 0, 1) == v, "Drehen zwischen den Tipps: kein Reset")
    tap(6, 14100); tap(9, 14250)
    check(amt(0, 0, 1) == v, "Tippen auf zwei verschiedene Knobs: kein Reset")
    uc.mem_write(UI + 0x18, bytes([1])); tap(6, 14700); poll(14850); tap(6, 14850); uc.mem_write(UI + 0x18, bytes([0]))
    check(amt(0, 0, 1) == 0 and amt(0, 0, 2) == 0, "Shift + Doppel-Tippen: alle Ziele des LFO aus")
    check("LFO1 targets off" in texts(), "Meldung „LFO1 targets off“")
    knob(1, 2); f1 = rd(st + O_FORM); tap(1, 15300); poll(15800)
    check(f1 != 0 and rd(st + O_FORM) == f1, "kurzes Antippen (Geister-Touch): kein Reset")
    n0 = len(d.eve.frames); touch(2, 0)
    for t in range(15900, 16900, 5): touch(2, 2); poll(t)      # Halten: Halte-Ereignisse alle 5 ms, eine Sekunde
    touch(2, 1); nf = len(d.eve.frames) - n0
    check(nf <= 1000 // 25 + 2, f"Halten: hoechstens 40 Bilder/s ({nf} Bilder in 1 s)")
    e.w32(APP + 0x2FC, SCR); e.w32(SCR + 0x2C, node)            # fuer E) wieder offen

    print("   055h: Seite 2 der Ziele")
    poll(17000); e.call(nm["sv_enc_hook"] | 1, UI, 0, 1); c0 = len(d.eve.cmd_log); poll(17100)
    t = [c[5] for c in d.eve.cmd_log[c0:] if c[0] == 0x0C]
    check(all(x in t for x in ("Pan", "Delay", "Reverb", "Start", "End", "Attack", "Decay")) and "Volume" not in t,
          f"Seite 2: Pan Delay Reverb Start End Attack Decay ({[x for x in t if x[:1].isalpha()][:16]})")
    check("Form" in t and not any(x in t for x in ("Polarity", "Mod To", "Rate Mod")), "Seite 2: Form bleibt, Polarity/Mod To/Rate Mod nur auf Seite 1 (F17)")
    fr = d.eve.frames[-1]
    dots = [(fr[21, 154:157].max(), fr[21, 164:167].max())]
    check(dots[0][1] > dots[0][0] > 30, f"Seitenpunkte oben mittig: rechter hell, linker gedimmt ({dots})")
    from PIL import Image as _I; _I.fromarray(fr).save(os.path.join(SCREENS, "08_lfo_page2.png"))
    vt_ = rd(st + O_VIEWT); tt = vt_ if vt_ < 8 else rd(st + O_SEL)
    amt2 = lambda L, t_, k: int.from_bytes(bytes(uc.mem_read(st + (36 + L * 64 + t_ * 8 + k if k < 8 else 1084 + L * 64 + t_ * 8 + k - 8), 1)), "little", signed=True)
    knob(5, 2); knob(6, 1); knob(8, -2)
    check(amt2(rd(st + O_SEL), tt, 7) == 1 and amt2(rd(st + O_SEL), tt, 8) == 1 and amt2(rd(st + O_SEL), tt, 10) == -1,
          f"Knob 5/6/8 auf Seite 2: Pan +1, Delay +1, Start −1 (kleiner Schritt) ({[amt2(rd(st + O_SEL), tt, k) for k in range(7, 14)]})")
    nb = e.call(nm["lfo_cfg_write"], 0x1FFFB480, 0, 0x7F); txt = bytes(uc.mem_read(0x1FFFB480, nb)).decode()
    check(":7:1" in txt and ":10:-1" in txt, f"engines.cfg mit Zielen 7…13 ({txt.strip().splitlines()[-1:]})")
    e.call(nm["sv_enc_hook"] | 1, UI, 0, -1 & 0xFFFFFFFF); c0 = len(d.eve.cmd_log); poll(17300)
    t = [c[5] for c in d.eve.cmd_log[c0:] if c[0] == 0x0C]
    check("Volume" in t and "Pan" not in t, f"zurueck auf Seite 1 ({t})")
    e.call(nm["lfo_cfg_reset"])

    print("   055i: Rate fein (freie Rate in mHz)")
    O_MHZ = 1612; L_ = rd(st + O_SEL)
    mhz = lambda: int.from_bytes(bytes(uc.mem_read(st + O_MHZ + 2 * L_, 2)), "little")
    rate_txt = lambda: [x for x in texts(40) if x.endswith(" Hz")][-1:]
    uc.mem_write(st + 20 + L_, bytes([0]))                      # sync aus: freie Rate
    uc.mem_write(st + 12 + L_, bytes([14])); uc.mem_write(st + O_MHZ + 2 * L_, b"\0\0")
    knob(2, 1); poll(17500)
    check(mhz() == 1010 and rate_txt() == ["1.01 Hz"], f"langsam drehen: 1.00 → 1.01 Hz ({mhz()} mHz, {rate_txt()})")
    for _ in range(6): knob(2, 1)
    poll(17600); check(1070 <= mhz() <= 1075 and rate_txt() == [f"{mhz() // 1000}.{mhz() // 10 % 100:02d} Hz"], f"7 Rasten: ~1.07 Hz ({mhz()}, {rate_txt()})")
    m0 = mhz(); shiftd(1); knob(2, 1); shiftd(0)
    check(mhz() - m0 == 2, f"Shift + Rate: 0,2 % ({m0} → {mhz()} mHz)")
    m0 = mhz(); knob(2, 6)
    check(mhz() > m0 * 1.1, f"schnell drehen: grosser Schritt ({m0} → {mhz()})")
    for _ in range(400): knob(2, 8)
    check(mhz() == 42000, f"oben begrenzt auf 42 Hz ({mhz()})")
    for _ in range(400): knob(2, -8)
    poll(17700); check(mhz() == 50 and rate_txt() == ["0.050 Hz"], f"unten 0.050 Hz ({mhz()}, {rate_txt()})")
    for _ in range(3): knob(2, 1)
    nb = e.call(nm["lfo_cfg_write"], 0x1FFFB480, 0, 0x7F); txt = bytes(uc.mem_read(0x1FFFB480, nb)).decode()
    check(f"R{L_ + 1}={mhz()}" in txt, f"engines.cfg: Rn=mHz ({[x for x in txt.splitlines() if x.startswith('R')]})")
    e.call(nm["lfo_cfg_reset"])

    print("   055k: Seite DS nur mit Zielen aus der DS-Ansicht (Shift + Drehen), Seitenname „DS Kick“")
    O_DSP, O_DSM = 2152, 2208
    L_ = rd(st + O_SEL); uc.mem_write(st + O_VIEWT, bytes([8]))
    dsp = lambda: list(bytes(uc.mem_read(st + O_DSP + 7 * L_, 7))) + list(bytes(uc.mem_read(st + 2736 + 3 * L_, 3)))   # 15.12. F17: 10 Plaetze (dsp2)
    amtd = lambda i: int.from_bytes(bytes(uc.mem_read(st + O_AMT3 + L_ * 64 + L_ * 8 + 6 + i - 8 if 6 + i >= 8 else st + 1084 + L_ * 64 + L_ * 8 + 6 + i, 1)), "little", signed=True)
    def frame_texts(t_):
        c0 = len(d.eve.cmd_log); poll(t_); return [c[5] for c in d.eve.cmd_log[c0:] if c[0] == 0x0C]
    uc.mem_write(st + O_PG, bytes([0])); t = frame_texts(18000)
    check("Sound" in t, "Seitenname „Sound“ oben")
    for _ in range(3): e.call(nm["sv_enc_hook"] | 1, UI, 0, 1)
    t = frame_texts(18100)
    check(rd(st + O_PG) == 1 and "Mix/Env" in t, f"ohne DS-Ziele: nur 2 Seiten, Encoder bleibt auf Mix/Env (Seite {rd(st + O_PG) + 1})")
    e.call(nm["lfo_ds_knob"] | 1, L_, 0, 2, 3)          # Kick, Decay, schnell → +5
    e.call(nm["lfo_ds_knob"] | 1, L_, 0, 0, 1)          # Kick, Pitch +1 → sortiert davor
    check(dsp()[:3] == [1, 3, 0] and rd(st + O_DSM + L_) == 1 and amtd(0) == 1 and amtd(1) == 5,
          f"Shift + Drehen in der DS-Ansicht: Plaetze Pitch, Decay (sortiert), Tiefen +1 / +5 ({dsp()}, {amtd(0)}, {amtd(1)})")
    mk = e.call(nm["lfo_ds_mark"] | 1, L_, 0, 2)
    check(mk == (0x1000000 | [0xE69F00, 0x56B4E9, 0xD55E00, 0x3FD0C9, 0xE040D0, 0x009E73, 0x3A6FE0, 0xBDBDBD][L_]) and e.call(nm["lfo_ds_mark"] | 1, L_, 0, 1) == 0,
          f"Markierung in der DS-Ansicht: Decay in LFO-Farbe, Tone keine ({mk:#x})")
    e.call(nm["sv_enc_hook"] | 1, UI, 0, 1); t = frame_texts(18200)
    check(rd(st + O_PG) == 2 and "DS Kick" in t and "Pitch" in t and "Decay" in t and "Tone" not in t and "Click" not in t,
          f"Seite 3 „DS Kick“ nur mit Pitch und Decay ({[x for x in t if x[:1].isalpha()][:24]})")
    fr = d.eve.frames[-1]; Image.fromarray(fr).save(os.path.join(SCREENS, "08_lfo_page_ds.png"))
    knob(7, 3); knob(6, -1)
    check(amtd(1) == 4 and dsp()[:3] == [1, 3, 0], f"Knob 7 (leeres Feld) aendert nichts, Knob 6 Decay −1 ({amtd(1)}, {dsp()})")
    knob(5, -1); frame_texts(18300)
    check(dsp()[:2] == [1, 3] and amtd(0) == 0, "Tiefe auf 0 gedreht: Feld bleibt waehrend der Bedienung")
    tap(5, 18400); poll(18600); tap(5, 18600); poll(18650); t = frame_texts(18760)
    check(dsp()[:2] == [1, 3] and amtd(0) == 0 and amtd(1) == 4 and "Pitch" in t and "Decay" in t,
          f"055l Doppel-Tippen: Pitch nur auf Off, Feld bleibt ({dsp()}, {amtd(0)}, {[x for x in t if x[:1].isalpha()][:30]})")
    e.call(nm["lfo_page_sync"] | 1, 0); e.call(nm["lfo_page_sync"] | 1, SCR); t = frame_texts(18780)
    check(dsp()[:3] == [1, 3, 0] and amtd(0) == 0 and amtd(1) == 4 and "Pitch" in t and "Decay" in t,
          f"F19: LFO-Seite neu geoeffnet: Pitch bleibt mit Tiefe 0 stehen ({dsp()}, {[x for x in t if x[:1].isalpha()][:30]})")
    nb = e.call(nm["lfo_cfg_write"], 0x1FFFB480, 0, 0x7F); txt = bytes(uc.mem_read(0x1FFFB480, nb)).decode()
    ln = [x for x in txt.splitlines() if x.startswith("D")]; mem = bytes(uc.mem_read(st, 3000))
    e.call(nm["lfo_cfg_reset"] | 1); leer = dsp()
    for x in txt.splitlines():
        uc.mem_write(0x1FFFB480, x.encode() + b"\0"); e.call(nm["lfo_cfg_line"] | 1, 0x1FFFB480, len(x))
    check(leer == [0] * 10 and dsp()[:3] == [1, 3, 0] and amtd(1) == 4, f"F19: Ziel mit Tiefe 0 ueberlebt Speichern und Laden ({ln}, {dsp()})")
    uc.mem_write(st, mem)
    print("   F19: Delete = Shift + Knob beruehren und drehen")
    O_DELK, O_DELV = 890, 891
    touch(5, 0); t = frame_texts(18880); check("Delete" not in t and "Pitch" in t, "ohne Shift beruehren: kein Delete"); touch(5, 1)
    shiftd(1); t = frame_texts(18980); check("Delete" not in t and "Pitch" in t, "Shift allein: kein Delete")
    touch(5, 0); t = frame_texts(19080); check("Delete" in t and "Pitch" not in t and "Decay" in t, f"Shift + beruehren: Name wird „Delete“ ({[x for x in t if x[:1].isalpha()][:30]})")
    for _ in range(6): knob(5, 1)
    frame_texts(19180); Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "08_lfo_delete.png"))
    check(rd(st + O_DELV) == 60 and dsp()[:2] == [1, 3] and amtd(0) == 0, f"6 Rasten: Balken 60 %, Ziel und Tiefe unveraendert ({rd(st + O_DELV)})")
    touch(5, 1); t = frame_texts(19280); check(rd(st + O_DELV) == 0 and "Pitch" in t and "Delete" not in t, "losgelassen: abgebrochen")
    touch(5, 0); 
    for _ in range(9): knob(5, 1)
    shiftd(0); knob(5, 1); check(dsp()[:2] == [1, 3] and amtd(0) == 1 and rd(st + O_DELV) == 0, f"Shift vorher losgelassen: kein Loeschen, normale Tiefe ({amtd(0)})")
    knob(5, -1); touch(5, 1); shiftd(1)
    o = amt(0, 0, 1); ms(19380); touch(6, 0); touch(6, 1); touch(6, 0); touch(6, 1); check(amtd(1) == 4 and amt(0, 0, 1) == o, "Shift + Doppel-Tippen auf DS-Feld: schaltet nicht alle Ziele aus")
    uc.mem_write(st + O_AMT3 - 548 + ((L_ + 1) % 8) * 64 + L_ * 8 + 6, bytes([7]))    # zweiter LFO auf demselben Ziel (amt2)
    touch(5, 0); 
    for _ in range(10): knob(5, 1)
    t = frame_texts(19480)
    check(dsp()[:2] == [0, 3] and "Pitch" not in t and "Decay" in t and "Pitch deleted" in t, f"100 %: Pitch weg, Decay bleibt auf seinem Knob ({dsp()}, {[x for x in t if x[:1].isalpha()][:30]})")
    check(rd(st + O_AMT3 - 548 + ((L_ + 1) % 8) * 64 + L_ * 8 + 6) == 0, "Tiefen aller LFOs auf diesem Ziel sind 0")
    for _ in range(5): knob(5, 5)
    check(dsp()[:2] == [0, 3] and amtd(1) == 4, "weiterdrehen: nichts passiert"); touch(5, 1); shiftd(0)
    e.call(nm["lfo_page_sync"] | 1, 0); e.call(nm["lfo_page_sync"] | 1, SCR); t = frame_texts(19580)
    check(dsp()[:2] == [3, 0] and amtd(0) == 4, f"neu geoeffnet: Luecke geschlossen ({dsp()})")
    OFF[0] += 1000
    for k_ in range(0, 11): e.call(nm["lfo_ds_knob"] | 1, L_, 8, k_, 1)      # F17: DS Free (15 Parameter)
    check(sum(1 for x in dsp() if x) == 10 and 11 not in dsp() and rd(st + O_DSM + L_) == 9, f"F17: hoechstens 10 Plaetze, das 11. Ziel wird abgelehnt ({dsp()})")
    e.call(nm["sv_enc_hook"] | 1, UI, 0, 1); t = frame_texts(18790)
    check("Polarity" not in t and "Rate Mod" not in t and "Ratio" in t and "Pitch" in t and sum(1 for x in t if x == "+1") >= 10,
          f"F17: DS-Seite mit 10 Feldern, ohne Polarity/Rate Mod ({[x for x in t if x[:1].isalpha()][:30]})")
    knob(14, 2)
    check(int.from_bytes(bytes(uc.mem_read(st + 2768 + L_ * 16 + L_ * 2 + 1, 1)), "little", signed=True) == 2, "F17: Knob 15 auf der DS-Seite = DS-Platz 10 (Ziel 33)")
    fr = d.eve.frames[-1]; Image.fromarray(fr).save(os.path.join(SCREENS, "08_lfo_page_ds10.png"))
    e.call(nm["lfo_ds_knob"] | 1, L_, 1, 0, 1)
    check(dsp() == [1] + [0] * 9 and rd(st + O_DSM + L_) == 2, f"anderes Modell auf der Spur: alte Plaetze weg ({dsp()})")

    print("   0.3: Seite „Grain“ auf Granular-Spuren (ersetzt den eigenen Granular-LFO)")
    SLM = 0x1FFF9800; sl_old = bytes(uc.mem_read(SLM, 8 + 4 * 8))
    uc.mem_write(SLM, (0x511CE021).to_bytes(4, "little")); uc.mem_write(SLM + 4 + 4 * L_, (9).to_bytes(4, "little"))
    amtg = lambda k: int.from_bytes(bytes(uc.mem_read(st + (O_AMT3 + k - 16 if k < 24 else 2216 + k - 24) + L_ * 64 + L_ * 8, 1)), "little", signed=True)
    uc.mem_write(st + O_PG, bytes([2])); t = frame_texts(18900)
    check("Grain" in t and "Position" in t and "Density" in t and "DS Kick" not in t and "DS Snare" not in t,
          f"Granular-Spur: Seite 3 = Grain mit 7 Zielen, DS-Seite verdeckt ({[x for x in t if x[:1].isalpha()][:30]})")
    knob(5, 3); knob(10, 1); knob(11, -1); t = frame_texts(19000)
    check(amtg(21) == 5 and amtg(26) == 1 and amtg(27) == -1 and "+5" in t,
          f"Knobs der Seite: Position +5, Speed +1, Density −1 ({amtg(21)}, {amtg(26)}, {amtg(27)})")
    knob(12, 3); knob(13, 1); knob(14, -1); t = frame_texts(19050)
    check(amtg(28) == 5 and amtg(29) == 1 and amtg(30) == -1 and "Shape" in t and "Jitter" in t and "Grains" in t and "Polarity" not in t,
          f"F17: Grain-Seite Knobs 13…15 = Shape, Jitter, Grains ({amtg(28)}, {amtg(29)}, {amtg(30)})")
    fr = d.eve.frames[-1]; Image.fromarray(fr).save(os.path.join(SCREENS, "08_lfo_page_grain.png"))
    nb = e.call(nm["lfo_cfg_write"], 0x1FFFB480, 0, 0x7F); txt = bytes(uc.mem_read(0x1FFFB480, nb)).decode()
    check(f"{L_}:21:5" in txt and f"{L_}:27:-1" in txt, f"engines.cfg speichert Grain-Ziele ({[x for x in txt.splitlines() if x.startswith('A')]})")
    e.call(nm["sv_enc_hook"] | 1, UI, 0, 1); frame_texts(19100)
    check(rd(st + O_PG) == 2, "Encoder: Grain ist die letzte Seite")
    for k_ in (21, 26, 27, 28, 29, 30): uc.mem_write(st + (O_AMT3 + k_ - 16 if k_ < 24 else 2216 + k_ - 24) + L_ * 64 + L_ * 8, b"\0")
    uc.mem_write(SLM, sl_old); frame_texts(19200)   # Seite 2 bleibt gewaehlt (naechste Pruefung)
    vw = bytes(uc.mem_read(st + O_VIEWT, 1)); frame_texts(19230)
    M0 = bytes(uc.mem_read(st + 28, 512)) + bytes(uc.mem_read(st + 1084, 512)); ms(19260); shiftd(1); touch(5, 0)
    for _ in range(25): knob(5, 5)                                # letztes Ziel: Seite verschwindet unter dem Finger
    check(dsp() == [0] * 10 and rd(st + O_DSM + L_) == 0, f"F19: letztes Ziel geloescht ({dsp()})")
    M1 = bytes(uc.mem_read(st + 28, 512)) + bytes(uc.mem_read(st + 1084, 512))
    check(sum(1 for a_, b_ in zip(M0, M1) if a_ != b_) <= 1, "… und beim Weiterdrehen kein Ziel der Seite darunter verstellt"); touch(5, 1); shiftd(0)
    t = frame_texts(18800)
    check(rd(st + O_PG) == 2 and "Mix/Env" in t, "keine DS-Ziele mehr: Seite 3 weg, zurueck auf Mix/Env")
    e.call(nm["lfo_cfg_reset"])
    print("   055l: DS-Ansicht = eine Spur → ihr LFO, auch bei Multi LFO = Page LFO")
    COLS_ = [0xE69F00, 0x56B4E9, 0xD55E00, 0x3FD0C9, 0xE040D0, 0x009E73, 0x3A6FE0, 0xBDBDBD]
    a2 = lambda L, t, i: int.from_bytes(bytes(uc.mem_read(st + 1084 + L * 64 + t * 8 + 6 + i, 1)), "little", signed=True)
    mode(1); uc.mem_write(st + O_SEL, bytes([1]))                # Seite: LFO 2 gewaehlt
    e.call(nm["lfo_ds_knob"] | 1, 3, 0, 2, 1)
    check(a2(3, 3, 0) == 1 and a2(1, 3, 0) == 0, f"Spur 4: LFO 4, nicht der Seiten-LFO 2 ({a2(3, 3, 0)}/{a2(1, 3, 0)})")
    mk = e.call(nm["lfo_ds_mark"] | 1, 3, 0, 2)
    check(mk == (0x1000000 | COLS_[3]), f"Punkt in der Farbe von LFO 4 ({mk:#x})")
    uc.mem_write(st + O_SEL, bytes([1])); uc.mem_write(st + O_VIEWT, bytes([3])); uc.mem_write(st + O_PG, bytes([2]))
    t = frame_texts(19000)
    check("DS Kick" in t and "Decay" in t, f"LFO 2 auf Spur 4: Seite 3 zeigt die DS-Ziele der Spur ({[x for x in t if x[:1].isalpha()][:20]})")
    knob(5, 1)
    check(a2(1, 3, 0) == 1 and a2(3, 3, 0) == 1, f"dort Decay-Tiefe fuer LFO 2 drehbar, LFO 4 bleibt ({a2(1, 3, 0)}/{a2(3, 3, 0)})")
    uc.mem_write(st + O_VIEWT, bytes([8]))
    print("   16.12.: Last LFO auch in der DS-Ansicht; LFO-Knob laesst die Spur stehen")
    e.call(nm["lfo_cfg_reset"]); mode(11); uc.mem_write(st + O_SEL, bytes([2]))
    e.call(nm["lfo_ds_knob"] | 1, 0, 0, 2, 1); mk = e.call(nm["lfo_ds_mark"] | 1, 0, 0, 2)
    check(a2(2, 0, 0) == 1 and a2(0, 0, 0) == 0 and mk == (0x1000000 | COLS_[2]), f"DS Spur 1: LFO 3, Punkt in seiner Farbe ({mk:#x}, {e.cstr(st + 712)})")
    uc.mem_write(st + O_SEL, bytes([0])); uc.mem_write(st + O_VIEWT, bytes([8])); knob(0, 1); knob(0, 1)
    check(rd(st + O_SEL) == 2 and rd(st + O_VIEWT) == 0, f"LFO 1 → 3: Spur 1 bleibt ({rd(st + O_SEL) + 1}/{rd(st + O_VIEWT)})")
    frame_texts(19050); knob(0, -1); knob(0, -1); check(rd(st + O_SEL) == 0 and rd(st + O_VIEWT) == 8, "zurueck auf LFO 1: eigene Spur")
    mode(0); e.call(nm["lfo_cfg_reset"])
    print("   055j: eine Farbe je LFO")
    COLS = [0xE69F00, 0x56B4E9, 0xD55E00, 0x3FD0C9, 0xE040D0, 0x009E73, 0x3A6FE0, 0xBDBDBD]
    uc.mem_write(st + O_PG, bytes([0])); uc.mem_write(st + O_VIEWT, bytes([8])); tiles = []
    import numpy as _np
    for L in range(8):
        uc.mem_write(st + O_SEL, bytes([L])); knob(6, 4 + L); knob(7, -3); poll(18400 + L * 137)
        fr = _np.array(d.eve.frames[-1]); tiles.append(fr)
        c = COLS[L]; rgb = _np.array([(c >> 16) & 255, (c >> 8) & 255, c & 255])
        hit = int((_np.abs(fr[60:125, 20:270, :3].astype(int) - rgb).sum(axis=2) < 30).sum())
        check(hit >= 20, f"LFO {L + 1}: Kurve in eigener Farbe #{c:06X} ({hit} Pixel)")
    grid = _np.concatenate([_np.concatenate(tiles[r * 4:r * 4 + 4], axis=1) for r in range(2)], axis=0)
    Image.fromarray(grid).save(os.path.join(SCREENS, "08_lfo_farben.png"))
    e.call(nm["lfo_cfg_reset"])

    print("   15.12.: LFO-Aenderungen sichern sich selbst, neues Projekt ohne alte LFOs")
    DF = e.call(nm["sv_dirty_flag"] | 1)
    def marks(f): e.w32(DF, 0); f(); return e.r32(DF) == 1
    e.call(nm["lfo_cfg_reset"] | 1)
    check(DF and marks(lambda: knob(1, 1)) and marks(lambda: knob(2, 3)) and marks(lambda: knob(5, 4)), "Form, Rate, Ziel-Tiefe gedreht → engines.cfg wird neu geschrieben")
    check(not marks(lambda: knob(0, 1)), "nur LFO-Auswahl: nichts zu sichern"); knob(0, -1)
    check(marks(lambda: e.call(nm["lfo_ds_knob"] | 1, 0, 0, 0, 5)) and marks(lambda: e.call(nm["lfo_tgt_knob"] | 1, 0, 3, 5)), "Shift + Drehen (DS-Seite, Granular-Seite) sichert")
    e.call(nm["lfo_copy"] | 1); check(marks(lambda: e.call(nm["lfo_paste"] | 1, 1)), "Paste sichert")
    nb = e.call(nm["lfo_cfg_write"], 0x1FFFB480, 0, 0x7F); SLM = e.r32(0x1FFF9800)
    e.call(nm["sl_reset"] | 1) if not SLM else None
    e.call(nm["sl_new_project"] | 1); nb2 = e.call(nm["lfo_cfg_write"], 0x1FFFB480, 0, 0x7F)
    check(nb > 0 and nb2 == 0, f"neues Projekt: LFOs auf Standard (vorher {nb} Zeichen, jetzt {nb2})")
    print("E) anderes Untermenue / Menue zu")
    uc.mem_write(OTHER, bytes(0x5C)); uc.mem_write(NAME_X, b"LFOX\0"); call5(0x3350D, OTHER, ROOT, NAME_X, 0, 0)
    e.w32(SCR + 0x2C, OTHER); ms(4000); sync()
    check(not d.visible(slot), "anderes Untermenue (\"LFOX\"): Seite weg")
    e.w32(SCR + 0x2C, node); ms(4100); sync()
    check(d.visible(slot) and not d.visible(lst), "zurueck auf LFO: Seite wieder da")
    ms(4200); sync(0)
    check(not d.visible(slot) and e.r32(p + 0x70) == 0, "Menue zu (scr 0): Seite weg")
    check(knob(6, 1) == 0, "zu: Knobs wieder fuer die Firmware")
    e.w32(LFO, 0xDEADBEEF); e.w32(LFO + 8, 0x12345678); e.w32(LFO + 4, 0x87654321); ms(5000); sync()
    e.call(nm["lfo_state"] | 1); e.w32(SCR + 0x2C, node); ms(5100); sync()
    check(e.r32(LFO) == 0x1F0A0570 and lp() and e.r32(lp() + 0x68) == 0x1F0A0572 and d.visible(e.r32(lp() + 0x6C)),
          "Kaltstart (lfo_t undefiniert): neu angelegt, Seite da")
    print(f"{checks} Pruefungen, {fails} Fehler")
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
