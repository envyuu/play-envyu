#!/usr/bin/env python3
"""0.3 F10 (15.12.2026): Reiter im Hauptmenue (mtab.c). Echter Widget-Manager + EVE-Nachbau (Disp), echte Knoten (MenuItem_ctor 0x3350C),
Menue-Bildschirm als Attrappe (vtable 0xA97E0, +0x2C Knoten, +0x3C Platz der Liste), Menu_openAt/Menu_close als Mitschrift.
Geprueft: Band nur auf der obersten Ebene eines Reiters, Liste rueckt nach rechts, links oben/unten wechseln, Ende bleibt stehen,
Back auf Engines/USB/envyu = zu, Untermenue = kein Band, Verlassen = Liste zurueck. Bilder: screens/52_menu_tab_*.png
usage: emu_mtab.py PPF"""
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_nis import load_ppf
from emu_slicer import syms
from emu_display import Disp, SCREENS, MGR
from PIL import Image
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1

MILLIS = 0x20000D7C; SV = 0x1FFFB940
SCR = 0x2003E000; ROOT = 0x20001EBC; SUB = 0x2003E300
APP, CTL, FWSCR, UI = 0x2002FA00, 0x2002F900, 0x2002F700, 0x2002FE00
checks = fails = 0
def check(c, m):
    global checks, fails
    checks += 1
    if not c: fails += 1; print("  FEHLER", m)
    else: print("  ok   ", m)

