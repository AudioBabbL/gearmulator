-- Create or refresh the 88emu Part Bridge JSFX control track.
-- Requires the Part Bridge toggle to be running.

local BRIDGE_SECTION = "88emu_part_bridge"

if reaper.GetExtState(BRIDGE_SECTION, "running") ~= "1" then
  reaper.ShowMessageBox("Start the 88emu Part Bridge first.", "88emu Part Bridge", 0)
  return
end

reaper.SetExtState(BRIDGE_SECTION, "request_create_control_track", "1", false)
