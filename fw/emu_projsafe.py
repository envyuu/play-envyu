#!/usr/bin/env python3
"""20.12.: Projekt laden/speichern bei knappem Heap darf keine Samples/Pattern kosten (projsafe.c). Echte Firmware: FUN_0001E044 (laden),
FUN_0001DEF0 (speichern), FUN_0001D264 (Abgleich), FUN_0001CE58 (Pattern), WAV-Lader/-Schreiber; Karte auf FatFs-Ebene nachgebildet.
   python3 emu_projsafe.py PolyendPlay_v1.6.0_mod.ppf [alt]     alt = nur Nachstellung mit einem Build ohne Schutz"""
import sys, struct
from emu_dsproj import Rig, mkwav, PS, R, off
from emu_dsview import check
import emu_dsview as V
from emu_display import syms, load_ppf, SLIST, SDRAM
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import *
FIL = 0x250
def rig(nm, img, lab):
    r = Rig(nm, img, lab=lab); ev, uc, c = r.ev, r.uc, r.card
    r.fil = set(); r.deny = None; r.den = 0
    def mal(uc_, a, s, u):
        p, n = uc.reg_read(R[0]), ev.heap - uc.reg_read(R[0])
        if n == FIL:
            if r.deny and r.deny(len(r.fil)): r.den += 1; r.live.pop(p, None); ev.heap = p; uc.reg_write(R[0], 0)
            else: r.fil.add(p)
    uc.hook_add(UC_HOOK_CODE, mal, begin=0x56F5C, end=0x56F5D)
    uc.hook_add(UC_HOOK_CODE, lambda *a: r.fil.discard(uc.reg_read(R[0])), begin=0x56F6C, end=0x56F6D)
    for a in (0x2A5F0, 0x2A654, 0x1D5F4, 0x1D504, 0x1CF70): ev.stub(a, ret=0)   # Fortschritt, settings, weitere Pattern-Dateien
    ev.stub(0x1DC2C, ret=1); ev.stub(0x1DBC4, ret=1); ev.stub(0x1DACC, ret=1)
    ev.w32(SLIST + 0x18, SDRAM + 0x3E0000); ev.w32(SLIST + 0x1C, 0x5000)
    def sc(e):                                                  # sscanf(name, "%03d …", &nr): newlib-Zustand fehlt hier
        t = c.cs(uc.reg_read(R[0])); ok = t[:3].isdigit()
        if ok: ev.w32(uc.reg_read(R[2]), int(t[:3]))
        uc.reg_write(R[0], 1 if ok else 0)
    ev.stub(0x57E7C, cb=sc)
    c.dirs |= {"Projects", "Projects/Song", "Projects/Song/samples", "Projects/Song/patterns", "workspace/patterns"}
    uc.mem_write(PS + 0xE4, b"Projects\0"); uc.mem_write(PS + 0x2C, b"Song\0")
    for k in range(4): ev.w32(PS + 0x428 + 4 * k, 0)
    ev.w32(PS + 0x428, 0b1011)
    r.path = ev.call(0x30C0, 64); uc.mem_write(r.path, b"Projects/Song\0")
    c.f.clear()
    for i, n in ((5, "Frozen Bear"), (7, "DS Kick"), (16, "Ghost Heart"), (30, "Break")): c.f[f"Projects/Song/samples/{i:03d} {n}.wav"] = mkwav(r.raw if i != 30 else b"\x10\x20" * 4000)
    for i in (0, 1, 3): c.f[f"Projects/Song/patterns/{i}.pattern"] = bytearray(b"P%d" % i * 500)
    r.soll = {k: bytes(v) for k, v in c.f.items()}
    r.load = lambda: ev.call(0x1E044 | 1, PS, r.path, limit=400_000_000)
    r.save = lambda: ev.call(0x1DEF0 | 1, PS, limit=400_000_000)
    r.proj = lambda: {k: bytes(v) for k, v in c.f.items() if k.startswith("Projects/Song/") and k.count("/") > 2}
    r.pool = lambda: [i for i in range(255) if r.data(i)]
    r.smp = lambda: {k: v for k, v in r.proj().items() if "/samples/" in k}
    r.ssoll = lambda: {k: v for k, v in r.soll.items() if "/samples/" in k}
    r.q32 = lambda f: ev.r32(r.Q + off(f)); r.q8 = lambda f: uc.mem_read(r.Q + off(f), 1)[0]
    tl = []; ev.stub(0x2A394, cb=lambda e: tl.append(c.cs(uc.reg_read(R[1])))); ev.w32(0x1FFF6CF8, 0x1FFF42CC)
    def toast(): tl.clear(); r.poll(); r.last = tl[-1] if tl else ""; return r.last
    r.toast = toast
    return r
