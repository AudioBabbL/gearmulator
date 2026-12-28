-- 88emu Part Bridge
--
-- Toggle action: run once to start the bridge, run again to stop it.
-- The UI assigns a MIDI port to each SC-8850 bank A/B/C/D.
-- Closing the UI hides it; the bridge keeps running until this action is toggled off.
-- Use SC8850_Part_Bridge_ShowUI.lua to reopen the UI while the bridge is running.
-- Bank shortcuts: SC8850_Select_Bank_A.lua .. SC8850_Select_Bank_D.lua
-- F-button shortcuts: SC8850_Button-F1.lua .. SC8850_Button-F4.lua
-- Panel-button shortcuts: SC8850_Button-Edit.lua, SC8850_Button-Effects.lua,
--   SC8850_Button-Var.lua, SC8850_Button-Inst.lua, SC8850_Button-Dec.lua, SC8850_Button-Inc.lua
-- Holding INC/DEC after the first tap streams VALUE-wheel detents for fast stepping.
-- Recording tracks: SC8850_Part_Bridge_CreateRecordTracks.lua
-- Control track: SC8850_Part_Bridge_CreateControlTrack.lua
--
-- Configure:
--   VMK_DEVICE_NAME = exact REAPER MIDI input name, or nil to accept any
--                      enabled MIDI input except the assigned 88emu bank ports
--                      and the 88emu reply input.
--   REPLY_PORT_NAME = default REAPER MIDI input that hears 88emu's MIDI out.
--                      The UI can change this; the choice is saved.
--
-- Mapping within the current bank:
--   MIDI channel 1 -> part 01; channel 16 -> part 16.
--
-- 88emu itself must receive each bank port on the matching part group A-D.
-- Starting the bridge opens the UI even if the Part Bridge JSFX is missing.
-- Create JSFX control track finds or makes that track, arms it for monitoring,
-- sends on the current bank's port, and listens on 88emu's MIDI out for
-- selected-part replies. The control track is record-disabled so playback
-- cannot replay stale probe replies into the JSFX. Switching bank tabs
-- retargets only the output.

local GMEM_NAME = "88emu_part_bridge"
local BRIDGE_SECTION = "88emu_part_bridge"
local VMK_DEVICE_NAME = nil
local PROBE_DELAY = 0.12
local INCDEC_REPEAT_STALE_MIN = 0.09
local INCDEC_REPEAT_STALE_MAX = 0.35
local INCDEC_INITIAL_STALE = 1.75
local INCDEC_LOST_KEY_STALE = 0.50
local INCDEC_HOLD_DELAY = 0.50
local INCDEC_DETENTS_PER_TICK = 1
local INCDEC_WHEEL_SLOW_TICKS = 5
local INCDEC_WHEEL_SLOW_INTERVAL = 0.10
local INCDEC_WHEEL_FAST_INTERVAL = 0.05
local MAX_EVENTS_PER_SCAN = 512
local BRIDGE_FX_NAME = "88emu Part Bridge"
local UI_TITLE = "88emu Part Bridge"
local UI_W, UI_H = 460, 660
local ROW_H = 24
local BANK_H = 28
local last_ui_scale = 1
local BANK_NAMES = { "A", "B", "C", "D" }
local REPLY_PORT_NAME = "loopMIDI Port"
local RECORD_TRACK_EXT = "P_EXT:88emu_record_bank"
local RECORD_TRACK_NAMES = {
  [0] = "88emu MIDI A",
  [1] = "88emu MIDI B",
  [2] = "88emu MIDI C",
  [3] = "88emu MIDI D",
}
local DEFAULT_RECORD_INPUT = "Virtual MIDI Keyboard"
local RECORD_MODES = {
  { id = "default", label = "Default  ·  input (MIDI or audio)", recmode = 0 },
  { id = "overdub", label = "MIDI overdub", recmode = 7 },
  { id = "replace", label = "MIDI replace", recmode = 8 },
  { id = "touch", label = "MIDI touch-replace", recmode = 9 },
  { id = "latch", label = "MIDI latch-replace", recmode = 16 },
}
local CONTROL_TRACK_NAME = "88emu Part Bridge"
local BRIDGE_FX_ADD_NAMES = {
  "JS: 88emu Part Bridge (SysEx TX/RX)",
  "88emu Part Bridge (SysEx TX/RX)",
  "JS: REAPER-SC8850/SC8850_Part_Bridge.jsfx",
  "JS: REAPER-SC8850/88emu_Part_Bridge.jsfx",
  "JS: AudioBabble/8850/88emu_Part_Bridge.jsfx",
  "JS: AudioBabble/8850/88emu_Part_Bridge_Phase2.jsfx",
}

local _, _, section_id, cmd_id = reaper.get_action_context()

-- Re-launching this action terminates the running instance and does not start another.
if reaper.set_action_options then reaper.set_action_options(1 | 4) end
reaper.SetToggleCommandState(section_id, cmd_id, 1)
reaper.RefreshToolbar2(section_id, cmd_id)

reaper.atexit(function()
  if gfx.quit then gfx.quit() end
  reaper.SetExtState(BRIDGE_SECTION, "running", "0", false)
  reaper.SetExtState(BRIDGE_SECTION, "show_ui", "0", false)
  reaper.SetExtState(BRIDGE_SECTION, "request_bank", "", false)
  reaper.SetExtState(BRIDGE_SECTION, "request_fbutton", "", false)
  reaper.SetExtState(BRIDGE_SECTION, "request_button", "", false)
  reaper.SetExtState(BRIDGE_SECTION, "incdec_hold", "", false)
  reaper.SetExtState(BRIDGE_SECTION, "incdec_beat", "", false)
  reaper.SetExtState(BRIDGE_SECTION, "incdec_started", "", false)
  reaper.SetExtState(BRIDGE_SECTION, "incdec_keys", "", false)
  reaper.SetExtState(BRIDGE_SECTION, "request_create_tracks", "", false)
  reaper.SetExtState(BRIDGE_SECTION, "request_create_control_track", "", false)
  reaper.SetToggleCommandState(section_id, cmd_id, 0)
  reaper.RefreshToolbar2(section_id, cmd_id)
end)

local last_midi_init_at = 0
local last_midi_reinit_at = 0
local last_incdec_wheel_at = 0
local incdec_wheel_ticks = 0
local last_incdec_beat = 0
local last_incdec_started = 0
local incdec_repeat_interval = 0.05

