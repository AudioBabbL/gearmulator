-- SC-8850 Navigator: Previous Instrument
local source = debug.getinfo(1, "S").source
if source:sub(1, 1) == "@" then source = source:sub(2) end
local folder = source:match("^(.*[/\\])") or ""
local run = dofile(folder .. "lib/SC8850_Navigator_Core.lua")
run("previous_instrument")
