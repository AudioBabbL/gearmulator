-- Reopen the 88emu Part Bridge UI while the bridge toggle is running.
-- Closing the UI does not stop the bridge; this action brings the UI back.

local BRIDGE_SECTION = "88emu_part_bridge"

if reaper.GetExtState(BRIDGE_SECTION, "running") ~= "1" then
  reaper.ShowMessageBox(
    "The 88emu Part Bridge is not running.\n\nStart it with the Part Bridge toggle action first.",
    "88emu Part Bridge",
    0)
  return
end

reaper.SetExtState(BRIDGE_SECTION, "show_ui", "1", false)
