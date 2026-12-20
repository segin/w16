# w16 MCI waveform audio driver (`MCIWAVE.DRV`, module `MCIWAVE`)

w16's own MCI driver for the `waveaudio` device type, in place of
Windows 3.1's `MCIWAVE.DRV` (`SYSTEM.INI [mci] WaveAudio=mciwave.drv 4`,
`WIN.INI [mci extensions] wav=waveaudio`). It plays, records, edits and
saves RIFF WAVE files through the low-level wave functions, for Media
Player and any program that uses MCI strings or commands.

`mciwave.c`, `mwentry.asm`, `mciwave.rc`, `mciwave.lnk`; `make` builds
`build/dos/MCIWAVE.DRV` and the install tree's `SYSTEM\MCIWAVE.DRV`. Its
command table is `tools/mkmcitab.py`'s waveaudio one, under the name
3.1's driver loads (`mciwave`).

Sources: the Multimedia Programmer's Guide (the MCI commands, parameter
blocks and flags), the Multimedia DDK (installable and MCI drivers, the
MCI helper functions), the RIFF WAVE format. Everything a caller can see
was observed on Windows 3.1's driver with the MCI probe behind the logging
driver MDSC1 (`tests/mmsystem/mci/wave1.txt`, `wave2.txt`); Microsoft's
file was never disassembled. The behaviour taken over is listed at the
top of `mciwave.c`.

## How it works

The element is held in memory: the samples in one global block. Each
device with an element has a task (`mmTaskCreate`) that the wave devices
call back (`CALLBACK_TASK`): it refills a play buffer or stores a recorded
one as it comes back, and ends the play or recording with the last one.
Buffers are one second each, as many as the buffer seconds (2 to 9,
default 4; `open ... buffer n`, or the number on the `[mci]` line, which
Control Panel's Drivers, Setup..., sets). As on 3.1, a recording keeps the
buffers that came back full; record `insert` is refused.

## Verified

`tests/mmsystem/mcidrv.sh` (boot-test case `mcidrv`): both scripts with
Windows 3.1's driver and with this one, on Microsoft's MMSYSTEM and Sound
Blaster driver: the MCI answers, the parameter blocks the driver fills,
the notifications identical.

## Not verified / not done

- Formats other than PCM: kept and handed to the wave devices as they
  are; not tried.
- `status level` outside a recording (0 here), record `insert` in other
  states, a seek during a play (notified as aborted here).
- How 3.1's driver streams long files from disk: this one reads the whole
  file into memory.
- 386 Enhanced mode.
