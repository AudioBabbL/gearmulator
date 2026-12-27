# Gearmulator SC-8850 / 88emuPlayer

This fork builds the 88emuPlayer standalone for Windows and Linux and adds REAPER control of an emulated SC-8850. 88emuPlayer runs the original Sound Canvas firmware from your own ROMs; the included scripts select parts, change instruments, and keep four MIDI banks in sync with the SC-8850 front panel.

ROMs are not included. 88emuPlayer can load other Sound Canvas and related devices, but the REAPER scripts in this fork are for the SC-8850 only.

Setup details for the player itself are in [doc/readme/88emuPlayer.md](doc/readme/88emuPlayer.md). The original Gearmulator project is [dsp56300/gearmulator](https://github.com/dsp56300/gearmulator).

## Setup

Follow these steps in order.

### 1. Put the SC-8850 ROMs in place

88emuPlayer looks for ROMs in its data folder and every subfolder:

- Windows: `Documents\The Usual Suspects\88emuPlayer`
- macOS: `~/Documents/The Usual Suspects/88emuPlayer`
- Linux: `~/.local/share/The Usual Suspects/88emuPlayer`

A subfolder such as `roms/sc8850` is fine. Files are identified by content, so the names can vary. A complete SC-8850 set needs:

- CPU / internal ROM
- program ROM
- data ROM
- wave ROM (one 32 MiB image, or two 16 MiB images)

Start 88emuPlayer and choose SC-8850. If a file is missing, the device selector lists the required sizes. Other device ROMs can sit in the same folder; they are ignored while SC-8850 is selected.

### 2. Create the virtual MIDI ports

**Windows:** use loopMIDI or another virtual MIDI driver. Create five ports:

| Port | Role |
| --- | --- |
| `sc8850-A` | 88emu MIDI input for part group A |
| `sc8850-B` | 88emu MIDI input for part group B |
| `sc8850-C` | 88emu MIDI input for part group C |
| `sc8850-D` | 88emu MIDI input for part group D |
| `sc8850-output` | 88emu MIDI output, the reply channel |

**Linux:** for independent A/B/C/D MIDI ports, use JACK virtual MIDI ports. ALSA in REAPER only supports one virtual MIDI port. 88emuPlayer can publish JACK ports named `88emu:MIDI IN A` through `88emu:MIDI IN D` when a JACK server is running.

Any names work, as long as you pick the same names later.

### 3. Point 88emu at those ports

In 88emuPlayer, open **Settings → MIDI**.

On Windows, assign each bank port to its part group and set Output to the reply port:

![Windows 88emuPlayer MIDI settings](REAPER-SC8850/Example-88emu-MIDI-io.png)

On Linux, assign the four REAPER or JACK outputs to banks A–D, set Output to the REAPER MIDI input, and leave **Enable Virtual Port** on if you want 88emu to publish its own ports:

![Linux 88emuPlayer MIDI settings](REAPER-SC8850/Example-88emu-MIDI_Linux.png)

The SC-8850 has four MIDI inputs and one MIDI output. Leave the device on SC-8850 and wait until it has finished booting.

### 4. Enable the ports in REAPER

Open **Options → Preferences → Audio → MIDI Devices**.

Enable the four bank ports as MIDI outputs, and the reply port as a MIDI input. Also enable the MIDI input you will play from, for example a USB keyboard or Virtual MIDI Keyboard.

The four bank ports only need to be REAPER outputs. 88emu hears them as its MIDI inputs. The reply port only needs to be a REAPER input. REAPER hears 88emu's MIDI output there.

If a port was created after REAPER started, enable it in this list. A full REAPER restart is not required.

### 5. Install the scripts and JSFX

The [`REAPER-SC8850`](REAPER-SC8850) folder is laid out so two subfolders can be copied into a REAPER resource directory:

- `Scripts/REAPER-SC8850` — Lua actions and the `lib` folder they use
- `Effects/REAPER-SC8850` — `SC8850_Part_Bridge.jsfx`

In REAPER, choose **Options → Show REAPER resource path in explorer/finder**. That directory already has Scripts and Effects folders.

1. Copy this package's `Scripts` folder into the resource directory.
2. Copy this package's `Effects` folder into the same resource directory.
3. If REAPER was already open, refresh the FX list, or restart REAPER, so it sees the new JSFX.

In REAPER, open the Actions window, choose **New action → Load ReaScript**, and load these files from `Scripts/REAPER-SC8850/`:

- `SC8850_Part_Bridge.lua`
- `SC8850_Part_Bridge_ShowUI.lua`
- `SC8850_Part_Bridge_CreateControlTrack.lua`
- `SC8850_Part_Bridge_CreateRecordTracks.lua`
- `SC8850_Select_Bank_A.lua`
- `SC8850_Select_Bank_B.lua`
- `SC8850_Select_Bank_C.lua`
- `SC8850_Select_Bank_D.lua`
- `SC8850_Next_Instrument.lua`
- `SC8850_Previous_Instrument.lua`
- `SC8850_Next_Variation.lua`
- `SC8850_Previous_Variation.lua`

Do not load the files in `lib/`. The navigator actions call those.

### 6. Start the Part Bridge and assign the ports

Run `SC8850_Part_Bridge.lua`. The UI opens. The action is a toggle: run it again to stop the bridge. Closing the window only hides the UI; use `SC8850_Part_Bridge_ShowUI.lua` to bring it back.

In the Part Bridge UI:

1. Click the blue reply-input line and choose the 88emu output / reply port.
2. Click **A**, then click the green bank-output line and choose the bank A port.
3. Repeat for B, C, and D.
4. Click the orange play/record line and choose the keyboard or Virtual MIDI Keyboard input.

The reply input is 88emu's single MIDI output. The bank outputs are the four ports that feed 88emu. Switching A/B/C/D only changes which bank port the control track sends to.

### 7. Create the control track

With the bridge running, click **Create JSFX control track**, or run `SC8850_Part_Bridge_CreateControlTrack.lua`.

This finds or creates a track named `88emu Part Bridge`, adds the JSFX, listens on the reply input, and sends on the current bank output.

The control track is for communication with 88emu. It is not a playing or recording track. If REAPER records anything onto it, that material is only probe and reply data. You can ignore it or delete those items.

### 8. Create the MIDI recording tracks

Choose the playing input first, then click **Create 88emu MIDI recording tracks**, or run `SC8850_Part_Bridge_CreateRecordTracks.lua`.

This finds or creates four tracks, one per bank, each sending to that bank's MIDI port. Each track uses the chosen playing input. Only the selected bank's recording track is armed and monitored, so one keyboard does not play all four banks at once.

Below the create button, choose Default or one of the MIDI record modes: overdub, replace, touch-replace, or latch-replace.

Play on the recording tracks. Notes played back from those tracks still sound. They do not move the 88emu display. The panel follows Part Bridge select commands and live MIDI input seen by the bridge.

### 9. Assign shortcuts if needed

In the Actions window, select an action, click **Add** next to Shortcuts, and press the key you want.

Example numpad layout, Num Lock off:

![Example REAPER numpad assignments](REAPER-SC8850/Example-Reaper-NumPad-assign.png)

| Key | Action |
| --- | --- |
| Down | Next instrument |
| Up | Previous instrument |
| Right | Next variation |
| Left | Previous variation |
| Home | Bank A |
| PgUp | Bank B |
| End | Bank C |
| PgDn | Bank D |

The navigator sends bank and program changes to the selected part. A01 is MIDI channel 1 on bank A; D16 is MIDI channel 16 on bank D. Instrument changes start at variation 000. Previous from the first instrument or variation wraps to the last.

Keep the Part Bridge running while you use the navigator or bank shortcuts.

## Building 88emuPlayer

The default Gearmulator build can compile every device. For this fork, 88emu is enough:

```bash
cmake . -B temp/cmake_88emu -Dgearmulator_SYNTH_OSIRUS=OFF -Dgearmulator_SYNTH_OSTIRUS=OFF -Dgearmulator_SYNTH_VAVRA=OFF -Dgearmulator_SYNTH_GOLDFINGER=OFF -Dgearmulator_SYNTH_XENIA=OFF -Dgearmulator_SYNTH_NODALRED2X=OFF -Dgearmulator_SYNTH_JE8086=OFF -Dgearmulator_SYNTH_NOVA=OFF -Dgearmulator_SYNTH_JADE=OFF -Dgearmulator_SYNTH_SONIQVX=OFF -Dgearmulator_SYNTH_CANDYVERB=OFF -Dgearmulator_SYNTH_DIGISPACE=OFF -Dgearmulator_SYNTH_OL3S=OFF -Dgearmulator_SYNTH_SXX330=OFF
cmake --build temp/cmake_88emu --config Release --target 88emuplayer_Standalone
```

Windows and Linux standalone builds are the intended release packages. See the original [Gearmulator README](https://github.com/dsp56300/gearmulator) for the full device list, plugin formats, and compile options.
