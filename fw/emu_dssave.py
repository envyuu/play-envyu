#!/usr/bin/env python3
"""13.12.: DS "Save new" (dssave.c ds_save_poll) im Emulator mit nachgebildeten FatFs-/Import-Aufrufen.
Prueft (Nutzer 13.12.): eigenes Pack "Sample Packs/envyu DS User/My <Kategorie>/<Name>.wav", Pool-Ordner "My <Kategorie>",
Name aus der Liste, belegter Name → neu gewuerfelt, WAV-Kopf passt zu den geschriebenen Daten, Meldung.
   python3 emu_dssave.py PolyendPlay_v1.6.0_mod.ppf"""
import os, sys, struct
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_display import syms, load_ppf, SDRAM, SLIST
import emu_dsview as V
from emu_dsview import page, check
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP

def main():
    nm = syms(); img = load_ppf(sys.argv[1] if len(sys.argv) > 1 else "PolyendPlay_v1.6.0_mod.ppf")
    dv, ev, render, f, texts = page(nm, img, "Kick", "kick_save")
    uc = ev.uc
    def cstr(a, n=96): return bytes(uc.mem_read(a, n)).split(b"\0")[0].decode(errors="replace")
    log = dict(mkdir=[], open=[], imp=[], bytes=0, hdr=None)
    taken = set(); files = {}
    cur = [None]
    ev.stub(0x10A78, cb=lambda e: log["mkdir"].append(cstr(uc.reg_read(UC_ARM_REG_R0))), ret=0)
    def f_open(e):
        p = cstr(uc.reg_read(UC_ARM_REG_R1))
        if not uc.reg_read(UC_ARM_REG_R2) & 0x1C and p not in files: uc.reg_write(UC_ARM_REG_R0, 4); return   # nur lesen: nicht da (Leuchtpunkt)
        log["open"].append(p)
        ok = p not in taken
        if ok: cur[0] = p; files[p] = bytearray(); taken.add(p)
        uc.reg_write(UC_ARM_REG_R0, 0 if ok else 8)
    ev.stub(0xFB38, cb=f_open)
    pos = [0]
    def f_write(e):
        b = bytes(uc.mem_read(uc.reg_read(UC_ARM_REG_R1), uc.reg_read(UC_ARM_REG_R2))); bw = uc.reg_read(UC_ARM_REG_R3)
        d = files[cur[0]]; p = pos[0]
        if p + len(b) > len(d): d.extend(b"\0" * (p + len(b) - len(d)))
        d[p:p + len(b)] = b; pos[0] = p + len(b)
        uc.mem_write(bw, struct.pack("<I", len(b))); uc.reg_write(UC_ARM_REG_R0, 0)
    ev.stub(0x10088, cb=f_write)
    ev.stub(0x10570, cb=lambda e: pos.__setitem__(0, uc.reg_read(UC_ARM_REG_R2)), ret=0)   # f_lseek (64 Bit: r2:r3)
    ev.stub(0x104F4, cb=lambda e: pos.__setitem__(0, 0), ret=0)
    # MALLOC/FREE echt (Firmware-Heap laeuft im Emulator)
    def imp(e):
        sp = uc.reg_read(UC_ARM_REG_SP); names = uc.reg_read(UC_ARM_REG_R2)
        log["imp"].append((cstr(uc.reg_read(UC_ARM_REG_R1)), cstr(struct.unpack("<I", bytes(uc.mem_read(names, 4)))[0]), struct.unpack("<I", bytes(uc.mem_read(sp, 4)))[0]))
        uc.reg_write(UC_ARM_REG_R0, 0)
    ev.stub(0x1DCF4, cb=imp)
    ev.stub(0x3741C, ret=0); ev.stub(0x37424, ret=0)
    ENGINE = 0x200025C4; ev.w32(ENGINE, 0xA99B4)
    playing = struct.unpack("<I", bytes(uc.mem_read(0xA99B4 + 0x28, 4)))[0] & ~1
    ev.stub(playing, ret=1)
    # Sample-Pool: Liste (PS + 0x418) = Sample-Liste, Ordnertabelle (+8) mit "DS Kick" (Ausgangs-Sound aus dem Grund-Pack)
    FOLD = SDRAM + 0x300000
    uc.mem_write(FOLD, bytes(0x404 + 17 * 20)); uc.mem_write(FOLD + 0x400, struct.pack("<I", 1)); uc.mem_write(FOLD + 0x404, b"DS Kick\0")
    ev.w32(SLIST + 8, FOLD); ev.w32(0x1FFF6EC8 + 0x418, SLIST)
    Q = ev.call(nm["ds_fw_state"] | 1)
    def st(): return bytes(uc.mem_read(Q + 852, 28)).split(b"\0")[0].decode()

    print("A) Vorschlag aus dem Pool-Ordner des Ausgangs-Sounds")
    c = ev.call(nm["ds_cat_default"] | 1, 7, 8)              # Sample 7 liegt in Ordner 0 = "DS Kick", Modell Free
    check(c == 0, f'"DS Kick" → Kategorie Kick, obwohl Modell Free ({c})')
    uc.mem_write(FOLD + 0x404, b"My Snare\0"); c2 = ev.call(nm["ds_cat_default"] | 1, 7, 0)
    check(c2 == 1, f'"My Snare" → Snare ({c2})')
    uc.mem_write(FOLD + 0x404, b"Breaks\0"); c3 = ev.call(nm["ds_cat_default"] | 1, 7, 4)
    check(c3 == 2, f'fremder Ordner → nach Modell (Hat → HiHat: {c3})')

    print("B) Speichern: My Kick / Dusty Ember")
    uc.mem_write(Q + 852, b"Dusty Ember\0"); uc.mem_write(Q + 842, bytes([1 + 0]))
    ev.call(nm["ds_save_poll"] | 1, limit=400_000_000)
    want = "Sample Packs/envyu DS User/My Kick/Dusty Ember.wav"
    check(log["open"] and log["open"][0] == want, f'Datei {log["open"][:1]}')
    check("Sample Packs/envyu DS User" in log["mkdir"] and "Sample Packs/envyu DS User/My Kick" in log["mkdir"], f'Ordner angelegt {log["mkdir"]}')
    check(log["imp"] and log["imp"][0][:2] == ("Sample Packs/envyu DS User/My Kick", "Dusty Ember.wav"), f'Import {log["imp"][:1]}')
    fo = log["imp"][0][2] if log["imp"] else -1
    fname = bytes(uc.mem_read(FOLD + 0x404 + 17 * fo, 17)).split(b"\0")[0].decode() if 0 <= fo < 20 else "?"
    check(fname == "My Kick", f'Pool-Ordner "{fname}" (Index {fo}), Grund-Pack-Ordner unberuehrt')
    d = files.get(want, b"")
    ok = len(d) > 44 and d[:4] == b"RIFF" and struct.unpack_from("<I", d, 40)[0] == len(d) - 44 and struct.unpack_from("<I", d, 4)[0] == len(d) - 8
    check(ok, f"WAV-Kopf passt ({len(d)} Byte, data {struct.unpack_from('<I', d, 40)[0] if len(d) > 44 else '-'})")
    check(st() == "My Kick: Dusty Ember" and uc.mem_read(Q + 843, 1)[0] == 0, f'Meldung "{st()}", fertig')
    if ok:
        uc.mem_write(SDRAM + 0x380000, bytes(d[44:])); md = ev.call(nm["ds_sig_model"] | 1, SDRAM + 0x380000, (len(d) - 44) // 2)
        check(md == 0, f"neue Datei wird als DS-Sound erkannt (Modell {md} = Kick) → DS-Seite beim Laden")

    print("C) Name belegt → neu gewuerfelt, gleicher Ordner")
    log["open"].clear(); log["imp"].clear()
    uc.mem_write(Q + 852, b"Dusty Ember\0"); uc.mem_write(Q + 842, bytes([1 + 3]))
    taken.add("Sample Packs/envyu DS User/My Perc/Dusty Ember.wav")
    ev.call(nm["ds_save_poll"] | 1, limit=400_000_000)
    o = [p for p in log["open"] if p.startswith("Sample Packs/")]   # 15.12.: Workspace-Dateien prueft emu_dsproj.py
    check(len(o) >= 2 and o[0].endswith("My Perc/Dusty Ember.wav") and o[-1].startswith("Sample Packs/envyu DS User/My Perc/") and o[-1] != o[0],
          f"zweiter Versuch mit neuem Namen: {o[-1] if o else '-'}")
    check(st().startswith("My Perc: ") and "Dusty Ember" not in st(), f'Meldung "{st()}"')
    print(f"OK: emu_dssave {V.checks} Pruefungen, {V.fails} Fehler" if not V.fails else f"FEHLER: emu_dssave {V.fails} von {V.checks}")
    sys.exit(1 if V.fails else 0)
if __name__ == "__main__": main()
