#!/usr/bin/env python3
"""Patch 041: echter gr_update/Render-Code mit zufaelligen und extremen Einstellungen. Sucht Haenger (Befehlslimit) und Ueberlast je Block."""
import os, sys, struct, random, math
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from unicorn import UC_HOOK_CODE
from emu_slicer import Rig, syms, load_ppf
def main():
    nm = syms(); r = Rig(load_ppf(sys.argv[1]), True, nm); e = r.e; T = r.track
    N = int(sys.argv[2]) if len(sys.argv) > 2 else 400
    rnd = random.Random(41)
    cfgp = e.call(nm['gr_cfg'] | 1, T)
    fn = e.r32(e.r32(r.stream)) | 1
    cnt = [0]; e.uc.hook_add(UC_HOOK_CODE, lambda uc, a, s, u: cnt.__setitem__(0, cnt[0] + 1))
    worst = (0, None); hang = []; over = []
    lens = [4, 5, 64, 300, 2000, 44100, 441000]
    sam = {}
    for it in range(N):
        L = rnd.choice(lens)
        if L not in sam:
            sam[L] = [int(20000 * math.sin(i * 0.05)) for i in range(L)]
        r.set_sample(L, gen=sam[L])
        r.set_mode(T, rnd.choice([9, 10, 11]))
        c = dict(n=rnd.choice([1, 2, 3, 4, 6, 8]), win=rnd.choice([0, 1, 17, 50, 100]), spray=rnd.choice([0, 1, 50, 100]), ps=rnd.choice([0, 1, 12, 24]),
                 scan=rnd.choice([0, 1, -1, 50, -50, 100, -100]), rate=rnd.randrange(32), depth=rnd.choice([0, 1, 50, 100]), tgt=rnd.randrange(4), pm=rnd.randrange(4))
        e.uc.mem_write(cfgp, bytes([c['n'], c['win'], c['spray'], c['ps']]) + struct.pack('<b', c['scan']) + bytes([c['rate'], c['depth'], c['tgt'], c['pm']]))
        e.uc.mem_write(cfgp + 10, bytes([rnd.choice([5, 20, 100, 200]), rnd.choice([10, 50, 100])]))
        st = {9: 0, 6: rnd.choice([0, 12, 36, 60, 84, 96, 119]), 10: rnd.choice([0, 1, 0x4000, 0x7FFF]), 11: rnd.choice([0, 1, 0x7FFF]), 12: rnd.choice([0, 10000, -10000]), 13: rnd.choice([0, 1, 5000, 10000]), 14: rnd.choice([0, 1, 5000, 10000])}
        try:
            r.trigger(st)
            for b in range(rnd.choice([3, 40, 200])):
                c0 = cnt[0]
                e.call(fn & ~1, r.stream, limit=3000000)
                d = cnt[0] - c0
                if d > worst[0]: worst = (d, (L, c, st))
                if d > 200000: over.append((d, L, c, st)); break
        except Exception as ex:
            hang.append((str(ex)[:60], L, c, st))
            r = Rig(load_ppf(sys.argv[1]), True, nm); e = r.e; cfgp = e.call(nm['gr_cfg'] | 1, T); fn = e.r32(e.r32(r.stream)) | 1
            cnt = [0]; e.uc.hook_add(UC_HOOK_CODE, lambda uc, a, s, u: cnt.__setitem__(0, cnt[0] + 1))
    print(f'{N} Durchlaeufe: {len(hang)} Abbrueche, {len(over)} ueber 200000 Befehle je Block; schlimmster Block {worst[0]} Befehle')
    print('  schlimmster Fall:', worst[1])
    for h in hang[:6]: print('  ABBRUCH', h)
    for o in sorted(over, key=lambda q: -q[0])[:6]: print('  UEBERLAST', o[0], 'L', o[1], o[2], 'Note', o[3][6], 'Size', o[3][11])
    if worst[0] > 90000: print('  ZU TEUER: schlimmster Block ueber 90000 Befehle')
    sys.exit(1 if hang or over or worst[0] > 90000 else 0)
if __name__ == '__main__': main()
