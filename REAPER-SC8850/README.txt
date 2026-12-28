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

Get the modified emu88Player win/linux binaries and REAPER scripts here:
https://github.com/AudioBabbL/gearmulator/releases/tag/88emu-sc8850


1. PUT THE SC-8850 ROMS IN PLACE
--------------------------------
88emuPlayer looks for ROMs in its data folder and every subfolder:

  Windows:  Documents\The Usual Suspects\88emuPlayer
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
Windows: use loopMIDI or another virtual MIDI driver. Create five ports:

  sc8850-A         88emu MIDI input for part group A
  sc8850-B         88emu MIDI input for part group B
  sc8850-C         88emu MIDI input for part group C
  sc8850-D         88emu MIDI input for part group D
  sc8850-output    88emu MIDI output, the reply channel

Linux: for independent A/B/C/D MIDI ports, use JACK virtual MIDI ports.
ALSA in REAPER only supports one virtual MIDI port.

Any names work, as long as you pick the same names later.


3. POINT 88EMU AT THOSE PORTS
-----------------------------
In 88emuPlayer, open Settings > MIDI.

Windows:
See Example-88emu-MIDI-io.png

Linux:
See Example-88emu-MIDI_Linux.png

The SC-8850 has four MIDI inputs and one MIDI output. Leave the device
on SC-8850 and wait until it has finished booting.

While working in REAPER it helps to keep the 88emuPlayer window on top.
On Windows, a tool such as Microsoft PowerToys can pin it. On modern
Linux desktops this is usually built in, for example Alt+Space >
Always on Top.


4. ENABLE THE PORTS IN REAPER
-----------------------------
Open Options > Preferences > Audio > MIDI Devices.

Enable the four bank ports as MIDI outputs, and the reply port as a MIDI
input. Also enable the MIDI input you will play from, for example a USB
keyboard or Virtual MIDI Keyboard.

The four bank ports only need to be REAPER outputs. 88emu hears them as
its MIDI inputs. The reply port only needs to be a REAPER input.

If a port was created after REAPER started, enable it in this list. A
full REAPER restart is not required.


5. INSTALL THE SCRIPTS AND JSFX
-------------------------------
This folder is laid out so two subfolders can be copied into a REAPER
resource directory:

  Scripts\REAPER-SC8850   Lua actions and the lib folder they use
  Effects\REAPER-SC8850   SC8850_Part_Bridge.jsfx

In REAPER, choose Options > Show REAPER resource path in explorer/finder.

  1. Copy this package's Scripts folder into the resource directory.
  2. Copy this package's Effects folder into the same resource
     directory.
  3. If REAPER was already open, refresh the FX list, or restart REAPER.

Keep the README files here. Do not copy them into Scripts or Effects.

In REAPER, open the Actions window, choose New action > Load ReaScript,
and load every .lua file in Scripts\REAPER-SC8850\. Leave the files in
lib\ unloaded. The actions call those.


6. START THE PART BRIDGE AND ASSIGN THE PORTS
---------------------------------------------
Run SC8850_Part_Bridge.lua. The UI opens. The action is a toggle: run it
again to stop the bridge. Closing the window only hides the UI; use
SC8850_Part_Bridge_ShowUI.lua to bring it back.

In the Part Bridge UI:

  1. Click the blue reply-input line and choose the 88emu output / reply
     port.
  2. Click A, then click the green bank-output line and choose the
     bank A port.
  3. Repeat for B, C, and D.
  4. Click the orange play/record line and choose the keyboard or
     Virtual MIDI Keyboard input.

The orange input is the live playing source the bridge watches. Change
its MIDI channel, then play a note. The 88emu front panel selects the
matching part on the current bank.


7. CREATE THE CONTROL TRACK
---------------------------
With the bridge running, click Create JSFX control track, or run
SC8850_Part_Bridge_CreateControlTrack.lua.

This finds or creates a track named 88emu Part Bridge, adds the JSFX,
listens on the reply input, and sends on the current bank output.

The control track is for communication with 88emu. If REAPER records
anything onto it, that material is only probe and reply data. You can
ignore it or delete those items.


8. CREATE THE MIDI RECORDING TRACKS
-----------------------------------
Choose the playing input first, then click Create 88emu MIDI recording
tracks, or run SC8850_Part_Bridge_CreateRecordTracks.lua.

This finds or creates four tracks, one per bank. Only the selected
bank's recording track is armed and monitored.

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

The SC8850_Button-* scripts press the matching keys on the 88emu front
panel:

  SC8850_Button-F1                F1
  SC8850_Button-F2                F2
  SC8850_Button-F3                F3
  SC8850_Button-F4                F4
  SC8850_Button-Edit              EDIT
  SC8850_Button-Effects           EFFECTS
  SC8850_Button-Var               VARIATION / Down
  SC8850_Button-Inst              INSTRUMENT / Up
  SC8850_Button-Dec               DEC
  SC8850_Button-Inc               INC

F1-F4 are the bank tabs on the play page, and the page keys in EDIT and
EFFECTS. A tap of INC or DEC is one panel step. Holding the shortcut
for 500 ms then streams VALUE-wheel detents, which the firmware steps
faster than a held INC/DEC switch. Stepping stops when the shortcut is
released. With the js_ReaScriptAPI extension installed, the scripts
read the real key state, so the stop is quicker and fast repeated taps
are told apart from a hold.

These instrument and variation scripts are extra convenience actions.
The example numpad layout below uses them for next and previous
instrument and variation. The same jobs are also available from the
panel-button scripts: INSTRUMENT/Up and VARIATION/Down.

  SC8850_Next_Instrument          Next instrument
  SC8850_Previous_Instrument      Previous instrument
  SC8850_Next_Variation           Next variation
  SC8850_Previous_Variation       Previous variation

The MIDI bank A-D scripts switch the Part Bridge to that bank. A note
on a MIDI channel then plays the part in that bank, so the sound
changes with the bank. They also arm that bank's recording track in
REAPER.

  SC8850_Select_Bank_A            MIDI bank A
  SC8850_Select_Bank_B            MIDI bank B
  SC8850_Select_Bank_C            MIDI bank C
  SC8850_Select_Bank_D            MIDI bank D

Example numpad layout, Num Lock off.
See Example-Reaper-NumPad-assign.png

  Down     Next instrument
  Up       Previous instrument
  Right    Next variation
  Left     Previous variation
  Home     Bank A
  PgUp     Bank B
  End      Bank C
  PgDn     Bank D
  F1       SC-8850 F1
  F2       SC-8850 F2
  F3       SC-8850 F3
  F4       SC-8850 F4

Keep the Part Bridge running while you use these shortcuts.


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
README.md / README.txt             this setup guide
Example-88emu-MIDI-io.png          Windows MIDI settings
Example-88emu-MIDI_Linux.png       Linux MIDI settings
Example-Reaper-NumPad-assign.png   example shortcuts
Scripts\REAPER-SC8850\             user actions
Scripts\REAPER-SC8850\lib\         navigator engine, instrument data,
                                   INC/DEC hold helper
Effects\REAPER-SC8850\             SC8850_Part_Bridge.jsfx
