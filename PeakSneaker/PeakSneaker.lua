-- @description PeakSneaker - Clip gain peak line
-- @author vazupReaperScripts
-- @version 1.1
-- @changelog
--   + Option: auto-analyze all items in the background (line is instant on first touch)
--   + Settings is now a window (ReaImGui) that stays open: color pickers,
--     sliders, live preview on the selected item, analysis progress
-- @provides
--   [main] PeakSneaker.lua
--   [main] PeakSneaker_Settings.lua
-- @about
--   # PeakSneaker
--
--   While you adjust an item's clip gain (item or take volume), a horizontal
--   line shows where the item's peak lands in the waveform, across the whole
--   track. The line disappears shortly after you stop adjusting.
--
--   - PeakSneaker: run once to start, run again (or use a toolbar toggle) to stop
--   - PeakSneaker_Settings: settings window for line color, clip color (> 0 dBFS),
--     opacity, thickness, hold time, keep while mouse held, line span
--     (track / item), dBFS label, mirror line, per-channel lines,
--     auto-analyze all items in the background.
--     Changes apply live, with a preview on the selected item.
--
--   Requires js_ReaScriptAPI and the SWS Extension; the settings window
--   requires ReaImGui.

local r = reaper
local EXT = "vazup_PeakSneaker"

if not r.JS_Composite then
  r.MB("This script needs js_ReaScriptAPI (install via ReaPack).", "PeakSneaker", 0)
  return
end
if not r.NF_GetMediaItemMaxPeak then
  r.MB("This script needs the SWS/S&M extension.", "PeakSneaker", 0)
  return
end

---------------------------------------------------------------- settings
local DEFAULTS = {
  color     = 0xFFFF2020, -- ARGB line color
  clipcolor = 0xFFFFC000, -- ARGB color when peak > 0 dBFS
  opacity   = 1.0,        -- 0..1
  thick     = 1,          -- px
  hold      = 0.8,        -- s visible after last change
  holdmouse = 1,          -- keep visible while mouse button is held during a drag
  span      = "arrange",  -- "arrange" = whole track width, "item" = item only
  label     = 0,          -- show dBFS label
  mirror    = 0,          -- also draw negative-side line
  perchan   = 1,          -- one line per displayed channel lane
  autoanalyze = 0,        -- analyze all items in the background
}
local S = {}

local function loadSettings()
  for k, def in pairs(DEFAULTS) do
    local v = r.GetExtState(EXT, k)
    if v == "" then
      S[k] = def
    elseif type(def) == "number" then
      S[k] = tonumber(v) or def
    else
      S[k] = v
    end
  end
end
loadSettings()

------------------------------------------------------------------------
local arrange = r.JS_Window_FindChildByID(r.GetMainHwnd(), 1000)
local bm      = r.JS_LICE_CreateBitmap(true, 1, 1)
local bmW, bmH = 1, 1
local linked  = false
local lastDrawKey = ""

local gdiFont  = r.JS_GDI_CreateFont(14, 600, 0, false, false, false, "Arial")
local liceFont = r.JS_LICE_CreateFont()
r.JS_LICE_SetFontFromGDI(liceFont, gdiFont, "")
r.JS_LICE_SetFontColor(liceFont, 0xFFFFFFFF)

local volCache  = {}   -- item -> "itemvol|takevol"
local target    = nil  -- item currently being clip-gained
local peakCache = {}   -- take -> { key = peakKey, raw = linear peak at item vol 1.0 }

local abs, floor, min, max = math.abs, math.floor, math.min, math.max

local function withOpacity(argb)
  local a = floor(max(0, min(1, S.opacity)) * 255 + 0.5)
  return (argb & 0xFFFFFF) | (a << 24)
end

local function valid(it)
  return it and r.ValidatePtr2(0, it, "MediaItem*")
end

local function volSig(it)
  local take = r.GetActiveTake(it)
  local tv = take and r.GetMediaItemTakeInfo_Value(take, "D_VOL") or 1
  return r.GetMediaItemInfo_Value(it, "D_VOL") .. "|" .. tv
end

-- returns the item whose item/take volume changed since last frame (if any)
local function findChangedItem()
  local newCache, changed = {}, nil
  for i = 0, r.CountMediaItems(0) - 1 do
    local it = r.GetMediaItem(0, i)
    local s = volSig(it)
    local old = volCache[it]
    if old and old ~= s then changed = it end
    newCache[it] = s
  end
  volCache = newCache
  return changed
end

-- Everything except clip gain that changes the item's peak.
local function peakKey(item, take)
  return table.concat({
    tostring(r.GetMediaItemTake_Source(take)),
    r.GetMediaItemTakeInfo_Value(take, "D_STARTOFFS"),
    r.GetMediaItemTakeInfo_Value(take, "D_PLAYRATE"),
    r.GetMediaItemTakeInfo_Value(take, "D_VOL"),
    r.GetMediaItemTakeInfo_Value(take, "I_CHANMODE"),
    r.GetMediaItemInfo_Value(item, "D_LENGTH"),
  }, "|")
