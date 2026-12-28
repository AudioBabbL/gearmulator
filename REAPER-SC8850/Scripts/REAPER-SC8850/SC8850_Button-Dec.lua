-- SC-8850: DEC. Requires the Part Bridge toggle to be running.
-- A tap pulses the panel DEC switch. Holding the shortcut turns the VALUE wheel down.
local source = debug.getinfo(1, "S").source
if source:sub(1, 1) == "@" then source = source:sub(2) end
local folder = source:match("^(.*[/\\])") or ""
local press = dofile(folder .. "lib/SC8850_IncDec_Hold.lua")
press("dec", 12, (select(8, reaper.get_action_context())))
