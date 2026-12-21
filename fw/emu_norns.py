#!/usr/bin/env python3
"""048: Norns Mode im Emulator (nm.c).

Echt: Widget-Manager + EVE-Nachbau (Disp), MenuItem-Knoten (MenuItem_ctor + nm_menu_add), usb_midi_read 0x124BC und
usb_midi_available 0x1247C (dekodieren echte USB-MIDI-Pakete), Leds_setPixel 0x6CD4 (SPI-Bitmuster im LED-Puffer),
alle Hooks (nm_pad_hook, lr_button_hook, sv_knob_hook, sv_touch_hook, sv_enc_hook, cb_pixel, nm_midi_hook, nm_poll).
Attrappen: Menue-Bildschirm (vtable 0xA97E0, +0x2C Knoten, +0x3C Liste), LED-Objekt (Typ 0, Puffer im RAM),
USB-Puffer (usb_malloc/usb_tx/usb_rx/usb_free/usb_tx_packet_count), Ui_onPad 0x2A6B0, Tasten-Verteiler 0x2A774,
FUN_00008694 (Original-MIDI-Eingang) – zeichnen nur auf.
Bilder: screens/08_norns_*.png
usage: emu_norns.py PolyendPlay_v1.6.0_mod.ppf ../stock/firmware.bin
"""
import os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_nis import load_ppf  # noqa: E402
from emu_slicer import syms  # noqa: E402
from emu_display import Disp, SCREENS, MGR  # noqa: E402
from PIL import Image  # noqa: E402
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2  # noqa: E402

MILLIS = 0x20000D7C
NM = 0x1FFFAFA0
SEQ_PLAYING = 0x1FFF9A04
LEDBUF = 0x20039000; LEDOBJ = 0x2003B800; POOL = 0x2003C000; RXP = 0x2003C600   # RX: 64 Puffer à 0x48 bis 0x2003D800
UI = 0x2003DC00; MFAKE = 0x2003DD00
SCR = 0x2003E000; ROOT = 0x2003E200; NAME_X = 0x2003E400
GAMMA = [0, 2, 3, 4, 6, 8, 11, 16, 23, 32, 45, 64, 91, 128, 181, 255]
DELUGE_BMAP = [0, 15, 23, 31, 39, 47, 55, 63, 71, 79, 87, 95, 103, 111, 119, 126]
IDENT = bytes([0xF0, 0x7E, 0x7F, 0x06, 0x02, 0x7D, 0x50, 0x00, 0x01, 0x00, 0x00, 0x03, 0x00, 0x00, 0xF7])
checks = fails = 0
def check(c, m):
    global checks, fails
    checks += 1
    if not c: fails += 1; print("  FEHLER", m)
    else: print("  ok   ", m)


