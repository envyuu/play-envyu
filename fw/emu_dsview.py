#!/usr/bin/env python3
"""052: DS-Seite in View im echten Display-Pfad (wave.c wv_ds/wv_draw, FT81x-Modell) → screens/07_ds_*.png.
Prüft: Felder/Namen/Werte, Knob dreht den Preset-Kopf im SDRAM (DS hört es sofort), Fokus, Rezept-Modell in der Mitte.
   UNICORN_PY emu_dsview.py PolyendPlay_v1.6.0_mod.ppf"""
import os, sys, struct, wave
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_display import Disp, syms, load_ppf, SDRAM, RECS, WV, SCREENS, save_png
KIT = os.path.join(HERE, "..", "050_drumsynth", "kit")
fails = checks = 0
def check(c, m):
    global fails, checks
    checks += 1; fails += not c; print(("  ok    " if c else "  FEHLER ") + m)

def wav(name):
    with wave.open(os.path.join(KIT, f"DS {name}.wav")) as w: return w.readframes(w.getnframes()), w.getnframes()

def page(nm, img, name, label):
    dv = Disp(img, True, nm); ev = dv.e
    raw, fr = wav(name)
    ev.uc.mem_write(SDRAM, raw); dv.set_sample(7, SDRAM, fr)
    ev.uc.mem_write(RECS + 0x38 * 7 + 0x14, (f"DS {name}"[:17] + "\0").encode())
    dv.rig.set_mode(0, 0); dv.rig.write_step({9: 7})
    ev.w32(0x1FFF450C + 0x7C, dv.rig.step); ev.w32(0x1FFF450C + 0x5C, 0)
    def render():
        n0 = len(dv.eve.cmd_log)
        ev.call(nm["wv_ds"] | 1, 0, limit=60_000_000)
        for _ in range(200):
            ev.call(nm["wv_poll"] | 1)
            if ev.r32(WV + 0x0C) == 0: break
        dv.pump()
        return dv.eve.frames[-1], [c[5] for c in dv.eve.cmd_log[n0:] if c[0] == 0x0C]
    fr0, t0 = render()
    save_png(fr0, os.path.join(SCREENS, f"07_ds_{label}.png"))
    return dv, ev, render, fr0, t0

def hdr(ev, fr):
    return bytes(ev.uc.mem_read(SDRAM, 51 * 2))

