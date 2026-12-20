# w16 MCI MIDI sequencer driver (`MCISEQ.DRV`, module `MCISEQ`)

w16's own MCI driver for the `sequencer` device type, in place of
Windows 3.1's `MCISEQ.DRV` (`SYSTEM.INI [mci] Sequencer=mciseq.drv`,
`WIN.INI [mci extensions] mid=sequencer`, `rmi=sequencer`). It plays
Standard MIDI Files (format 0 and 1, PPQN or SMPTE division, also inside
a RIFF RMID form) through the MIDI Mapper or a MIDI output device.

`mciseq.c`, `mstimer.c` (the timer callback, in a fixed segment),
`msentry.asm`, `mciseq.rc`, `mciseq.lnk`; `make` builds
`build/dos/MCISEQ.DRV` and the install tree's `SYSTEM\MCISEQ.DRV`.

Sources: the Multimedia Programmer's Guide (the MCI commands and the
sequencer's flags and values), the Multimedia DDK, the Standard MIDI File
1.0 format and the RIFF RMID form. Everything a caller can see was
observed on Windows 3.1's driver with the MCI probe behind the logging
driver MDSC2 (`tests/mmsystem/mci/seq1.txt`, `seq2.txt`); Microsoft's file
was never disassembled. The behaviour taken over is listed at the top of
`mciseq.c`.

## How it works

At open the file is read whole, its tracks merged into one time-ordered
list of events, and a tempo map made (tempo meta events) for turning
ticks into milliseconds, song pointers (sixteenth notes) and SMPTE times.
Each device has a task (`mmTaskCreate`): it sends the events that are due
as short messages (system exclusive as long ones) and sets a one-shot
multimedia timer for the next, whose callback only wakes the task. A play
from a position first sends the channel messages before it other than
notes (programs, controllers, pitch bend). Stopping sends sustain off on
every channel, note off for each note still sounding, and closes the port
(3.1 opens the port when a play starts and closes it when it ends).

## Verified

`tests/mmsystem/mcidrv.sh` (boot-test case `mcidrv`): both scripts with
Windows 3.1's driver and with this one, on Microsoft's MMSYSTEM, Sound
Blaster and MIDI Mapper drivers, over CANYON.MID and over test files of
known contents (`tests/mmsystem/mci/mkmidi.py`: one tempo, the end of track
after the last note, SMPTE division, an RMID form): the MCI answers, the
parameter blocks the driver fills, the notifications identical, tempo
changes and SMPTE files included.

## Times as 3.1 counts them

Windows 3.1's driver turns ticks into time its own way, and this one does
the same (mapped tick by tick with `tests/mmsystem/mci/seq5.txt` and
`seq6.txt` over `mkmidi.py`'s files): the stretch from one tempo change to
the next goes at the *later* change's tempo, and the last tempo holds from
the second-last change on; each change's time is kept in whole
milliseconds, truncated; a tick within a stretch is its start plus whole
microseconds a tick (quarter-note time / division), rounded to the
millisecond. A time is turned into the nearest tick; a play ends at the
first tick at or after its end. An SMPTE-division file counts its own
frames, laid out at the asked-for rate (a second of a 25-frame file is
00:00:00:25 in SMPTE 30). This is only how times are *reported*: the
music itself plays its tempo changes where they are, as 3.1's does
(`seq7.txt`: `mkmidi.py`'s U1 ends after 3.5 s, though its reported length
is 4.5 s), so the driver keeps a second, true tempo map for playing; a
position read during a play is the tick reached, in the reported time.

## Not verified / not done

- The MIDI messages themselves are not compared with 3.1's (only the MCI
  side); `midiOutCachePatches`, which 3.1's calls, is not.
- `set offset` limits other than 0 and 100 hours; status tempo during a
  play (the file's last tempo here, as 3.1's when stopped).
- `set tempo`: here it replaces the file's tempo for the speed of playing.
- Seeking is done at once here; 3.1's goes on in the background (a
  position read straight after a seek is partway there).
- `stop` during a play notified as aborted (as MCIWAVE's; not seen on
  3.1's MCISEQ).
- Times past 71 minutes (microseconds in 32 bits).