local function clear_incdec_hold()
  reaper.SetExtState(BRIDGE_SECTION, "incdec_hold", "", false)
  reaper.SetExtState(BRIDGE_SECTION, "incdec_beat", "", false)
  reaper.SetExtState(BRIDGE_SECTION, "incdec_started", "", false)
  reaper.SetExtState(BRIDGE_SECTION, "incdec_keys", "", false)
  last_incdec_wheel_at = 0
  incdec_wheel_ticks = 0
  last_incdec_beat = 0
  incdec_repeat_interval = 0.05
end

-- true = shortcut still down, false = released, nil = key state unavailable
local function incdec_captured_keys_down(started)
  local keys = reaper.GetExtState(BRIDGE_SECTION, "incdec_keys")
  if keys == "" or not reaper.JS_VKeys_GetState then
    return nil
  end
  local cutoff = started > 0 and (started - 0.5) or -2
  local state = reaper.JS_VKeys_GetState(cutoff)
  if not state or #state < 8 then
    return nil
  end
  local found = false
  for vk_text in string.gmatch(keys, "%d+") do
    found = true
    local vk = tonumber(vk_text)
    if not vk or vk < 1 or vk > #state or state:byte(vk) ~= 1 then
      return false
    end
  end
  if not found then
    return nil
  end
  return true
end

local function midi_input_count()
  return math.max(reaper.GetNumMIDIInputs() or 0, reaper.GetMaxMidiInputs() or 0)
end

local function midi_output_count()
  return math.max(reaper.GetNumMIDIOutputs() or 0, reaper.GetMaxMidiOutputs() or 0)
end

local function refresh_midi_devices(rescan_if_missing)
  local now = reaper.time_precise()
  if now - last_midi_init_at >= 0.75 then
    reaper.midi_init(-1, -1)
    last_midi_init_at = now
  end
  if rescan_if_missing and now - last_midi_reinit_at >= 8.0 then
    reaper.midi_reinit()
    last_midi_reinit_at = now
    reaper.midi_init(-1, -1)
    last_midi_init_at = reaper.time_precise()
  end
end

local function input_name(i)
  local ok, name = reaper.GetMIDIInputName(i, "")
  if ok then return name end
end

local function output_name(i)
  local ok, name = reaper.GetMIDIOutputName(i, "")
  if ok then return name end
end

local function names_equal(a, b)
  return a and b and a:lower() == b:lower()
end

local function find_input(name)
  if not name or name == "" then return nil end
  for i = 0, midi_input_count() - 1 do
    local found = input_name(i)
    if names_equal(found, name) then return i, found end
  end
end

local function find_output(name)
  if not name or name == "" then return nil end
  for i = 0, midi_output_count() - 1 do
    local found = output_name(i)
    if names_equal(found, name) then return i, found end
  end
end

local function gmem_byte(i)
  return math.floor(reaper.gmem_read(100 + i) + 0.5)
end

local function part_name(linear)
  return string.char(65 + math.floor(linear / 16)) ..
         string.format("%02d", (linear % 16) + 1)
end

local function send_command(cmd, arg, has_arg)
  local seq = reaper.gmem_read(0) + 1
  if seq > 2000000000 then seq = 1 end
  reaper.gmem_write(10, cmd)
  reaper.gmem_write(11, arg or 0)
  reaper.gmem_write(12, has_arg and 1 or 0)
  reaper.gmem_write(0, seq)
  return seq
end

