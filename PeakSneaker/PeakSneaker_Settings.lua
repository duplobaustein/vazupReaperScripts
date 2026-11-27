-- @noindex
-- PeakSneaker Settings
-- Part of the "PeakSneaker" package by duplobaustein.
-- Settings window for PeakSneaker (ReaImGui). Stays open; every change is
-- saved and applied live by the running PeakSneaker script.

local r = reaper
local EXT = "vazup_PeakSneaker"

if not r.ImGui_GetBuiltinPath then
  r.MB("PeakSneaker Settings needs ReaImGui (install via ReaPack).", "PeakSneaker", 0)
  return
end
package.path = r.ImGui_GetBuiltinPath() .. '/?.lua'
local ImGui = require 'imgui' '0.9'

local DEFAULTS = {
  color       = 0xFFFF2020,
  clipcolor   = 0xFFFFC000,
  opacity     = 1.0,
  thick       = 1,
  hold        = 0.8,
  holdmouse   = 1,
  span        = "arrange",
  label       = 0,
  mirror      = 0,
  perchan     = 1,
  autoanalyze = 0,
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

-- local working copy
local S = {}
local function reload() for k in pairs(DEFAULTS) do S[k] = get(k) end end
reload()

local previewOn = true -- show the line on the selected item while this window is open

local ctx = ImGui.CreateContext('PeakSneaker Settings')

---------------------------------------------------------------- widgets
local function colorRow(label, key)
  local rv, rgb = ImGui.ColorEdit3(ctx, label, S[key] & 0xFFFFFF,
    ImGui.ColorEditFlags_NoInputs)
  if rv then
    S[key] = 0xFF000000 | rgb
    set(key, S[key])
  end
end

local function checkbox(label, key)
  local rv, v = ImGui.Checkbox(ctx, label, S[key] == 1)
  if rv then
    S[key] = v and 1 or 0
    set(key, S[key])
  end
end

---------------------------------------------------------------- main loop
local function frame()
  ImGui.SeparatorText(ctx, 'Look')
  colorRow('Line color', 'color')
  ImGui.SameLine(ctx, 0, 24)
  colorRow('Clip color (> 0 dBFS)', 'clipcolor')

  ImGui.SetNextItemWidth(ctx, 200)
  local rv, op = ImGui.SliderInt(ctx, 'Opacity', math.floor(S.opacity * 100 + 0.5), 10, 100, '%d %%')
  if rv then S.opacity = op / 100; set('opacity', S.opacity) end

  ImGui.SetNextItemWidth(ctx, 200)
  local rv2, th = ImGui.SliderInt(ctx, 'Thickness', math.floor(S.thick), 1, 8, '%d px')
  if rv2 then S.thick = th; set('thick', th) end

  ImGui.Text(ctx, 'Line span:')
  ImGui.SameLine(ctx)
  if ImGui.RadioButton(ctx, 'Whole track width', S.span == 'arrange') then
    S.span = 'arrange'; set('span', 'arrange')
  end
  ImGui.SameLine(ctx)
  if ImGui.RadioButton(ctx, 'Item only', S.span == 'item') then
    S.span = 'item'; set('span', 'item')
  end

  checkbox('Show dBFS label', 'label')
  checkbox('Mirror line (negative side)', 'mirror')
  checkbox('One line per channel lane', 'perchan')

  ImGui.SeparatorText(ctx, 'Behaviour')
  ImGui.SetNextItemWidth(ctx, 200)
  local rv3, hold = ImGui.SliderDouble(ctx, 'Hold time after change', S.hold, 0.1, 5.0, '%.1f s')
  if rv3 then S.hold = hold; set('hold', hold) end
  checkbox('Keep visible while mouse button is held', 'holdmouse')

  ImGui.SeparatorText(ctx, 'Analysis')
  checkbox('Auto-analyze all items (background)', 'autoanalyze')
  if S.autoanalyze == 1 then
    local status = r.GetExtState(EXT, 'status')
    ImGui.TextDisabled(ctx, status ~= '' and status or 'PeakSneaker is not running')
  end

  ImGui.Separator(ctx)
  local rvp, pv = ImGui.Checkbox(ctx, 'Preview on selected item while this window is open', previewOn)
  if rvp then previewOn = pv end

  if ImGui.Button(ctx, 'Reset to defaults') then
    for k in pairs(DEFAULTS) do r.DeleteExtState(EXT, k, true) end
    reload()
  end
end

local function loop()
  if previewOn then
    r.SetExtState(EXT, 'preview_until', tostring(r.time_precise() + 0.3), false)
  end

  ImGui.SetNextWindowSize(ctx, 420, 0, ImGui.Cond_FirstUseEver)
  local visible, open = ImGui.Begin(ctx, 'PeakSneaker Settings', true,
    ImGui.WindowFlags_AlwaysAutoResize)
  if visible then
    frame()
    ImGui.End(ctx)
  end

  if open then r.defer(loop) end
end

local _, _, sec, cmd = r.get_action_context()
r.SetToggleCommandState(sec, cmd, 1)
r.RefreshToolbar2(sec, cmd)
r.atexit(function()
  r.SetExtState(EXT, 'preview_until', '0', false)
  r.SetToggleCommandState(sec, cmd, 0)
  r.RefreshToolbar2(sec, cmd)
end)

r.defer(loop)
