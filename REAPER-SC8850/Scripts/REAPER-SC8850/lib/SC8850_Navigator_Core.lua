-- Roland Sound Canvas SC-8850 Navigator core for REAPER.
-- Loads its instrument/variation database from SC8850_InstrumentData.lua.
-- Bank/program changes are sent on the MIDI channel of the currently selected
-- 88emu front-panel part. Each shortcut reads the Part Bridge cache, sends MIDI,
-- and exits so keyboard hold/repeat can run the same action again immediately.

local SECTION = "SC8850_Navigator"
local BRIDGE_SECTION = "88emu_part_bridge"
local DATA_FILE = "SC8850_InstrumentData.lua" -- swap this for another map's data file later
local GMEM_NAME = "88emu_part_bridge"

local function fail(message)
  reaper.ShowMessageBox(message, "SC-8850 Navigator", 0)
end

local function script_folder()
  local source = debug.getinfo(1, "S").source
  if source:sub(1, 1) == "@" then source = source:sub(2) end
  return source:match("^(.*[/\\])") or ""
end

local function find_output_device(group)
  group = group or 0
  local port_name = reaper.GetExtState(BRIDGE_SECTION, "bank_port_" .. tostring(group))
  if not port_name or port_name == "" then
    port_name = reaper.GetExtState(BRIDGE_SECTION, "midi_port_name")
  end
  if not port_name or port_name == "" then
    return nil, "Start the 88emu Part Bridge and choose a MIDI port for this bank in its UI."
  end

  local saved_index = tonumber(reaper.GetExtState(BRIDGE_SECTION, "bank_output_" .. tostring(group)))
  if not saved_index and group == 0 then
    saved_index = tonumber(reaper.GetExtState(BRIDGE_SECTION, "midi_output_index"))
  end
  if saved_index then
    local ok, name = reaper.GetMIDIOutputName(saved_index, "")
    if ok and name:lower() == port_name:lower() then
      return saved_index
    end
  end

  reaper.midi_init(-1, -1)
  local count = math.max(reaper.GetNumMIDIOutputs() or 0, reaper.GetMaxMidiOutputs() or 0)
  for i = 0, count - 1 do
    local ok, name = reaper.GetMIDIOutputName(i, "")
    if ok and name:lower() == port_name:lower() then
      return i
    end
  end

  return nil, "REAPER cannot find MIDI output '" .. port_name .. "'.\n\nEnable it under Preferences > Audio > MIDI Devices, then choose it in the 88emu Part Bridge UI."
end