end

local function isCached(item, take)
  local c = peakCache[take]
  return c ~= nil and c.key == peakKey(item, take)
end

-- Peak normalized to item volume = 1.0 (linear), cached per take.
-- NF_GetMediaItemMaxPeak is post item gain, so item volume is divided out;
-- the scan only reruns when something other than clip gain changes.
local function getRawPeak(item, take)
  local key = peakKey(item, take)
  local c = peakCache[take]
  if c and c.key == key then return c.raw end

  local iv = abs(r.GetMediaItemInfo_Value(item, "D_VOL"))
  if iv < 1e-9 then return nil end -- item at -inf, can't derive
  local db = r.NF_GetMediaItemMaxPeak(item)
  local raw = (not db or db < -140) and 0 or (10 ^ (db / 20)) / iv
  peakCache[take] = { key = key, raw = raw }
  return raw
end

---------------------------------------------------------- auto-analyze
-- Walks through all items in small time slices and fills the peak cache,
-- so the line is instant on first touch. After a full pass with nothing
-- new to analyze, it sleeps until the project changes.
local SCAN_BUDGET   = 0.004 -- s of work per defer cycle
local scanIdx       = 0
local scanDirty     = true
local scanWorked    = false
local lastStateCnt  = -1
local lastStatusPub = 0

local function prunePeakCache()
  for take in pairs(peakCache) do
    if not r.ValidatePtr2(0, take, "MediaItem_Take*") then peakCache[take] = nil end
  end
end

local function analyzableTake(item)
  local take = r.GetActiveTake(item)
  if take and not r.TakeIsMIDI(take) and r.GetMediaItemTake_Source(take) then
    return take
  end
end

local function publishStatus(now)
  if now - lastStatusPub < 0.5 then return end
  lastStatusPub = now
  if S.autoanalyze ~= 1 then r.SetExtState(EXT, "status", "", false) return end
  local total, done = 0, 0
  for i = 0, r.CountMediaItems(0) - 1 do
    local it = r.GetMediaItem(0, i)
    local take = analyzableTake(it)
    if take then
      total = total + 1
      if isCached(it, take) then done = done + 1 end
    end
  end
  r.SetExtState(EXT, "status", string.format("%d / %d items analyzed", done, total), false)
end

local function backgroundAnalyze(now)
  local cnt = r.GetProjectStateChangeCount(0)
  if cnt ~= lastStateCnt then lastStateCnt, scanDirty = cnt, true end
  if not scanDirty then return end

  local n = r.CountMediaItems(0)
  local t0 = r.time_precise()
  while r.time_precise() - t0 < SCAN_BUDGET do
    if scanIdx >= n then
      scanIdx = 0
      prunePeakCache()
      if not scanWorked then scanDirty = false end -- full clean pass: sleep
      scanWorked = false
      break
    end
    local it = r.GetMediaItem(0, scanIdx)
    scanIdx = scanIdx + 1
    local take = it and analyzableTake(it)
    if take and not isCached(it, take) then
      getRawPeak(it, take)
      scanWorked = true
    end
  end
end

local function displayLanes(take)
  if S.perchan == 0 then return 1 end
  local mode = r.GetMediaItemTakeInfo_Value(take, "I_CHANMODE")
  if mode >= 2 then return 1 end
  local n = r.GetMediaSourceNumChannels(r.GetMediaItemTake_Source(take))
  return max(1, n)
end

local function unlink()
  if linked then
    r.JS_Composite_Unlink(arrange, bm, true)
    linked = false
  end
  lastDrawKey = ""
end

local function settingsSig()
  return table.concat({ S.color, S.clipcolor, S.opacity, S.thick, S.span,
    S.label, S.mirror, S.perchan }, "|")
end

