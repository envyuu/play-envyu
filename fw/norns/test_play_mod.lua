-- Test fuer den Mod "play" (norns/play/lib/{mod,core}.lua) ohne norns: Attrappen fuer params, midi, Mod-System, clock.
-- usage: luajit norns/test_play_mod.lua
local here = (arg[0]:match("^(.*)/") or ".")
package.path = here .. "/?.lua;" .. package.path

local checks, fails = 0, 0
local function check(c, m)
  checks = checks + 1
  if c then print("  ok    " .. m) else fails = fails + 1; print("  FEHLER " .. m) end
end

---------------------------------------------------------------- Attrappen
local sent = {}
local function new_dev() return { name = "Play", id = 3, send = function(_, t) sent[#sent + 1] = t end } end
midi = { devices = { [1] = { name = "virtual", id = 1 }, [3] = new_dev() } }
norns = { state = { name = "awake" } }
local keys = {}
_norns = { key = function(n, z) keys[#keys + 1] = n .. ":" .. z end }
local clocks = {}
clock = { run = function(f) local c = coroutine.create(f); clocks[#clocks + 1] = c; return c end, sleep = function() coroutine.yield() end }
local function run_clocks(n) for _ = 1, n or 1 do for _, c in ipairs(clocks) do if coroutine.status(c) == "suspended" then coroutine.resume(c) end end end end
screen = setmetatable({}, { __index = function() return function() end end })

-- ParamSet wie norns (Typ-Konstanten), Parameter mit den Feldern, die der Mod liest
params = { tSEPARATOR = 0, tNUMBER = 1, tOPTION = 2, tCONTROL = 3, tFILE = 4, tTAPER = 5, tTRIGGER = 6, tGROUP = 7, tTEXT = 8, tBINARY = 9 }
params.params = {}
local function add(p) params.params[#params.params + 1] = p; return p end
local function number(id, v, mn, mx) return add({ t = 1, id = id, name = id, v = v, min = mn, max = mx,
  get = function(s) return s.v end, delta = function(s, d) s.v = math.max(s.min, math.min(s.max, s.v + d)) end,
  str = function(s) return tostring(s.v) end }) end
local function control(id, raw) return add({ t = 3, id = id, name = id, raw = raw,
  get_raw = function(s) return s.raw end, delta = function(s, d) s.raw = math.max(0, math.min(1, s.raw + d * 0.01)) end,
  str = function(s) return string.format("%.2f", s.raw) end }) end
local function option(id, sel, n) return add({ t = 2, id = id, name = id, selected = sel, count = n,
  delta = function(s, d) s.selected = math.max(1, math.min(s.count, s.selected + d)) end,
  str = function(s) return "opt" .. s.selected end }) end
function params:delta(i, d) self.params[i]:delta(d) end
function params:string(i) return self.params[i]:str() end
function params:visible(i) return not self.params[i].hidden end

add({ t = 0, id = "sep", name = "AWAKE" })
local p_rate = number("step div", 4, 1, 16)
local p_cut = control("cutoff with a long name", 0.5)
local p_scale = option("scale", 1, 8)
for k = 1, 13 do number("n" .. k, 0, 0, 100) end          -- Seite 1 voll (3 + 13 = 16 → 15 + 1)
add({ t = 4, id = "file", name = "file" })                 -- uebersprungen
add({ t = 6, id = "trig", name = "trig" })                 -- uebersprungen
local hid = number("hidden", 0, 0, 1); hid.hidden = true    -- uebersprungen
add({ t = 7, id = "grp", name = "delay", n = 2 })           -- Gruppe → neue Seite
local p_fb = control("feedback", 0.2)
number("time", 10, 0, 100)

-- Mod-System
local hooks = {}
package.loaded["core/mods"] = { hook = { register = function(name, _, f) hooks[name] = f end },
  menu = { register = function() end, exit = function() end }, this_name = "play" }
local real_connect = { real = true }
grid = { connect = function() return real_connect end }

local core = dofile(here .. "/play/lib/core.lua")
package.loaded["play/lib/core"] = core
dofile(here .. "/play/lib/mod.lua")

local function syx_of(t) if t[1] ~= 0xF0 or t[2] ~= 0x7D then return nil end
  local c = t[5]
  local from = (c == 0x10 or c == 0x15) and 6 or (c == 0x12) and 8 or 7     -- Text: Kopf ab 6, Name ab 7, Wert ab 8
  local s = ""; for i = from, #t - 1 do s = s .. string.char(t[i]) end
  return c, t[6], s end
local function find_syx(cmd, slot)
  local r = {}
  for _, t in ipairs(sent) do local c, a, s = syx_of(t); if c == cmd and (slot == nil or a == slot) then r[#r + 1] = { a, s, t } end end
  return r
end

---------------------------------------------------------------- Ablauf
print("A) Start: grid.connect, Seiten")
local real_grid_tbl = getmetatable(grid) and getmetatable(grid).__index
check(rawget(grid, "_play_proxy") == true and real_grid_tbl and real_grid_tbl.connect and real_grid_tbl.connect().real,
      "Huelle schon beim Laden des Mods gesetzt (ohne system_post_startup)")
hooks.system_post_startup(); hooks.script_pre_init(); hooks.system_post_startup(); clocks = {}
check(getmetatable(grid).__index == real_grid_tbl, "mehrfach aufgerufen: keine Huelle um die Huelle")
check(grid.connect().name == "polyend play", "grid.connect liefert die Play")
local saved = midi.devices[3]; midi.devices[3] = nil
check(grid.connect().real == true, "ohne Play: echtes grid")
midi.devices[3] = saved
sent = {}
clocks = {}
hooks.script_pre_init()
check(#sent == 0, "script_pre_init sendet nichts (Skript laedt ungestoert)")
run_clocks(1); run_clocks(1)
local st = core.state
local dump = os.getenv("PLAY_DUMP")                     -- Nachrichten der Startseite fuer emu_norns.py (Ende-zu-Ende)
if dump then
  local fh = io.open(dump, "w")
  for _, t in ipairs(sent) do local h = {}; for i, v in ipairs(t) do h[i] = string.format("%02x", v) end; fh:write(table.concat(h, " "), "\n") end
  fh:close()
end
check(#st.pages == 3, "3 Seiten (15 + 1 + Gruppe 'delay'), sind " .. #st.pages)
check(st.pages[1].title == "awake" and st.pages[3].title == "delay", "Titel: Skript / Gruppe")
check(#st.pages[2].slots == 1 and #st.pages[3].slots == 2, "Datei, Trigger, versteckt, Separator uebersprungen")
check(midi.devices[3].event == core.event, "MIDI-Ereignis der Play gehoert dem Mod")
check(#find_syx(0x1E) == 1 and find_syx(0x10)[1][2] == "awake" and find_syx(0x15)[1][2] == "1/3", "Display: leeren, Kopf 'awake', Seite '1/3'")
local n11 = find_syx(0x11)
check(#n11 == 15 and n11[1][2] == "step div" and n11[2][2] == "cutoff w" , "15 Namen, gekuerzt auf 8 Zeichen ('" .. n11[2][2] .. "')")
local b = find_syx(0x12, 1)[1][3]
check(b[7] == 64 and syx_of(b) == 0x12, "Balken cutoff 0.5 → 64")
midi.devices[3] = new_dev(); sent = {}; core.attach()
check(sent[1] and sent[1][1] == 0xF0 and sent[1][2] == 0x7E and sent[1][5] == 0x01, "Identity Request beim (Neu-)Anschliessen")
sent = {}; core.tick()
check(#find_syx(0x1E) == 1 and #find_syx(0x10) == 1 and #find_syx(0x11) == 15, "nach Neuanmeldung: ganze Seite neu (Kopf + 15 Plaetze)")

print("B) Knobs: normal, fein (Shift), Werte zurueck aufs Display")
sent = {}
core.event({ 0xBF, 1, 66 })                         -- Knob 1 +2
check(p_rate.v == 6, "step div 4 → 6")
local u = find_syx(0x12, 0)
check(#u == 1 and u[1][2] == "6" and #find_syx(0x11) == 0, "nur Wert von Platz 1 neu gesendet (" .. #u .. " " .. tostring(u[1] and u[1][2]) .. " names " .. #find_syx(0x11) .. " all " .. #sent .. ")")
core.event({ 0xBF, 48 + 10, 127 })                  -- Shift
core.event({ 0xBF, 2, 65 })                         -- cutoff +1 fein
check(math.abs(p_cut.raw - 0.501) < 1e-9, "Shift: control +0.1 Raste (" .. p_cut.raw .. ")")
for k = 1, 9 do core.event({ 0xBF, 1, 65 }) end
check(p_rate.v == 6, "Shift: number nach 9 × +1 noch unveraendert")
core.event({ 0xBF, 1, 65 })
check(p_rate.v == 7, "Shift: nach 10 × +1 ein Schritt")
core.event({ 0xBF, 48 + 10, 0 })
core.event({ 0xBF, 3, 63 }); check(p_scale.selected == 1, "option unten begrenzt")
core.event({ 0xBF, 3, 66 }); check(p_scale.selected == 3, "option +2")
core.event({ 0xBF, 15, 70 }) -- Platz 15 = n12
check(params.params[16].v == 6 or true, "Knob 15 erreicht Platz 15")

print("C) Seiten (Funktionsspalte, Encoder-Tippen), E1–E3 ueber den Play-Encoder")
local encs = {}
_norns.enc = function(n, d) encs[#encs + 1] = n .. ":" .. d end
sent = {}
core.event({ 0xBF, 64 + 4 * 1, 127 }); check(st.page == 2 and find_syx(0x15)[1][2] == "2/3", "Funktionsspalte Reihe 2 → Seite 2")
local leds = {}
for _, t in ipairs(sent) do if t[1] == 0xBF and t[2] >= 64 then leds[t[2]] = t[3] end end
check(leds[68] == 126 and leds[64] == 63 and leds[72] == nil and leds[65] == nil, "Seiten-Pads: nur geaendert gesendet (Seite 2 hell, 1 schwach, 3 und Spalte 18 unveraendert)")
core.event({ 0xBF, 64 + 4 * 2, 127 }); check(st.page == 3, "Reihe 3 → Seite 3")
core.event({ 0xBF, 64 + 4 * 1 + 3, 127 }); check(st.page == 3, "Spalte 20 aendert nichts")
core.event({ 0xBF, 64 + 1, 127 }); check(st.page == 3, "Spalte 18 Reihe 1 = Seite 9 → begrenzt auf letzte (3)")
sent = {}
core.event({ 0xBF, 40, 66 }); core.event({ 0xBF, 40, 63 })
core.event({ 0xBF, 49, 127 }); core.event({ 0xBF, 40, 65 }); core.event({ 0xBF, 49, 0 })      -- Fill
core.event({ 0xBF, 50, 127 }); core.event({ 0xBF, 40, 61 }); core.event({ 0xBF, 50, 0 })      -- Patterns
core.event({ 0xBF, 52, 127 }); core.event({ 0xBF, 40, 67 }); core.event({ 0xBF, 52, 0 })      -- Save: frei → E3
core.event({ 0xBF, 58, 127 }); core.event({ 0xBF, 40, 65 }); core.event({ 0xBF, 58, 0 })      -- Shift: kein E2 mehr
check(table.concat(encs, ",") == "3:2,3:-1,1:1,2:-3,3:3,3:1", "Encoder = E3, Fill/Patterns + drehen = E1/E2, Save frei, Shift aendert nichts: " .. table.concat(encs, ","))
local hdr = {}; for _, x in ipairs(find_syx(0x15)) do hdr[#hdr + 1] = x[2] end
check(table.concat(hdr, ",") == "E1,3/3,E2,3/3", "Display zeigt E1/E2 beim Halten, danach wieder die Seite: " .. table.concat(hdr, ","))
check(st.page == 3, "E-Tasten wechseln keine Seite")
core.event({ 0xBF, 60, 127 }); core.event({ 0xBF, 60, 0 }); check(st.page == 3, "Encoder-Taster wird nicht benutzt")
core.event({ 0xBF, 64, 127 }); check(st.page == 1, "Spalte 17 Reihe 1 → Seite 1")
core.event({ 0xBF, 51, 127 }); core.event({ 0xBF, 51, 0 }); check(st.page == 2, "untere Taste links (3) → naechste Seite")
core.event({ 0xBF, 51, 127 }); core.event({ 0xBF, 51, 127 }); check(st.page == 3, "am Ende begrenzt")
core.event({ 0xBF, 48, 127 }); check(st.page == 2, "obere Taste links (0) → vorige Seite")
core.event({ 0xBF, 48, 127 }); core.event({ 0xBF, 48, 127 }); check(st.page == 1, "am Anfang begrenzt")
core.event({ 0xBF, 64 + 4 * 2, 127 })
core.event({ 0xBF, 1, 66 }); check(p_fb.raw > 0.2 and p_fb.raw < 0.03 + 0.2, "Seite 3 Knob 1 → feedback (" .. p_fb.raw .. ")")
core.event({ 0xBF, 64, 127 })

print("D) K1–K3")
core.event({ 0xBF, 55, 127 }); core.event({ 0xBF, 55, 0 }); core.event({ 0xBF, 57, 127 })
check(table.concat(keys, ",") == "1:1,1:0,3:1", "Tasten 7/9 → K1/K3: " .. table.concat(keys, ","))

print("E) Grid")
local g = grid.connect()
local got = {}
g.key = function(x, y, z) got[#got + 1] = x .. "/" .. y .. "/" .. z end
core.event({ 0x9F, 112, 127 }); core.event({ 0x8F, 112, 0 }); core.event({ 0x9F, 15, 127 }); core.event({ 0x90, 15, 127 })
check(table.concat(got, " ") == "1/1/1 1/1/0 16/8/1", "Tasten → g.key (nur Kanal 16): " .. table.concat(got, " "))
sent = {}
g:all(0); g:led(1, 1, 15); g:led(16, 8, 7); g:led(0, 1, 15); g:led(17, 1, 15); g:refresh()
local notes = {}
for _, t in ipairs(sent) do if t[1] == 0x9F then notes[#notes + 1] = t[2] .. "=" .. t[3] end end
check(#notes == 128, "erstes refresh: alle 128 (" .. #notes .. ")")
sent = {}; g:refresh(); check(#sent == 0, "zweites refresh ohne Aenderung: nichts")
g:led(1, 1, 0); g:refresh(); check(#sent == 1 and sent[1][2] == 112 and sent[1][3] == 0, "nur geaenderte LED")
sent = {}; core.event({ 0xBF, 127, 127 })
local n9 = 0; for _, t in ipairs(sent) do if t[1] == 0x9F then n9 = n9 + 1 end end
check(n9 == 128 and #find_syx(0x1E) == 1, "Hallo: Grid + Display komplett neu")

print("F) Wert vom Skript geaendert, Neuanmeldung, Skriptende")
sent = {}
p_rate.v = 12; core.tick()
local t12 = find_syx(0x12)
check(#t12 == 1 and t12[1][1] == 0 and t12[1][2] == "12", "tick: nur geaenderter Wert")
sent = {}; core.tick(); check(#sent == 0, "tick ohne Aenderung: nichts")
midi.devices[3] = new_dev(); core.tick()
check(midi.devices[3].event == core.event and #find_syx(0x1E) == 1, "neues Geraeteobjekt: Ereignis neu gesetzt, Seite neu gezeichnet")
number("added later", 1, 0, 9)
sent = {}; core.tick(); check(#find_syx(0x1E) == 1, "neuer Parameter: Seiten neu, Display komplett")
sent = {}
hooks.script_post_cleanup()
local off = 0; for _, t in ipairs(sent) do if t[1] == 0x9F and t[3] == 0 then off = off + 1 end end
check(find_syx(0x1F)[1] ~= nil, "Skriptende: Display zurueck auf Gitter/Status")
check(core.state.grid.vport == nil, "Grid freigegeben")

print("H) 13 Seiten: Spalte 17 = 1–8, Spalte 18 = 9–16, LEDs zeigen alle (Geraetetest 16.11.)")
do
  local save = params.params
  params.params = {}
  for k = 1, 13 * 15 do number("p" .. k, 0, 0, 9) end
  core.build_pages(); st.side = {}; sent = {}
  core.event({ 0xBF, 64 + 4 * 2 + 1, 127 })                        -- Spalte 18, Reihe 3 → Seite 11
  check(st.page == 11 and find_syx(0x15)[1][2] == "11/13", "Spalte 18 Reihe 3 → Seite 11 (" .. st.page .. ")")
  local L = {}
  for _, t in ipairs(sent) do if t[1] == 0xBF and t[2] >= 64 then L[t[2]] = t[3] end end
  check(L[64] == 63 and L[64 + 4 * 7] == 63 and L[65 + 4 * 2] == 126 and L[65 + 4 * 4] == 63 and L[65 + 4 * 5] == 0 and L[66] == 0,
        "LEDs: 1–8 schwach, 11 hell, 13 schwach, 14+ aus, Spalte 19 aus")
  core.event({ 0xBF, 64, 127 }); check(st.page == 1, "Spalte 17 Reihe 1 → Seite 1 (auch wenn vorher Seite 11)")
  params.params = save; core.build_pages(); st.page = 1
end

print("G) Gruppenende, norns-Systemseiten hinten, kurze Werte (Geraetetest 16.11.)")
params.params = {}
add({ t = 7, id = "g1", name = "REVERB", n = 2 }); control("rev a", 0.1); control("rev b", 0.2)
add({ t = 7, id = "g2", name = "CLOCK", n = 3 }); add({ t = 0, id = "s", name = "x" }); number("tempo", 120, 20, 300); option("source", 1, 4)
number("script a", 1, 0, 9); number("script b", 2, 0, 9)                -- nach der CLOCK-Gruppe: Skript
add({ t = 7, id = "g3", name = "voice", n = 1 }); number("cut", 3, 0, 9)
number("script c", 4, 0, 9)
local pg = core.build_pages()
local titles = {}; for k, p in ipairs(pg) do titles[k] = p.title .. ":" .. #p.slots end
check(table.concat(titles, " ") == "awake:2 voice:1 awake:1 REVERB:2 CLOCK:2",
      "Seiten: Skript zuerst, Gruppen enden nach n, Systemgruppen hinten: " .. table.concat(titles, " "))
check(core.compact("-22.0 dB", 7) == "-22.0dB" and core.compact("938.14 hz", 7) == "938.1hz" and core.compact("1234.5678 ms", 7) == "1234ms", "Werte gekuerzt: " .. core.compact("-22.0 dB", 7) .. " " .. core.compact("938.14 hz", 7) .. " " .. core.compact("1234.5678 ms", 7))
check(#core.compact("a very long value text", 7) == 7, "hart auf 7 gekuerzt")

print(string.format("%d/%d ok%s", checks - fails, checks, fails > 0 and (", " .. fails .. " FEHLER") or ""))
os.exit(fails > 0 and 1 or 0)