local function load_map(folder)
  local path = folder .. DATA_FILE
  local ok, data = pcall(dofile, path)
  if not ok then
    return nil, "Could not load instrument data:\n" .. path .. "\n\n" .. tostring(data)
  end
  if type(data) ~= "table" or type(data.instruments) ~= "table" then
    return nil, "The data file does not return the expected Lua table:\n" .. path
  end
  if type(data.map_name) ~= "string" or type(data.map_lsb) ~= "number" then
    return nil, "The data file must define map_name and map_lsb."
  end

  local instrument_numbers = {}
  for instrument, entry in pairs(data.instruments) do
    if type(instrument) == "number" and type(entry) == "table"
      and type(entry.name) == "string" and type(entry.variations) == "table" then
      local variation_list = {}
      for variation, name in pairs(entry.variations) do
        if type(variation) == "number" and variation >= 0 and variation <= 127
          and type(name) == "string" then
          variation_list[#variation_list + 1] = variation
        end
      end
      table.sort(variation_list)
      if #variation_list > 0 then
        entry.variation_list = variation_list
        instrument_numbers[#instrument_numbers + 1] = instrument
      end
    end
  end
  table.sort(instrument_numbers)

  if #instrument_numbers == 0 then
    return nil, "No usable instruments were found in " .. path
  end

  return {
    map_name = data.map_name,
    map_lsb = data.map_lsb,
    instruments = data.instruments,
    instrument_numbers = instrument_numbers,
    source = data.source or "Unspecified"
  }
end

local function find_index(list, value)
  for i, v in ipairs(list) do
    if v == value then return i end
  end
  return nil
end

local function wrap_index(idx, count, delta)
  return ((idx - 1 + delta) % count) + 1
end

local function gmem_byte(index)
  return math.floor(reaper.gmem_read(index) + 0.5)
end

local function part_name(group, part)
  return string.char(65 + group) .. string.format("%02d", part)
end

local function selected_from_linear(linear)
  if not linear or linear < 0 or linear > 63 then return nil end
  local group = math.floor(linear / 16)
  local part = (linear % 16) + 1
  return {
    linear = linear,
    group = group,
    part = part,
    channel = part, -- within a group, part 01-16 uses MIDI channel 1-16
    name = part_name(group, part)
  }
end

local function parse_selected_reply()
  local len = gmem_byte(3)
  if len ~= 11 then return nil end
  if gmem_byte(100) ~= 0xF0 or gmem_byte(101) ~= 0x7D or gmem_byte(102) ~= 0x54
    or gmem_byte(103) ~= 0x75 or gmem_byte(104) ~= 0x53 or gmem_byte(105) ~= 0x60
    or gmem_byte(110) ~= 0xF7 then
    return nil
  end

  local cmd = gmem_byte(106)
  if cmd ~= 0x01 and cmd ~= 0x05 then return nil end

  local linear = gmem_byte(107)
  local group = gmem_byte(108)
  local part = gmem_byte(109)
  if linear > 63 or group > 3 or part < 1 or part > 16 then return nil end
  if linear ~= group * 16 + part - 1 then return nil end

  return selected_from_linear(linear)
end

local function request_part_probe()
  reaper.gmem_attach(GMEM_NAME)
  local seq = gmem_byte(0) + 1
  if seq > 2000000000 then seq = 1 end
  reaper.gmem_write(10, 0x05) -- probe selected part and current tone
  reaper.gmem_write(11, 0)
  reaper.gmem_write(12, 0)
  reaper.gmem_write(0, seq)
end

local function current_selected_part()
  reaper.gmem_attach(GMEM_NAME)
  local selected = parse_selected_reply()
  if selected then
    reaper.SetExtState(SECTION, "last_linear", tostring(selected.linear), false)
    return selected
  end

  -- Keep cycling possible if the cache is briefly empty, using the last known part.
  return selected_from_linear(tonumber(reaper.GetExtState(SECTION, "last_linear")))
end

local function state_key(prefix, linear)
  return prefix .. "_" .. tostring(linear)
end

local function read_live_tone(linear)
  reaper.gmem_attach(GMEM_NAME)
  if gmem_byte(6) ~= 1 then return nil end
  if gmem_byte(9) ~= linear then return nil end

  local variation = gmem_byte(7)
  local instrument = gmem_byte(8)
  if instrument < 1 or instrument > 128 or variation > 127 then return nil end
  return instrument, variation
end

local function load_part_state(map, linear)
  local instrument = tonumber(reaper.GetExtState(SECTION, state_key("instrument", linear)))
  local variation = tonumber(reaper.GetExtState(SECTION, state_key("variation", linear)))
  local live_instrument, live_variation = read_live_tone(linear)
  local last_send = tonumber(reaper.GetExtState(SECTION, "last_send_time")) or 0
  local recent_send = last_send > 0 and (reaper.time_precise() - last_send) < 0.30

  -- Prefer the synth's current tone unless a shortcut was just sent and the
  -- live cache may still be one probe behind.
  if live_instrument and (not instrument or not recent_send) then
    instrument = live_instrument
    variation = live_variation
  end

  if not instrument or not map.instruments[instrument]
    or not map.instruments[instrument].variation_list
    or #map.instruments[instrument].variation_list == 0 then
    instrument = map.instruments[1] and 1 or map.instrument_numbers[1]
  end

  local current = map.instruments[instrument]
  if not variation or not current.variations[variation] then
    variation = current.variations[0] and 0 or current.variation_list[1]
  end

  return instrument, variation, current
end

local function save_part_state(linear, instrument, variation)
  -- Persist, but keep the write cheap enough for key-repeat.
  reaper.SetExtState(SECTION, state_key("instrument", linear), tostring(instrument), true)
  reaper.SetExtState(SECTION, state_key("variation", linear), tostring(variation), true)
  reaper.SetExtState(SECTION, "last_send_time", tostring(reaper.time_precise()), false)
  reaper.gmem_attach(GMEM_NAME)
  reaper.gmem_write(6, 1)
  reaper.gmem_write(7, variation)
  reaper.gmem_write(8, instrument)
  reaper.gmem_write(9, linear)
end

local function send_selection(output_index, midi_channel, map_lsb, instrument, variation)
  local channel_zero_based = midi_channel - 1
  local cc_status = 0xB0 + channel_zero_based
  local pc_status = 0xC0 + channel_zero_based
  local mode = 16 + output_index -- 16 = hardware output 0, 17 = output 1, etc.

  -- Roland's documented order: CC0 (variation), CC32 (map), then Program Change.
  reaper.StuffMIDIMessage(mode, cc_status, 0, variation)
  reaper.StuffMIDIMessage(mode, cc_status, 32, map_lsb)
  reaper.StuffMIDIMessage(mode, pc_status, instrument - 1, 0)
end

local function apply_action(action, map, output_index, selected)
  local instrument, variation, current = load_part_state(map, selected.linear)

  if action == "next_instrument" or action == "previous_instrument" then
    local idx = find_index(map.instrument_numbers, instrument) or 1
    if action == "next_instrument" then
      idx = wrap_index(idx, #map.instrument_numbers, 1)
    else
      idx = wrap_index(idx, #map.instrument_numbers, -1)
    end
    instrument = map.instrument_numbers[idx]
    current = map.instruments[instrument]
    -- Every instrument change starts at Capital (variation 000),
    -- regardless of the variation selected on the previous instrument.
    variation = 0
  elseif action == "next_variation" or action == "previous_variation" then
    current = map.instruments[instrument]
    local idx = find_index(current.variation_list, variation) or 1
    if action == "next_variation" then
      idx = wrap_index(idx, #current.variation_list, 1)
    else
      idx = wrap_index(idx, #current.variation_list, -1)
    end
    variation = current.variation_list[idx]
  elseif action == "initialize" then
    instrument = map.instruments[1] and 1 or map.instrument_numbers[1]
    current = map.instruments[instrument]
    variation = current.variations[0] and 0 or current.variation_list[1]
  else
    fail("Unknown navigator action: " .. tostring(action))
    return
  end

  send_selection(output_index, selected.channel, map.map_lsb, instrument, variation)
  save_part_state(selected.linear, instrument, variation)
end

return function(action)
  local folder = script_folder()
  local map, map_error = load_map(folder)
  if not map then fail(map_error); return end

  local selected = current_selected_part()
  if not selected then
    request_part_probe()
    fail("Could not read the selected 88emu part.\n\nStart the 88emu Part Bridge, choose the MIDI port for each bank in its UI, and keep the Part Bridge track armed and monitored.\n\n88emu MIDI out must return on a port that track is listening to. With A/B/C/D send ports, that return port is usually 88emu's MIDI out, not the bank send port.")
    return
  end

  local output_index, output_error = find_output_device(selected.group)
  if output_index == nil then fail(output_error); return end

  apply_action(action, map, output_index, selected)
  request_part_probe() -- refresh the cache for the next key-repeat without waiting
end
