-- play: Polyend Play (custom firmware "Norns Mode") as grid + knobs for norns.
-- core logic, independent of the mod system (tested on the Mac with mocks: norns/test_play_mod.lua).
--
-- grid   : 16x8 pads = grid 128 (note on/off channel 16, LEDs = note on, velocity = level)
-- knobs  : 15 knobs = parameters of the running script, 15 per page (3 rows x 5, like the panel)
--          turn = params:delta, Shift (button 10) + turn = fine
-- touch  : the Play highlights the touched slot itself
-- pages  : the two buttons left of the display = previous / next page (upper / lower),
--          side columns 17/18/19 = pages 1-8 / 9-16 / 17-24 direct (all pages visible at once)
-- keys   : the three buttons below the Play display = norns K1-K3 (press/release passed on at once, holds work)
-- encoder: turn = E3; hold Fill / Patterns (top row of the right button block, left to right) + turn = E1 / E2
--          (16.11.: the encoder push opens the Play menu → not used; Shift stays "fine" for the knobs)
-- display: names, values and bars go to the Play display (SysEx F0 7D 50 01 ...)

local core = {}

-- protocol (firmware nm.c, patch 048)
core.CH = 16                -- MIDI channel of the Play in Norns Mode (1-16)
core.KNOB_CC = 1            -- 1-15, relative 64 +/- n
core.TOUCH_CC = 21          -- 21-35, 127/0
core.ENC_CC = 40            -- relative 64 +/- n
core.BTN_CC = 48            -- 48 + button number, 127/0
core.SIDE_CC = 64           -- 64 + row*4 + (column-16), 127/0; same CCs light the side pads
core.HELLO_CC = 127         -- Play entered Norns Mode -> redraw everything
core.BTN_SHIFT = 10
core.BTN_ENC = 12
core.BTN_K = { [7] = 1, [8] = 2, [9] = 3 }   -- buttons below the display -> K1-K3
core.BTN_E = { [1] = 1, [2] = 2 }            -- Fill, Patterns held + encoder = E1, E2 (encoder alone = E3)
core.BTN_PAGE_UP = 0        -- upper button left of the display (above the encoder): previous page
core.BTN_PAGE_DOWN = 3      -- lower button: next page
core.SLOTS = 15
core.BMAP = { 0, 15, 23, 31, 39, 47, 55, 63, 71, 79, 87, 95, 103, 111, 119, 126 }   -- level 0-15 -> velocity
core.SYX = { 0xF0, 0x7D, 0x50, 0x01 }
core.FINE = 0.1             -- Shift + turn: control/taper get delta * FINE
core.FINE_DIV = 10          -- Shift + turn: number/option move one step per FINE_DIV detents

local function lower(s) return string.lower(s or "") end
local function clamp(v, a, b) if v < a then return a elseif v > b then return b end return v end
local function ascii(s, n)
  s = tostring(s or ""):gsub("[^\32-\126]", "")
  if #s > n then s = s:sub(1, n) end
  return s
end

-- norns' own parameter groups: shown after the script's pages (page 1 = the script)
core.SYSTEM_GROUPS = { levels = true, reverb = true, compressor = true, softcut = true, clock = true, tape = true }
core.NAME_LEN = 8           -- fits a 64 px cell on the Play (ROM font 26)
core.VAL_LEN = 7            -- ROM font 27

