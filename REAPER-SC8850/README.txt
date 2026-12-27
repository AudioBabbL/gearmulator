SC-8850 PART BRIDGE AND NAVIGATOR FOR REAPER
===========================================

This package connects 88emuPlayer, REAPER, and the SC-8850 front-panel
part selection. Follow the steps below in order.

With the Part Bridge running, set the MIDI channel on your keyboard or
Virtual MIDI Keyboard and play a note. The 88emu display follows that
channel on the current bank: channel 1 is part 01, channel 16 is part 16.

88emuPlayer can load other Sound Canvas and related ROMs. This set of
scripts is designed for the SC-8850 only. The navigator map, four MIDI
banks A/B/C/D, selected-part readout, and front-panel sync all assume an
SC-8850.

Get the modified binaries and REAPER scripts here:
https://github.com/AudioBabbL/gearmulator/releases/tag/88emu-sc8850


1. PUT THE SC-8850 ROMS IN PLACE
--------------------------------
88emuPlayer looks for ROMs in its data folder and every subfolder:

  Windows:  Documents\The Usual Suspects\88emuPlayer
  macOS:    ~/Documents/The Usual Suspects/88emuPlayer
  Linux:    ~/.local/share/The Usual Suspects/88emuPlayer

A subfolder such as roms\sc8850 is fine. The files are identified by
content, so the names can vary. A complete SC-8850 set needs:

  CPU / internal ROM
  program ROM
  data ROM
  wave ROM  (one 32 MiB image, or two 16 MiB images)

Start 88emuPlayer and choose SC-8850. If a file is missing, the device
selector lists the required sizes. Other device ROMs can sit in the same
folder; they are ignored while SC-8850 is selected.


2. CREATE THE VIRTUAL MIDI PORTS
--------------------------------
on Windows: Use loopMIDI or another virtual MIDI driver. Create five ports:

  sc8850-A         88emu MIDI input for part group A
  sc8850-B         88emu MIDI input for part group B
  sc8850-C         88emu MIDI input for part group C
  sc8850-D         88emu MIDI input for part group D
  sc8850-output    88emu MIDI output, the reply channel

on Linux, if you want independent a/b/c/d midi ports, you will most likely want to use JACK's virtual midi ports. ALSA in Reaper only supports one virtual midi port to my knowledge.

Any names work, as long as you pick the same names later. The five ports
above are only the names used in this setup.


3. POINT 88EMU AT THOSE PORTS
-----------------------------
In 88emuPlayer, open Settings > MIDI.

Windows example: assign sc8850-A/B/C/D to part groups A/B/C/D and set
Output to sc8850-output. See Example-88emu-MIDI-io.png

Linux example: assign the four REAPER or JACK outputs to banks A-D, set
Output to the REAPER MIDI input, and leave Enable Virtual Port on if
needed. See Example-88emu-MIDI_Linux.png

The SC-8850 has four MIDI inputs and one MIDI output. Leave the device
on SC-8850 and wait until it has finished booting.

While working in REAPER it helps to keep the 88emuPlayer window on top.
On Windows, a tool such as Microsoft PowerToys can pin it. On modern
Linux desktops this is usually built in, for example Alt+Space >
Always on Top.


4. ENABLE THE PORTS IN REAPER
-----------------------------
Open Options > Preferences > Audio > MIDI Devices.

Enable these as MIDI outputs:
  sc8850-A
  sc8850-B
  sc8850-C
  sc8850-D

Enable this as a MIDI input:
  sc8850-output

Also enable the MIDI input you will play from, for example a USB
keyboard or Virtual MIDI Keyboard.

The four bank ports only need to be REAPER outputs. 88emu hears them as
its MIDI inputs. The reply port only needs to be a REAPER input. REAPER
hears 88emu's MIDI output there.

If a port was created after REAPER started, enable it in this list. A
full REAPER restart is not required.


5. INSTALL THE SCRIPTS AND JSFX
-------------------------------
This folder is laid out so two subfolders can be copied into a REAPER
resource directory:

  Scripts\REAPER-SC8850   Lua actions and the lib folder they use
  Effects\REAPER-SC8850   SC8850_Part_Bridge.jsfx

In REAPER, choose Options > Show REAPER resource path in explorer/finder.
That directory already has Scripts and Effects folders.

  1. Copy this package's Scripts folder into the resource directory.
     The Lua files then live in:
       <REAPER resource path>\Scripts\REAPER-SC8850\
  2. Copy this package's Effects folder into the same resource
     directory. The JSFX then lives in:
       <REAPER resource path>\Effects\REAPER-SC8850\SC8850_Part_Bridge.jsfx
  3. If REAPER was already open, refresh the FX list, or restart REAPER,
     so it sees the new JSFX.

Keep README.txt here. Do not copy it into Scripts or Effects.

