#!/usr/bin/env python3
"""15.12.: DS-Sounds gehoeren zum Projekt (dssave.c) – ganze Ablaeufe auf einer nachgebildeten SD-Karte (FatFs-Ebene); Import
(FUN_0001D9EC), WAV-Lader/-Schreiber, Kopieren, Dateivergleich und Projekt-Abgleich (FUN_0001D264) sind die ECHTE Firmware.
   python3 emu_dsproj.py PolyendPlay_v1.6.0_mod.ppf"""
import os, sys, struct
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_display import syms, load_ppf, SDRAM, SLIST, RECS, SCREENS, save_png, WV
import emu_dsview as V
from emu_dsview import page, check, wav
from unicorn.arm_const import *
PS, ENGINE = 0x1FFF6EC8, 0x200025C4
R = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
LIB = "Sample Packs/envyu DS User/"

class Card:
    """FatFs-Aufrufe der Firmware auf ein dict Pfad → bytearray"""
    bad = None
    def __init__(s, ev):
        s.ev, s.uc, s.f, s.h, s.dirs, s.log, s.it, s.itp = ev, ev.uc, {}, {}, {"workspace", "workspace/samples"}, [], {}, {}
        a = lambda i: s.uc.reg_read(R[i])
        def ret(v): s.uc.reg_write(R[0], v)
        def f_open(e):
            p, m, fil = s.cs(a(1)), a(2) & 0xFF, a(0)
            if not fil: return ret(9)                            # 20.12.: wie FatFs (FR_INVALID_OBJECT), z. B. FIL ohne Heap
            s.log.append(("open", p, m))
            if s.bad and s.bad(p, m): return ret(1)              # Kartenfehler (Test)
            ex = p in s.f
            if (m & 4) and ex: return ret(8)
            if not ex and not m & 0x1C: return ret(4)
            if m & 0x0C: s.f[p] = bytearray()
            s.h[fil] = [p, 0, m]; s.sz(fil); ret(0)
        def f_read(e):
            fil, buf, n, br = a(0), a(1), a(2), a(3); h = s.h[fil]; d = bytes(s.f[h[0]][h[1]:h[1] + n])
            if d: s.uc.mem_write(buf, d)
            h[1] += len(d); s.uc.mem_write(br, struct.pack("<I", len(d))); s.sz(fil); ret(0)
        def f_write(e):
            fil, buf, n, bw = a(0), a(1), a(2), a(3); h = s.h[fil]; assert h[2] & 2, "Schreiben ohne FA_WRITE"
            d = s.f[h[0]]; b = bytes(s.uc.mem_read(buf, n)) if n else b""; d[h[1]:h[1] + n] = b; h[1] += n
            s.log.append(("write", h[0], n)); s.uc.mem_write(bw, struct.pack("<I", n)); s.sz(fil); ret(0)
        def f_seek(e): s.h[a(0)][1] = a(2); s.sz(a(0)); ret(0)
        def f_close(e):
            s.log.append(("close", s.h.get(a(0), ["?"])[0])); ret(0 if s.h.pop(a(0), None) else 9)
        def f_stat(e):
            p, inf = s.cs(a(0)), a(1)
            if inf and p in s.f: s.uc.mem_write(inf, struct.pack("<Q", len(s.f[p])))   # FILINFO.fsize
            ret(0 if p in s.f or p in s.dirs else 4)
        def f_unlink(e): p = s.cs(a(0)); s.log.append(("unlink", p)); ret(0 if s.f.pop(p, None) is not None else 4)
        def f_mkdir(e): s.dirs.add(s.cs(a(0))); ret(0)
        def opendir(e):
            p = s.cs(a(1))
            if not a(0): return ret(9)
            s.itp[a(0)] = p; s.it[a(0)] = sorted(q[len(p) + 1:] for q in s.f if q.startswith(p + "/") and "/" not in q[len(p) + 1:]); ret(0)
        def readdir(e):
            l = s.it.get(a(0), []); n = l.pop(0) if l else ""
            s.uc.mem_write(a(1), struct.pack("<Q", len(s.f.get(s.itp.get(a(0), "") + "/" + n, b""))) + bytes(0x12) + n.encode() + b"\0"); ret(0)
        for ad, cb in ((0xFB38, f_open), (0xFEB4, f_read), (0x10088, f_write), (0x10570, f_seek), (0x104F4, f_close), (0x10958, f_stat),
                       (0x1099C, f_unlink), (0x10A78, f_mkdir), (0x107DC, opendir), (0x108FC, readdir)): ev.stub(ad, cb=cb)
        ev.stub(0x10890, ret=0)
    def cs(s, a): return bytes(s.uc.mem_read(a, 160)).split(b"\0")[0].decode(errors="replace")
    def sz(s, fil):
        h = s.h[fil]; s.uc.mem_write(fil + 0x10, struct.pack("<I", len(s.f[h[0]]))); s.uc.mem_write(fil + 0x38, struct.pack("<II", h[1], 0))

