#!/usr/bin/env python3
"""10.12. (Nutzer): Knackser an jedem Granular-Step, nicht bei Drone.
Ursache: Sampler_start (0x18F8C) setzt den Pegel-Index +0x52 auf 0, der Knackschutz (+0x54/+0x56) ersetzt den Ton dann
1,5 ms durch eine Rampe. Die Wolke laeuft aber durch → am Step darf der Ton keine Delle/Treppe haben."""
import sys, math
from klick_mess import render
from emu_slicer import Rig, syms, load_ppf
checks = fails = 0
def check(c, m):
    global checks, fails
    checks += 1; fails += 0 if c else 1; print(('  ok  ' if c else '  FEHLER ') + m)
nm = syms(); img = load_ppf(sys.argv[1]); r = Rig(img, True, nm); e = r.e
L = 88200
r.set_sample(L, gen=[int(12000 * math.sin(i * 0.02)) for i in range(L)])
r.set_mode(r.track, 9)
cfgp = e.call(nm['gr_cfg'] | 1, r.track)
e.uc.mem_write(cfgp + 15, b'\x07')                         # Length Next: Ton klingt durch
e.call(nm['gr_set_playing'] | 1, 1)
r.trigger({9: 0, 6: 60, 10: 0x2000, 11: 6000, 13: 0, 14: 3000}); render(r, 40)
for k, pos in enumerate((0x2000, 0x5000, 0x2000)):
    pre = render(r, 20)
    r.trigger({9: 0, 6: 60, 10: pos, 11: 6000, 13: 0, 14: 3000})
    o = render(r, 3)
    x = list(pre[-1]) + list(o[0]) + list(o[1])
    d2 = [abs(x[i + 1] - 2 * x[i] + x[i - 1]) for i in range(1, len(x) - 1)]   # Kruemmung: Sinus ~ 12000 * 0.0004 ≈ 5
    step_ = max(d2[120:200]); rest = max(d2[:110])
    check(step_ <= 3 * rest + 20, f'Step {k + 1} (Position {pos:#x}): keine Delle am Step (Kruemmung {step_} / sonst {rest})')
print(f'{checks} Pruefungen, {fails} Fehler'); sys.exit(1 if fails else 0)