In REAPER, open the Actions window, choose New action > Load ReaScript,
and load these files from Scripts\REAPER-SC8850\:

  SC8850_Part_Bridge.lua
  SC8850_Part_Bridge_ShowUI.lua
  SC8850_Part_Bridge_CreateControlTrack.lua
  SC8850_Part_Bridge_CreateRecordTracks.lua
  SC8850_Select_Bank_A.lua
  SC8850_Select_Bank_B.lua
  SC8850_Select_Bank_C.lua
  SC8850_Select_Bank_D.lua
  SC8850_Next_Instrument.lua
  SC8850_Previous_Instrument.lua
  SC8850_Next_Variation.lua
  SC8850_Previous_Variation.lua

Do not load the files in lib\. The navigator actions call those.


6. START THE PART BRIDGE AND ASSIGN THE PORTS
---------------------------------------------
Run SC8850_Part_Bridge.lua. The UI opens. The action is a toggle: run it
again to stop the bridge. Closing the window only hides the UI; use
SC8850_Part_Bridge_ShowUI.lua to bring it back.

In the Part Bridge UI:

  1. Click the blue reply-input line and choose sc8850-output.
  2. Click A, then click the green bank-output line and choose sc8850-A.
  3. Repeat for B, C, and D with sc8850-B, sc8850-C, and sc8850-D.
  4. Click the orange play/record line and choose the keyboard or
     Virtual MIDI Keyboard input.

The orange input is the live playing source the bridge watches. Change
its MIDI channel, then play a note. The 88emu front panel selects the
matching part on the current bank.

The reply input is 88emu's single MIDI output. The bank outputs are the
four ports that feed 88emu. Switching A/B/C/D only changes which bank
port the control track sends to.


7. CREATE THE CONTROL TRACK
---------------------------
With the bridge running, click Create JSFX control track, or run
SC8850_Part_Bridge_CreateControlTrack.lua.

This finds or creates a track named 88emu Part Bridge, adds the JSFX,
listens on the reply input, and sends on the current bank output.

The control track is for communication with 88emu. It is not a playing
or recording track. If REAPER records anything onto it, that material is
only probe and reply data. You can ignore it or delete those items.


8. CREATE THE MIDI RECORDING TRACKS
-----------------------------------
Choose the playing input first, then click Create 88emu MIDI recording
tracks, or run SC8850_Part_Bridge_CreateRecordTracks.lua.

This finds or creates four tracks:

  88emu MIDI A  -> output sc8850-A
  88emu MIDI B  -> output sc8850-B
  88emu MIDI C  -> output sc8850-C
  88emu MIDI D  -> output sc8850-D

Each track uses the chosen playing input. Only the selected bank's
recording track is armed and monitored, so one keyboard does not play
all four banks at once. Bank changes in the UI or from the bank actions
update that arming.

Below the create button, choose Default or one of the MIDI record modes:
overdub, replace, touch-replace, or latch-replace.

Play a note on the keyboard or Virtual MIDI Keyboard. The 88emu display
moves to the part that matches that MIDI channel on the selected bank.
Notes played back from the recording tracks still sound. They do not
move the 88emu display.


9. ASSIGN SHORTCUTS IF NEEDED
-----------------------------
In the Actions window, select an action, click Add next to Shortcuts,
and press the key you want.

Example numpad layout, Num Lock off.
See Example-Reaper-NumPad-assign.png

  Down     SC8850_Next_Instrument.lua
  Up       SC8850_Previous_Instrument.lua
  Right    SC8850_Next_Variation.lua
  Left     SC8850_Previous_Variation.lua
  Home     SC8850_Select_Bank_A.lua
  PgUp     SC8850_Select_Bank_B.lua
  End      SC8850_Select_Bank_C.lua
  PgDn     SC8850_Select_Bank_D.lua

The navigator sends bank and program changes to the selected part.
A01 is MIDI channel 1 on bank A; D16 is MIDI channel 16 on bank D.
Instrument changes start at variation 000. Previous from the first
instrument or variation wraps to the last.

Keep the Part Bridge running while you use the navigator or bank
shortcuts.


10. IN PRACTICE
---------------
This workflow is a good way to record MIDI parts on the fly while
selecting different parts and sounds from 88emu.

In the current setup, those takes land in one MIDI item per bank. Each
item holds multichannel MIDI for that bank.

If individual MIDI channels are needed afterwards, use REAPER's Explode
item function.

If certain parts should be dropped, or edited on their own before
exploding, open the MIDI editor and choose Filter. Filter by channel so
only those notes appear.

The current limitation is freeze or print of the MIDI audio. 88emuPlayer
runs as a standalone, so that REAPER freeze/print path is not available.

A possible later development is an automation system that solo-renders
individual MIDI parts from 88emu through its Render to WAV function.


FILES
-----
README.txt / README.md             this setup guide
Example-88emu-MIDI-io.png          Windows MIDI settings
Example-88emu-MIDI_Linux.png       Linux MIDI settings
Example-Reaper-NumPad-assign.png   example shortcuts

Scripts\REAPER-SC8850\             user actions, copy into the REAPER
                                   Scripts folder
Scripts\REAPER-SC8850\lib\         navigator engine and instrument data

Effects\REAPER-SC8850\             SC8850_Part_Bridge.jsfx, copy into the
                                   REAPER Effects folder
