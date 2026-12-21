#!/usr/bin/env python3
"""055: Animation der LFO-Seite fuer Feedback (kein Test). Gleicher Aufbau wie emu_lfopage.py, dann ein Ablauf
mit 25 Bildern/s (40 ms, wie am Geraet). Der Audio-Pfad wird vertreten: vor jedem Bild any = 0 → die Seite
schreitet die Phasen selbst fort. Ergebnis: screens/08_lfo_page_anim.gif (+ Bildunterschriften).
usage: emu_lfoanim.py PolyendPlay_v1.6.0_mod.ppf
"""
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from emu_nis import load_ppf  # noqa: E402
from emu_slicer import syms  # noqa: E402
from emu_display import Disp, SCREENS, MGR  # noqa: E402
from PIL import Image, ImageDraw, ImageFont  # noqa: E402

MILLIS = 0x20000D7C; LFO = 0x1FFFB6E0; RS = 0x1FFF9A40; UI = 0x2002FE00
SCR = 0x2003E000; ROOT = 0x2003E200


def main():
    img = load_ppf(sys.argv[1]); nm = syms()
    d = Disp(img, True, nm); e = d.e; uc = e.uc
    def call5(a, a0, a1, a2, a3, a4): e.w32(e.sp, a4); return e.call(a, a0, a1, a2, a3)
    for k in [k for k in range(50) if d.slot_obj(k) and d.visible(k)]: e.call(e.r32(e.r32(MGR) + 0x28), MGR, k)
    MGRA = e.r32(MGR + 8); lst = next(k for k in range(50) if e.r32(MGRA + 4 * k) == 0)
    LIST = 0x2002E800; NOPF = 0x2002E7F0; uc.mem_write(NOPF, bytes([0x00, 0x20, 0x70, 0x47]))
    uc.mem_write(LIST, bytes(0x60)); uc.mem_write(LIST + 0x40, b"".join((NOPF | 1).to_bytes(4, "little") for _ in range(10)))
    e.w32(LIST, LIST + 0x40); e.w32(LIST + 0xC, 0x0001); e.w32(MGRA + 4 * lst, LIST); d.pump()
    uc.mem_write(ROOT, bytes(0x5C)); call5(0x3350D, ROOT, ROOT, 0xA490C, 0, 0)
    node = e.call(nm["lfo_node"] | 1)
    uc.mem_write(SCR, bytes(0x100)); e.w32(SCR, 0xA97E0); e.w32(SCR + 4, MGR); e.w32(SCR + 0x30, ROOT)
    e.w32(SCR + 0x3C, lst); e.w32(SCR + 0x2C, node)
    e.w32(RS, 0x52534554); e.w32(RS + 0x10, 0)
    uc.mem_write(UI, bytes(0x40)); e.call(nm["sv_set_ui"] | 1, UI)
    e.w32(UI + 8, 0x2002FA00); e.w32(0x2002FA00 + 0x2FC, SCR)

    T = [1000]; out = []; cap = [""]
    font = ImageFont.truetype("/System/Library/Fonts/Helvetica.ttc", 22)
    def frame(n=1):
        for _ in range(n):
            T[0] += 40; e.w32(MILLIS, T[0])
            anyv = e.r32(LFO + 0x18); e.w32(LFO + 0x18, 0)
            e.call(nm["lfo_poll"] | 1); d.pump()                 # Hauptschleife: Rate neu rechnen, Seite fuehren
            e.w32(LFO + 0x18, anyv)
            st = e.r32(LFO + 4); e.w32(st + 660, 1200)          # 120 BPM
            im = Image.fromarray(d.eve.frames[-1]).resize((640, 480), Image.NEAREST)
            c = Image.new("RGB", (640, 530), (18, 18, 18)); c.paste(im, (0, 0))
            ImageDraw.Draw(c).text((14, 492), cap[0], fill=(230, 230, 230), font=font)
            out.append(c)
    def knob(k, dl, n=1, gap=3):
        for _ in range(n): e.call(nm["lfo_page_knob"] | 1, k, dl & 0xFFFFFFFF); frame(gap)
    def shift(on): uc.mem_write(UI + 0x18, bytes([on])); e.call(nm["lfo_page_button"] | 1, 10, 0 if on else 1, on); frame(2)
    def btn(b, ev, sh=1): e.call(nm["lfo_page_button"] | 1, b, ev, sh)

    cap[0] = "1  LFO page, no targets yet: the curve runs anyway"; frame(40)
    cap[0] = "2  Depths: Volume, Cutoff, Reso - the bars swing live"
    knob(5, 5, 6, 1); knob(6, 5, 12, 1); knob(7, -5, 8, 1); frame(40)
    cap[0] = "3  Form: Triangle, Ramp Up, Ramp Down, Square, S&H, Drift"
    for _ in range(6): knob(1, 1, 1, 28)
    knob(1, -6, 1, 4)
    cap[0] = "4  Rate faster / slower"; knob(2, 1, 4, 6); frame(25); knob(2, -1, 7, 4); frame(15)
    cap[0] = "5  Clock = Sync (120 BPM): pulse on every period"; knob(3, 1, 1, 50)
    knob(2, 1, 1, 50); knob(2, -1, 1, 4)
    cap[0] = "6  LFO 2 with its own form; minis on the right = all 8 LFOs"
    knob(0, 1, 1, 4); knob(1, 4, 1, 4); knob(12, 1, 1, 4); knob(6, 5, 10, 1); knob(12, -1, 1, 4); frame(40)
    knob(0, -1, 1, 4)
    cap[0] = "7  Settings: Multi LFO = Page LFO -> name turns green (Shared)"; e.w32(RS + 0x10, 1); frame(45)
    e.w32(RS + 0x10, 0)
    cap[0] = "8  LFO 2 (slow sine) -> Mod To LFO 1, Rate Mod +80"
    knob(0, 1, 1, 4); knob(1, -6, 1, 2); knob(1, -1, 4, 1); knob(2, -1, 9, 1); knob(13, 1, 1, 6); knob(14, 5, 16, 1); frame(10)
    knob(0, -1, 1, 2); knob(1, -1, 6, 1); knob(3, -1, 1, 2)
    cap[0] = "9  LFO 1 now speeds up and slows down (rate follows LFO 2)"; frame(170)
    cap[0] = "10  Copy key = copy LFO 1"; btn(5, 0, 0); btn(5, 1, 0); frame(40)
    cap[0] = "11  Select LFO 3, Shift + Copy = paste"; knob(0, 1, 2, 6); btn(5, 0, 1); frame(4); btn(5, 1, 0); frame(40)
    cap[0] = "12  Hold Shift + Copy = paste to all 8 LFOs"; btn(5, 0, 1)
    for _ in range(20): frame(1); btn(5, 2, 1)
    btn(5, 1, 1); frame(45)
    p = os.path.join(SCREENS, "08_lfo_page_anim.gif")
    out[0].save(p, save_all=True, append_images=out[1:], duration=40, loop=0, optimize=True)
    print(p, len(out), "Bilder", os.path.getsize(p) // 1024, "KB")


if __name__ == "__main__":
    main()
