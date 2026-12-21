#!/bin/bash
# Mod "play" (Polyend Play: Grid + Knobs in jedem Skript) auf die norns kopieren – OHNE Internet.
# Mac im norns-Hotspot (oder im selben WLAN), dann:  bash install_play.sh   (oder: bash install_play.sh we@<IP>)
# Passwort ab Werk: sleep.  Danach auf der norns: SYSTEM > MODS → play mit E3 auf +, midigrid auf − (nicht beide!),
# dann SYSTEM > RESTART.  Play: Menü → Norns Mode, dann ein beliebiges Skript laden.
set -e
cd "$(dirname "$0")"
HOST="$1"
if [ -z "$HOST" ]; then
  for h in 172.24.1.1 norns.local; do
    if ping -c 1 -t 2 "$h" >/dev/null 2>&1; then HOST="we@$h"; break; fi
  done
fi
[ -n "$HOST" ] || { echo "norns nicht gefunden. IP unter SYSTEM > WIFI ablesen und: bash install_play.sh we@<IP>"; exit 1; }
echo "Kopiere Mod play nach $HOST:~/dust/code/play (Passwort ab Werk: sleep) …"
# 16.11.: ohne Mac-Attribute packen; danach auf der norns `sync` (die Dateien standen sonst nur im Arbeitsspeicher –
# Strom aus kurz danach hinterliess 0-Byte-Dateien, ext4) und erst dann die Pruefsummen gegen die lokalen vergleichen.
WANT=$(cd play && md5 -q lib/core.lua lib/mod.lua | tr '\n' ' ')
GOT=$(COPYFILE_DISABLE=1 tar --no-xattrs --no-mac-metadata -czf - play | ssh -o StrictHostKeyChecking=accept-new "$HOST" \
  'mkdir -p ~/dust/code && rm -rf ~/dust/code/play && tar xzf - -C ~/dust/code 2>/dev/null; sync; sync; echo 3 | sudo -n tee /proc/sys/vm/drop_caches >/dev/null 2>&1; cd ~/dust/code/play && md5sum lib/core.lua lib/mod.lua | cut -d" " -f1 | tr "\n" " "')
echo "lokal : $WANT"
echo "norns : $GOT"
if [ "$WANT" = "$GOT" ]; then echo "OK: Dateien vollstaendig auf der norns."; else echo "FEHLER: Dateien auf der norns weichen ab."; exit 1; fi
echo
echo "Fertig. norns: SYSTEM > MODS → play aktivieren (+), midigrid deaktivieren (−),"
echo "danach SYSTEM > RESTART. Die Dateien sind per sync auf der Karte; trotzdem nach dem Kopieren nicht sofort den Strom ziehen."
