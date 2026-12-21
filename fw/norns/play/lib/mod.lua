-- play: Polyend Play (Norns Mode) as grid + knobs for every script.
-- SYSTEM > MODS > play: enable with E3 (+), then restart the norns (after copying new files: power off/on).
-- Do not enable midigrid at the same time (both take over the grid).
local mod = require 'core/mods'
local core = require((mod.this_name or 'play') .. '/lib/core')   -- folder name = mod name (repo may be renamed)

local real_grid = nil

local function log(s) print("play: " .. s) end

-- 16.11. Geraet: system_post_startup lief nach "audio engine failed" nicht → Hülle um grid deshalb auch beim Laden
-- und bei jedem Skriptstart setzen (nur einmal: erkennt die eigene Hülle).
local function install_grid()
  if type(grid) ~= "table" or rawget(grid, "_play_proxy") then return end
  real_grid = grid
  local proxy = setmetatable({ _play_proxy = true }, { __index = real_grid })
  proxy.connect = function(n)
    if core.find_device() then
      core.attach()
      log("grid.connect -> Polyend Play")
      return core.state.grid.vport or core.new_grid()
    end
    return real_grid.connect(n)
  end
  grid = proxy
  log("grid ready")
end

install_grid()

mod.hook.register("system_post_startup", "play: grid", function()
  install_grid()
  log("ready")
end)

mod.hook.register("system_pre_shutdown", "play: shutdown", function()
  if real_grid then grid = real_grid end
end)

mod.hook.register("script_pre_init", "play: script start", function()
  install_grid()
  -- 16.11.: nichts senden, solange das Skript laedt (Engine laden nicht aufhalten); erst nach 0,5 s die Seite
  clock.run(function()
    clock.sleep(0.5)
    local ok, err = pcall(core.script_start)
    if not ok then log("start: " .. tostring(err)) end
    while true do
      clock.sleep(0.1)
      local ok, err = pcall(core.tick)
      if not ok then log("tick: " .. tostring(err)) end
    end
  end)
end)

mod.hook.register("script_post_cleanup", "play: script stop", function()
  core.script_stop()
end)

-- SYSTEM > MODS > play (K3): status page
local m = {}
m.key = function(n, z) if n == 2 and z == 1 then mod.menu.exit() end end
m.enc = function(n, d) end
m.redraw = function()
  local s = core.state
  screen.clear()
  screen.level(15); screen.move(0, 10); screen.text("play")
  screen.level(s.dev and 15 or 4); screen.move(0, 26)
  screen.text(s.dev and ("Play connected" .. (s.identity and " (fw ok)" or "")) or "no Play found")
  screen.level(6); screen.move(0, 40)
  screen.text("pages " .. #s.pages .. "  page " .. s.page)
  screen.move(0, 62); screen.text("K2 back")
  screen.update()
end
m.init = function() core.attach() end
m.deinit = function() end
mod.menu.register(mod.this_name, m)

return core