local function draw(item)
  local take = r.GetActiveTake(item)
  if not take or r.TakeIsMIDI(take) then unlink() return end

  local track = r.GetMediaItem_Track(item)
  local tY = r.GetMediaTrackInfo_Value(track, "I_TCPY")
  local tH = r.GetMediaTrackInfo_Value(track, "I_TCPH")
  local iY = r.GetMediaItemInfo_Value(item, "I_LASTY")
  local iH = r.GetMediaItemInfo_Value(item, "I_LASTH")
  if tH <= 0 or iH <= 2 then unlink() return end

  local raw = getRawPeak(item, take)
  if not raw then unlink() return end

  local amp = raw * abs(r.GetMediaItemInfo_Value(item, "D_VOL"))

  local _, aw, ah = r.JS_Window_GetClientSize(arrange)
  if aw <= 0 then unlink() return end

  -- item horizontal position in arrange pixels
  local viewStart = r.GetSet_ArrangeView2(0, false, 0, 0)
  local zoom = r.GetHZoomLevel()
  local pos = r.GetMediaItemInfo_Value(item, "D_POSITION")
  local len = r.GetMediaItemInfo_Value(item, "D_LENGTH")
  local itemX0 = floor((pos - viewStart) * zoom + 0.5)
  local itemX1 = floor((pos + len - viewStart) * zoom + 0.5)

  local x0, x1 = 0, aw
  if S.span == "item" then
    x0, x1 = max(0, itemX0), min(aw, itemX1)
    if x1 <= x0 then unlink() return end
  end

  local lanes = displayLanes(take)
  local dstY  = floor(tY + iY)
  local h     = floor(iH)

  local drawKey = table.concat({ aw, ah, dstY, h, lanes, x0, x1, itemX0,
    string.format("%.6f", amp), settingsSig() }, "|")
  if drawKey == lastDrawKey then return end
  lastDrawKey = drawKey

  if bmW ~= aw or bmH ~= h then
    r.JS_LICE_Resize(bm, aw, h)
    bmW, bmH = aw, h
  end
  r.JS_LICE_Clear(bm, 0)

  local color = withOpacity(amp > 1 and S.clipcolor or S.color)
  local thick = max(1, floor(S.thick))
  local a = min(amp, 1)
  local laneH = h / lanes
  local firstLineY

  for c = 0, lanes - 1 do
    local center = c * laneH + laneH / 2
    local yTop = floor(center - a * laneH / 2 + 0.5)
    r.JS_LICE_FillRect(bm, x0, yTop, x1 - x0, thick, color, 1, "COPY")
    if c == 0 then firstLineY = yTop end
    if S.mirror == 1 then
      local yBot = floor(center + a * laneH / 2 + 0.5) - thick + 1
      r.JS_LICE_FillRect(bm, x0, yBot, x1 - x0, thick, color, 1, "COPY")
    end
  end

  if S.label == 1 then
    local text = amp > 0 and string.format("%.1f dBFS", 20 * math.log(amp, 10)) or "-inf dBFS"
    local tw, th = #text * 7 + 8, 16
    local lx = min(max(0, itemX0) + 4, aw - tw)
    local ly = firstLineY - th - 2
    if ly < 0 then ly = firstLineY + thick + 2 end
    r.JS_LICE_FillRect(bm, lx, ly, tw, th, 0xC0202020, 1, "COPY")
    r.JS_LICE_DrawText(bm, liceFont, text, #text, lx + 4, ly + 1, lx + tw, ly + th)
  end

  r.JS_Composite(arrange, 0, dstY, aw, h, bm, 0, 0, aw, h, true)
  linked = true
  r.JS_Window_InvalidateRect(arrange, 0, 0, aw, ah, false)
end

------------------------------------------------------------------------
local lastChangeTime   = -math.huge
local dragActive       = false
local lastSettingsLoad = 0

local function loop()
  local now = r.time_precise()

  if now - lastSettingsLoad > 0.1 then
    loadSettings()
    lastSettingsLoad = now
  end

  local changed = findChangedItem()
  local mouseDown = (r.JS_Mouse_GetState(1) & 1) == 1

  if changed then
    target = changed
    lastChangeTime = now
    if mouseDown then dragActive = true end
  end
  if not mouseDown and dragActive then
    dragActive = false
    lastChangeTime = now -- start hold timer on release
  end

  local active = valid(target) and (
    (now - lastChangeTime) < S.hold or
    (S.holdmouse == 1 and dragActive))

  -- preview requested by the settings action: show on first selected item
  if not active then
    local pv = tonumber(r.GetExtState(EXT, "preview_until")) or 0
    if pv > now then
      local sel = r.GetSelectedMediaItem(0, 0)
      if sel then target, active = sel, true end
    end
  end

  if active then draw(target) else unlink() end

  -- background analysis, paused while you're dragging
  if S.autoanalyze == 1 and not dragActive then backgroundAnalyze(now) end
  publishStatus(now)

  r.defer(loop)
end

local _, _, sec, cmd = r.get_action_context()
r.SetToggleCommandState(sec, cmd, 1)
r.RefreshToolbar2(sec, cmd)

r.atexit(function()
  unlink()
  r.SetExtState(EXT, "status", "", false)
  r.JS_LICE_DestroyBitmap(bm)
  r.JS_LICE_DestroyFont(liceFont)
  r.JS_GDI_DeleteObject(gdiFont)
  r.SetToggleCommandState(sec, cmd, 0)
  r.RefreshToolbar2(sec, cmd)
end)

r.JS_Composite_Delay(arrange, 0.015, 0.03, 2)
loop()