def mkwav(raw):
    return bytearray(b"RIFF" + struct.pack("<I", 36 + len(raw)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, 44100, 88200, 2, 16) + b"data" + struct.pack("<I", len(raw)) + raw)

class Rig:
    def __init__(s, nm, img, name="Kick", own=None, lab="proj"):
        s.nm = nm; s.dv, s.ev, s.render, s.f0, s.t0 = page(nm, img, name, lab); ev = s.ev; uc = s.uc = ev.uc
        # 16.12.: Heap mit echtem Freigeben (emu_nis zaehlt nur hoch): letzter Block frei → Zeiger zurueck; so faellt auch ein Leck auf
        s.live = {}; s.hmax = 0
        def mal(uc_, a_, n_, u_): p = uc.reg_read(R[0]); s.live[p] = ev.heap - p; s.hmax = max(s.hmax, ev.heap)   # laeuft nach emu_nis._heap (r0 = Block)
        def fre(e):
            p = uc.reg_read(R[0])
            if p in s.live: s.live[p] = -abs(s.live[p])
            while s.live and s.live[max(s.live)] < 0: ev.heap = max(s.live); del s.live[ev.heap]
        from unicorn import UC_HOOK_CODE
        uc.hook_add(UC_HOOK_CODE, mal, begin=0x56F5C, end=0x56F5D); ev.stub(0x56F6C, cb=fre)
        s.card = Card(ev); s.raw = wav(name)[0]
        s.Q = ev.call(nm["ds_fw_state"] | 1)
        ev.w32(0x1FFF9A38, 0x5A5A5A5A)                          # SN_FLAG = GOOD (Weichen → unser Code)
        ev.w32(ENGINE, 0xA99B4); ev.stub(struct.unpack("<I", bytes(uc.mem_read(0xA99B4 + 0x28, 4)))[0] & ~1, ret=1)
        s.q = []; ev.stub(0x3741C, ret=0); ev.stub(0x37424, ret=0)
        s.meta_saved = 0
        def sv(e): s.meta_saved += 1
        ev.stub(0x1DC94, cb=sv)
        al = lambda n: ev.call(0x30C0, n)
        ev.stub(0x30B0, cb=lambda e: uc.reg_write(R[0], uc.reg_read(R[2])))   # Fehlertext auf die serielle Konsole (Objekt fehlt hier)
        fs = al(0x40); uc.mem_write(fs, bytes(0x40)); ev.w32(fs, 0x9AE48); ev.w32(fs + 0x1C, al(0x400)); ev.w32(fs + 0x20, al(0x2800))
        ev.w32(PS + 0x1C, fs); ev.w32(PS + 0x418, SLIST); s.psn = al(0x5100); ev.w32(PS + 0x438, s.psn); ev.w32(PS + 0x43C, 0x5100)
        pt = al(64); uc.mem_write(pt, bytes(64)); ev.w32(PS + 4, pt); ev.w32(PS + 0x18, 0)   # Fortschritts-Tabelle: leer
        s.M = SDRAM + 0x3F0000; uc.mem_write(s.M, bytes(0x404 + 17 * 20)); ev.w32(SLIST + 8, s.M)
        s.fold(0, (own or "DS Kick")); ev.w32(s.M + 0x400, 1)
        s.name = f"DS {name}" if not own else "Ghost Heart"
        ev.uc.mem_write(RECS + 0x38 * 7 + 0x14, s.name.encode() + b"\0")
        ev.w32(SLIST + 0xC, SDRAM); ev.w32(SLIST + 0x10, 0x1F0000); ev.w32(SLIST + 0x14, SDRAM + len(s.raw))
        ev.w32(SLIST + 0x20, fs); ev.w32(SLIST + 0x24, fs); ev.w32(SLIST + 0x28, 0)
        s.card.f[s.ws(7, s.name)] = mkwav(s.raw)
        s.t(10_000)
    def fold(s, i, n): s.uc.mem_write(s.M + 0x404 + 17 * i, n.encode() + b"\0")
    def ws(s, i, n, d="workspace"): return f"{d}/samples/{i:03d} {n}.wav"
    def t(s, ms): s.ev.w32(0x20000D7C, s.ev.r32(0x20000D7C) + ms)
    def poll(s): s.ev.call(s.nm["ds_save_poll"] | 1, limit=60_000_000)
    def settle(s, ms=25):
        n = 0
        while any(s.uc.mem_read(s.Q + OFF_ED + SZ_ED * k + OFF_BODY, 1)[0] for k in range(8)) and n < 2000: s.t(ms); s.poll(); n += 1
        return n
    def body(s, i): return s.arr(s.data(i), s.frames(i))[51:]
    def arr(s, a, n): return np.frombuffer(bytes(s.uc.mem_read(a, 2 * n)), "<i2").astype(int)
    def mod(s): return s.uc.mem_read(s.Q + OFF_MOD, 1)[0]
    def data(s, i): r = RECS + 0x38 * i; b = s.ev.r32(r); return 0 if b == s.ev.r32(r + 4) else s.ev.r32(b)
    def hdr(s, i): return bytes(s.uc.mem_read(s.data(i), 102))
    def pname(s, i): return bytes(s.uc.mem_read(RECS + 0x38 * i + 0x14, 33)).split(b"\0")[0].decode()
    def pfold(s, i): return bytes(s.uc.mem_read(s.M + 0x404 + 17 * s.ev.r32(s.M + 4 * i), 17)).split(b"\0")[0].decode()
    def frames(s, i): return s.ev.r32(RECS + 0x38 * i + 12)
    def knob(s, k, d): s.ev.call(s.nm["wv_ds_knob"] | 1, k, d & 0xFFFFFFFF)
    def btn(s, b, ev=0, sh=0): return s.ev.call(s.nm["wv_ds_button"] | 1, b, ev, sh, limit=60_000_000)
    def enc(s, d, sh=0): s.ev.call(s.nm["wv_ds_enc"] | 1, d & 0xFFFFFFFF, sh)
    def msg(s): return bytes(s.uc.mem_read(s.Q + 852, 24)).split(b"\0")[0].decode()
    def wfile(s): return sorted(p for p in s.card.f if p.startswith("workspace/samples/"))
    def h(s, p): return bytes(s.card.f[p][44:146])

