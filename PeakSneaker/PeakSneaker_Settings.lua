-- @noindex
-- PeakSneaker Settings
-- Part of the "PeakSneaker" package by duplobaustein.
-- Settings menu for PeakSneaker.
-- Opens a popup menu at the mouse. Changes are saved and applied live;
-- a 2 s preview is shown on the first selected item.

local r = reaper
local EXT = "vazup_PeakSneaker"

local DEFAULTS = {
  color     = 0xFFFF2020,
  clipcolor = 0xFFFFC000,
  opacity   = 1.0,
  thick     = 1,
  hold      = 0.8,
  holdmouse = 1,
  span      = "arrange",
  label     = 0,
  mirror    = 0,
  perchan   = 1,
}

local function get(k)
  local v, def = r.GetExtState(EXT, k), DEFAULTS[k]
  if v == "" then return def end
  if type(def) == "number" then return tonumber(v) or def end
  return v
end

local function set(k, v)
  r.SetExtState(EXT, k, tostring(v), true)
end

local function preview()
  r.SetExtState(EXT, "preview_until", tostring(r.time_precise() + 2.0), false)
end

local PRESETS = {
  { "Red",    0xFFFF2020 },
  { "Orange", 0xFFFF8000 },
  { "Amber",  0xFFFFC000 },
  { "Yellow", 0xFFFFE000 },
  { "Green",  0xFF20FF40 },
  { "Cyan",   0xFF20E0FF },
  { "Blue",   0xFF4060FF },
  { "Magenta",0xFFFF30E0 },
  { "White",  0xFFFFFFFF },
}

local function pickCustomColor(current)
  local ok, native = r.GR_SelectColor(r.GetMainHwnd())
  if ok == 0 or not native then return nil end
  local R, G, B = r.ColorFromNative(native)
  return 0xFF000000 | (R << 16) | (G << 8) | B
end

---------------------------------------------------------------- menu builder
local parts, acts = {}, {}

-- flags: ">" opens submenu (header, not selectable), "<" marks last item of a submenu
local function item(text, fn, checked, closeSub, grayed)
  parts[#parts + 1] = (closeSub and "<" or "") .. (grayed and "#" or "") ..
                      (checked and "!" or "") .. text
  acts[#acts + 1] = fn or false
end
local function submenu(text) parts[#parts + 1] = ">" .. text end
local function sep() parts[#parts + 1] = "" end

local function colorSubmenu(title, key)
  local cur = get(key)
  submenu(title)
  for _, p in ipairs(PRESETS) do
    item(p[1], function() set(key, p[2]) end, (cur & 0xFFFFFF) == (p[2] & 0xFFFFFF))
  end
  sep()
  item("Custom...", function()
    local c = pickCustomColor(cur)
    if c then set(key, c) end
  end, false, true)
end

local function choiceSubmenu(title, key, choices, fmt)
  local cur = get(key)
  submenu(title)
  for i, v in ipairs(choices) do
    local label = type(fmt) == "function" and fmt(v) or string.format(fmt, v)
    item(label, function() set(key, v) end,
         math.abs(cur - v) < 1e-6, i == #choices)
  end
end

local function toggle(text, key)
  local on = get(key) == 1
  item(text, function() set(key, on and 0 or 1) end, on)
end

------------------------------------------------------------------ build menu
item("PeakSneaker", nil, false, false, true)
sep()
colorSubmenu("Line color", "color")
colorSubmenu("Clip color (peak > 0 dBFS)", "clipcolor")
choiceSubmenu("Opacity", "opacity", { 1.0, 0.75, 0.5, 0.3 },
  function(v) return string.format("%d%%", math.floor(v * 100 + 0.5)) end)
choiceSubmenu("Thickness", "thick", { 1, 2, 3, 4 }, "%d px")
sep()
choiceSubmenu("Hold time after change", "hold", { 0.3, 0.5, 0.8, 1.2, 2.0, 4.0 }, "%.1f s")
toggle("Keep visible while mouse button is held", "holdmouse")
sep()
local span = get("span")
submenu("Line span")
item("Whole track width", function() set("span", "arrange") end, span == "arrange")
item("Item only", function() set("span", "item") end, span == "item", true)
toggle("Show dBFS label", "label")
toggle("Mirror line (negative side)", "mirror")
toggle("One line per channel lane", "perchan")
sep()
item("Reset to defaults", function()
  for k in pairs(DEFAULTS) do r.DeleteExtState(EXT, k, true) end
end)

------------------------------------------------------------------- show menu
local title = "PeakSneaker_menu"
local mx, my = r.GetMousePosition()
gfx.init(title, 0, 0, 0, mx, my)
if r.JS_Window_Find then
  local hwnd = r.JS_Window_Find(title, true)
  if hwnd then r.JS_Window_SetOpacity(hwnd, "ALPHA", 0) end
end
gfx.x, gfx.y = gfx.mouse_x, gfx.mouse_y
local sel = gfx.showmenu(table.concat(parts, "|"))
gfx.quit()

if sel > 0 and acts[sel] then
  acts[sel]()
  preview()
end
