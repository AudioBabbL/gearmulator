-- Shared by SC8850_Button-Inc.lua and SC8850_Button-Dec.lua.
-- A new press pulses the panel switch once. Key repeats of the same press only
-- refresh a heartbeat; the Part Bridge times the hold and turns the VALUE wheel.
-- With js_ReaScriptAPI the bridge watches the real key, so it sees the release.

local BRIDGE_SECTION = "88emu_part_bridge"
-- Without js_ReaScriptAPI: longer than the slowest initial keyboard repeat delay.
local HOLD_STALE = 1.75

local function is_modifier_vk(vk)
  return vk == 16 or vk == 17 or vk == 18 or vk == 91 or vk == 92
    or (vk >= 160 and vk <= 165)
end

-- The key that ran this action, or every non-modifier key that is down when
-- REAPER does not name it. Empty when the key state is unavailable.
local function shortcut_keys(context)
  if not reaper.JS_VKeys_GetState then return "" end
  local state = reaper.JS_VKeys_GetState(-2)
  if not state then return "" end

  local named = tonumber((context or ""):match("^key:[^:]*:(%d+)"))
  if named and named >= 1 and named <= #state and state:byte(named) == 1 then
    return tostring(named)
  end

  local keys = {}
  for vk = 8, math.min(#state, 254) do
    if not is_modifier_vk(vk) and state:byte(vk) == 1 then
      keys[#keys + 1] = tostring(vk)
    end
  end
  return table.concat(keys, ",")
end

local function released_since(keys, time)
  local up = reaper.JS_VKeys_GetUp and reaper.JS_VKeys_GetUp(time)
  if not up then return false end
  for vk in keys:gmatch("%d+") do
    if (up:byte(tonumber(vk)) or 0) ~= 0 then return true end
  end
  return false
end

return function(direction, button, context)
  if reaper.GetExtState(BRIDGE_SECTION, "running") ~= "1" then
    reaper.ShowMessageBox("Start the 88emu Part Bridge first.", "88emu Part Bridge", 0)
    return
  end

  local now = reaper.time_precise()
  local beat = tonumber(reaper.GetExtState(BRIDGE_SECTION, "incdec_beat")) or 0
  local keys = reaper.GetExtState(BRIDGE_SECTION, "incdec_keys")

  local new_press = reaper.GetExtState(BRIDGE_SECTION, "incdec_hold") ~= direction
  if not new_press then
    if keys ~= "" then
      new_press = released_since(keys, beat)
    elseif reaper.JS_VKeys_GetState then
      -- No key was down at the last press: a very short tap, a toolbar click or MIDI.
      new_press = true
    else
      new_press = now - beat >= HOLD_STALE
    end
  end

  if new_press then
    reaper.SetExtState(BRIDGE_SECTION, "request_button", tostring(button), false)
    reaper.SetExtState(BRIDGE_SECTION, "incdec_started", tostring(now), false)
    reaper.SetExtState(BRIDGE_SECTION, "incdec_keys", shortcut_keys(context), false)
  end
  reaper.SetExtState(BRIDGE_SECTION, "incdec_hold", direction, false)
  reaper.SetExtState(BRIDGE_SECTION, "incdec_beat", tostring(now), false)
end
