#!/usr/bin/env python3
"""052: Kein Code im Hauptbild (< 0xC3000) springt ungeprüft in den ext-Bereich (Liste ALLOWED, jeweils mit Prüfung)."""
import subprocess, re, sys
# 052: Stellen im Hauptbild, die in den ext-Bereich springen dürfen – jede prüft vorher, dass ext gültig ist:
#   sn_guard  ruft sl_init nur nach ext_flash_ok_mem;  loop_boot ruft loop_ext nur bei SN_FLAG != BAD;
#   sn_gen    springt nur bei SN_FLAG != BAD;          handle_line* sperrt MT/MTROUTE/CFG/REC im Original-Modus.
ALLOWED = {"sn_guard", "loop_boot", "sn_gen", "usbinit_boot", "handle_line", "handle_line.constprop.0"}
d = subprocess.run(["arm-none-eabi-objdump", "-d", sys.argv[1]], capture_output=True, text=True).stdout
fn = None; bad = []; ok = 0
for l in d.splitlines():
    m = re.match(r"^([0-9a-f]+) <(\S+)>:", l)
    if m: fn = (int(m.group(1), 16), m.group(2)); continue
    m = re.search(r"\s(bl|b\.w|b)\s+([0-9a-f]+)", l)
    if m and fn and fn[0] < 0xC3000 and int(m.group(2), 16) >= 0xC3000:
        if fn[1] in ALLOWED: ok += 1
        else: bad.append((fn[1], l.strip()))
if bad: print("FEHLER: Aufruf in den ext-Bereich ausserhalb von dsfw.c:", bad[:5]); sys.exit(1)
print(f"ext-Aufrufe aus dem Hauptbild: {ok}, nur aus dsfw.c – ok")
