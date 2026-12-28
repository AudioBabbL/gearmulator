-- SC-8850: INC. Requires the Part Bridge toggle to be running.
-- A tap pulses the panel INC switch. Holding the shortcut turns the VALUE wheel up.
local source = debug.getinfo(1, "S").source
if source:sub(1, 1) == "@" then source = source:sub(2) end
local folder = source:match("^(.*[/\\])") or ""
local press = dofile(folder .. "lib/SC8850_IncDec_Hold.lua")
press("inc", 13, (select(8, reaper.get_action_context())))