local function list_enabled_inputs()
  local inputs = {}
  for i = 0, midi_input_count() - 1 do
    local name = input_name(i)
    if name and name ~= "" then
      inputs[#inputs + 1] = { index = i, name = name }
    end
  end
  return inputs
end

local function list_record_inputs()
  local inputs = {}
  for i = 0, midi_input_count() - 1 do
    local name = input_name(i)
    if name and name ~= "" and not names_equal(name, reply_port_name) then
      inputs[#inputs + 1] = { index = i, name = name }
    end
  end
  return inputs
end

local function list_enabled_outputs()
  local outputs = {}
  for i = 0, midi_output_count() - 1 do
    local name = output_name(i)
    if name and name ~= "" then
      outputs[#outputs + 1] = { index = i, name = name }
    end
  end
  return outputs
end

local function fx_is_bridge(tr, fx)
  local ok, fx_name = reaper.TrackFX_GetFXName(tr, fx, "")
  if not ok or not fx_name or fx_name == "" then return false end
  local lower = fx_name:lower()
  return lower:find("88emu part bridge", 1, true) ~= nil
      or lower:find("88emu_part_bridge", 1, true) ~= nil
      or lower:find("sc8850 part bridge", 1, true) ~= nil
      or lower:find("sc8850_part_bridge", 1, true) ~= nil
end

local function scan_track_for_bridge(tr)
  if not tr then return nil end
  for f = 0, reaper.TrackFX_GetCount(tr) - 1 do
    if fx_is_bridge(tr, f) then return tr, f end
  end
  for f = 0, reaper.TrackFX_GetRecCount(tr) - 1 do
    local fx = 0x1000000 + f
    if fx_is_bridge(tr, fx) then return tr, fx end
  end
end

local function find_bridge_instance()
  for t = 0, reaper.CountTracks(0) - 1 do
    local tr, fx = scan_track_for_bridge(reaper.GetTrack(0, t))
    if tr then return tr, fx end
  end
  return scan_track_for_bridge(reaper.GetMasterTrack(0))
end

local function find_bridge_track()
  local tr = find_bridge_instance()
  return tr
end

local function bridge_missing_message()
  return 'No instance of the 88emu Part Bridge JSFX was found.\n\nUse Create JSFX control track in the Part Bridge UI.'
end

local function bank_port_key(group)
  return "bank_port_" .. tostring(group)
end

local function mute_control_track_items(tr)
  for i = 0, reaper.CountTrackMediaItems(tr) - 1 do
    local item = reaper.GetTrackMediaItem(tr, i)
    if reaper.GetMediaItemInfo_Value(item, "B_MUTE") ~= 1 then
      reaper.SetMediaItemInfo_Value(item, "B_MUTE", 1)
    end
  end
end

local function arm_bridge_track(tr)
  reaper.SetMediaTrackInfo_Value(tr, "I_RECARM", 1)
  reaper.SetMediaTrackInfo_Value(tr, "I_RECMON", 1)
  -- Monitor the reply port, but never record or play back probe/SysEx traffic.
  -- A recorded control-track item would feed stale selected-part replies into
  -- the JSFX during playback and throw the navigator off the real part.
  reaper.SetMediaTrackInfo_Value(tr, "I_RECMODE", 2)
  mute_control_track_items(tr)
end

local function apply_track_routing(tr, input_index, output_index)
  reaper.SetMediaTrackInfo_Value(tr, "I_RECINPUT", 4096 | (input_index << 5))
  arm_bridge_track(tr)
  reaper.SetMediaTrackInfo_Value(tr, "I_MIDIHWOUT", output_index << 5)
end

local ui_open = false
local mouse_was_down = false
local list_scroll = 0
local bank_chooser_open = false
local reply_list_scroll = 0
local reply_chooser_open = false
local record_list_scroll = 0
local record_chooser_open = false
local record_input_name = ""
local record_mode_id = "default"
local status_text = ""
local bank_ports = {}
local current_bank = tonumber(reaper.GetExtState(BRIDGE_SECTION, "current_bank")) or 0
local bridge_input_index = nil
local reply_port_name = ""
local assigned_input_indices = {}
local last_confirmed_linear = nil
local last_event_seq = 0
local last_rx_seq = 0
local last_followed_linear = nil
local pending_probe_at = nil
local vmk_index = nil
local warned_missing_bridge = false

if current_bank < 0 or current_bank > 3 then current_bank = 0 end

local function configured_ports_missing()
  if reply_port_name ~= "" and not find_input(reply_port_name) then return true end
  for group = 0, 3 do
    local name = bank_ports[group]
    if name and name ~= "" and not find_output(name) then return true end
  end
  return false
end

local function set_status(text)
  status_text = text or ""
end

local function current_linear()
  if gmem_byte(0) ~= 0xF0 or gmem_byte(1) ~= 0x7D or gmem_byte(10) ~= 0xF7 then
    return last_confirmed_linear
  end
  local cmd = gmem_byte(6)
  if cmd ~= 0x01 and cmd ~= 0x05 then return last_confirmed_linear end
  local linear = gmem_byte(7)
  if linear > 63 then return last_confirmed_linear end
  return linear
end

local function current_part_label()
  local linear = current_linear()
  if not linear then return "--" end
  return part_name(linear)
end

local function refresh_assigned_inputs()
  assigned_input_indices = {}
  for group = 0, 3 do
    local idx = find_input(bank_ports[group])
    if idx then assigned_input_indices[idx] = true end
  end
  local reply_idx = find_input(reply_port_name)
  if reply_idx then assigned_input_indices[reply_idx] = true end
end

local function resolve_reply_input()
  return find_input(reply_port_name)
end

local function load_saved_reply_port()
  local saved = reaper.GetExtState(BRIDGE_SECTION, "reply_port")
  if saved and saved ~= "" then
    reply_port_name = saved
  else
    reply_port_name = REPLY_PORT_NAME or ""
  end
end

local function publish_bank_port(group, name, input_index, output_index)
  bank_ports[group] = name
  reaper.SetExtState(BRIDGE_SECTION, bank_port_key(group), name, true)
  reaper.SetExtState(BRIDGE_SECTION, "bank_input_" .. group, input_index and tostring(input_index) or "", true)
  reaper.SetExtState(BRIDGE_SECTION, "bank_output_" .. group, tostring(output_index), true)
  if group == 0 then
    reaper.SetExtState(BRIDGE_SECTION, "midi_port_name", name, true)
    reaper.SetExtState(BRIDGE_SECTION, "midi_output_index", tostring(output_index), true)
  end
  refresh_assigned_inputs()
end

local function ensure_bridge_track(show_dialog)
  local tr, fx = find_bridge_instance()
  if not tr then
    set_status('No Part Bridge JSFX instance found. Use Create JSFX control track.')
    if show_dialog and not warned_missing_bridge then
      warned_missing_bridge = true
      reaper.ShowMessageBox(bridge_missing_message(), "88emu Part Bridge", 0)
    end
    return nil
  end
  warned_missing_bridge = false
  if fx and not reaper.TrackFX_GetEnabled(tr, fx) then
    set_status("Part Bridge JSFX is on a track but bypassed.")
  end
  arm_bridge_track(tr)
  return tr
end

local function route_current_bank_track()
  local tr = ensure_bridge_track(false)
  if not tr then return false end

  local name = bank_ports[current_bank]
  local output_index = find_output(name)
  local input_index, input_name = resolve_reply_input()
  if not output_index then
    return false
  end
  if not input_index then
    set_status("Choose the 88emu reply input. Enable that MIDI input in REAPER if it is missing.")
    return false
  end

  apply_track_routing(tr, input_index, output_index)
  bridge_input_index = input_index
  reply_port_name = input_name or reply_port_name
  reaper.gmem_write(4, output_index)
  reaper.gmem_write(5, input_index)
  reaper.SetExtState(BRIDGE_SECTION, "midi_port_name", name, true)
  reaper.SetExtState(BRIDGE_SECTION, "midi_input_index", tostring(input_index), true)
  reaper.SetExtState(BRIDGE_SECTION, "midi_output_index", tostring(output_index), true)
  reaper.SetExtState(BRIDGE_SECTION, "reply_port", reply_port_name, true)
  refresh_assigned_inputs()
  return true
end

local function add_bridge_fx(tr)
  for _, name in ipairs(BRIDGE_FX_ADD_NAMES) do
    local fx = reaper.TrackFX_AddByName(tr, name, false, -1)
    if fx and fx >= 0 then return fx end
  end
  return -1
end

local function create_control_track()
  refresh_midi_devices(false)
  local tr, fx = find_bridge_instance()
  if tr then
    if fx and not reaper.TrackFX_GetEnabled(tr, fx) then
      reaper.TrackFX_SetEnabled(tr, fx, true)
    end
    if not route_current_bank_track() then
      arm_bridge_track(tr)
    end
    set_status("JSFX control track ready")
    return true
  end

  reaper.Undo_BeginBlock()
  reaper.PreventUIRefresh(1)
  local index = reaper.CountTracks(0)
  reaper.InsertTrackAtIndex(index, true)
  tr = reaper.GetTrack(0, index)
  reaper.GetSetMediaTrackInfo_String(tr, "P_NAME", CONTROL_TRACK_NAME, true)
  fx = add_bridge_fx(tr)
  reaper.PreventUIRefresh(-1)
  reaper.TrackList_AdjustWindows(false)
  reaper.Undo_EndBlock("Create 88emu JSFX control track", -1)

  if not fx or fx < 0 then
    set_status('Could not add "88emu Part Bridge (SysEx TX/RX)". Check that the JSFX is installed.')
    return false
  end

  if not route_current_bank_track() then
    arm_bridge_track(tr)
  end
  set_status("JSFX control track created")
  return true
end

local function port_enabled(name)
  return find_output(name) ~= nil
end

local update_record_tracks

local function apply_bank_port(group, name)
  local output_index, output_label = find_output(name)
  if not output_index then
    refresh_midi_devices(true)
    output_index, output_label = find_output(name)
  end
  if not output_index then
    bank_ports[group] = name
    set_status("Enable MIDI output '" .. tostring(name) .. "' in Preferences.")
    return false
  end
  local input_index = find_input(name)
  name = output_label or name
  publish_bank_port(group, name, input_index, output_index)
  if group == current_bank then
    if not route_current_bank_track() and not find_bridge_track() then
      return false
    end
    send_command(0x01, 0, false)
  end
  update_record_tracks()
  bank_chooser_open = false
  set_status("Bank " .. BANK_NAMES[group + 1] .. " MIDI port: " .. name)
  return true
end

local function apply_reply_port(name)
  local input_index, input_label = find_input(name)
  if not input_index then
    refresh_midi_devices(true)
    input_index, input_label = find_input(name)
  end
  if not input_index then
    reply_port_name = name or ""
    set_status("MIDI input '" .. tostring(name) .. "' is not enabled in REAPER.")
    return false
  end
  reply_port_name = input_label or name
  reaper.SetExtState(BRIDGE_SECTION, "reply_port", reply_port_name, true)
  refresh_assigned_inputs()
  if not route_current_bank_track() and not find_bridge_track() then
    return false
  end
  send_command(0x01, 0, false)
  reply_chooser_open = false
  if names_equal(record_input_name, reply_port_name) then
    record_input_name = ""
    reaper.SetExtState(BRIDGE_SECTION, "record_input", "", true)
  end
  update_record_tracks()
  set_status("88emu reply input: " .. reply_port_name)
  return true
end

local function load_saved_record_input()
  local saved = reaper.GetExtState(BRIDGE_SECTION, "record_input")
  if saved and saved ~= "" and not names_equal(saved, reply_port_name) then
    record_input_name = saved
  elseif find_input(DEFAULT_RECORD_INPUT) and not names_equal(DEFAULT_RECORD_INPUT, reply_port_name) then
    record_input_name = DEFAULT_RECORD_INPUT
  else
    record_input_name = ""
  end
end

local function record_mode_entry(id)
  for _, mode in ipairs(RECORD_MODES) do
    if mode.id == id then return mode end
  end
  return RECORD_MODES[1]
end

local function load_saved_record_mode()
  local saved = reaper.GetExtState(BRIDGE_SECTION, "record_mode")
  record_mode_id = record_mode_entry(saved).id
end

local function apply_record_mode(id)
  local mode = record_mode_entry(id)
  record_mode_id = mode.id
  reaper.SetExtState(BRIDGE_SECTION, "record_mode", record_mode_id, true)
  update_record_tracks()
  set_status("Recording mode: " .. mode.label)
end

local function record_bank_of(tr)
  if not tr then return nil end
  local ok, value = reaper.GetSetMediaTrackInfo_String(tr, RECORD_TRACK_EXT, "", false)
  local group = tonumber(value)
  if ok and group and group >= 0 and group <= 3 then return group end
  local _, name = reaper.GetTrackName(tr, "")
  for i = 0, 3 do
    if names_equal(name, RECORD_TRACK_NAMES[i]) then return i end
  end
end

local function find_record_track(group)
  for t = 0, reaper.CountTracks(0) - 1 do
    local tr = reaper.GetTrack(0, t)
    if record_bank_of(tr) == group and tr ~= find_bridge_track() then
      return tr
    end
  end
end

local function apply_record_track_routing(tr, group)
  reaper.GetSetMediaTrackInfo_String(tr, "P_NAME", RECORD_TRACK_NAMES[group], true)
  reaper.GetSetMediaTrackInfo_String(tr, RECORD_TRACK_EXT, tostring(group), true)

  local input_index = find_input(record_input_name)
  if input_index then
    reaper.SetMediaTrackInfo_Value(tr, "I_RECINPUT", 4096 | (input_index << 5))
  end

  local output_index = find_output(bank_ports[group])
  if output_index then
    reaper.SetMediaTrackInfo_Value(tr, "I_MIDIHWOUT", output_index << 5)
  end

  local selected = group == current_bank
  reaper.SetMediaTrackInfo_Value(tr, "I_RECARM", selected and 1 or 0)
  reaper.SetMediaTrackInfo_Value(tr, "I_RECMON", selected and 1 or 0)
  reaper.SetMediaTrackInfo_Value(tr, "I_RECMODE", record_mode_entry(record_mode_id).recmode)
end

update_record_tracks = function()
  for group = 0, 3 do
    local tr = find_record_track(group)
    if tr then apply_record_track_routing(tr, group) end
  end
end

local function create_record_tracks()
  refresh_midi_devices(false)
  if record_input_name == "" or not find_input(record_input_name) then
    load_saved_record_input()
  end
  if not find_input(record_input_name) or names_equal(record_input_name, reply_port_name) then
    set_status("Choose the MIDI input used for playing, then create the recording tracks.")
    record_chooser_open = true
    reply_chooser_open = false
    bank_chooser_open = false
    return false
  end

  reaper.Undo_BeginBlock()
  reaper.PreventUIRefresh(1)
  for group = 0, 3 do
    local tr = find_record_track(group)
    if not tr then
      local index = reaper.CountTracks(0)
      reaper.InsertTrackAtIndex(index, true)
      tr = reaper.GetTrack(0, index)
    end
    apply_record_track_routing(tr, group)
  end
  reaper.PreventUIRefresh(-1)
  reaper.TrackList_AdjustWindows(false)
  reaper.Undo_EndBlock("Create 88emu MIDI recording tracks", -1)
  reaper.SetExtState(BRIDGE_SECTION, "record_input", record_input_name, true)
  set_status("Recording tracks ready  ·  input " .. record_input_name)
  return true
end

local function apply_record_input(name)
  local input_index, input_label = find_input(name)
  if not input_index then
    refresh_midi_devices(true)
    input_index, input_label = find_input(name)
  end
  if not input_index then
    record_input_name = name or ""
    set_status("MIDI input '" .. tostring(name) .. "' is not enabled in REAPER.")
    return false
  end
  if names_equal(name, reply_port_name) then
    set_status("Playing input must be separate from the 88emu reply input.")
    return false
  end
  record_input_name = input_label or name
  reaper.SetExtState(BRIDGE_SECTION, "record_input", record_input_name, true)
  record_chooser_open = false
  update_record_tracks()
  set_status("Recording input: " .. record_input_name)
  return true
end

local function select_bank(group)
  if group < 0 or group > 3 then return end
  current_bank = group
  last_followed_linear = nil
  reaper.SetExtState(BRIDGE_SECTION, "current_bank", tostring(group), true)
  route_current_bank_track()
  update_record_tracks()

  local linear = current_linear() or 0
  local part0 = linear % 16
  local new_linear = group * 16 + part0
  send_command(0x02, new_linear, true)
  last_followed_linear = new_linear
  pending_probe_at = reaper.time_precise() + PROBE_DELAY
  local port_label = bank_ports[group]
  if port_label and port_label ~= "" then
    set_status("Bank " .. BANK_NAMES[group + 1] .. "  ·  " .. part_name(new_linear) .. "  ·  " .. port_label)
  else
    set_status("Bank " .. BANK_NAMES[group + 1] .. "  ·  " .. part_name(new_linear))
  end
end

local DEFAULT_BANK_PORTS = {
  [0] = "sc8850-A",
  [1] = "sc8850-B",
  [2] = "sc8850-C",
  [3] = "sc8850-D",
}

local function load_saved_ports()
  local fallback = reaper.GetExtState(BRIDGE_SECTION, "midi_port_name") or ""
  for group = 0, 3 do
    local name = reaper.GetExtState(BRIDGE_SECTION, bank_port_key(group))
    local preferred = DEFAULT_BANK_PORTS[group]
    if name and name ~= "" and port_enabled(name) then
      -- Keep a still-enabled assignment, including a port the user chose.
    elseif preferred and port_enabled(preferred) then
      name = preferred
    elseif preferred then
      -- Keep the intended bank output names even before REAPER has opened them.
      name = preferred
    elseif not name or name == "" then
      name = fallback
    end
    bank_ports[group] = name or ""
  end
  load_saved_reply_port()
  load_saved_record_input()
  load_saved_record_mode()
end

local function ui_scale()
  local scale = tonumber(gfx.ext_retina) or 1
  if scale < 1 then scale = 1 end
  return scale
end

local function px(n, scale)
  return math.floor(n * scale + 0.5)
end

local function apply_ui_scale(force_resize)
  local scale = ui_scale()
  if force_resize or math.abs(scale - last_ui_scale) > 0.01 then
    gfx.init("", px(UI_W, scale), px(UI_H, scale))
    last_ui_scale = scale
    list_scroll = 0
    reply_list_scroll = 0
    record_list_scroll = 0
  end
  return scale
end

local function open_ui()
  gfx.ext_retina = 1
  gfx.init(UI_TITLE, UI_W, UI_H, 0)
  last_ui_scale = 1
  apply_ui_scale(true)
  ui_open = true
  mouse_was_down = false
end

local function hit_row(inputs, x, y, top, bottom, scroll, scale)
  local margin = px(16, scale)
  local row_h = px(ROW_H, scale)
  if x < margin or x > gfx.w - margin then return nil end
  if y < top or y > bottom then return nil end
  local idx = math.floor((y - top + scroll) / row_h) + 1
  if idx >= 1 and idx <= #inputs then return inputs[idx] end
end

local function point_in_rect(x, y, left, top, right, bottom)
  return x >= left and x <= right and y >= top and y <= bottom
end

local function draw_port_list(inputs, selected_name, top, bottom, scroll, scale, sel_r, sel_g, sel_b)
  local margin = px(16, scale)
  local row_h = px(ROW_H, scale)
  local list_h = bottom - top
  gfx.set(0.12, 0.12, 0.12, 1)
  gfx.rect(margin, top, gfx.w - margin * 2, list_h, 1)

  local max_scroll = math.max(0, #inputs * row_h - list_h)
  scroll = math.max(0, math.min(max_scroll, scroll))

  for i, item in ipairs(inputs) do
    local y = top + (i - 1) * row_h - scroll
    if y >= top and y + row_h <= bottom then
      local selected = names_equal(item.name, selected_name)
      if selected then
        gfx.set(sel_r, sel_g, sel_b, 1)
        gfx.rect(margin + px(2, scale), y + px(1, scale), gfx.w - margin * 2 - px(4, scale), row_h - px(2, scale), 1)
      end
      gfx.set(selected and 0.95 or 0.82, selected and 0.95 or 0.82, selected and 0.95 or 0.82, 1)
      gfx.x, gfx.y = px(28, scale), y + px(4, scale)
      gfx.drawstr((selected and "●  " or "○  ") .. item.name)
    end
  end

  if #inputs == 0 then
    gfx.set(0.75, 0.45, 0.35, 1)
    gfx.x, gfx.y = px(28, scale), top + px(8, scale)
    gfx.drawstr("No enabled MIDI inputs")
  end

  return scroll, max_scroll
end

local function hit_bank(x, y, top, scale)
  local margin = px(16, scale)
  local gap = px(8, scale)
  local bank_h = px(BANK_H, scale)
  local bank_w = math.floor((gfx.w - margin * 2 - gap * 3) / 4)
  if y < top or y > top + bank_h then return nil end
  for group = 0, 3 do
    local bx = margin + group * (bank_w + gap)
    if x >= bx and x <= bx + bank_w then return group end
  end
end

local function hit_reply(x, y, top, scale)
  local margin = px(16, scale)
  return x >= margin and x <= gfx.w - margin and y >= top and y <= top + px(22, scale)
end

local function hit_bar(x, y, top, height, scale)
  local margin = px(16, scale)
  return x >= margin and x <= gfx.w - margin and y >= top and y <= top + px(height, scale)
end

local function draw_ui()
  if not ui_open then return end

  local char = gfx.getchar()
  if char == -1 then
    ui_open = false
    return
  end

  local scale = apply_ui_scale(false)
  local inputs = list_enabled_inputs()
  local record_inputs = list_record_inputs()
  local outputs = list_enabled_outputs()
  local margin = px(16, scale)
  gfx.clear = 0x1C1C1C
  gfx.set(0.92, 0.92, 0.92, 1)

  gfx.x, gfx.y = margin, px(14, scale)
  gfx.setfont(1, "Arial", px(18, scale), string.byte("b"))
  gfx.drawstr("88emu Part Bridge")

  gfx.setfont(1, "Arial", px(14, scale))
  gfx.x, gfx.y = margin, px(40, scale)
  gfx.set(0.70, 0.70, 0.70, 1)
  gfx.drawstr("Running  ·  close this window to hide the UI")

  local reply_top = px(66, scale)
  gfx.set(reply_chooser_open and 0.16 or 0.12, reply_chooser_open and 0.34 or 0.24, reply_chooser_open and 0.56 or 0.42, 1)
  gfx.rect(margin, reply_top, gfx.w - margin * 2, px(22, scale), 1)
  gfx.x, gfx.y = margin + px(4, scale), reply_top + px(3, scale)
  gfx.set(0.90, 0.94, 0.98, 1)
  local reply_label = reply_port_name ~= "" and reply_port_name or "not set"
  if reply_port_name ~= "" and not find_input(reply_port_name) then
    reply_label = reply_label .. "  (not enabled in REAPER)"
  end
  gfx.drawstr("88emu reply input: " .. reply_label .. "   [click to choose]")

  local y = reply_top + px(28, scale)
  local reply_list_top, reply_list_bottom = nil, nil
  if reply_chooser_open then
    reply_list_top = y
    reply_list_bottom = y + px(120, scale)
    y = reply_list_bottom + px(16, scale)
  end

  local bank_top = y
  local gap = px(8, scale)
  local bank_h = px(BANK_H, scale)
  local bank_w = math.floor((gfx.w - margin * 2 - gap * 3) / 4)
  for group = 0, 3 do
    local bx = margin + group * (bank_w + gap)
    local selected = group == current_bank
    gfx.set(selected and 0.18 or 0.16, selected and 0.42 or 0.16, selected and 0.28 or 0.16, 1)
    gfx.rect(bx, bank_top, bank_w, bank_h, 1)
    gfx.set(0.92, 0.92, 0.92, 1)
    gfx.x, gfx.y = bx, bank_top + px(6, scale)
    gfx.drawstr(BANK_NAMES[group + 1], 1, bx + bank_w, bank_top + bank_h)
  end

  local output_top = bank_top + bank_h + px(8, scale)
  gfx.set(bank_chooser_open and 0.18 or 0.14, bank_chooser_open and 0.42 or 0.32, bank_chooser_open and 0.28 or 0.22, 1)
  gfx.rect(margin, output_top, gfx.w - margin * 2, px(22, scale), 1)
  gfx.x, gfx.y = margin + px(4, scale), output_top + px(3, scale)
  gfx.set(0.90, 0.96, 0.92, 1)
  local port_label = bank_ports[current_bank]
  if not port_label or port_label == "" then
    port_label = "not set"
  elseif not find_output(port_label) then
    port_label = port_label .. "  (output not enabled in REAPER)"
  end
  gfx.drawstr("Bank " .. BANK_NAMES[current_bank + 1] .. " output: " .. port_label .. "   [click to choose]")

  y = output_top + px(28, scale)
  local list_top, list_bottom = nil, nil
  if bank_chooser_open then
    list_top = y
    list_bottom = y + px(120, scale)
    y = list_bottom + px(16, scale)
  end

  local record_top = y
  local record_list_top, record_list_bottom = nil, nil
  local create_control_top = record_top + px(28, scale)
  if record_chooser_open then
    record_list_top = create_control_top
    record_list_bottom = record_list_top + px(120, scale)
    create_control_top = record_list_bottom + px(12, scale)
  end
  local create_top = create_control_top + px(32, scale)

  if gfx.mouse_wheel ~= 0 then
    if reply_chooser_open and point_in_rect(gfx.mouse_x, gfx.mouse_y, margin, reply_list_top, gfx.w - margin, reply_list_bottom) then
      reply_list_scroll = reply_list_scroll - gfx.mouse_wheel / 4
    elseif bank_chooser_open and point_in_rect(gfx.mouse_x, gfx.mouse_y, margin, list_top, gfx.w - margin, list_bottom) then
      list_scroll = list_scroll - gfx.mouse_wheel / 4
    elseif record_chooser_open and point_in_rect(gfx.mouse_x, gfx.mouse_y, margin, record_list_top, gfx.w - margin, record_list_bottom) then
      record_list_scroll = record_list_scroll - gfx.mouse_wheel / 4
    end
    gfx.mouse_wheel = 0
  end

  if reply_chooser_open then
    reply_list_scroll = draw_port_list(inputs, reply_port_name, reply_list_top, reply_list_bottom, reply_list_scroll, scale, 0.16, 0.34, 0.56)
  end
  if bank_chooser_open then
    list_scroll = draw_port_list(outputs, bank_ports[current_bank] or "", list_top, list_bottom, list_scroll, scale, 0.18, 0.42, 0.28)
  end

  gfx.set(record_chooser_open and 0.56 or 0.42, record_chooser_open and 0.34 or 0.24, record_chooser_open and 0.16 or 0.12, 1)
  gfx.rect(margin, record_top, gfx.w - margin * 2, px(22, scale), 1)
  gfx.x, gfx.y = margin + px(4, scale), record_top + px(3, scale)
  gfx.set(0.98, 0.94, 0.90, 1)
  local record_label = record_input_name ~= "" and record_input_name or "not set"
  if record_input_name ~= "" and not find_input(record_input_name) then
    record_label = record_label .. "  (not enabled in REAPER)"
  end
  gfx.drawstr("Play/record input: " .. record_label .. "   [click to choose]")

  if record_chooser_open then
    record_list_scroll = draw_port_list(record_inputs, record_input_name, record_list_top, record_list_bottom, record_list_scroll, scale, 0.56, 0.34, 0.16)
  end

  gfx.set(0.52, 0.44, 0.12, 1)
  gfx.rect(margin, create_control_top, gfx.w - margin * 2, px(24, scale), 1)
  gfx.set(0.98, 0.96, 0.86, 1)
  gfx.x, gfx.y = margin, create_control_top + px(4, scale)
  gfx.drawstr("Create JSFX control track", 1, gfx.w - margin, create_control_top + px(24, scale))

  gfx.set(0.48, 0.28, 0.12, 1)
  gfx.rect(margin, create_top, gfx.w - margin * 2, px(24, scale), 1)
  gfx.set(0.98, 0.94, 0.90, 1)
  gfx.x, gfx.y = margin, create_top + px(4, scale)
  gfx.drawstr("Create 88emu MIDI recording tracks", 1, gfx.w - margin, create_top + px(24, scale))

  local mode_top = create_top + px(32, scale)
  local mode_h = px(22, scale)
  local mode_gap = px(4, scale)
  for i, mode in ipairs(RECORD_MODES) do
    local top = mode_top + (i - 1) * (mode_h + mode_gap)
    local selected = mode.id == record_mode_id
    gfx.set(selected and 0.56 or 0.36, selected and 0.34 or 0.22, selected and 0.16 or 0.10, 1)
    gfx.rect(margin, top, gfx.w - margin * 2, mode_h, 1)
    gfx.set(0.98, 0.94, 0.90, 1)
    gfx.x, gfx.y = margin + px(8, scale), top + px(3, scale)
    gfx.drawstr((selected and "●  " or "○  ") .. mode.label)
  end

  local status_top = mode_top + #RECORD_MODES * (mode_h + mode_gap) + px(12, scale)
  gfx.set(0.70, 0.70, 0.70, 1)
  gfx.x, gfx.y = margin, status_top
  gfx.drawstr("Selected part: " .. current_part_label())
  gfx.x, gfx.y = margin, status_top + px(20, scale)
  gfx.set(0.85, 0.78, 0.45, 1)
  gfx.drawstr(status_text ~= "" and status_text or "Choose the reply input, then a bank output")
  gfx.x, gfx.y = margin, status_top + px(40, scale)
  gfx.set(0.55, 0.55, 0.55, 1)
  gfx.drawstr("Toggle the Part Bridge action to stop")

  local mouse_down = (gfx.mouse_cap & 1) == 1
  if mouse_down and not mouse_was_down then
    if hit_reply(gfx.mouse_x, gfx.mouse_y, reply_top, scale) then
      reply_chooser_open = not reply_chooser_open
      record_chooser_open = false
      bank_chooser_open = false
      if reply_chooser_open then
        set_status("Choose the REAPER MIDI input that hears 88emu MIDI out")
      end
    elseif hit_bar(gfx.mouse_x, gfx.mouse_y, output_top, 22, scale) then
      bank_chooser_open = not bank_chooser_open
      reply_chooser_open = false
      record_chooser_open = false
      if bank_chooser_open then
        set_status("Choose the MIDI output for bank " .. BANK_NAMES[current_bank + 1])
      end
    elseif hit_bar(gfx.mouse_x, gfx.mouse_y, record_top, 22, scale) then
      record_chooser_open = not record_chooser_open
      reply_chooser_open = false
      bank_chooser_open = false
      if record_chooser_open then
        set_status("Choose the MIDI input used for playing and recording")
      end
    elseif hit_bar(gfx.mouse_x, gfx.mouse_y, create_control_top, 24, scale) then
      create_control_track()
    elseif hit_bar(gfx.mouse_x, gfx.mouse_y, create_top, 24, scale) then
      create_record_tracks()
    else
      local picked_mode = nil
      for i, mode in ipairs(RECORD_MODES) do
        local top = mode_top + (i - 1) * (mode_h + mode_gap)
        if hit_bar(gfx.mouse_x, gfx.mouse_y, top, 22, scale) then
          picked_mode = mode.id
          break
        end
      end
      if picked_mode then
        apply_record_mode(picked_mode)
      else
      local bank = hit_bank(gfx.mouse_x, gfx.mouse_y, bank_top, scale)
      if bank ~= nil then
        select_bank(bank)
      elseif reply_chooser_open then
        local reply_item = hit_row(inputs, gfx.mouse_x, gfx.mouse_y, reply_list_top, reply_list_bottom, reply_list_scroll, scale)
        if reply_item then apply_reply_port(reply_item.name) end
      elseif bank_chooser_open then
        local bank_item = hit_row(outputs, gfx.mouse_x, gfx.mouse_y, list_top, list_bottom, list_scroll, scale)
        if bank_item then apply_bank_port(current_bank, bank_item.name) end
      elseif record_chooser_open then
        local record_item = hit_row(record_inputs, gfx.mouse_x, gfx.mouse_y, record_list_top, record_list_bottom, record_list_scroll, scale)
        if record_item then apply_record_input(record_item.name) end
      end
      end
    end
  end
  mouse_was_down = mouse_down

  gfx.update()
end

local function decode_reply(len)
  if len == 11 and gmem_byte(0) == 0xF0 and
     gmem_byte(1) == 0x7D and gmem_byte(2) == 0x54 and
     gmem_byte(3) == 0x75 and gmem_byte(4) == 0x53 and
     gmem_byte(5) == 0x60 and (gmem_byte(6) == 0x01 or gmem_byte(6) == 0x05 or gmem_byte(6) == 0x02) and
     gmem_byte(10) == 0xF7 then
    local linear = gmem_byte(7)
    if linear <= 63 then
      last_confirmed_linear = linear
      last_followed_linear = linear
      local group = math.floor(linear / 16)
      -- Keep the chosen tab while a bank switch is still waiting for its reply.
      if group ~= current_bank and not pending_probe_at then
        current_bank = group
        reaper.SetExtState(BRIDGE_SECTION, "current_bank", tostring(current_bank), true)
        route_current_bank_track()
        update_record_tracks()
      end
    end
  end
end

reaper.gmem_attach(GMEM_NAME)
reaper.SetExtState(BRIDGE_SECTION, "running", "1", false)
reaper.SetExtState(BRIDGE_SECTION, "show_ui", "0", false)
reaper.SetExtState(BRIDGE_SECTION, "request_bank", "", false)
reaper.SetExtState(BRIDGE_SECTION, "request_fbutton", "", false)
reaper.SetExtState(BRIDGE_SECTION, "request_button", "", false)
reaper.SetExtState(BRIDGE_SECTION, "incdec_hold", "", false)
reaper.SetExtState(BRIDGE_SECTION, "incdec_beat", "", false)
reaper.SetExtState(BRIDGE_SECTION, "incdec_started", "", false)
reaper.SetExtState(BRIDGE_SECTION, "incdec_keys", "", false)
reaper.SetExtState(BRIDGE_SECTION, "request_create_tracks", "", false)
reaper.SetExtState(BRIDGE_SECTION, "request_create_control_track", "", false)

if VMK_DEVICE_NAME then
  vmk_index = find_input(VMK_DEVICE_NAME)
end

ensure_bridge_track(false)
refresh_midi_devices(false)
load_saved_ports()
if configured_ports_missing() then
  refresh_midi_devices(true)
  load_saved_ports()
end
local missing_ports = {}
for group = 0, 3 do
  if bank_ports[group] ~= "" then
    if not apply_bank_port(group, bank_ports[group]) then
      missing_ports[#missing_ports + 1] = BANK_NAMES[group + 1]
    end
  end
end
route_current_bank_track()
update_record_tracks()
if not find_bridge_instance() then
  set_status("No Part Bridge JSFX instance found.")
elseif #missing_ports > 0 then
  set_status("Enable MIDI output for bank " .. table.concat(missing_ports, "/") .. " in Preferences.")
elseif bank_ports[current_bank] and bank_ports[current_bank] ~= "" then
  set_status("Bank " .. BANK_NAMES[current_bank + 1] .. "  ·  part " .. current_part_label())
else
  set_status("Choose a MIDI port for bank " .. BANK_NAMES[current_bank + 1])
end
reaper.SetExtState(BRIDGE_SECTION, "current_bank", tostring(current_bank), true)

last_event_seq = reaper.MIDI_GetRecentInputEvent(0) or 0
last_rx_seq = reaper.gmem_read(2)
open_ui()

local function run()
  refresh_midi_devices(configured_ports_missing())

  if reaper.GetExtState(BRIDGE_SECTION, "show_ui") == "1" then
    reaper.SetExtState(BRIDGE_SECTION, "show_ui", "0", false)
    if not ui_open then open_ui() end
  end

  local requested = reaper.GetExtState(BRIDGE_SECTION, "request_bank")
  if requested ~= "" then
    reaper.SetExtState(BRIDGE_SECTION, "request_bank", "", false)
    local group = tonumber(requested)
    if group then select_bank(group) end
  end

  local requested_f = reaper.GetExtState(BRIDGE_SECTION, "request_fbutton")
  if requested_f ~= "" then
    reaper.SetExtState(BRIDGE_SECTION, "request_fbutton", "", false)
    local f = tonumber(requested_f)
    if f and f >= 1 and f <= 4 then
      send_command(0x12, f, true)
      pending_probe_at = reaper.time_precise() + PROBE_DELAY
    end
  end

  local requested_button = reaper.GetExtState(BRIDGE_SECTION, "request_button")
  if requested_button ~= "" then
    reaper.SetExtState(BRIDGE_SECTION, "request_button", "", false)
    local button = tonumber(requested_button)
    if button and button >= 0 and button <= 20 then
      send_command(0x13, button, true)
      pending_probe_at = reaper.time_precise() + PROBE_DELAY
    end
  end

  local incdec_hold = reaper.GetExtState(BRIDGE_SECTION, "incdec_hold")
  if incdec_hold == "inc" or incdec_hold == "dec" then
    local now = reaper.time_precise()
    local beat = tonumber(reaper.GetExtState(BRIDGE_SECTION, "incdec_beat")) or 0
    local started = tonumber(reaper.GetExtState(BRIDGE_SECTION, "incdec_started")) or now
    if started ~= last_incdec_started then
      last_incdec_started = started
      last_incdec_wheel_at = 0
      incdec_wheel_ticks = 0
    end
    local keys_down = incdec_captured_keys_down(started)
    local holding = false
    if keys_down == false then
      clear_incdec_hold()
    elseif keys_down == true then
      -- Key repeats stop when REAPER loses focus, and then it never sees the
      -- key-up either. Do not let the wheel run on in that case.
      local limit = beat > started and INCDEC_LOST_KEY_STALE or INCDEC_INITIAL_STALE
      if now - beat > limit then
        clear_incdec_hold()
      else
        holding = true
      end
    else
      local repeating = beat > started
      if beat ~= last_incdec_beat then
        if last_incdec_beat > 0 and beat > last_incdec_beat then
          local gap = beat - last_incdec_beat
          if gap < 0.20 then
            incdec_repeat_interval = gap
          end
        end
        last_incdec_beat = beat
      end
      local repeat_stale = incdec_repeat_interval * 2.5
      if repeat_stale < INCDEC_REPEAT_STALE_MIN then repeat_stale = INCDEC_REPEAT_STALE_MIN end
      if repeat_stale > INCDEC_REPEAT_STALE_MAX then repeat_stale = INCDEC_REPEAT_STALE_MAX end
      -- Before the wheel starts, a late repeat only pauses the hold. Clearing it
      -- there would turn the next repeat into a new press and restart the timer.
      local stale = INCDEC_INITIAL_STALE
      if repeating then
        stale = incdec_wheel_ticks > 0 and repeat_stale or INCDEC_LOST_KEY_STALE
      end
      if now - beat > stale then
        clear_incdec_hold()
      else
        holding = repeating and now - beat <= repeat_stale
      end
    end
    if holding and now - started >= INCDEC_HOLD_DELAY then
      local interval = incdec_wheel_ticks < INCDEC_WHEEL_SLOW_TICKS and INCDEC_WHEEL_SLOW_INTERVAL or INCDEC_WHEEL_FAST_INTERVAL
      if now - last_incdec_wheel_at >= interval then
        local detents = incdec_hold == "inc" and INCDEC_DETENTS_PER_TICK or -INCDEC_DETENTS_PER_TICK
        send_command(0x14, detents + 64, true)
        last_incdec_wheel_at = now
        incdec_wheel_ticks = incdec_wheel_ticks + 1
      end
    end
  end

  if reaper.GetExtState(BRIDGE_SECTION, "request_create_tracks") == "1" then
    reaper.SetExtState(BRIDGE_SECTION, "request_create_tracks", "", false)
    create_record_tracks()
  end

  if reaper.GetExtState(BRIDGE_SECTION, "request_create_control_track") == "1" then
    reaper.SetExtState(BRIDGE_SECTION, "request_create_control_track", "", false)
    create_control_track()
  end

  local bridge_tr = find_bridge_instance()
  if bridge_tr then
    if not bridge_input_index then
      route_current_bank_track()
    else
      arm_bridge_track(bridge_tr)
    end
  end

  if bridge_input_index then
    local events, max_seq = {}, last_event_seq

    for idx = 0, MAX_EVENTS_PER_SCAN - 1 do
      local seq, msg, ts, dev_idx = reaper.MIDI_GetRecentInputEvent(idx)
      if seq == 0 then break end
      if seq > last_event_seq then
        if seq > max_seq then max_seq = seq end
        if msg and #msg >= 3 then
          local device = dev_idx & 0xFFFF
          if not assigned_input_indices[device] and (vmk_index == nil or device == vmk_index) then
            events[#events + 1] = {seq = seq, msg = msg}
          end
        end
      end
    end

    for i = #events, 1, -1 do
      local msg = events[i].msg
      local status = msg:byte(1)
      local command = status & 0xF0
      local channel = (status & 0x0F) + 1

      if command == 0x90 and msg:byte(3) > 0 then
        local linear = current_bank * 16 + channel - 1
        if linear ~= last_followed_linear then
          last_followed_linear = linear
          send_command(0x02, linear, true)
          pending_probe_at = reaper.time_precise() + PROBE_DELAY
        end
      end
    end

    if max_seq > last_event_seq then last_event_seq = max_seq end

    if pending_probe_at and reaper.time_precise() >= pending_probe_at then
      send_command(0x01, 0, false)
      pending_probe_at = nil
    end
  end

  local rx_seq = reaper.gmem_read(2)
  if rx_seq ~= last_rx_seq then
    last_rx_seq = rx_seq
    local len = math.floor(reaper.gmem_read(3) + 0.5)
    if len > 0 and len <= 256 then decode_reply(len) end
  end

  draw_ui()
  reaper.defer(run)
end

run()