def ls(d): return sorted(k.split("/", 2)[2] for k in d)
def main():
    nm = syms(); img = load_ppf(sys.argv[1]); alt = len(sys.argv) > 2
    print("A) ohne Mangel")
    r = rig(nm, img, "ps_a"); ev, uc = r.ev, r.uc
    r.load(); check(r.pool() == [5, 7, 16, 30] and len(r.wfile()) == 4, "Laden: vier Samples im Speicher und im Workspace"); r.save()
    check(r.proj() == r.soll, "Laden + Speichern: Projekt unveraendert")
    if not alt:
        check([r.q32("pj_copy"), r.q32("pj_mem"), r.q8("pj_msg")] == [0, 0, 0], "nichts nachgeholt, keine Meldung")
        r.card.f.pop("workspace/samples/016 Ghost Heart.wav"); ev.call(0x1DB70 | 1, PS, 16, limit=50_000_000); r.save()
        check(r.pool() == [5, 7, 30] and "Projects/Song/samples/016 Ghost Heart.wav" not in r.card.f and len(r.proj()) == 6, "absichtlich entferntes Sample verschwindet weiter aus dem Projekt")
        check(not r.fil and not r.card.h, "keine Datei, kein FIL offen")
    print("B) Heap beim Laden fast voll: nur eine Datei gleichzeitig (Fall Writer-flowers)")
    r = rig(nm, img, "ps_b"); r.deny = lambda n: n >= 1; r.load(); r.deny = None
    print("   Pool", r.pool(), "| Workspace", [x[-18:] for x in r.wfile()]); r.save()
    check(r.proj() == r.soll, f"danach gespeichert: Projekt vollstaendig ({ls(r.proj())})")
    if alt: print(f"{V.fails} Fehler (Build ohne Schutz)"); return
    check(len(r.wfile()) == 4 and r.q8("pj_msg") == 0 and r.q32("pj_copy") == 7, f"Workspace beim Laden vervollstaendigt ({r.q32('pj_copy')} Dateien ohne Heap nachkopiert), keine Meldung noetig")
    print("C) Heap beim Laden ganz voll: gar keine Datei")
    r = rig(nm, img, "ps_c"); r.deny = lambda n: True; r.load(); r.deny = None
    check(r.pool() == [] and r.q8("pj_msg") == 1 and r.toast() == "Some files not loaded", f"nichts geladen, Meldung „{r.last}“"); r.save()
    check(r.smp() == r.ssoll(), f"danach gespeichert: kein Sample im Projekt geloescht ({ls(r.smp())})")
    print("D) Mangel nur voruebergehend (erste Versuche)")
    r = rig(nm, img, "ps_d"); r.deny = lambda n: n >= 1 and r.den < 5; r.load(); r.deny = None
    check(r.pool() == [5, 7, 16, 30] and len(r.wfile()) == 4 and r.q8("pj_msg") == 0, f"nachgeholt ({r.q32('pj_copy')} kopiert), keine Meldung"); r.save(); check(r.proj() == r.soll, "Projekt vollstaendig")
    r = rig(nm, img, "ps_d"); r.deny = lambda n: r.den < 6; r.load(); r.deny = None
    check(r.pool() == [5, 7, 16, 30] and r.q32("pj_mem") >= 1 and r.q8("pj_msg") == 0, f"auch der Speicher: {r.q32('pj_mem')} Samples nachgeladen"); r.save(); check(r.proj() == r.soll, "Projekt vollstaendig")
    print("E) Heap beim Speichern voll")
    r = rig(nm, img, "ps_e"); r.load(); r.deny = lambda n: n >= 1; r.save(); r.deny = None
    check(r.proj() == r.soll and r.q8("pj_msg") == 0, "Samples und Pattern vollstaendig")
    r = rig(nm, img, "ps_e"); r.load(); r.deny = lambda n: True; r.save(); r.deny = None
    check(r.proj() == r.soll, "Heap ganz voll: ebenso")
    print("E2) Karte nimmt beim Speichern keine Dateien an")
    r = rig(nm, img, "ps_e"); r.load(); r.card.bad = lambda p, m: p.startswith("Projects/") and m & 2; r.save(); r.card.bad = None
    check(r.smp() == r.ssoll() and r.q8("pj_msg") == 2 and r.toast() == "Project not fully saved", f"kein Sample verloren, Meldung „{r.last}“"); r.save()
    check(r.proj() == r.soll and r.q8("pj_msg") == 0, "noch einmal speichern: alles da, auch die Pattern")
    r = rig(nm, img, "ps_e"); r.load(); r.deny = lambda n: n >= 1 and r.den < 2; r.save(); r.deny = None
    check(r.proj() == r.soll and r.q8("pj_msg") == 0, "kurzer Mangel: Pattern sofort nachgeholt")
    r = rig(nm, img, "ps_e"); r.card.bad = lambda p, m: "016 Ghost" in p; r.load(); r.card.bad = None
    check(r.pool() == [5, 7, 30] and r.toast() == "Some files not loaded", f"ein Sample beim Laden nicht lesbar: Meldung „{r.last}“"); r.save()
    check(r.smp() == r.ssoll(), "es bleibt beim Speichern im Projekt")
    print("F) Workspace-Dateien fehlen (z. B. Laden mit einem aelteren Build)")
    r = rig(nm, img, "ps_f"); r.load()
    for k in r.wfile(): del r.card.f[k]
    r.save(); check({k: v[44:] for k, v in r.smp().items()} == {k: v[44:] for k, v in r.ssoll().items()} and len(r.wfile()) == 4, "aus dem Speicher neu geschrieben, Projekt vollstaendig")
    print("G) Unbenutzte Samples: Pattern nicht lesbar → nichts loeschen")
    ev, uc = r.ev, r.uc; ret = [0]
    def rd(e): uc.reg_write(R[0], ret[0])
    ev.stub(0x1CBD8, cb=rd); ev.stub(0x2A654, ret=0); n0 = r.pool()
    ev.call(nm["ds_unused_hook"] | 1, PS, 255, limit=400_000_000)
    check(r.pool() == n0 and r.toast() == "Read error: none deleted", f"nichts geloescht, Meldung „{r.last}“")
    for k in range(4): r.card.f.pop(f"workspace/patterns/{k}.pattern", None)
    ev.call(nm["ds_unused_hook"] | 1, PS, 255, limit=400_000_000); check(r.pool() == [], "ohne Pattern-Dateien: alles unbenutzt, geloescht wie bisher")
    print("H) grosse Bloecke im SDRAM")
    er = nm["ext_ram"] | 1; B, C = 0x704D900C, 0xD92F3A; L = SLIST
    ev.w32(L + 0xC, B); ev.w32(L + 0x10, C); ev.w32(L + 0x14, B + 2 * C - 100)
    check(ev.call(er, 0, 0x2000) == 0 and ev.r32(L + 0x10) == C, "Sample-Speicher voll: Heap als Rueckfall, Kapazitaet bleibt")
    ev.w32(L + 0x14, B + 1000); p0, p1 = ev.call(er, 0, 0x2000), ev.call(er, 0x2000, 0x1200)
    check(p0 == B + 2 * (C - 0x4000) and p1 == p0 + 0x2000 and ev.r32(L + 0x10) == C - 0x4000, f"32 KB am Ende ({p0:#x}), Kapazitaet einmal verkleinert")
    check(p0 + 0x8000 <= B + 0x1B25E74 and ev.call(er, 0x7000, 0x2000) == 0, "innerhalb des Sample-Speichers, zu grosse Anforderung abgelehnt")
    ev.w32(L + 0x14, B + 2 * (C - 0x4000)); check(ev.call(er, 0, 0x2000) == p0, "Pool spaeter voll: Bereich bleibt gueltig")
    print("I) Undo auf der DS-Seite")
    r = Rig(nm, img, lab="ps_i")
    check(r.btn(7, 0, 1) == 0 and r.btn(7, 1, 1) == 0, "am Sound nichts zurueckzunehmen: Firmware bekommt Undo (Druck und Loslassen)")
    h0 = r.hdr(7); r.btn(3, 0, 1); h1 = r.hdr(7); check(h1 != h0 and r.btn(7, 0, 1) == 1 and r.hdr(7) == h0, "nach Mutate: nimmt Mutate zurueck, verbraucht")
    check(r.btn(7, 1, 0) == 1 and r.btn(7, 0, 1) == 0 and r.btn(7, 1, 0) == 0, "Loslassen geschluckt; das naechste Undo gehoert der Firmware")
    check(r.btn(7, 0, 0) == 0, "Live Rec ohne Shift unberuehrt")
    print("OK" if not V.fails else "FEHLER", f": emu_projsafe {V.checks} Pruefungen, {V.fails} Fehler"); sys.exit(1 if V.fails else 0)
if __name__ == "__main__": main()