def main():
    nm = syms(); img = load_ppf(sys.argv[1])
    print("A) Autosave: Drehen → nach 1,5 s Ruhe steht der Kopf in der Workspace-Datei")
    r = Rig(nm, img); W = r.ws(7, "DS Kick"); h0 = r.hdr(7); f0 = bytes(r.card.f[W])
    r.knob(5, 6); r.poll(); r.t(1400); r.poll()
    check(bytes(r.card.f[W]) == f0, "waehrend des Drehens und 1,4 s danach: nichts geschrieben")
    r.t(200); r.card.log.clear(); r.poll()
    check(r.hdr(7) != h0 and r.h(W) == r.hdr(7) and bytes(r.card.f[W][146:]) == f0[146:] and bytes(r.card.f[W][:44]) == f0[:44], "danach: Datei-Kopf = Klang im Geraet, Rest unveraendert")
    check([x for x in r.card.log if x[0] == "write"] == [("write", W, 102)], f"genau ein Schreiben, 102 Byte ({[x for x in r.card.log if x[0] == 'write']})")
    n = r.settle(); r.card.log.clear(); r.t(5000); r.poll(); check(not r.card.log and n < 400, "ohne weitere Aenderung kein Kartenzugriff")
    check(r.uc.mem_read(PS + 0x1EC, 1)[0] == 1, "Projekt gilt als geaendert")
    r.btn(3, 0, 1); r.t(1600); r.poll(); check(r.h(W) == r.hdr(7), "Mutate wird gesichert")
    r.btn(7, 0, 1); r.t(1600); r.poll(); check(r.h(W) == r.hdr(7), "Undo wird gesichert")
    check(not r.card.h, "keine Datei offen geblieben")

    print("B) Projekt speichern in ein vorhandenes Projekt (echte FUN_0001D264)")
    P = "Projects/Song"; PF = r.ws(7, "DS Kick", P); r.card.f[PF] = bytearray(f0)
    r.card.f[r.ws(9, "Break")] = mkwav(b"\x10\x20" * 4000); r.card.f[r.ws(9, "Break", P)] = mkwav(b"\x10\x20" * 4000)
    buf = r.ev.call(0x30C0, 64); r.uc.mem_write(buf, b"workspace\0"); r.uc.mem_write(buf + 32, P.encode() + b"\0")
    r.knob(6, 5)                                                # noch nicht automatisch gesichert: muss trotzdem mit
    r.card.log.clear(); r.ev.call(0x1D264 | 1, PS, buf, buf + 32, 1, limit=60_000_000)
    check(r.card.f[PF] == r.card.f[W] and r.h(PF) == r.hdr(7), "Projektdatei hat den aktuellen Klang (gleiche Dateigroesse, letzte Drehung inklusive)")
    wr = {x[1] for x in r.card.log if x[0] == "write"}
    check(wr == {W, PF}, f"unveraendertes Sample wird nicht neu kopiert ({sorted(wr)})")
    r.card.log.clear(); r.ev.call(0x1D264 | 1, PS, buf, buf + 32, 1, limit=60_000_000)
    check(not [x for x in r.card.log if x[0] == "write"], "zweites Speichern ohne Aenderung schreibt nichts")

    print("C) Save new ohne gehaltenen Step")
    r = Rig(nm, img, lab="proj_c"); h0 = r.hdr(7); d0 = bytes(r.uc.mem_read(r.data(7), len(r.raw)))
    r.knob(5, 9); r.knob(7, -7); hn = r.hdr(7); r.t(1600); r.poll()
    r.btn(0, 0, 1); new = r.msg(); r.btn(6, 0, 0); r.poll(); r.btn(6, 1, 0)
    L = f"{LIB}My Kick/{new}.wav"
    check(L in r.card.f and r.h(L) == hn, f"Bibliothek: {L}")
    check(r.pname(7) == new and r.hdr(7) == hn and r.pfold(7) == "My Kick", f"Pool-Platz 7 (alle Steps) ist jetzt „{r.pname(7)}“ in {r.pfold(7)}, Klang unveraendert")
    check(r.pname(0) == "DS Kick" and r.hdr(0) == h0 and r.pfold(0) == "DS Kick", f"alter Sound auf freiem Platz 0, Klang wie vor dem Drehen ({r.pname(0)}/{r.pfold(0)})")
    nb = r.body(7); r.settle(); o0 = np.frombuffer(d0, "<i2").astype(int)[51:]
    check(np.abs(r.body(0) - o0).max() < 900 and np.corrcoef(r.body(0), o0)[0, 1] > 0.999, f"alter Sound klingt wieder wie im Pack (Abweichung max {np.abs(r.body(0) - o0).max()})")
    check((r.body(7) == nb).all(), "neuer Sound dabei unveraendert")
    check(bytes(r.card.f[r.ws(0, "DS Kick")][44:]) == bytes(r.uc.mem_read(r.data(0), len(r.raw))), "seine Workspace-Datei = Speicher")
    check(r.wfile() == [r.ws(0, "DS Kick"), r.ws(7, new)], f"Workspace: {r.wfile()}")
    check(r.h(r.ws(0, "DS Kick")) == h0 and r.h(r.ws(7, new)) == hn and r.card.f[r.ws(7, new)] == mkwav(bytes(r.uc.mem_read(r.data(7), len(r.raw)))), "Workspace-Dateien: alt = Ausgangsklang, neu = Sample im Speicher (gleiche Laenge)")
    check(r.meta_saved >= 1 and not r.card.h, "Pool-Liste gespeichert, keine Datei offen")
    check(r.msg().startswith("My Kick: ") , f"Meldung „{r.msg()}“")
    check(r.ev.call(nm["wv_ds_on"] | 1) == 1, "DS-Seite bleibt offen")
    _, tx = r.render(); check(any(new[:8] in x for x in tx), "Seite zeigt den neuen Namen")
    r.knob(5, -4); check(r.hdr(0) == h0 and r.hdr(7) != hn, "weiterdrehen aendert nur den neuen Sound")
    r.t(1600); r.poll(); check(r.h(r.ws(7, new)) == r.hdr(7) and r.h(L) == hn, "Autosave trifft den neuen Sound im Projekt, Bibliothek bleibt")

    print("D) Save new mit gehaltenem Step")
    r = Rig(nm, img, lab="proj_d"); h0 = r.hdr(7); r.knob(5, 9); hn = r.hdr(7); r.t(1600); r.poll()
    r.btn(0, 0, 1); new = r.msg(); r.btn(6, 0, 0); hold = r.Q_hold = None
    import re
    r.set_hold = lambda v: r.uc.mem_write(HOLD(r), bytes([v]))
    r.set_hold(1)
    def imp(e):                                                 # „Load Wav“ 0x1DCF4: auf die echte Platz-Funktion 0x1D9EC zurueckgefuehrt
        pass
    r.real_import(); r.poll()
    check(r.pname(7) == "DS Kick" and r.hdr(7) == h0, "alter Sound (andere Steps) klingt wieder wie vorher")
    check(r.h(r.ws(7, "DS Kick")) == h0, "auch in der Workspace-Datei")
    check(r.imported and r.imported[-1].endswith(f"My Kick/{new}.wav") and r.h(LIB + f"My Kick/{new}.wav") == hn, f"neuer Sound geladen: {r.imported}")

    print("E) Eigener Sound: Nummer, Update mit Rueckfrage")
    r = Rig(nm, img, own="My Kick", lab="proj_e"); L = LIB + "My Kick/Ghost Heart.wav"; r.card.f[L] = mkwav(r.raw)
    r.card.f["Projects/Other/samples/003 Ghost Heart.wav"] = mkwav(r.raw)
    r.knob(5, 9); hn = r.hdr(7); r.btn(0, 0, 1)
    check(r.msg() == "Ghost Heart 2", f"Vorschlag „{r.msg()}“")
    fr, tx = r.render(); save_png(fr, os.path.join(SCREENS, "07_ds_save_own.png"))
    check("Update Ghost Heart" in tx and "Save sound" in tx, "Zeile „Update Ghost Heart“, Save new vorausgewaehlt")
    r.enc(1, 1); n1 = r.msg(); r.enc(-1, 1); check("Ghost Heart" not in n1 and r.msg() == "Ghost Heart 2", f"Shift+Drehen: neuer Name ({n1}), zurueck → Ghost Heart 2")
    r.enc(-1); fr, tx = r.render(); save_png(fr, os.path.join(SCREENS, "07_ds_update.png")); check("Push: update" in tx, "Update gewaehlt")
    r.btn(6, 0, 0); r.btn(6, 1, 0); r.poll(); fr, tx = r.render(); save_png(fr, os.path.join(SCREENS, "07_ds_overwrite.png"))
    check("Overwrite Ghost Heart?" in tx and r.h(L) != hn, "erster Druck fragt nur")
    r.enc(1); r.enc(-1); _, tx = r.render(); check("Overwrite Ghost Heart?" not in tx, "Drehen nimmt die Rueckfrage zurueck")
    r.btn(6, 0, 0); r.btn(6, 1, 0); r.btn(6, 0, 0); r.poll(); r.btn(6, 1, 0)
    check(r.h(L) == hn and r.msg() == "Updated Ghost Heart", f"zweiter Druck schreibt die Bibliotheks-Datei („{r.msg()}“)")
    check(r.pname(7) == "Ghost Heart" and r.data(0) == 0, "Pool unveraendert")
    check(r.h("Projects/Other/samples/003 Ghost Heart.wav") == bytes(r.raw[:102]), "Kopie im anderen Projekt unberuehrt")
    check(not any("ds_update" in p for p in r.card.f) and not r.card.h, "keine Reste")

    print("F) Nummern")
    r.card.f[LIB + "My Kick/Ghost Heart 2.wav"] = bytearray(b"x"); r.card.f[LIB + "My Kick/Ghost Heart 3.wav"] = bytearray(b"x")
    r.btn(0, 0, 1); check(r.msg() == "Ghost Heart 4", f"2 und 3 belegt → „{r.msg()}“")
    r.card.f[LIB + "My Kick/Ghost Heart 4.wav"] = bytearray(b"x"); r.btn(6, 0, 0); r.poll(); r.btn(6, 1, 0)
    check(r.pname(7) == "Ghost Heart 5" and r.card.f[LIB + "My Kick/Ghost Heart 4.wav"] == b"x", f"inzwischen belegt → „{r.pname(7)}“, nichts ueberschrieben")
    b = r.ev.call(0x30C0, 64); d = b + 32
    def nxt(x): r.uc.mem_write(b, x.encode() + b"\0"); r.ev.call(nm["ds_name_next"] | 1, d, b, 0); return r.card.cs(d)
    got = {x: nxt(x) for x in ("A", "Kick 9", "Kick 99", "Kick 808", "B2", "Abcdefghijklmnopqrstuvwxyz")}
    check(got["A"] == "A 2" and got["Kick 9"] == "Kick 10" and got["B2"] == "B2 2" and all(len(v) <= 23 for v in got.values()), f"{got}")

    print("H) 16.12.: Klang im Sample wird nachgefuehrt, Laenge bleibt; Leuchtpunkt")
    r = Rig(nm, img, lab="proj_h"); W = r.ws(7, "DS Kick"); r.card.f["Sample Packs/0_envyu DS/DS Kick/DS Kick.wav"] = mkwav(r.raw)
    r.poll(); check(r.mod() == 0, "Sound wie im Pack: kein Punkt")
    b0 = r.body(7); fr = r.frames(7); h0 = r.hdr(7)
    r.knob(7, -30); r.t(200); r.poll(); check((r.body(7) == b0).all() and r.mod() == 1, "0,2 s nach dem Drehen: noch nicht gerendert, Punkt an")
    f1, _ = r.render(); save_png(f1, os.path.join(SCREENS, "07_ds_modified.png"))
    r.t(150); r.poll(); p1 = r.body(7); k = np.nonzero(p1 != b0)[0]
    check(len(k) and k[-1] < 128 * 9, f"je Schleife hoechstens 8 Bloecke (bis Frame {k[-1] if len(k) else '-'})")
    r.knob(7, 1); r.poll(); check((r.body(7) == p1).all(), "weiterdrehen bricht ab")
    n = 0; r.t(300)
    while r.uc.mem_read(r.Q + OFF_ED + OFF_BODY, 1)[0] & 1: r.poll(); n += 1
    b1 = r.body(7); s = slice(-fr // 4, None)
    check(r.frames(7) == fr and np.abs(b1[s]).max() < np.abs(b0[s]).max() / 4 + 2, f"kuerzerer Decay: gleiche Laenge, Ende leise ({np.abs(b0[s]).max()} → {np.abs(b1[s]).max()}), {n} Schleifen")
    check(bytes(r.card.f[W][146:]) == bytes(r.raw[102:]), "Datei noch alt")
    m = r.settle(); check(bytes(r.card.f[W]) == bytes(mkwav(bytes(r.uc.mem_read(r.data(7), 2 * fr)))) and not r.card.h, f"danach Workspace-Datei = Sample ({m} Schleifen)")
    r.knob(7, 60); r.settle(); b2 = r.body(7)
    check(np.abs(b2[s]).max() > 3 * np.abs(b0[s]).max() and abs(b2[-1]) < 200, f"langer Decay: laut bis zum Ende ({np.abs(b2[s]).max()}), dort ausgeblendet ({b2[-1]})")
    r.uc.mem_write(r.data(7), h0); r.t(200); r.poll(); check(r.mod() == 0, "zurueck auf den alten Wert: Punkt aus")
    r.knob(7, 5); P = "Projects/Song"; buf = r.ev.call(0x30C0, 64); r.uc.mem_write(buf, b"workspace\0"); r.uc.mem_write(buf + 32, P.encode() + b"\0")
    r.ev.call(0x1D264 | 1, PS, buf, buf + 32, 1, limit=400_000_000)
    check(r.card.f[r.ws(7, "DS Kick", P)] == mkwav(bytes(r.uc.mem_read(r.data(7), 2 * fr))) and r.settle() == 0, "Projekt speichern direkt nach dem Drehen: Kopf und Klang vollstaendig")
    r.t(200); r.poll(); r.btn(0, 0, 1); r.btn(6, 0, 0); r.poll(); r.btn(6, 1, 0); r.t(200); r.poll(); check(r.mod() == 0, "nach Save: Punkt aus")
    r.knob(7, 5); r.t(400); r.poll(); r.ev.call(nm["ds_ed_reset"] | 1); r.t(500); r.card.log.clear(); r.poll(); check(not [x for x in r.card.log if x[0] == "write"], "Projektwechsel mitten im Rendern: nichts geschrieben")

    for pre in ("DS ", ""):                                     # "" = aeltere Kit-Version auf der Karte (Ordner "Kick", Geraet 16.12.)
        print(f"I) Menue Samples: Load My DS Sounds / Delete Unused DS Kit, Ordner {pre}Kick")
        r = Rig(nm, img, own=None, lab="proj_i"); ev, uc = r.ev, r.uc; al = lambda n: ev.call(0x30C0, n)
        r.fold(0, pre + 'Kick'); items = []; toast = []; shut = []; unused = [set()]
        def addi(e):
            fn = uc.reg_read(R[3]); items.append((r.card.cs(uc.reg_read(R[2])), ev.r32(fn), ev.r32(fn + 8), ev.r32(fn + 12), uc.reg_read(R[1])))
        ev.stub(0x33A04, cb=addi); ev.stub(0x2A394, cb=lambda e: toast.append(r.card.cs(uc.reg_read(R[1])))); ev.w32(0x1FFF6CF8, 0x1FFF42CC)
        for a_ in (0x43360, 0x2A228, 0x2A5F0, 0x2A654, 0x2BB34): ev.stub(a_, ret=0)
        ev.stub(0x21C00, ret=255); ev.stub(0x32DBC, cb=lambda e: shut.append(1))
        def bm(e):
            b = [0] * 8
            for i in unused[0]: b[i >> 5] |= 1 << (i & 31)
            uc.mem_write(uc.reg_read(R[1]), struct.pack("<8I", *b))
        ev.stub(0x1E31C, cb=bm)
        APP, UIO, VW, PAR = al(0x100), al(0x200), al(0x400), al(0x40)
        for p_, n_ in ((APP, 0x100), (UIO, 0x200), (VW, 0x400)): uc.mem_write(p_, bytes(n_))
        ev.w32(APP, UIO); ev.w32(APP + 4, PS); ev.w32(UIO + 8, VW)
        f_ = al(16); uc.mem_write(f_, struct.pack("<4I", APP, 0, 0x316BD, 0x32F9D)); nme = al(32); uc.mem_write(nme, b"Delete Unused Samples\0")
        ev.call(nm["ds_samples_menu"] | 1, al(0x38), PAR, nme, f_)   # 5. Argument (Stack) ohne Bedeutung im Stub
        check([i[0] for i in items] == ["Load My DS Sounds", "Delete Unused Samples", "Delete Unused DS Kit"], f"Eintraege {[i[0] for i in items]}")
        check(all(i[1] == APP and i[2] == 0x316BD and i[4] == PAR for i in items) and items[1][3] == 0x32F9D, "Rueckrufe mit App-Objekt, Original unveraendert")
        def press(n):
            toast.clear(); shut.clear(); ev.w32(f_, APP); uc.mem_write(VW + 0x50, b"\x01"); h_ = ev.heap
            ev.call(dict((i[0], i[3]) for i in items)[n], f_, limit=400_000_000); return ev.heap - h_
        def pool(): return sorted((r.pfold(i), r.pname(i)) for i in range(255) if r.data(i))
        used0 = pool(); print("   Pool am Anfang", used0)
        press("Load My DS Sounds"); check(toast == ["No own DS sounds yet"] and pool() == used0 and shut, f"keine eigenen: {toast}")
        for c_, n_ in (("Kick", "Boom"), ("Kick", "Aua"), ("Snare", "Crack")): r.card.f[f"{LIB}My {c_}/{n_}.wav"] = mkwav(r.raw)
        r.card.f[f"{LIB}My Kick/._Boom.wav"] = bytearray(b"x"); r.card.f[f"{LIB}My Kick/notes.txt"] = bytearray(b"x")
        r.meta_saved = 0; press("Load My DS Sounds")
        check(toast == ["3 sounds loaded"] and [p for p in pool() if p not in used0] == [("My Kick", "Aua"), ("My Kick", "Boom"), ("My Snare", "Crack")], f"geladen: {toast} {pool()}")
        check(all(r.ws(i, r.pname(i)) in r.card.f for i in range(255) if r.data(i)) and r.meta_saved, "Workspace-Dateien und Ordnerliste gesichert")
        check(uc.mem_read(VW + 0x50, 1)[0] == 0 and shut == [1], "Pool-Ansicht baut sich neu auf, Menue zu")
        p1 = pool(); d_ = press("Load My DS Sounds"); check(toast == ["All sounds already loaded"] and pool() == p1 and d_ == 0, f"nochmal: keine Doppelten, kein Speicher verloren ({toast}, {d_})")
        r.card.f[f"{LIB}My Kick/Neu.wav"] = mkwav(r.raw); press("Load My DS Sounds"); check(toast == ["1 sound loaded"] and ("My Kick", "Neu") in pool() and len(pool()) == len(p1) + 1, f"nur das neue: {toast}")
        # Grund-Pack: ein Kick (Platz 7) + eine Snare in DS Snare
        r.card.f["Sample Packs/0_envyu DS/DS Snare/DS Snare.wav"] = mkwav(r.raw); n0 = ev.r32(r.M + 0x400)
        r.fold(n0, pre + "Snare"); ev.w32(r.M + 0x400, n0 + 1); ns = [i for i in range(255) if r.data(i) and r.pname(i) == "Crack"][0]; ev.w32(r.M + 4 * ns, n0)   # Crack in DS Snare umgehaengt
        uc.mem_write(RECS + 0x38 * ns + 0x14, b"DS Snare\0"); r.card.f[r.ws(ns, "DS Snare")] = r.card.f.pop(r.ws(ns, "Crack"))
        idx = {i for i in range(255) if r.data(i)}; before = {i: (r.pfold(i), r.pname(i), r.hdr(i)) for i in idx}
        unused[0] = idx - {7}; r.meta_saved = 0; press("Delete Unused DS Kit")
        check(toast == ["1 deleted, 1 in use"], f"{toast}")
        check(r.data(7) and not r.data(ns) and r.ws(ns, "DS Snare") not in r.card.f, "benutzter Kit-Sound bleibt, unbenutzter samt Datei weg")
        check(all((r.pfold(i), r.pname(i), r.hdr(i)) == before[i] for i in idx - {ns}), "alle anderen: gleicher Platz, Ordner, Name und Klang (auch unbenutzte eigene)")
        fl = [bytes(uc.mem_read(r.M + 0x404 + 17 * i, 17)).split(b"\0")[0].decode() for i in range(ev.r32(r.M + 0x400))]
        check(pre + "Snare" not in fl and pre + "Kick" in fl and r.meta_saved, f"leerer Ordner weg ({fl})")
        unused[0] = {i for i in range(255) if r.data(i)}; press("Delete Unused DS Kit")
        fl = [bytes(uc.mem_read(r.M + 0x404 + 17 * i, 17)).split(b"\0")[0].decode() for i in range(ev.r32(r.M + 0x400))]
        check(toast == ["1 deleted"] and not r.data(7) and pre + "Kick" not in fl, f"alles Unbenutzte weg: {toast} {fl}")
        check(all((r.pfold(i), r.pname(i), r.hdr(i)) == before[i] for i in idx - {ns, 7}), "eigene Sounds unveraendert, Ordner-Nummern nachgezogen")
        press("Delete Unused DS Kit"); check(toast == ["No DS kit in this project"], f"nochmal: {toast}")
        r.t(5000); r.poll(); check(not r.card.h, "keine Datei offen, Autosave laeuft weiter")
        ev.call(0x32F58 | 1, APP, limit=400_000_000); check(not pool(), "Original-Eintrag loescht weiter alle unbenutzten")

    print("G) Anderes Projekt geladen, bevor gesichert wurde")
    r = Rig(nm, img, lab="proj_g"); W = r.ws(7, "DS Kick"); f0 = bytes(r.card.f[W]); r.knob(5, 9)
    r.ev.call(nm["ds_ed_reset"] | 1); r.t(5000); r.poll()
    check(bytes(r.card.f[W]) == f0, "alte Aenderung landet nicht im neuen Projekt")
    r.knob(5, 1); r.ev.uc.mem_write(RECS + 0x38 * 7 + 0x14, b"Other\0"); r.t(5000); r.card.log.clear(); r.poll()
    check(not [x for x in r.card.log if x[0] == "write"], "Platz gehoert inzwischen einem anderen Sample: nichts geschrieben")
    r = Rig(nm, img, lab="proj_g"); del r.card.f[r.ws(7, "DS Kick")]; r.knob(5, 2); n = 0
    for _ in range(8): r.t(1600); r.card.log.clear(); r.poll(); n += any(x[0] == "open" for x in r.card.log)
    check(n == 3, f"Workspace-Datei fehlt: hoechstens 3 Versuche ({n})")
    print(f"   Heap hoechstens {r.hmax:#x}")
    print("OK" if not V.fails else "FEHLER", f": emu_dsproj {V.checks} Pruefungen, {V.fails} Fehler"); sys.exit(1 if V.fails else 0)

def HOLD(r): return r.Q + OFF_HOLD
def real_import(r):
    r.imported = []
    def cb(e):
        d = r.card.cs(r.uc.reg_read(R[1])); n = r.card.cs(r.ev.r32(r.uc.reg_read(R[2]))); r.imported.append(d + "/" + n); r.uc.reg_write(R[0], 0)
    r.ev.stub(0x1DCF4, cb=cb)
Rig.real_import = real_import
import subprocess, tempfile
def off(field):
    """Feld-Offset in ds_play_t vom Cross-Compiler"""
    with tempfile.TemporaryDirectory() as t:
        open(t + "/o.c", "w").write('#include <stddef.h>\n#include "%s"\nconst unsigned v = offsetof(ds_play_t, %s);\n' % (os.path.join(HERE, "ds_play.h"), field))
        subprocess.run(["arm-none-eabi-gcc", "-mcpu=cortex-m4", "-mthumb", "-ffreestanding", "-S", "-o", t + "/o.s", t + "/o.c"], check=True)
        import re; return int(re.search(r"\.word\s+(\d+)", open(t + "/o.s").read()).group(1))
OFF_HOLD = off("hold"); OFF_ED = off("ed"); SZ_ED = (off("ed_ms") - OFF_ED) // 8; OFF_MOD = off("mod"); SZ_ED = off("ed[1]") - OFF_ED; OFF_BODY = off("ed[0].body") - OFF_ED
if __name__ == "__main__": main()
