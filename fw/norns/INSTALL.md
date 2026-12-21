# Polyend Play + norns: Mod „play“ – Installation und Bedienung

Stand 16.11.2026. Die Play (Firmware mit **Norns Mode**, Patch 048) wird an der norns zum **Grid** und zum **Regler-Pult für jedes Skript**: Pads = Grid 16×8, die 15 Knobs steuern die Parameter des laufenden Skripts, Namen und Werte stehen auf dem Play-Display. Kein Einrichten pro Skript.

## Was man braucht

- Polyend Play (Rev A) mit Firmware ab Patch 048 (Menü **Norns Mode** vorhanden).
- monome norns (getestet mit maiden 1.1.6).
- Einen Mac/PC, der sich ins WLAN der norns hängen kann (norns-Hotspot oder dasselbe WLAN). **Die norns braucht kein Internet.**

## Installation (einmalig)

1. Mac ins WLAN der norns (Hotspot der norns oder dasselbe Netz).
2. Terminal:
   ```
   cd <Ordner mit norns/> && bash norns/install_play.sh
   ```
   - Passwort ab Werk: `sleep`
   - findet die norns unter `172.24.1.1` (Hotspot) oder `norns.local`; sonst `… install_play.sh we@<IP>` (IP unter SYSTEM > WIFI)
   - Am Ende muss **„OK: Dateien vollstaendig auf der norns.“** stehen (Prüfsummen lokal = norns).
3. norns: **SYSTEM > MODS** → **play** mit E3 auf **+**. Falls **midigrid** aktiv ist: mit E3 auf **−** (nie beide).
4. **SYSTEM > RESTART**. Erscheint „audio engine failed“: noch einmal SYSTEM > RESTART (bekannte Eigenheit direkt nach dem Kopieren, siehe unten).

⚠️ **Nach dem Kopieren nie sofort den Strom ziehen.** Die norns hält neue Dateien kurz im Arbeitsspeicher; ein harter Neustart hinterließ leere Mod-Dateien. Das Skript macht deshalb `sync`, trotzdem: immer SYSTEM > RESTART.

## Benutzen

1. Play per USB an die norns.
2. Auf der Play: Menü → **Norns Mode**.
3. Auf der norns ein Skript laden. Sobald es läuft, zeigt die Play die **Parameterseite** (statt der Gitter-Ansicht) – daran sieht man, dass die norns bereit ist.

| Play | norns |
|---|---|
| Pads 16×8 | Grid (128) in jedem Grid-Skript |
| 15 Knobs (3 Reihen × 5, wie auf dem Display) | Parameter der aktuellen Seite |
| **Shift** + Knob | fein einstellen |
| Knob berühren | Feld wird hervorgehoben |
| Funktionsspalten 17 / 18 / 19 (rechts neben dem Grid) | Seite 1–8 / 9–16 / 17–24 direkt; vorhandene Seiten leuchten schwach, aktuelle hell |
| Tasten links neben dem Display: oben / unten | Seite zurück / weiter |
| **Encoder** drehen | **E3** |
| **Fill** halten + Encoder | **E1** (Display zeigt „E1“) |
| **Patterns** halten + Encoder | **E2** (Display zeigt „E2“) |
| 3 Tasten unter dem Display | **K1 K2 K3** (auch halten) |
| **Menu** | Norns Mode verlassen |

Seiten: Seite 1 ist immer das Skript; Parametergruppen bekommen eigene Seiten; die norns-eigenen Gruppen (LEVELS, REVERB, COMPRESSOR, SOFTCUT, CLOCK, TAPE) kommen ans Ende.

## Wenn etwas nicht geht

Im maiden-REPL (`http://<IP der norns>`):
```lua
for _, n in ipairs({"core", "mod"}) do local fh = io.open(_path.code.."play/lib/"..n..".lua", "rb"); print(n, #fh:read("*a")); fh:close() end
m = require 'core/mods'; print("aktiv:", m.is_enabled("play"), "geladen:", m.is_loaded("play"))
print("huelle:", rawget(grid, "_play_proxy"), "grid:", grid.connect().name)
for i,d in pairs(midi.devices) do print("midi", i, d.name) end
```
- Dateigrößen **0** → neu installieren (siehe ⚠️).
- `grid: none` / keine „Play“ unter midi → Play hängt nicht an der norns oder ist noch nicht hochgefahren.
- Protokoll ohne ssh: `p = io.popen("journalctl -u norns-matron -b --no-pager | grep -iE 'play|lua:|error' | tail -30"); print(p:read("*a")); p:close()`
- Status: SYSTEM > MODS > play (K3) zeigt „Play connected“, Seitenzahl.

**Mod abschalten:** SYSTEM > MODS > play → E3 auf −, Neustart. Notfalls im REPL: `require('core/mods').set_enabled('play', false)`.

## Bekannte Punkte

- „audio engine failed“ beim **ersten** RESTART direkt nach dem Kopieren (2×–3× beobachtet), der nächste RESTART ist sauber. Ob es am Mod liegt: offen (Gegentest ohne Mod).
- Encoder-Taster öffnet im Norns Mode das Play-Menü (Firmware-Bug, offen) → vom Mod nicht benutzt.
- arc-Unterstützung: geplant.

## Für Entwickler

- Mod: `play/lib/mod.lua` (Anbindung an das Mod-System, Grid-Hülle um `grid.connect`), `play/lib/core.lua` (Logik).
- Tests am Mac: `luajit test_play_mod.lua` (Attrappen für params, midi, Mod-System); Ende-zu-Ende mit der emulierten Firmware über `../test_all.sh` (Abschnitt 35).
- Protokoll Play ↔ norns: Vault `Firmware/Norns_Controller.md`.
- Alter Weg über midigrid (nur noch zum Vergleich): `midigrid_weg/`.