-- "-22.0 dB" -> "-22.0dB", "938.14 hz" -> "938.1hz": drop spaces, then decimals, then cut
function core.compact(s, n)
  s = ascii(s, 40):gsub(" ", "")
  local pre, frac, post = s:match("^(.-%d)%.(%d+)(.*)$")
  while #s > n and frac and #frac > 0 do
    frac = frac:sub(1, -2)
    s = pre .. ((#frac > 0) and ("." .. frac) or "") .. post
  end
  if #s > n then s = s:sub(1, n) end
  return s
end

---------------------------------------------------------------------------- state
local st = {
  dev = nil,             -- midi.devices entry of the Play
  shift = false,
  page = 1,
  pages = {},            -- { {title=, slots={param index,...}}, ... }
  nparams = -1,
  shown = {},            -- slot -> {name=, val=, bar=} last sent to the Play
  side = {},             -- side LED state sent (page pads)
  acc = {},              -- fine accumulators per param index
  grid = { buf = {}, sent = {}, key = nil },
  sent_count = 0,
}
core.state = st

local function send(t)
  if st.dev and st.dev.send then st.dev:send(t); st.sent_count = st.sent_count + 1 end
end

local function syx(cmd, ...)
  local t = { core.SYX[1], core.SYX[2], core.SYX[3], core.SYX[4], cmd }
  for _, v in ipairs({ ... }) do
    if type(v) == "string" then
      for i = 1, #v do t[#t + 1] = v:byte(i) end
    else
      t[#t + 1] = clamp(math.floor(v), 0, 127)
    end
  end
  t[#t + 1] = 0xF7
  send(t)
end

---------------------------------------------------------------------------- device
function core.find_device()
  for _, d in pairs(midi.devices or {}) do
    if lower(d.name) == "play" or lower(d.name):match("^play %d+$") then return d end
  end
  return nil
end

-- attach (or re-attach after a reconnect); returns true if a Play is there
function core.attach()
  local d = core.find_device()
  if d ~= st.dev then
    st.dev = d
    st.grid.sent = {}
    st.shown = {}
    st.side = {}
    st.need_full = true                                           -- new device object: redraw the whole page
    if d then send({ 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 }) end   -- identity request (reply is logged only)
  end
  if d and d.event ~= core.event then d.event = core.event end
  return d ~= nil
end

---------------------------------------------------------------------------- params -> pages
local function T(name, fallback) return (params and params[name]) or fallback end

local function usable(p, i)
  if p == nil then return false end
  local t = p.t
  if t == T("tSEPARATOR", 0) or t == T("tGROUP", 7) or t == T("tFILE", 4) or t == T("tTEXT", 8)
     or t == T("tTRIGGER", 6) then return false end
  if params.visible then
    local ok, vis = pcall(params.visible, params, i)
    if ok and vis == false then return false end
  end
  return true
end

-- pages of 15: a group starts its own pages and ends after its n entries (16.11.: script params after the
-- CLOCK group landed on the clock page); norns' own groups go behind the script's pages
function core.build_pages()
  local pages = {}
  local cur, grp, remaining = nil, nil, 0
  local list = (params and params.params) or {}
  local script = ascii((norns and norns.state and norns.state.name) or "norns", 23)
  for i, p in ipairs(list) do
    if p.t == T("tGROUP", 7) then
      grp = { title = ascii(p.name, 23), system = core.SYSTEM_GROUPS[lower(p.name)] or false }
      remaining = p.n or 0
      if remaining <= 0 then grp = nil end
    else
      if usable(p, i) then
        if cur == nil or cur.grp ~= grp or #cur.slots >= core.SLOTS then
          cur = { title = grp and grp.title or script, system = grp and grp.system or false, grp = grp, slots = {} }
          pages[#pages + 1] = cur
        end
        cur.slots[#cur.slots + 1] = i
      end
      if grp then remaining = remaining - 1; if remaining <= 0 then grp = nil end end
    end
  end
  local ordered = {}
  for _, pg in ipairs(pages) do if not pg.system then ordered[#ordered + 1] = pg end end
  for _, pg in ipairs(pages) do if pg.system then ordered[#ordered + 1] = pg end end
  pages = ordered
  st.pages = pages
  st.nparams = #list
  st.page = clamp(st.page, 1, math.max(1, #pages))
  return pages
end

local function bar_of(i)
  local p = params.params[i]
  local ok, v = pcall(function()
    local t = p.t
    if t == T("tCONTROL", 3) or t == T("tTAPER", 5) then return p:get_raw() end
    if t == T("tNUMBER", 1) then return (p:get() - p.min) / math.max(1, p.max - p.min) end
    if t == T("tOPTION", 2) then return (p.selected - 1) / math.max(1, p.count - 1) end
    if t == T("tBINARY", 9) then return p:get() end
    return 0
  end)
  if not ok or type(v) ~= "number" then return 0 end
  return clamp(math.floor(v * 127 + 0.5), 0, 127)
end

local function slot_info(i)
  local p = params.params[i]
  local ok, s = pcall(params.string, params, i)
  return ascii(p.name or p.id, core.NAME_LEN), core.compact(ok and s or "", core.VAL_LEN), bar_of(i)
end

-- send the current page; full = everything, otherwise only changed values
function core.show(full)
  if not st.dev then return end
  if (params and params.params and #params.params ~= st.nparams) then core.build_pages(); full = true end
  if st.need_full then full = true; st.need_full = false end
  local pg = st.pages[st.page]
  if full then
    st.shown = {}
    syx(0x1E)
    syx(0x10, pg and pg.title or ascii((norns and norns.state and norns.state.name) or "norns", 23))
    syx(0x15, (#st.pages > 0) and (st.page .. "/" .. #st.pages) or "no params")
  end
  if not pg then return end
  for k = 1, core.SLOTS do
    local i = pg.slots[k]
    if i then
      local name, val, bar = slot_info(i)
      local old = st.shown[k] or {}
      if full or old.name ~= name then syx(0x11, k - 1, name) end
      if full or old.val ~= val or old.bar ~= bar then syx(0x12, k - 1, bar, val) end
      st.shown[k] = { name = name, val = val, bar = bar }
    end
  end
  core.side_leds()
end

-- 16.11. (Nutzer): Seiten 9-16 in Spalte 18, 17-24 in Spalte 19 statt Shift → alle Seiten sichtbar, Druck = Anzeige
core.SIDE_PAGE_COLS = 3
function core.side_leds()
  for c = 0, core.SIDE_PAGE_COLS - 1 do
    for r = 0, 7 do
      local pg = c * 8 + r + 1
      local z = (pg == st.page) and 15 or ((pg <= #st.pages) and 7 or 0)        -- 7: clearly visible
      local cc = core.SIDE_CC + r * 4 + c
      if st.side[cc] ~= z then
        send({ 0xB0 + core.CH - 1, cc, core.BMAP[z + 1] })
        st.side[cc] = z
      end
    end
  end
end

function core.set_page(n)
  if #st.pages == 0 then core.build_pages() end
  local new = clamp(n, 1, math.max(1, #st.pages))
  if new ~= st.page then st.page = new; core.show(true) end
end

---------------------------------------------------------------------------- knobs
function core.knob(k, d)   -- k 1-15, d = delta
  if #st.pages == 0 or #params.params ~= st.nparams then core.build_pages() end
  local pg = st.pages[st.page]
  local i = pg and pg.slots[k]
  if not i then return end
  local p = params.params[i]
  if st.shift then
    if p.t == T("tCONTROL", 3) or p.t == T("tTAPER", 5) then
      params:delta(i, d * core.FINE)
    else
      st.acc[i] = (st.acc[i] or 0) + d                -- whole detents, no float drift
      local a = st.acc[i]
      local step = (a >= 0) and math.floor(a / core.FINE_DIV) or -math.floor(-a / core.FINE_DIV)
      if step ~= 0 then st.acc[i] = a - step * core.FINE_DIV; params:delta(i, step) end
    end
  else
    params:delta(i, d)
  end
  core.show(false)
end

---------------------------------------------------------------------------- grid
function core.grid_led(x, y, z)
  if x < 1 or x > 16 or y < 1 or y > 8 then return end
  st.grid.buf[(y - 1) * 16 + x] = clamp(math.floor(z), 0, 15)
end

function core.grid_all(z)
  for n = 1, 128 do st.grid.buf[n] = clamp(math.floor(z), 0, 15) end
end

function core.grid_refresh()
  if not st.dev then core.attach() end
  if not st.dev then return end
  for n = 1, 128 do
    local z = st.grid.buf[n] or 0
    if st.grid.sent[n] ~= z then
      local x, y = (n - 1) % 16 + 1, math.floor((n - 1) / 16) + 1
      send({ 0x90 + core.CH - 1, (8 - y) * 16 + (x - 1), core.BMAP[z + 1] })
      st.grid.sent[n] = z
    end
  end
end

-- vport-like object handed to scripts by grid.connect()
function core.new_grid()
  local g = { name = "polyend play", cols = 16, rows = 8, key = nil }
  g.device = { id = 1, name = "polyend play", cols = 16, rows = 8, port = 1, serial = "play" }
  function g:led(x, y, z) core.grid_led(x, y, z) end
  function g:all(z) core.grid_all(z) end
  function g:refresh() core.grid_refresh() end
  function g:rotation() end
  function g:intensity() end
  st.grid.vport = g
  return g
end

---------------------------------------------------------------------------- MIDI from the Play
function core.event(data)
  local s, d1, d2 = data[1] or 0, data[2] or 0, data[3] or 0
  local typ, ch = s - s % 16, s % 16 + 1
  if s == 0xF0 then
    if data[2] == 0x7E and data[5] == 0x02 and data[6] == 0x7D then st.identity = true end
    return
  end
  if ch ~= core.CH then return end
  if typ == 0x90 or typ == 0x80 then
    local z = (typ == 0x90 and d2 > 0) and 1 or 0
    local x, y = d1 % 16 + 1, 8 - math.floor(d1 / 16)
    local g = st.grid.vport
    if g and g.key then g.key(x, y, z) end
  elseif typ == 0xB0 then
    if d1 >= core.KNOB_CC and d1 < core.KNOB_CC + core.SLOTS then
      core.knob(d1 - core.KNOB_CC + 1, d2 - 64)
    elseif d1 == core.ENC_CC then
      local n = st.e_sel or 3
      if _norns and _norns.enc then _norns.enc(n, d2 - 64) end
    elseif d1 >= core.BTN_CC and d1 <= core.BTN_CC + 15 then
      local b, on = d1 - core.BTN_CC, d2 > 0
      if b == core.BTN_SHIFT then st.shift = on
      elseif b == core.BTN_PAGE_UP then if on then core.set_page(st.page - 1) end
      elseif b == core.BTN_PAGE_DOWN then if on then core.set_page(st.page + 1) end
      elseif core.BTN_E[b] then
        if on then st.e_sel = core.BTN_E[b]; syx(0x15, "E" .. st.e_sel)       -- display: which encoder
        elseif st.e_sel == core.BTN_E[b] then
          st.e_sel = nil
          syx(0x15, (#st.pages > 0) and (st.page .. "/" .. #st.pages) or "no params")
        end
      elseif core.BTN_K[b] and _norns and _norns.key then _norns.key(core.BTN_K[b], on and 1 or 0) end
    elseif d1 >= core.SIDE_CC and d1 < core.SIDE_CC + 32 then
      local k = d1 - core.SIDE_CC
      local col, row = k % 4, math.floor(k / 4)
      if col < core.SIDE_PAGE_COLS and d2 > 0 then core.set_page(col * 8 + row + 1) end
    elseif d1 == core.HELLO_CC then
      st.grid.sent = {}; st.side = {}
      core.grid_refresh()
      core.show(true)
    end
  end
end

---------------------------------------------------------------------------- script lifecycle
function core.script_start()
  st.page = 1; st.pages = {}; st.nparams = -1; st.acc = {}; st.shift = false
  core.attach()
  core.build_pages()
  core.show(true)
end

function core.script_stop()
  core.grid_all(0); core.grid_refresh()
  st.grid.vport = nil
  if st.dev then syx(0x1E); syx(0x1F, 0) end
  st.pages = {}; st.nparams = -1; st.shown = {}
end

-- called ~10x per second: re-attach after reconnects, follow value changes made by the script
function core.tick()
  if core.attach() then core.show(false) end
end

return core
