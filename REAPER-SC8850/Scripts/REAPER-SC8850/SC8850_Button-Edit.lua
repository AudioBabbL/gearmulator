-- SC-8850: Pulse EDIT. Requires the Part Bridge toggle to be running.
-- This is a real panel EDIT press: enter or leave the edit pages.
local BRIDGE_SECTION = "88emu_part_bridge"
if reaper.GetExtState(BRIDGE_SECTION, "running") ~= "1" then
  reaper.ShowMessageBox("Start the 88emu Part Bridge first.", "88emu Part Bridge", 0)
  return
end
reaper.SetExtState(BRIDGE_SECTION, "request_button", "0", false)
