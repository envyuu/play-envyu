#!/usr/bin/env python3
"""055 LFO im Emulator (aus 047 ausgebaut): echter Spurknoten (Hal_createTrackNode), echtes TrackNode_updateParams
0x16994 je Audioblock (~2,9 ms), Hook lfo_read an den 7 bl ParamSlot_readIfDirty (eine Weiche, Code im ext-Bereich).
Einstellungen kommen ueber den echten cfg-Parser (lfo_cfg_line), Phasenschritte ueber lfo_poll (Hauptschleife).
Mitgeschrieben wird, was der Filter wirklich bekommt (Aufruf 0x173C0, r1) und wie viele Befehle ein Block kostet.
Nicht abgedeckt (Attrappe/Geraet): Shift + Drehen (g_knobActions erst zur Laufzeit), Seite im Menue, Tempo aus SeqCtl.
usage: emu_lfo.py PolyendPlay_v1.6.0_mod.ppf ../stock/firmware.bin
"""
import sys, os, struct
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R1
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from emu_nis import load_ppf  # noqa: E402
from emu_slicer import Rig, syms  # noqa: E402
import numpy as np  # noqa: E402

MILLIS = 0x20000D7C
SL_NODE = 0x1FFF9800 + 0xAC
LFO_T = 0x1FFFB6E0
STR = 0x1FFFB400          # Zeilenpuffer fuer cfg-Zeilen (Namenspuffer, im Emulator frei)
OUT = 0x1FFFB480
# ls_t-Offsets (lfo.c): magic 0, form 4, rate 12, sync 20, restart 28, amt 36 (8·8·8), mask 548, ph 556, val 588,
# rnd 620, r0 624, r1 640, last_ms 656, bpm10 660, inc 664
O_AMT, O_MASK, O_PH, O_VAL, O_BPM = 36, 548, 556, 588, 660
fails = 0; checks = 0
def check(c, m):
    global fails, checks
    checks += 1
    if not c: fails += 1; print("  FEHLER", m)
    else: print("  ok   ", m)


class Bench:
    def __init__(self, img, patched, nm, track=0):
        self.r = Rig(img, patched, nm, track=track); self.e = e = self.r.e; self.track = track; self.nm = nm
        self.node = self.r.node
        if patched: e.w32(SL_NODE + 4 * track, self.node)
        self.freq = []
        def h(uc, a, s, ud): self.freq.append(uc.reg_read(UC_ARM_REG_R1) & 0xFFFF)
        e.uc.hook_add(UC_HOOK_CODE, h, begin=0x173C0, end=0x173C1)
        self.ins = 0
        def hc(uc, a, s, ud): self.ins += 1
        self._hc = hc
        self.st = e.call(nm["lfo_state"]) if patched else 0
    def slot(self, i): return self.e.call(self.e.r32(self.e.r32(self.node) + 0x18), self.node, i)
    def set_step(self, i, v): self.e.call(0x14601, self.slot(i), 1, v & 0xFFFF)
    def cfg(self, line):
        b = line.encode() + b"\0"
        self.e.uc.mem_write(STR, b)
        r = self.e.call(self.nm["lfo_cfg_line"], STR, len(line))
        self.e.call(self.nm["lfo_poll"])
        return r
    def blocks(self, n, t0=0, dt=3):
        out = []; e = self.e
        h = e.uc.hook_add(UC_HOOK_CODE, self._hc)
        self.ins = 0
        for k in range(n):
            e.w32(MILLIS, t0 + k * dt); f0 = len(self.freq)
            e.call(0x16995, self.node)
            out.append(self.freq[-1] if len(self.freq) > f0 else None)
        e.uc.hook_del(h)
        return out, self.ins / n


def signed(v): return v - 65536 if v >= 32768 else v
def apply(e, fn, st, t, idx, base, lo, hi):
    """lfo_apply(s, t, idx, base, lo, hi): Argumente 5/6 auf den Stack (AAPCS)."""
    e.w32(e.sp, lo); e.w32(e.sp + 4, hi)
    return signed(e.call(fn, st, t, idx, base) & 0xFFFF)
def period_ms(v, dt=3):
    v = np.array(v, float); m = (v.max() + v.min()) / 2; s = (v > m).astype(int); zc = np.where(np.diff(s) > 0)[0]
    return np.diff(zc).mean() * dt if len(zc) > 1 else 0