def main():
    img = load_ppf(sys.argv[1]); nm = syms()
    d = Disp(img, True, nm); e = d.e; uc = e.uc
    def ms(t): e.w32(MILLIS, t)
    def call5(a, a0, a1, a2, a3, a4): e.w32(e.sp, a4); return e.call(a, a0, a1, a2, a3)
    def reg(i): return uc.reg_read(UC_ARM_REG_R0 + i)

    # ---- Attrappen
    pad_calls, btn_calls, midi_orig = [], [], [0]
    e.stub(0x2A6B0, cb=lambda _: pad_calls.append((reg(1), reg(2))))
    e.stub(0x2A774, ret=1, cb=lambda _: btn_calls.append((reg(1), reg(2))))
    e.stub(0x8694, cb=lambda _: midi_orig.__setitem__(0, midi_orig[0] + 1))
    pool = [POOL + 0x60 * i for i in range(16)]; free = list(pool); sent = []
    def malloc(_):
        p = free.pop(0) if free else 0
        if p: uc.mem_write(p, bytes(0x60))
        uc.reg_write(UC_ARM_REG_R0, p)
    def tx(_):
        ep, p = reg(0), reg(1)
        n = struct.unpack("<H", uc.mem_read(p, 2))[0] // 4
        sent.extend(struct.unpack("<I", uc.mem_read(p + 8 + 4 * i, 4))[0] for i in range(n)); free.append(p)
        check(ep == 4, "usb_tx auf EP 4") if ep != 4 else None
    e.stub(0x11F20, cb=malloc); e.stub(0x12B14, cb=tx); e.stub(0x129AC, ret=0)
    rxq = []; rx_n = [0]
    def usb_rx(_):
        p = rxq.pop(0) if rxq else 0
        uc.reg_write(UC_ARM_REG_R0, p)
    e.stub(0x1296C, cb=usb_rx); e.stub(0x11F60)
    uc.mem_write(0x20000D67, b"\x01")                         # USB konfiguriert
    e.w32(0x20000A94, 0); e.w32(0x20000A8C, 0)
    def flush():                                              # usb_midi_flush_callback (SOF) – echt
        e.call(0x12451)
    def packets():
        flush(); r = list(sent); sent.clear(); return r
    def feed(words):                                          # ein USB-RX-Paket mit 4-Byte-Ereignissen
        for i in range(0, len(words), 16):
            chunk = words[i:i + 16]; assert len(rxq) < 64, "Testpuffer voll"; p = RXP + 0x48 * (rx_n[0] % 64); rx_n[0] += 1
            uc.mem_write(p, struct.pack("<HH", 4 * len(chunk), 0) + bytes(4) + b"".join(struct.pack("<I", w) for w in chunk))
            rxq.append(p)
        e.w32(0x20000A8C, 0)
    def ev(st, d1, d2, cin=None): return (cin if cin is not None else st >> 4) | st << 8 | d1 << 16 | d2 << 24

    # LED-Objekt Typ 0 mit Puffer (176 LEDs × 0x30)
    uc.mem_write(LEDBUF, bytes([0x3F]) * (161 * 0x30) + bytes([0xC5]) * 0x400);   # 161 LEDs wie am Geraet, dahinter Waechter
    uc.mem_write(LEDOBJ, bytes(0x40)); e.w32(LEDOBJ + 8, LEDBUF)
    def led(i):
        b = bytes(uc.mem_read(LEDBUF + i * 0x30, 0x30))
        val = lambda o: sum((b[o + j] == 7) << (8 - j) for j in range(9))
        return (val(0x10), val(0), val(0x20))
    def cb_pixel(i, r, g, b): call5(nm["cb_pixel"] | 1, LEDOBJ, i, r, g, b)

    # UI-Zuhoerer: +8 → Objekt mit +0x2FC = aktiver Bildschirm, +0x18 Shift
    uc.mem_write(UI, bytes(0x40)); e.w32(UI + 8, MFAKE); uc.mem_write(MFAKE, bytes(0x300))

    # Menue (wie emu_lfopage.py): leere Liste als Attrappe, echter Knoten ueber nm_menu_add
    for k in [k for k in range(50) if d.slot_obj(k) and d.visible(k)]: e.call(e.r32(e.r32(MGR) + 0x28), MGR, k)
    MGRA = e.r32(MGR + 8); lst = next(k for k in range(50) if e.r32(MGRA + 4 * k) == 0)
    LIST = 0x2002E800; NOPF = 0x2002E7F0; uc.mem_write(NOPF, bytes([0x00, 0x20, 0x70, 0x47]))
    uc.mem_write(LIST, bytes(0x60)); uc.mem_write(LIST + 0x40, b"".join((NOPF | 1).to_bytes(4, "little") for _ in range(10)))
    e.w32(LIST, LIST + 0x40); e.w32(LIST + 0xC, 0x0001); e.w32(MGRA + 4 * lst, LIST)
    d.pump()
    uc.mem_write(ROOT, bytes(0x5C)); call5(0x3350D, ROOT, ROOT, 0xA490C, 0, 0)
    e.call(nm["nm_menu_add"] | 1, ROOT)
    kb = e.r32(ROOT + 0x28); node = e.r32(kb) if e.r32(ROOT + 0x2C) - kb == 4 else 0
    check(node and e.r32(node) == 0xA4928 and e.cstr(e.r32(node + 0x10)) == "Norns Mode", "nm_menu_add: Knoten \"Norns Mode\"")
    uc.mem_write(SCR, bytes(0x100)); e.w32(SCR, 0xA97E0); e.w32(SCR + 4, MGR); e.w32(SCR + 0x30, ROOT); e.w32(SCR + 0x3C, lst)
    e.w32(SCR + 0x2C, ROOT)

    def poll(): e.call(nm["nm_poll"] | 1); d.pump()
    def btn(b, v): return e.call(nm["lr_button_hook"] | 1, UI, b, v)
    # 16.11.: ueber die ECHTEN Patchstellen im Image (vtable-Wort → Weiche des Sicherheitsnetzes → Hook), nicht direkt
    import veneer as V
    e.w32(0x1FFF9A38, 0x5A5A5A5A)                             # 053: Merker SN_GOOD (seit 052 fuehrt nur GOOD in unseren Code)
    def target(word_addr):
        w = e.r32(word_addr) & ~1
        code = bytes(uc.mem_read(w, 24))
        if code[:4] != bytes.fromhex("dff810c0"): return w
        return w + 20 + V.dec_bl(*struct.unpack_from("<HH", code, 16))[1]
    check(target(0xA0158) == nm["nm_pad_hook"], f"Image: vtable 0xA0158 [0] → Weiche → nm_pad_hook ({target(0xA0158):#x})")
    check(target(0x9AF44) == nm["nm_midi_hook"], f"Image: vtable-Wort 0x9AF44 → Weiche → nm_midi_hook ({target(0x9AF44):#x})")
    VT_PAD, VT_MIDI = e.r32(0xA0158), e.r32(0x9AF44)
    def pad(p, v): e.call(VT_PAD | 1, UI, p, v)
    def midi_in(): e.call(VT_MIDI | 1, 0x20001000, 0x20001100)

    print("A) Kaltstart: Muell in nm_t → alles wie Original")
    uc.mem_write(NM, bytes([0xA5]) * 0x40)
    pad(37, 0); check(pad_calls == [(37, 0)], "Pad → Ui_onPad")
    midi_in(); check(midi_orig[0] == 1, "MIDI-Eingang → Original")
    cb_pixel(0, 200, 0, 0); cb_pixel(37, 0, 180, 0); cb_pixel(159, 0, 0, 90); cb_pixel(160, 50, 50, 50)
    check(led(0) == (200, 0, 0) and led(37) == (0, 180, 0) and led(160) == (50, 50, 50), "Firmware-LEDs normal")
    check(e.r32(NM) == 0x4E0A0480 and e.r32(NM + 4) == 0 and e.r32(NM + 0xC) == LEDOBJ, "nm_t gesetzt, aus, LED-Objekt gemerkt")
    poll(); check(e.r32(NM + 4) == 0, "Menue zu: Modus bleibt aus")
    check(not packets(), "nichts gesendet")

    print("B) Seite \"Norns Mode\" oeffnen, Sequencer laeuft")
    btn(9, 0); btn(9, 1); btn_calls.clear()                  # sv_set_ui ueber lr_button_hook
    e.w32(MFAKE + 0x2FC, SCR); e.w32(SCR + 0x2C, node); e.w32(SEQ_PLAYING, 1); ms(5000); poll()
    check(e.r32(NM + 4) == 1, "Modus Norns an")
    check(btn_calls == [(8, 0), (8, 1)], f"Sequencer angehalten ueber Play-Taste: {btn_calls}")
    check(packets() == [ev(0xBF, 127, 127)], "Hallo an den Host: CC 127 = 127")
    check(all(led(p) == (0, 0, 0) for p in range(160)), "alle Pad-LEDs aus")
    check(led(160) == (50, 50, 50), "LED 160 (keine Pad-LED) bleibt")
    pg = e.r32(NM + 0x2C); slot = e.r32(pg + 0x6C) if pg else 99
    check(pg and slot < 50 and d.visible(slot) and not d.visible(lst), f"eigenes Widget Platz {slot}, Liste aus")
    Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "08_norns_a_leer.png"))
    txt = [c[5] for c in d.eve.cmd_log if c[0] == 0x0C][-4:]
    check("Waiting for norns" in txt and "Menu: exit" in txt and "Grid on MIDI ch 16" in txt, f"Texte {txt}")

    print("C) Pads → MIDI (Kanal 16, Deluge-Belegung)")
    btn_calls.clear(); pad_calls.clear()
    pad(0, 0); pad(0, 2); pad(0, 1); pad(7 * 20 + 15, 0); pad(2 * 20 + 17, 0); pad(2 * 20 + 17, 1)
    got = packets()
    want = [ev(0x9F, 112, 127), ev(0x8F, 112, 0), ev(0x9F, 15, 127), ev(0xBF, 73, 127), ev(0xBF, 73, 0)]
    check(got == want, f"Pads: {[hex(w) for w in got]}")
    check(not pad_calls, "Ui_onPad nicht aufgerufen")
    print("D) Knobs, Touch, Encoder, Tasten")
    e.call(nm["sv_knob_hook"] | 1, UI, 3, 2); e.call(nm["sv_knob_hook"] | 1, UI, 14, 0xFFFFFF9C)
    e.call(nm["sv_touch_hook"] | 1, UI, 3, 0); e.call(nm["sv_touch_hook"] | 1, UI, 3, 2); e.call(nm["sv_touch_hook"] | 1, UI, 3, 1)
    e.call(nm["sv_enc_hook"] | 1, UI, 0, 0xFFFFFFFF)
    got = packets()
    want = [ev(0xBF, 4, 66), ev(0xBF, 15, 1), ev(0xBF, 24, 127), ev(0xBF, 24, 0), ev(0xBF, 40, 63)]
    check(got == want, f"Knob/Touch/Encoder: {[hex(w) for w in got]}")
    btn(8, 0); btn(8, 1); btn(12, 0); btn(10, 0); btn(10, 1)
    got = packets()
    check(got == [ev(0xBF, 56, 127), ev(0xBF, 56, 0), ev(0xBF, 60, 127), ev(0xBF, 58, 127), ev(0xBF, 58, 0)], f"Tasten: {[hex(w) for w in got]}")
    check(btn_calls == [(10, 0), (10, 1)], f"nur Shift auch an die Firmware: {btn_calls}")

    print("E) MIDI rein → LEDs")
    base = (255, 190, 110)
    feed([ev(0x9F, 112, 126), ev(0x9F, 0, 15), ev(0x9F, 1, 119), ev(0xB0, 64, 126), ev(0x90, 50, 100), ev(0xF8, 0, 0, cin=0xF)])
    midi_in(); poll()
    check(midi_orig[0] == 1, "Original-MIDI-Eingang nicht aufgerufen (auch kein Clock)")
    check(led(0) == base, f"Note 112 → oben links volle Farbe {led(0)}")
    g1 = (base[0] * GAMMA[1] + 127) // 255
    check(led(7 * 20)[0] == g1 and led(7 * 20)[0] > 0, f"Note 0 vel 15 → unten links Stufe 1 {led(140)}")
    check(0 < led(7 * 20 + 1)[0] < 255, f"Note 1 vel 119 → Stufe 14 {led(141)}")
    check(led(16) == base, f"CC 64 (Kanal 1) → Funktions-Pad oben {led(16)}")
    check(all(led(p) == (0, 0, 0) for p in range(160) if p not in (0, 140, 141, 16)), "Kanal 1 Note ignoriert, sonst alles aus")
    feed([ev(0x8F, 112, 0), ev(0x9F, 0, 0)])                # Note Off, Note On vel 0
    midi_in(); poll()
    check(led(0) == (0, 0, 0) and led(140) == (0, 0, 0), "Note Off / Velocity 0 → aus")
    lv = [e.call(nm["nm_level"] | 1, v) for v in DELUGE_BMAP]
    check(lv == list(range(16)), f"Stufen aus brightness_map: {lv}")

    print("F) Identity Request → Reply")
    feed([0x4 | 0xF0 << 8 | 0x7E << 16 | 0x7F << 24, 0x7 | 0x06 << 8 | 0x01 << 16 | 0xF7 << 24])
    midi_in()
    got = packets(); syx = b""
    for w in got:
        cin = w & 0xF; n = {4: 3, 5: 1, 6: 2, 7: 3}.get(cin, 0); syx += bytes((w >> (8 + 8 * k)) & 0xFF for k in range(n))
    check(syx == IDENT and [w & 0xF for w in got] == [4, 4, 4, 4, 7], f"Reply {syx.hex(' ')}")
    check(e.r32(NM + 0x20) == 1, "n_id = 1")

    print("G) volles Bild: 128 Noten in einem Aufruf, Firmware schreibt dazwischen")
    words = [ev(0x9F, n, DELUGE_BMAP[(n * 7) % 16]) for n in range(128)]
    feed(words)
    midi_in()
    cb_pixel(0, 1, 2, 3); cb_pixel(37, 4, 5, 6)     # Firmware-Blinken waehrend des Modus
    ms(6000); poll()
    ok = all((led((7 - n // 16) * 20 + n % 16) != (0, 0, 0)) == (((n * 7) % 16) != 0) for n in range(128))
    check(ok, "alle 128 Pads wie gesendet (an/aus)")
    check(led(0) == (0, 0, 0) or led(0) != (1, 2, 3), "Firmware-Schreiben landet nicht auf den Pads")
    check(e.r32(NM + 0x30) == 2, "zwei Firmware-Schreiber im Schatten")
    pad(3 * 20 + 5, 0); e.call(nm["sv_knob_hook"] | 1, UI, 4, 0xFFFFFFFD); packets()
    ms(6100); poll()
    Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "08_norns_b_muster.png"))
    txt = [c[5] for c in d.eve.cmd_log if c[0] == 0x0C][-4:]
    check(any(t.startswith("Knob 5 -3") for t in txt) and any(t.startswith("In ") for t in txt), f"Status {txt}")

    print("H) Menu-Taste verlaesst, Firmware-LEDs kommen zurueck")
    btn_calls.clear(); btn(6, 0); btn(6, 1)
    check(btn_calls == [(7, 0), (7, 1)], f"Menu → Zurueck an die Firmware: {btn_calls}")
    check(not packets(), "Menu sendet kein MIDI")
    e.w32(SCR + 0x2C, ROOT); ms(7000); poll()               # Firmware ist eine Ebene hoch
    check(e.r32(NM + 4) == 0, "Modus aus")
    check(led(0) == (1, 2, 3) and led(37) == (4, 5, 6) and led(159) == (0, 0, 90), f"Schatten zurueck {led(0)} {led(37)} {led(159)}")
    check(not d.visible(slot) and d.visible(lst), "Widget weg, Liste wieder da")
    pad_calls.clear(); pad(5, 0); check(pad_calls == [(5, 0)], "Pads wieder an die Firmware")
    midi_in(); check(midi_orig[0] == 2, "MIDI-Eingang wieder Original")
    cb_pixel(0, 9, 9, 9); check(led(0) == (9, 9, 9), "Firmware-LEDs direkt")

    print("I) Wiedereintritt ohne laufenden Sequencer")
    btn_calls.clear(); e.w32(SEQ_PLAYING, 0); e.w32(SCR + 0x2C, node); ms(8000); poll()
    check(e.r32(NM + 4) == 1 and not btn_calls, "an, keine Play-Taste")
    check(packets() == [ev(0xBF, 127, 127)], "wieder Hallo")
    check(led(0) == (0, 0, 0), "Pads wieder leer (Host zeichnet neu)")
    e.w32(SCR + 0x2C, ROOT); poll(); check(led(0) == (9, 9, 9), "raus: Schatten")

    print("J) Animation (Controller-Kern): blinken / pulsieren")
    e.w32(SCR + 0x2C, node); poll(); packets()
    call5(nm["nm_led"] | 1, 10, 0, 0, 200, 1); call5(nm["nm_led"] | 1, 11, 0, 200, 0, 2)
    seen_b, seen_p = set(), set()
    for t in range(9000, 10000, 25):
        ms(t); e.call(nm["nm_flush"] | 1); seen_b.add(led(10)[2]); seen_p.add(led(11)[1])
    check(seen_b == {0, 200}, f"blinken an/aus {sorted(seen_b)}")
    check(len(seen_p) > 8 and min(seen_p) > 0, f"pulsieren {len(seen_p)} Stufen, min {min(seen_p)}")
    e.w32(SCR + 0x2C, ROOT); poll()

    print("K) LED-DMA laeuft (Objekt-Byte 2): nichts schreiben, spaeter nachholen (16.11. Geraet: jeder ~3. Wert ging verloren)")
    import random
    e.w32(SCR + 0x2C, node); poll(); packets()
    def stage_flags(): return [i for i in range(161) if uc.mem_read(LEDOBJ + 0x18 + 4 * i, 1)[0]]
    uc.mem_write(LEDOBJ, b"\x02")                            # Uebertragung laeuft
    feed([ev(0x9F, 112, 126), ev(0x9F, 0, 126)]); midi_in(); poll()
    check(led(0) == (0, 0, 0) and led(140) == (0, 0, 0) and not stage_flags(), "waehrend DMA: Puffer und Zwischenspeicher unberuehrt")
    uc.mem_write(LEDOBJ, b"\x00"); poll()
    check(led(0) == base and led(140) == base, "nach der DMA nachgeholt")
    rnd = random.Random(16); want = {}
    for step in range(60):
        n = rnd.randrange(128); v = rnd.choice(DELUGE_BMAP); want[n] = v
        feed([ev(0x9F, n, v)]); midi_in()
        uc.mem_write(LEDOBJ, b"\x02" if rnd.random() < 0.4 else b"\x00"); poll()
    uc.mem_write(LEDOBJ, b"\x00"); poll()
    g = lambda v: GAMMA[e.call(nm["nm_level"] | 1, v)]
    ok = all(led((7 - n // 16) * 20 + n % 16)[0] == (base[0] * g(v) + 127) // 255 for n, v in want.items())
    check(ok and not stage_flags(), "60 Werte bei zufaelligen DMA-Phasen: alle am Ende richtig, nie Zwischenspeicher")
    uc.mem_write(LEDOBJ, b"\x02"); e.w32(SCR + 0x2C, ROOT); poll()
    check(led(0) == base, "Verlassen waehrend DMA: noch nichts zurueckgeschrieben")
    uc.mem_write(LEDOBJ, b"\x00")                            # DMA fertig, Firmware schreibt vor unserem Nachholen selbst
    cb_pixel(5, 7, 8, 9); poll()
    check(led(0) == (9, 9, 9) and led(5) == (7, 8, 9), f"Schatten zurueck nach der DMA, frischer Firmware-Wert gewinnt {led(0)} {led(5)}")
    print("L) Parameterseite per Display-SysEx (Mod \"play\"), Touch, Fusszeile K1–K3, Taste 7 = K1")
    def syx(b):
        w = []; i = 0
        while len(b) - i > 3: w.append(0x4 | b[i] << 8 | b[i + 1] << 16 | b[i + 2] << 24); i += 3
        r = len(b) - i; x_ = 0x4 + r
        for k in range(r): x_ |= b[i + k] << (8 + 8 * k)
        return w + [x_]
    def disp(*cmds):
        words = []
        for c in cmds: words += syx(bytes([0xF0, 0x7D, 0x50, 0x01]) + bytes(c) + b"\xF7")
        feed(words); midi_in(); poll()
    e.w32(SCR + 0x2C, node); ms(20000); poll(); packets()
    NAMES = ["rate", "depth", "cutoff", "release", "pw", "step div", "loop len", "scale", "root", "probab",
             "delay", "feedback", "rate", "amp", "pan"]
    cmds = [b"\x1E", b"\x10awake", b"\x151/3"]
    for k, nmx in enumerate(NAMES):
        cmds.append(bytes([0x11, k]) + nmx.encode())
        cmds.append(bytes([0x12, k, (k * 9) % 128]) + f"{k * 7}%".encode())
    ms(20100); disp(*cmds)
    ms(20200); poll()
    fr = d.eve.frames[-1]; Image.fromarray(fr).save(os.path.join(SCREENS, "08_norns_c_params.png"))
    txt = [c[5] for c in d.eve.cmd_log if c[0] == 0x0C]
    miss = [n_ for n_ in NAMES + ["awake", "1/3", "98%"] if n_ not in txt]
    check(not miss, f"Parameterseite gezeichnet ({len(txt)} Texte, fehlt {miss}, letzte {txt[-6:]})")
    x0 = e.r32(NM + 8); VIEW, NDISP, HL = x0 + 1160, x0 + 1164, x0 + 1168
    check(e.r32(VIEW) == 1, "Ansicht = Parameter")
    e.call(nm["sv_touch_hook"] | 1, UI, 3, 0); ms(20300); poll()
    check(e.r32(HL) == 1 << 3, "Touch Knob 4 hebt Platz 4 hervor")
    Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "08_norns_d_touch.png"))
    e.call(nm["sv_touch_hook"] | 1, UI, 3, 1); check(e.r32(HL) == 0, "loslassen: aus")
    packets()
    foot = e.r32(0xA980C)
    lab = [e.call(foot | 1, SCR, i) for i in range(3)]
    check([e.cstr(a) for a in lab] == ["K1", "K2", "K3"], f"Fusszeile auf der Seite: {[e.cstr(a) for a in lab]}")
    btn_calls.clear(); btn(7, 0); btn(7, 1)
    check(packets() == [ev(0xBF, 55, 127), ev(0xBF, 55, 0)] and not btn_calls, "Taste 7 = K1 (CC 55), nicht mehr an die Firmware")
    n0 = e.r32(NDISP); disp(bytes([0x11, 0]) + b"x")  # gueltig
    feed(syx(b"\xF0\x7D\x51\x01\x11\x00evil\xF7") + syx(b"\xF0\x00\x21\x4E\x11\x00evil\xF7")); midi_in(); poll()
    check(e.r32(NDISP) == n0 + 1, "fremde SysEx (andere Familie/Hersteller) ignoriert")
    disp(b"\x1F\x00"); ms(20400); poll()
    txt = [c[5] for c in d.eve.cmd_log if c[0] == 0x0C][-4:]
    check(e.r32(VIEW) == 0 and any(t.startswith("In ") for t in txt), "1F 00: zurueck zu Gitter + Status")
    dump = os.environ.get("PLAY_DUMP")
    if dump and os.path.exists(dump):
        print("M) Ende-zu-Ende: echte Nachrichten des norns-Mods (test_play_mod.lua) → Firmware → Display")
        msgs = [bytes.fromhex(l.replace(" ", "")) for l in open(dump) if l.strip()]
        words = []
        for m in msgs:
            if m[0] == 0xF0: words += syx(m)
            else: words.append((m[0] >> 4) | m[0] << 8 | m[1] << 16 | m[2] << 24)
        ms(21000); feed(words); midi_in(); poll(); ms(21100); poll()
        Image.fromarray(d.eve.frames[-1]).save(os.path.join(SCREENS, "08_norns_e_mod.png"))
        txt = [c[5] for c in d.eve.cmd_log if c[0] == 0x0C]
        check(e.r32(VIEW) == 1 and "step div" in txt and "cutoff w" in txt and "awake" in txt and "1/3" in txt and "0.50" in txt,
              f"Mod-Seite auf dem Play-Display ({len(msgs)} Nachrichten): {txt[-6:]}")
        sp = [led(r * 20 + 16) for r in range(5)]                 # Funktionsspalte 17, Reihen 1-5
        check(sp[0][0] == base[0] and 0 < sp[1][0] < sp[0][0] and 0 < sp[2][0] < sp[0][0] and sp[3] == (0, 0, 0) and sp[4] == (0, 0, 0),
              f"Seiten-Pads: Seite 1 hell, 2 und 3 schwach, 4/5 aus {sp[:4]}")
    e.w32(SCR + 0x2C, ROOT); poll()
    lab = e.call(foot | 1, SCR, 0)
    check(lab == 0xA0734 and e.call(foot | 1, SCR, 1) == 0, "anderer Knoten: Fusszeile wie Original (\"Back\", sonst 0)")
    check(bytes(uc.mem_read(LEDBUF + 161 * 0x30, 0x400)) == bytes([0xC5]) * 0x400, "nie ueber LED 160 hinaus geschrieben (Waechter)")
    print(f"{checks - fails}/{checks} ok" + ("" if not fails else f", {fails} FEHLER"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