def main():
    img = load_ppf(sys.argv[1]); nm = syms()
    d = Disp(img, True, nm); e = d.e; uc = e.uc
    def call5(a, a0, a1, a2, a3, a4): e.w32(e.sp, a4); return e.call(a, a0, a1, a2, a3)
    for k in [k for k in range(50) if d.slot_obj(k) and d.visible(k)]: e.call(e.r32(e.r32(MGR) + 0x28), MGR, k)
    MGRA = e.r32(MGR + 8); lst = next(k for k in range(50) if e.r32(MGRA + 4 * k) == 0)
    LIST = 0x2002E800; NOPF = 0x2002E7F0; uc.mem_write(NOPF, bytes([0x00, 0x20, 0x70, 0x47]))
    uc.mem_write(LIST, bytes(0x60)); uc.mem_write(LIST + 0x40, b"".join((NOPF | 1).to_bytes(4, "little") for _ in range(10)))
    e.w32(LIST, LIST + 0x40); e.w32(LIST + 0xC, 0x0001); e.w32(MGRA + 4 * lst, LIST)
    e.w32(LIST + 0x1C, 10); e.w32(LIST + 0x20, 28); e.w32(LIST + 0x24, 310); e.w32(LIST + 0x28, 175)
    uc.mem_write(ROOT, bytes(0x5C)); call5(0x3350D, ROOT, ROOT, 0xA490C, 0, 0)
    uc.mem_write(SUB, bytes(0x5C)); call5(0x3350D, SUB, ROOT, 0xA44E0, 0x36141, 0)       # Untermenue "Settings"
    uc.mem_write(SCR, bytes(0x100)); e.w32(SCR, 0xA97E0); e.w32(SCR + 4, MGR); e.w32(SCR + 0x3C, lst)
    uc.mem_write(FWSCR, bytes(0x40)); e.w32(FWSCR, 0xA06B8)
    uc.mem_write(UI, bytes(0x40)); e.w32(UI + 8, APP); e.w32(UI + 0x14, CTL); e.w32(CTL, APP)
    e.w32(SV, 0x5356E029); e.w32(SV + 0x64, UI)
    e.w32(0x1FFFB86C, 0)                                     # Kaltstart: kein Zustand
    calls = []
    def m_open(em):
        r0, r1 = em.uc.reg_read(UC_ARM_REG_R0), em.uc.reg_read(UC_ARM_REG_R1)
        calls.append(("open", r0, r1)); em.w32(APP + 0x2FC, SCR); em.w32(SCR + 0x2C, r1)
    def m_close(em):
        calls.append(("close", em.uc.reg_read(UC_ARM_REG_R0))); em.w32(APP + 0x2FC, FWSCR)
    e.stub(0x32D70, cb=m_open); e.stub(0x32DBC, cb=m_close)
    def sync(): e.call(nm["mt_sync"] | 1, e.r32(APP + 0x2FC)); d.pump()
    def poll(): e.call(nm["mt_poll"] | 1); d.pump()
    def btn(b, ev=0, sh=0): return e.call(nm["mt_button"] | 1, b, ev, sh)
    def press(b, sh=0): r = btn(b, 0, sh); btn(b, 1, sh); return r
    def texts(n=40): return [c[5] for c in d.eve.cmd_log if c[0] == 0x0C][-n:]
    mt = lambda: e.r32(0x1FFFB86C)

    print("A) Ansicht: nichts")
    e.w32(APP + 0x2FC, FWSCR); poll()
    check(mt() == 0 and press(3) == 0, "kein Zustand, Tasten bleiben Firmware")
    print("B) Menue-Taste: Wurzel = Reiter Menu")
    e.w32(APP + 0x2FC, SCR); e.w32(SCR + 0x2C, ROOT); sync()
    m = mt()
    check(m and e.r32(m + 0x68) == 0x4D544142 and e.r32(m + 0x70) == 1 and e.r32(m + 0x74) == 0, "Band sichtbar, Reiter 0")
    nodes = [e.r32(m + 0x78 + 4 * i) for i in range(4)]
    check(nodes[0] == ROOT and all(e.r32(n) == 0xA4928 and e.r32(n + 4) == n for n in nodes[1:]), "drei eigene Knoten (item == parent)")
    check([e.r32(n + 0x44) for n in nodes[1:]] == [nm["sl_build"] | 1, nm["um_build"] | 1, nm["env_build"] | 1], "Builder: sl_build / um_build / env_build")
    check(e.r32(LIST + 0x1C) == 32 and e.r32(LIST + 0x24) == 288, f"Liste nach rechts (x {e.r32(LIST + 0x1C)}, w {e.r32(LIST + 0x24)})")
    t = texts(80); check("M" in t and "E" in t, f"Reitertexte gezeichnet ({t[-12:]})")
    Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "52_menu_tab_menu.png"))
    n0 = len(calls)
    check(press(0) == 1 and len(calls) == n0, "links oben auf dem ersten Reiter: verbraucht, bleibt")
    print("C) links unten → Engines → USB → envyu, Ende bleibt")
    check(press(3) == 1 and calls[-1] == ("open", CTL, nodes[1]), "→ Engines"); sync()
    check(e.r32(m + 0x74) == 1 and e.r32(LIST + 0x1C) == 32, "Reiter 1, Liste bleibt gerueckt")
    Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "52_menu_tab_engines.png"))
    press(3); sync(); press(3); sync()
    check(calls[-1] == ("open", CTL, nodes[3]) and e.r32(m + 0x74) == 3, "→ USB → envyu")
    Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "52_menu_tab_envyu.png"))
    n0 = len(calls); check(press(3) == 1 and len(calls) == n0, "letzter Reiter: links unten bleibt stehen")
    check(press(0) == 1 and calls[-1] == ("open", CTL, nodes[2]), "links oben → USB"); sync()
    print("D) Back auf USB = Menue zu, Band weg, Liste zurueck")
    check(press(7) == 1 and calls[-1] == ("close", CTL), "Back → zu"); poll()
    check(e.r32(m + 0x70) == 0 and e.r32(LIST + 0x1C) == 10 and e.r32(LIST + 0x24) == 310, "Band weg, Liste zurueck")
    print("E) Untermenue: kein Band, Tasten Firmware; Back in der Wurzel = Firmware")
    e.w32(APP + 0x2FC, SCR); e.w32(SCR + 0x2C, SUB); sync()
    check(e.r32(m + 0x70) == 0 and press(3) == 0 and press(0) == 0, "Settings-Untermenue: kein Band, linke Tasten an die Firmware")
    e.w32(SCR + 0x2C, ROOT); sync()
    check(press(7) == 0, "Back in der Wurzel bleibt Firmware (schliesst selbst)")
    check(btn(3, 0, 1) == 0, "Shift + links unten: Firmware")
    print(f"{checks - fails}/{checks} ok"); sys.exit(1 if fails else 0)

if __name__ == "__main__": main()