def main():
    ppf, orig = sys.argv[1], sys.argv[2]
    nm = syms(); img = load_ppf(ppf); oimg = bytearray(open(orig, "rb").read())

    print("A) Original-Image: Cutoff per Step, 400 Bloecke")
    bo = Bench(oimg, False, {})
    bo.set_step(1, 5000)
    fo, ins_o = bo.blocks(400)
    lo_ = [x for x in fo if x is not None]
    check(len(lo_) == 1, f"Original rechnet den Filter nur einmal (dirty) ({len(lo_)}x)")
    f_static = lo_[0] if lo_ else None

    print("B) 055 ohne Zuweisung: verhaelt sich wie das Original")
    b = Bench(img, True, nm)
    check(b.st and b.e.r32(b.st) == 0x1F0A0555 and b.e.r32(LFO_T) == 0x1F0A0570, "Zustand angelegt (lfo_t + ls_t auf dem Heap)")
    check(b.e.r32(b.st + O_BPM) == 1200, "Offsets ls_t stimmen (bpm10 = 1200)")
    b.set_step(1, 5000)
    f0, ins_0 = b.blocks(300)
    n0 = [x for x in f0 if x is not None]
    check(len(n0) == 1 and n0[0] == f_static, f"keine Tiefe → Filter einmal, gleicher Wert ({len(n0)}x, {n0[:1]} / {f_static})")
    print(f"   Befehle je Block: Original {ins_o:.0f}, 055 ohne LFO {ins_0:.0f}")
    check(ins_0 - ins_o < 120, f"ohne Zuweisung kaum Mehrlast (+{ins_0 - ins_o:.0f} Befehle, Schnellweg)")

    print("C) cfg 'A1=0:1:30' → LFO 1 Sinus 1 Hz, Tiefe 30 auf Spur 1 Cutoff")
    check(b.cfg("A1=0:1:30") == 1, "Zeile gehoert dem LFO")
    check(b.e.r32(b.st + O_MASK) & 0xFF == 0b10, "Maske Spur 1 = Cutoff")
    fv, ins_p = b.blocks(1000, t0=10000)
    v = np.array([x for x in fv if x is not None], float)
    check(len(v) == 1000, f"jeder Block rechnet den Filter neu ({len(v)}/1000)")
    print(f"   Befehle je Block mit LFO: {ins_p:.0f} (+{ins_p - ins_o:.0f} gegenueber Original)")
    check(ins_p - ins_o < 1600, "Last je Block klein (< 1600 Befehle mehr)")   # 15.12. F17: 34 Ziele, AMT/has_mod ein Zweig mehr (1504)
    sl = b.slot(1); lo, hi = signed(b.e.r32(sl + 8) & 0xFFFF), signed(b.e.r32(sl + 8) >> 16)
    print(f"   Slot Cutoff: min {lo}, max {hi}; Filterwert {v.min():.0f}…{v.max():.0f} (statisch {f_static})")
    per = period_ms(v)
    check(abs(per - 1000) < 30, f"Periode {per:.0f} ms (Soll 1000)")
    check(v.min() > 0 and v.min() < f_static < v.max(), "schwingt um den Grundwert, bleibt Tiefpass")
    d = np.abs(np.diff(v)); rng = v.max() - v.min()
    check(d.max() < rng * 0.03, f"glatt: groesster Sprung {100 * d.max() / rng:.1f} % des Hubs")

    print("D) Tiefe: 30 → 60 verdoppelt den Hub, negativ kehrt um")
    b.cfg("A1=0:1:60"); f6, _ = b.blocks(400, t0=20000)
    v6 = np.array([x for x in f6 if x is not None], float)
    check(1.7 < (v6.max() - v6.min()) / rng < 2.3, f"Hub x{(v6.max() - v6.min()) / rng:.2f}")

    print("E) Formen (Rate 1 Hz)")
    for form, name in enumerate(["Sine", "Triangle", "Ramp Up", "Ramp Dn", "Square", "S&H", "Drift"]):
        b.cfg(f"L1={form},14,0,1"); b.cfg("A1=0:1:40")
        fx, _ = b.blocks(700, t0=30000 + form * 5000)
        x = np.array([y for y in fx if y is not None], float)
        lv = len(set(x.astype(int)))
        if form == 4: ok = lv <= 3; info = f"{lv} Stufen"
        elif form == 5: ok = 2 <= lv <= 4; info = f"{lv} Werte in 2,1 s"
        elif form in (2, 3):
            dd = np.diff(x); big = np.sum(np.abs(dd) > (x.max() - x.min()) * 0.5); ok = big >= 1 and big <= 3; info = f"{big} Ruecksprung(e)"
        elif form == 6: ok = lv > 10 and np.abs(np.diff(x)).max() < (x.max() - x.min()) * 0.05 + 1; info = f"{lv} Werte, glatt"
        else: ok = lv > 50 and np.abs(np.diff(x)).max() < (x.max() - x.min()) * 0.05 + 1; info = f"{lv} Werte, glatt"
        check(ok, f"{name}: {info}")

    print("F) Rate 22 (5,9 Hz) und Sync 1/4 bei 120 BPM")
    b.cfg("L1=0,22,0,1"); fr, _ = b.blocks(600, t0=70000)
    p = period_ms([y for y in fr if y is not None])
    check(abs(p - 1000 / 5.9) < 8, f"Periode {p:.0f} ms (Soll {1000 / 5.9:.0f})")
    b.cfg("L1=0,14,6,1"); fs, _ = b.blocks(700, t0=80000)
    p = period_ms([y for y in fs if y is not None])
    check(abs(p - 500) < 15, f"Sync 1/4 @120: Periode {p:.0f} ms (Soll 500)")
    b.e.w32(b.st + O_BPM, 900); b.e.call(nm["lfo_poll"])
    b.e.w32(b.st + O_BPM, 900)   # lfo_poll liest kein Tempo (Attrappe) → bleibt 90 BPM
    fs, _ = b.blocks(900, t0=90000)
    p = period_ms([y for y in fs if y is not None])
    check(abs(p - 666.7) < 20, f"Sync 1/4 @90: Periode {p:.0f} ms (Soll 667)")

    print("G) Restart = Play: Start setzt die Phase zurueck")
    b.cfg("L1=1,14,0,1")         # Dreieck startet unten
    b.blocks(100, t0=100000)
    b.e.call(nm["lfo_transport"], 1)
    fg, _ = b.blocks(3, t0=100400)
    ph = b.e.r32(b.st + O_PH)
    check(ph < 0x03000000, f"Phase nach Start nahe 0 ({ph:#x} ≈ {ph / 2**32 * 1000:.0f} ms bei 1 Hz, 2 Bloecke danach)")
    b.cfg("L1=1,14,0,0"); b.blocks(50, t0=101000); b.e.call(nm["lfo_transport"], 1); b.blocks(2, t0=101200)
    check(b.e.r32(b.st + O_PH) > 0x08000000, "Restart = Free: Phase laeuft weiter")

    print("H) Grenzfaelle Cutoff")
    b.cfg("L1=0,14,0,1"); b.cfg("A1=0:1:100")
    b.set_step(1, 0); fz, _ = b.blocks(80, t0=110000)
    vz = {x for x in fz if x is not None}
    check(not vz or vz == {0}, f"Cutoff 0 (Filter aus) bleibt aus ({sorted(vz)[:3]})")
    b.set_step(1, -3000 & 0xFFFF); fh, _ = b.blocks(400, t0=120000)
    vh = [signed(x) for x in fh if x is not None]
    check(len(vh) == 400 and len(set(vh)) > 50, f"Hochpass wird moduliert ({len(set(vh))} Werte)")
    ap = nm["lfo_apply"]
    for val in (32767, -32768):
        b.e.w32(b.st + O_VAL, val)
        r = apply(b.e, ap, b.st, 0, 1, -3000, -10000, 10000)
        r2 = apply(b.e, ap, b.st, 0, 1, 3000, -10000, 10000)
        check(r <= -1 and r2 >= 1, f"Tiefe 100, LFO {val:+d}: Hochpass {r} bleibt < 0, Tiefpass {r2} bleibt > 0")
    b.e.w32(b.st + O_VAL, 32767)
    b.cfg("A1=0:5:100"); b.e.w32(b.st + O_VAL, 32767); rn = apply(b.e, ap, b.st, 0, 5, 0, -4800, 5900)
    check(1190 <= rn <= 1200, f"Note: Tiefe 100 = +12 Halbtoene ({rn} Cent)")
    b.set_step(1, 9990); fm, _ = b.blocks(300, t0=130000)
    check(all(x is not None for x in fm), "Grundwert nahe Maximum: geklemmt, kein Absturz")

    print("I) Slots 0–6: Bereiche (fuer Note/Fine-Skalierung)")
    for i, nmz in enumerate(["Volume", "Cutoff", "Reso", "Bits", "Drive", "Note", "Fine"]):
        s_ = b.slot(i); print(f"   {nmz:7s} min {signed(b.e.r32(s_ + 8) & 0xFFFF):6d} max {signed(b.e.r32(s_ + 8) >> 16):6d}")

    print("J) engines.cfg: Schreiben → Lesen")
    b.cfg("L3=6,20,0,0"); b.cfg("A3=2:4:-55,7:6:12")
    nbytes = b.e.call(nm["lfo_cfg_write"], OUT, 0, 0x7F)
    txt = bytes(b.e.uc.mem_read(OUT, nbytes)).decode()
    print("   " + txt.replace("\n", " | "))
    check("L3=6,20,0,0" in txt and "A3=2:4:-55,7:6:12" in txt and "A1=0:1:100" in txt, "Zeilen vollstaendig")
    b.e.call(nm["lfo_cfg_reset"])
    check(b.e.r32(b.st + O_MASK) == 0 and b.e.r32(b.st + O_MASK + 4) == 0, "Reset loescht alle Zuweisungen")
    for line in txt.strip().split("\n"): b.cfg(line)
    n2 = b.e.call(nm["lfo_cfg_write"], OUT + 0x100, 0, 0x7F)
    check(bytes(b.e.uc.mem_read(OUT + 0x100, n2)).decode() == txt, "gleicher Text nach Neu-Einlesen")
    check(b.cfg("t1=3") == 0 and b.cfg("A9=0:1:5") == 0, "fremde Zeilen gehoeren nicht dem LFO")
    b.cfg("A1=0:1:999,0:9:5,x"); amt = struct.unpack("b", bytes(b.e.uc.mem_read(b.st + O_AMT + 0 * 64 + 0 * 8 + 1, 1)))[0]
    check(amt == 100, f"kaputte Zeile: Tiefe geklemmt, Unsinn ignoriert ({amt})")

    print("M) LFO → LFO (055b): LFO 2 moduliert die Rate von LFO 1")
    O_MTO, O_MAMT = 844, 852
    rf = nm["lfo_rate_fac"]
    def setb(off, v): b.e.uc.mem_write(b.st + off, struct.pack("b" if v < 0 else "B", v))
    b.e.call(nm["lfo_cfg_reset"]); b.cfg("L1=0,14,0,1"); b.cfg("A1=0:1:60")
    check(b.e.call(rf, b.st, 0) == 16384, "ohne Quelle: Faktor 1")
    setb(O_MTO + 1, 1); setb(O_MAMT + 1, 100)
    b.e.w32(b.st + O_VAL + 4, 32767); f_hi = b.e.call(rf, b.st, 0)
    b.e.w32(b.st + O_VAL + 4, -32768 & 0xFFFFFFFF); f_lo = b.e.call(rf, b.st, 0)
    b.e.w32(b.st + O_VAL + 4, 0); f_0 = b.e.call(rf, b.st, 0)
    check(65000 < f_hi <= 65536 and f_lo == 4096 and f_0 == 16384, f"Faktoren +1 / −1 / 0: {f_hi / 16384:.2f} / {f_lo / 16384:.2f} / {f_0 / 16384:.2f} (Soll 4 / 0,25 / 1)")
    setb(O_MAMT + 1, 50); b.e.w32(b.st + O_VAL + 4, 32767)
    check(abs(b.e.call(rf, b.st, 0) - 32768) < 40, "Staerke 50 = 1 Oktave")
    setb(O_MTO + 0, 1); setb(O_MAMT + 0, 100); b.e.w32(b.st + O_VAL, 32767)
    check(abs(b.e.call(rf, b.st, 0) - 32768) < 40, "Ziel = sich selbst wird ignoriert")
    setb(O_MTO + 0, 0); setb(O_MAMT + 0, 0)
    b.cfg("L2=4,0,0,0,1,100")                             # Rechteck 0,05 Hz (+1 fuer 10 s), Ziel LFO 1, +100
    b.e.w32(b.st + O_PH + 4, 0)                            # LFO 2 am Anfang der +1-Haelfte
    fm2, _ = b.blocks(700, t0=140000)
    p = period_ms([y for y in fm2 if y is not None])
    check(abs(p - 250) < 15, f"LFO 1 mit LFO 2 = +1, Staerke +100: Periode {p:.0f} ms (Soll 250, 2 Oktaven schneller)")
    b.cfg("L2=4,0,0,0,1,-50"); b.e.w32(b.st + O_PH + 4, 0)
    fm3, _ = b.blocks(2000, t0=150000)
    p = period_ms([y for y in fm3 if y is not None])
    check(abs(p - 2000) < 120, f"Staerke −50: Periode {p:.0f} ms (Soll 2000, 1 Oktave langsamer)")
    nb = b.e.call(nm["lfo_cfg_write"], OUT, 0, 0x7F); txt = bytes(b.e.uc.mem_read(OUT, nb)).decode()
    check("L2=4,0,0,0,1,-50" in txt and "L1=" not in txt, f"engines.cfg: {txt.strip().replace(chr(10), ' | ')}")
    b.cfg("L2=4,0,0,0"); check(bytes(b.e.uc.mem_read(b.st + O_MTO + 1, 1))[0] == 0, "alte Zeile (4 Werte): Mod aus")
    b.cfg("L2=4,0,0,0,3,20"); b.cfg("L2=1,0,0,0,3")
    check(bytes(b.e.uc.mem_read(b.st + 4 + 1, 1))[0] == 4, "5 Werte: Zeile verworfen")
    b.cfg("L2=4,0,0,0,2,20")
    check(bytes(b.e.uc.mem_read(b.st + O_MTO + 1, 1))[0] == 0, "Ziel = eigener LFO beim Laden verworfen")
    b.e.call(nm["lfo_cfg_reset"])

    print("L) Shift + Drehen (echter lfo_knob; Attrappe: g_knobActions-Eintrag, ui, Auswahl, Multi LFO)")
    e = b.e; b.e.call(nm["lfo_cfg_reset"])
    UI, KOBJ, SEL, RS, TOAST = 0x2003E800, 0x2003E900, 0x1FFF4518, 0x1FFF9A40, b.st + 712
    e.uc.mem_write(UI, bytes(0x40)); e.uc.mem_write(KOBJ, bytes(0x10))
    e.w32(KOBJ, 0x9DDA0); e.uc.mem_write(KOBJ + 4, bytes([2]))           # Param 2 = Cutoff
    e.w32(0x20001C2C + 4 * 11, KOBJ)                                       # Knob 11 oben → Cutoff (wie am Geraet)
    e.w32(0x20001C2C + 4 * 5, 0)                                           # Knob 5: kein Parameter-Objekt
    e.w32(RS, 0x52534554)
    def amt(L, t, k=1): return struct.unpack("b", bytes(e.uc.mem_read(b.st + O_AMT + L * 64 + t * 8 + k, 1)))[0]
    def turn(knob, d, shift=1):
        e.uc.mem_write(UI + 0x18, bytes([shift])); return e.call(nm["lfo_knob"], UI, knob, d & 0xFFFFFFFF)
    def toast(): return e.cstr(TOAST)
    def sel(mask): e.w32(SEL, mask); e.call(nm["lfo_poll"])
    def mode(v): e.w32(RS + 4 + 12, v)
    mode(0); sel(0b100)
    check(turn(11, 1, shift=0) == 0, "ohne Shift: nicht verbraucht (Original)")
    check(turn(5, 1) == 0, "Knob ohne LFO-Ziel: nicht verbraucht (Shift bleibt Original)")
    check(turn(11, 1) == 1 and amt(2, 2) == 1 and toast() == "LFO3 Cutoff +1", f"eine Spur (3): LFO3 → Spur 3 ({toast()})")
    turn(11, -1)
    check(amt(2, 2) == 0 and toast() == "LFO3 Cutoff Off", f"zurueck auf 0: {toast()}")
    sel(0b11111100)
    check(turn(11, 3) == 1 and all(amt(t, t) == 5 for t in range(2, 8)) and amt(0, 0) == 0, "Per Track: jede Spur 3–8 ihr LFO, +5 (Beschleunigung)")
    check(toast() == "LFO 3-8 Cutoff +5", f"Toast {toast()}")
    b.e.call(nm["lfo_cfg_reset"]); mode(1); e.uc.mem_write(b.st + 696, bytes([1]))   # Seite: LFO 2 gewaehlt
    turn(11, 1)
    check(all(amt(1, t) == 1 for t in range(2, 8)) and all(amt(t, t) == 0 for t in range(2, 8)), "Page LFO: LFO 2 → Spuren 3–8")
    check(toast() == "LFO2 > T3-8 Cutoff +1", f"Toast {toast()}")
    b.e.call(nm["lfo_cfg_reset"]); mode(2)
    sel(0); sel(0b1000); sel(0b11111000)                                    # erst Spur 4, dann 4–8
    turn(11, 1)
    check(all(amt(3, t) == 1 for t in range(3, 8)), f"First Track: zuerst Spur 4 gedrueckt → LFO 4 ({toast()})")
    sel(0b11110000); turn(11, 1)
    check(amt(4, 4) == 1 and toast().startswith("LFO5 > T5-8"), f"Spur 4 abgewaehlt → niedrigste uebrige (5): {toast()}")
    sel(0); sel(0b10100100); turn(11, 1)
    check(toast() == "LFO3 > T3,6,8 Cutoff +1", f"gleichzeitig gedrueckt → niedrigste; Liste: {toast()}")
    b.e.call(nm["lfo_cfg_reset"]); mode(5)                                  # 5 = LFO 3 fest
    sel(0b11); turn(11, 1)
    check(amt(2, 0) == 1 and amt(2, 1) == 1 and toast() == "LFO3 > T1,2 Cutoff +1", f"fest LFO 3: {toast()}")
    sel(0b1); turn(11, 1)
    check(amt(0, 0) == 1, "eine Spur gewaehlt: immer ihr eigener LFO, egal welche Einstellung")
    b.e.call(nm["lfo_cfg_reset"]); mode(1); e.uc.mem_write(b.st + 696, bytes([2])); turn(11, 1)
    check(amt(0, 0) == 1 and amt(2, 0) == 0, f"Page LFO, eine Spur: weiter ihr LFO ({toast()})")
    b.e.call(nm["lfo_cfg_reset"]); mode(11); e.uc.mem_write(b.st + 696, bytes([2])); turn(11, 1)
    check(amt(2, 0) == 1 and amt(0, 0) == 0 and toast() == "LFO3 > T1 Cutoff +1", f"16.12. Last LFO, eine Spur: {toast()}")
    sel(0b110); turn(11, 1); check(amt(2, 1) == 1 and amt(2, 2) == 1 and toast() == "LFO3 > T2,3 Cutoff +1", f"Last LFO, mehrere: {toast()}")
    check(e.call(nm["lfo_tgt_knob"] | 1, 0, 2, 1) == 1 and amt(2, 0, 2) == 1 and toast().startswith("LFO3 > T1 "), f"Last LFO, Granular-Seite: {toast()}")
    b.e.call(nm["lfo_cfg_reset"]); mode(5); sel(0b1); turn(11, 1)
    for _ in range(40): turn(11, 9)
    check(amt(0, 0) == 100, "klemmt bei +100")
    b.e.call(nm["lfo_cfg_reset"]); sel(0); mode(0)

    print("N) 055d: Polaritaet Uni, cfg mit 7 Werten, Kurve laeuft bei ruhendem Audio weiter")
    b.e.call(nm["lfo_cfg_reset"])
    b.cfg("L1=0,14,0,1"); b.cfg("A1=0:1:100")
    b.e.w32(b.st + O_VAL, -32768 & 0xFFFFFFFF); rb = apply(b.e, ap, b.st, 0, 1, 3000, -10000, 10000)
    b.cfg("L1=0,14,0,1,0,0,1")
    b.e.w32(b.st + O_VAL, -32768 & 0xFFFFFFFF); ru = apply(b.e, ap, b.st, 0, 1, 3000, -10000, 10000)
    b.e.w32(b.st + O_VAL, 32767); ru2 = apply(b.e, ap, b.st, 0, 1, 3000, -10000, 10000)
    b.e.w32(b.st + O_VAL, 0); ru0 = apply(b.e, ap, b.st, 0, 1, 3000, -10000, 10000)
    check(rb < 3000 and ru == 3000 and ru2 == 7998 and abs(ru0 - (3000 + 7998) // 2) <= 2,
          f"Bi: −1 senkt ({rb}); Uni: −1 = Grundwert ({ru}), 0 = halber Hub ({ru0}), +1 = voller Hub wie Bi ({ru2})")
    nb = b.e.call(nm["lfo_cfg_write"], OUT, 0, 0x7F); txt = bytes(b.e.uc.mem_read(OUT, nb)).decode()
    check("L1=0,14,0,1,0,0,1" in txt, f"cfg schreibt Uni als 7. Wert ({txt.splitlines()[:1]})")
    b.cfg("L1=0,14,0,1"); b.e.w32(b.st + O_VAL, -32768 & 0xFFFFFFFF)
    check(apply(b.e, ap, b.st, 0, 1, 3000, -10000, 10000) == rb, "alte Zeile mit 4 Werten: wieder Bi")
    check(b.cfg("L1=0,14,0,1,0,0,1,5") == 1 and b.e.r32(b.st + O_VAL) is not None, "8 Werte: Zeile verworfen, kein Absturz")
    O_PH0, O_LASTMS = 556, 656
    b.cfg("L1=0,14,0,1"); T = 200000
    b.e.w32(MILLIS, T); b.e.w32(b.st + O_LASTMS, T); ph0 = b.e.r32(b.st + O_PH0)
    b.e.w32(MILLIS, T + 10); b.e.call(nm["lfo_idle_advance"])
    check(b.e.r32(b.st + O_PH0) == ph0, "Audio-Pfad lief vor 10 ms: Hauptschleife schiebt nicht (ein Schreiber)")
    b.e.w32(MILLIS, T + 200); b.e.call(nm["lfo_idle_advance"])
    d = (b.e.r32(b.st + O_PH0) - ph0) & 0xFFFFFFFF
    check(abs(d - int(0.2 * 2**32)) < 2**32 // 100, f"Audio ruht 200 ms: Phase laeuft trotz Zuweisung weiter ({d / 2**32:.3f} Perioden, 1 Hz)")
    b.e.call(nm["lfo_cfg_reset"])

    print("O) 055h: Seite 2 – Anschlag (Start/End) und Mixer (Pan/Delay/Reverb), echter Firmware-Code")
    import veneer as VN
    def bl_target(a):
        h1, h2 = img[a] | img[a + 1] << 8, img[a + 2] | img[a + 3] << 8
        return VN.follow(img, (a + 4 + VN.dec_bl(h1, h2)[1]) | 1) & ~1
    check(all(bl_target(a) == nm["lfo_trig_value"] for a in (0x1676C, 0x16798, 0x16834, 0x1685E)),
          "TrackNode_trigger: 4 bl ParamSlot_value (Start/End/Attack/Decay) → lfo_trig_value")
    check(all(bl_target(a) == nm["lfo_mix_value"] for a in (0x153BC, 0x15462)), "updateGains: bl Pan/Sends → lfo_mix_value")
    check(VN.follow(img, struct.unpack_from("<I", img, 0x9BEAC)[0]) & ~1 == nm["lfo_mix_gains"], "Mixer-vtable +0x0C → lfo_mix_gains")
    b.e.call(nm["lfo_cfg_reset"]); b.cfg("L1=0,14,0,1")
    s8, s9 = b.slot(8), b.slot(9)
    b.set_step(8, 10000); b.set_step(9, 30000)
    tv = lambda sl: signed(b.e.call(nm["lfo_trig_value"], sl) & 0xFFFF)
    check(tv(s8) == 10000 and tv(s9) == 30000, f"ohne Zuweisung: Start/End unveraendert ({tv(s8)}/{tv(s9)})")
    b.cfg("A1=0:10:50"); b.e.w32(b.st + O_VAL, 32767); v_hi = tv(s8)
    b.e.w32(b.st + O_VAL, -32768 & 0xFFFFFFFF); v_lo = tv(s8)
    check(abs(v_hi - (10000 + 8191)) < 30 and abs(v_lo - (10000 - 8192)) < 30, f"Start +50: ±halber Bereich·0,5 um 10000 ({v_lo} … {v_hi})")
    check(tv(s9) == 30000, "End ohne eigene Tiefe bleibt")
    b.cfg("A1=0:11:100"); b.e.w32(b.st + O_VAL, 32767)
    check(tv(s9) == 32767, f"End +100 klemmt am Slot-Ende ({tv(s9)})")
    b.e.call(nm["lfo_cfg_reset"]); b.cfg("L1=0,14,0,1")
    # Mixer-Attrappe: vtable 0x9BEA0, 8 Kanaele, Slots wie AudioMixer_initParamRanges (Quelle 0, Modus Summe)
    M = 0x20024000
    b.e.uc.mem_write(M, bytes(0x500)); b.e.w32(M, 0x9BEA0); b.e.w32(M + 8, 8)
    def mslot(a, v, lo, hi):
        b.e.uc.mem_write(a, struct.pack("<hhhhhhBBBB", v, 0, 0, 0, lo, hi, 1, 0, 1, 0))
    for t in range(8):
        c = M + 0x200 + t * 0x40
        mslot(c, 0x7FFF, 0, 0x7FFF); mslot(c + 0x10, 0, -10000, 10000); mslot(c + 0x20, 2000, 0, 10000); mslot(c + 0x30, 0, 0, 10000)
    gains = lambda t: (b.e.r32(M + 0x28 + 4 * t), b.e.r32(M + 0x48 + 4 * t))
    b.e.call(nm["lfo_mix_gains"], M); g0 = gains(0)
    check(g0[0] == g0[1] and g0[0] > 0, f"Pan Mitte: L = R ({g0})")
    b.e.call(nm["lfo_mix_gains"], M)
    check(bytes(b.e.uc.mem_read(M + 0x210 + 0xE, 1)) == b"\0", "ohne Zuweisung: dirty bleibt aus (Original-Verhalten)")
    b.cfg("A1=0:7:100"); b.e.w32(b.st + O_VAL, 32767); b.e.w32(b.st + 656, 0); b.e.w32(MILLIS, 0)
    b.e.call(nm["lfo_mix_gains"], M); g1 = gains(0)
    b.e.w32(b.st + O_VAL, -32768 & 0xFFFFFFFF); b.e.w32(MILLIS, 0); b.e.call(nm["lfo_mix_gains"], M); g2 = gains(0)
    check(g1[0] < g1[1] // 4 and g2[1] < g2[0] // 4, f"Pan +100: LFO +1 → rechts ({g1}), −1 → links ({g2})")
    check(gains(1) == g0, f"Spur 2 ohne Zuweisung: Pan unveraendert ({gains(1)})")
    send = lambda t, j: b.e.r32(M + 0x68 + 4 * t + 0x20 * j)
    d0 = send(0, 0)
    b.cfg("A1=0:8:100"); b.e.w32(b.st + O_VAL, 32767); b.e.w32(MILLIS, 0); b.e.call(nm["lfo_mix_gains"], M); d1 = send(0, 0)
    b.e.w32(b.st + O_VAL, -32768 & 0xFFFFFFFF); b.e.call(nm["lfo_mix_gains"], M); d2 = send(0, 0)
    check(d2 < d0 < d1 and send(0, 1) == 0, f"Delay +100: Send 2000 → {d2} … {d0} … {d1}, Reverb bleibt 0")
    b.cfg("A1=")
    b.e.call(nm["lfo_cfg_reset"]); b.e.call(nm["lfo_mix_gains"], M)
    check(gains(0) == g0, f"Zuweisung weg: Grundwert kommt im naechsten Block zurueck ({gains(0)})")
    print(f"   Mixer: Pan Mitte {g0}, rechts {g1}, links {g2}")

    print("P) 055i: feine freie Rate Rn=mHz")
    b.e.call(nm["lfo_cfg_reset"]); b.cfg("L1=0,14,0,1"); b.cfg("R1=1070"); b.cfg("A1=0:1:60")
    b.set_step(1, 3000); f, _ = b.blocks(1400)
    pm = period_ms([x for x in f if x is not None])
    check(abs(pm - 1000 / 1.07) < 15, f"R1=1070: Periode {pm:.0f} ms (soll {1000 / 1.07:.0f})")
    nb = b.e.call(nm["lfo_cfg_write"], OUT, 0, 0x7F); txt = bytes(b.e.uc.mem_read(OUT, nb)).decode()
    check("R1=1070" in txt and txt.index("L1=") < txt.index("R1="), f"cfg schreibt R1 nach L1 ({txt.splitlines()[:2]})")
    b.cfg("L1=0,14,0,1"); nb = b.e.call(nm["lfo_cfg_write"], OUT, 0, 0x7F); txt = bytes(b.e.uc.mem_read(OUT, nb)).decode()
    check("R1=" not in txt, "neue Ln=-Zeile ohne Rn=: wieder Tabellenstufe (alte Dateien)")
    b.cfg("R1=99999"); b.cfg("R1="); b.cfg("R1=12x")
    nb = b.e.call(nm["lfo_cfg_write"], OUT, 0, 0x7F); txt = bytes(b.e.uc.mem_read(OUT, nb)).decode()
    check("R1=" not in txt, "Rn ausserhalb 50…42000 / leer / kaputt: verworfen, kein Absturz")
    b.e.call(nm["lfo_cfg_reset"])

    print("Q) 055i: DS-Ziele (ds_lfo_par aus ds_voice_update, je Block)")
    PAR = 0x20024800
    b.e.uc.mem_write(PAR, bytes(0x40)); b.e.call(nm["ds_defaults"], 0, PAR)          # Kick
    g = lambda k: b.e.call(nm["ds_edit_get"], PAR, k)
    p0 = [g(k) for k in range(6)]
    b.e.call(nm["lfo_cfg_reset"]); b.cfg("L1=0,14,0,1")
    b.e.call(nm["ds_lfo_par"], b.node, PAR)
    check([g(k) for k in range(6)] == p0, f"ohne Zuweisung: DS-Parameter unveraendert ({p0})")
    b.cfg("A1=0:14:50,0:15:-100"); b.e.w32(b.st + O_VAL, 32767); b.e.w32(b.st + 656, 0); b.e.w32(MILLIS, 0)
    b.e.call(nm["ds_lfo_par"], b.node, PAR)
    check([g(k) for k in range(6)] == p0, "055k: Tiefen ohne belegte Plaetze (kein Dn=): unveraendert")
    b.cfg("D1=1,1,3"); b.e.call(nm["ds_lfo_par"], b.node, PAR)
    check([g(k) for k in range(6)] == p0, "055k: Plaetze fuer anderes Modell (Snare) auf Kick-Stimme: unveraendert")
    b.cfg("D1=0,1,3"); b.e.call(nm["ds_lfo_par"], b.node, PAR); p1 = [g(k) for k in range(6)]
    check(abs(p1[0] - (p0[0] + 64)) <= 1 and p1[2] == max(0, p0[2] - 127) and p1[1] == p0[1] and p1[3:] == p0[3:],
          f"Kick: Pitch +50 → +64 ({p0[0]} → {p1[0]}), Decay −100 → {p1[2]} (von {p0[2]}), Rest gleich")
    b.e.call(nm["ds_defaults"], 0, PAR); b.e.call(nm["ds_lfo_par"], b.node + 0x40, PAR)
    check([g(k) for k in range(6)] == p0, "fremder Knoten (keine Spur): unveraendert")
    nb = b.e.call(nm["lfo_cfg_write"], OUT, 0, 0x7F); txt = bytes(b.e.uc.mem_read(OUT, nb)).decode()
    check("D1=0,1,3,0,0,0,0,0,0,0,0\n" in txt and txt.index("D1=") < txt.index("A1="), f"055k: cfg schreibt D1= vor A1= ({txt!r})")
    b.e.call(nm["lfo_cfg_reset"])

    print("K) andere Spur ohne Zuweisung unveraendert")
    b2 = Bench(img, True, nm, track=1)
    b2.cfg("A1=0:1:50")          # Tiefe nur auf Spur 1
    b2.set_step(1, 5000); f2, _ = b2.blocks(200)
    n2_ = [x for x in f2 if x is not None]
    check(len(n2_) == 1, f"Spur 2: Filter nur einmal gerechnet wie im Original ({len(n2_)}x)")
    print(f"{checks} Pruefungen, {fails} Fehler")
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