def main():
    nm = syms(); img = load_ppf(sys.argv[1])
    print("A) Free-Preset „Ring Bell“: 15 Felder")
    dv, ev, render, f, texts = page(nm, img, "Ring Bell", "free")
    names = ["Pitch", "Wave", "Decay", "Sweep", "Sweep T", "Mod", "Mod Rate", "Ring", "Ratio", "Metal", "Filter", "Cutoff", "Reso", "N Decay", "Mix"]
    check(all(n in texts for n in names), f"alle 15 Namen auf der Seite ({sum(n in texts for n in names)}/15)")
    check(any(x.startswith("DS Free") and "Ring Bell" in x for x in texts) and "VIEW" in texts, "Kopf: Modell + Sample-Name, VIEW")
    check(ev.call(nm["wv_ds_on"] | 1) == 1, "wv_ds_on = 1")
    print("B) Knob 0 (Pitch) −5 Rasten → Preset im SDRAM")
    h0 = hdr(ev, 0)
    r = ev.call(nm["wv_ds_knob"] | 1, 0, (-5) & 0xFFFFFFFF)
    h1 = hdr(ev, 0)
    # Byte 4+DS_F_RING (8) = x[8] im Preset (Halb-Bytes ab Sample 10)
    def byte(h, i):
        s = struct.unpack("<51h", h); return ((s[10 + 2 * i] + 8) << 4) | (s[11 + 2 * i] + 8)
    check(r == 1 and byte(h1, 4 + 0) == byte(h0, 4 + 0) - 10 and byte(h1, 4 + 8) == byte(h0, 4 + 8),
          f"Pitch {byte(h0, 4)} → {byte(h1, 4)}, Ring unverändert ({byte(h1, 12)})")
    check(max(abs(v) for v in struct.unpack("<51h", h1)) <= 41, "Kopf bleibt leise (≤ 41 LSB)")
    f2, t2 = render(); save_png(f2, os.path.join(SCREENS, "07_ds_free_focus.png"))
    yel = ((f2[:, :, 0] > 0xE0) & (f2[:, :, 1] > 0xC0) & (f2[:, :, 2] < 0x40)).sum()
    check(yel > 20, f"Fokus-Balken gelb ({yel} Pixel)")
    print("B1) 16.12.: Anzeige beim Drehen – 100 Schleifen a 5 ms, jede Schleife ein Knob-Schritt und zwei Firmware-Widgets neu")
    MG = 0x1FFF42CC; arr = ev.r32(MG + 8); own = ev.r32(WV + 0x88) and WV + 0x88
    fw = [k for k in range(50) if ev.r32(arr + 4 * k) and ev.r32(arr + 4 * k) != own][:2]
    def turn(steps):
        dv.pump(); n0 = len(dv.eve.frames); d0 = len([1 for c in dv.eve.cmd_log if c[0] == 0x0C and "Pitch" in str(c[5])])
        for i in range(100):
            ev.w32(0x20000D7C, ev.r32(0x20000D7C) + 5)
            ev.call(0x3E79, MG)                                            # Hal_update
            if steps: ev.call(nm["wv_steps"] | 1, ev.call(nm["cm_micros"] | 1))
            ev.call(nm["wv_poll"] | 1)
            for k in fw: ev.call(0x3C29, MG, k)                            # App->update: Firmware-Widgets
            ev.call(0x3A49, MG); ev.call(nm["wv_ds_knob"] | 1, 1, 1 if i & 1 else 0xFFFFFFFF)
        r = len([1 for c in dv.eve.cmd_log if c[0] == 0x0C and "Pitch" in str(c[5])]) - d0, len(dv.eve.frames) - n0
        dv.pump(); return r
    a, b = turn(0), turn(1)
    print(f"   in 0,5 s: ohne Fix {a[0]} Zeichnungen/{a[1]} Bilder, mit Fix {b[0]}/{b[1]}")
    check(a[0] <= 7 and 20 <= b[0] <= 27 and b[1] >= 20, "mit wv_steps 20…25 Bilder je 0,5 s (vorher wie am Geraet gemessen 4…6)")
    print("B2) Encoder frei; Mutate = Shift + Taste 3, Undo = Shift + Live Rec (Taste 7)")
    hm0 = hdr(ev, 0)
    re1 = ev.call(nm["wv_ds_enc"] | 1, 1, 0); re2 = ev.call(nm["wv_ds_enc"] | 1, 0xFFFFFFFF, 0)
    check(re1 == 1 and re2 == 1 and hdr(ev, 0) == hm0, "Encoder auf DS-Seite: geschluckt, Preset unverändert")
    ev.call(nm["wv_ds_button"] | 1, 3, 0, 1); hm1 = hdr(ev, 0)
    ev.call(nm["wv_ds_button"] | 1, 3, 0, 1); hm2 = hdr(ev, 0)
    check(hm1 != hm0 and hm2 != hm1, "Shift + Taste 3: zwei Mutationen ändern das Preset")
    ru1 = ev.call(nm["wv_ds_button"] | 1, 7, 0, 1); hu1 = hdr(ev, 0)
    ru2 = ev.call(nm["wv_ds_button"] | 1, 7, 0, 1); hu2 = hdr(ev, 0)
    check(ru1 == 1 and ru2 == 1 and hu1 == hm1 and hu2 == hm0, "Shift + Live Rec: zweimal Undo = exakt der Ausgangszustand, Firmware-Undo bekommt es nicht")
    check(ev.call(nm["wv_ds_button"] | 1, 7, 0, 0) == 0, "Live Rec ohne Shift: an die Firmware")
    dsp = ev.r32(0x1FFF9A3C)
    ev.uc.mem_write(0x1FFFB940 + 0x44, bytes([0]))
    # 13.12. (Nutzer): Save new → Liste "Save new sound to" (My Kick … My Free), Name vorgeschlagen, Encoder waehlt, Druck speichert
    Q = ev.call(nm["ds_fw_state"] | 1)
    st = lambda: dict(pg_r=ev.uc.mem_read(Q + 23, 1)[0], save_req=ev.uc.mem_read(Q + 842, 1)[0], cat=ev.uc.mem_read(Q + 851, 1)[0],
                      msg=bytes(ev.uc.mem_read(Q + 852, 28)).split(b"\0")[0].decode())
    r0 = ev.call(nm["wv_ds_button"] | 1, 0, 0, 1)
    fc, tc = render(); save_png(fc, os.path.join(SCREENS, "07_ds_save_liste.png")); s0 = st()
    cats = [f"My {c}" for c in ("Kick", "Snare", "HiHat", "Perc", "Free")]
    check(r0 == 1 and s0["pg_r"] == 1 and s0["save_req"] == 0 and all(c in tc for c in cats) and "Save sound" in tc,
          f"Shift + Taste 0: Liste offen, noch nichts gespeichert ({s0})")
    check(s0["cat"] == 4 and len(s0["msg"].split()) == 2 and s0["msg"] in tc, f"Vorschlag: Free-Modell → My Free, Name \"{s0['msg']}\" angezeigt")
    ev.call(nm["wv_ds_enc"] | 1, 0xFFFFFFFF, 0); ev.call(nm["wv_ds_enc"] | 1, 0xFFFFFFFF, 0); s1 = st()
    check(s1["cat"] == 2, f"Encoder links ×2: My HiHat ({s1['cat']})")
    names = set()
    for i in range(6): ev.w32(0x20000D7C, ev.r32(0x20000D7C) + 13 * (i + 1)); ev.call(nm["wv_ds_enc"] | 1, 1, 1); names.add(st()["msg"])
    check(len(names) >= 3 and st()["cat"] == 2, f"Shift + Drehen: neue Namen ({sorted(names)[:4]}), Kategorie bleibt")
    rp = ev.call(nm["wv_ds_button"] | 1, 6, 0, 0); s2 = st()
    fm, tm = render()
    check(rp == 1 and s2["save_req"] == 3 and s2["pg_r"] == 2 and any("Saving" in x for x in tm), f"Encoder-Druck: Save angefordert mit My HiHat ({s2}), Meldung")
    rr = ev.call(nm["wv_ds_button"] | 1, 6, 1, 0)
    check(rr == 1 and st()["pg_r"] == 0, "Loslassen des Encoders geschluckt (kein Firmware-Menue)")
    ev.uc.mem_write(Q + 842, b"\0")
    hx = hdr(ev, 0); ev.call(nm["wv_ds_button"] | 1, 0, 0, 1); rc = ev.call(nm["wv_ds_button"] | 1, 3, 0, 1)
    check(rc == 1 and st()["pg_r"] == 0 and st()["save_req"] == 0 and hdr(ev, 0) == hx, "Taste unten links: Liste zu, nichts gespeichert, kein Mutate")
    cd = [ev.call(nm["ds_cat_default"] | 1, 0xFFFFFFFF, m) for m in range(9)]
    check(cd == [0, 0, 1, 1, 2, 1, 3, 3, 4], f"Kategorie nach Modell: {cd}")
    hb = hdr(ev, 0); r3 = ev.call(nm["wv_ds_button"] | 1, 3, 0, 1)
    check(r3 == 1 and hdr(ev, 0) != hb, "Shift + Taste 3: Mutate")
    check(ev.call(nm["wv_ds_button"] | 1, 0, 0, 0) == 0, "Taste 0 ohne Shift: an die Firmware")
    save_png(fm, os.path.join(SCREENS, "07_ds_saving.png"))
    print("C) Rezept-Modell „Kick“: 6 Felder ab der ersten Spalte der Mitte")
    dk, ek, rk, fk, tk = page(nm, img, "Kick", "kick")
    want = ["Pitch", "Tone", "Decay", "Click", "Punch", "Accent"]
    check(all(x in tk for x in want), f"Felder {[x for x in tk if x in want]}")
    hk0 = hdr(ek, 0); r0k = ek.call(nm["wv_ds_knob"] | 1, 0, 3); hk1 = hdr(ek, 0)
    check(r0k == 1 and hk0 == hk1, "unbelegter Knob (Master Volume): gehört der Seite, ändert nichts")
    ek.call(nm["wv_ds_knob"] | 1, 5, (-4) & 0xFFFFFFFF); hk2 = hdr(ek, 0)
    check(hk2 != hk1, "Knob 5 (erstes Feld, Pitch) ändert das Preset")
    print("C2) 055k: Shift + Drehen = LFO-Ziel, Punkt in LFO-Farbe; Preset bleibt")
    hb = hdr(ek, 0)
    r = ek.call(nm["lfo_ds_knob"] | 1, 0, 0, 0, 5)
    fm, _ = rk()
    save_png(fm, os.path.join(SCREENS, "07_ds_kick_lfo.png"))
    px = fm[114:127, 22:82, :3].reshape(-1, 3).astype(int)   # 11.12.: Punkt auf dem Balken (y0 + 40), nicht mehr vor dem Namen
    hit = int((abs(px - [0xE6, 0x9F, 0x00]).sum(axis=1) < 40).sum())
    check(r == 1 and hdr(ek, 0) == hb and hit >= 3, f"Pitch bekommt Punkt in LFO-1-Orange ({hit} Pixel), Preset unveraendert")
    fm2 = fm[114:127, 85:140, :3].reshape(-1, 3).astype(int)
    check(int((abs(fm2 - [0xE6, 0x9F, 0x00]).sum(axis=1) < 40).sum()) == 0, "Tone ohne Punkt")
    print("D) 055j: Spur nach Neustart ohne Markierung (Geraet 07.12.: View zeigte Original-Seiten)")
    ek.call(nm["sv_reset"] | 1); ek.w32(0x1FFF4518, 0)
    ed = ek.r32(0x1FFF6994); okd = 0x1FFF0000 <= ed < 0x20030000
    if okd:
        for i in range(4): ek.w32(ed + 0x88 + 4 * i, 0)
    check(ek.call(nm["sv_cur_track"] | 1) == 0, "frisch, nichts markiert: Spur 1 statt keiner")
    if okd:
        ek.w32(ed + 0x88 + 4, 1 << 16 | 0)   # Spur 3 (Bit 16 von h[1]) Step 0 gehalten
        check(ek.call(nm["sv_cur_track"] | 1) == 3, "gehaltener Step auf Spur 4 → Spur 4")
        ek.w32(ed + 0x88 + 4, 0)
        check(ek.call(nm["sv_cur_track"] | 1) == 3, "losgelassen: Spur 4 bleibt gemerkt")
    ek.w32(0x1FFF4518, 1 << 5)
    check(ek.call(nm["sv_cur_track"] | 1) == 5, "markierte Spur 6 hat Vorrang")
    print(f"{'OK' if not fails else 'FEHLER'}: emu_dsview {checks} Pruefungen, {fails} Fehler")
    sys.exit(1 if fails else 0)

if __name__ == "__main__": main()
