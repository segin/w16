# w16 communications driver (`COMM.DRV`, module `COMM`)

w16's own serial and parallel port driver for Windows 3.1. Like every w16
driver it is a genuine Windows 3.1 driver (ARCHITECTURE.md 6.7): it
implements the communications-driver interface of the Windows 3.1 DDK and
nothing w16-specific, and replaces Windows 3.1's `SYSTEM\COMM.DRV` as it
is (`SYSTEM.INI` `[boot] comm.drv=comm.drv`, as Setup leaves it).

`comm.asm` (NASM) and `comm.lnk` (wlink); `make` builds
`build/dos/COMM.DRV` (one fixed code segment, one fixed data segment,
expected Windows version 3.10) and copies it into the install tree.
8250, 16450 and 16550(A) UARTs on COM1-COM4, LPT1-LPT3 through their ports.
Standard mode, and 386 Enhanced mode as any program of the System VM's
(below).

Applications never call the driver: USER's OpenComm, ReadComm, WriteComm,
... do (DDK "About the Communications Driver"). Windows 3.1's USER imports
ordinals 1-15 and looks for 19, 20 and 100 at run time; WINOLDAP imports
17 and 18; nothing imports 16 and 101 (`tools/neimports.py --importers
COMM`). Everything here was measured and is tested with Microsoft's
USER; w16's USER (`user/comm.c`) uses the driver the same way, call for
call (probe CM2 and the COMMREC recorder, `tests/commusr.sh`; boot-test
cases `commuser`, `commall`, `termclose`).

## Interface

Module name, ordinals and residency are those of Windows 3.1's COMM.DRV
(its NE tables: `tools/neinfo.py`, `docs/exports/COMM.txt`). The
signatures are the DDK's ("Communication-Driver Functions"); the bytes
each entry takes off the stack were measured (CM1, part A: every entry
called through a thunk that compares SP before and after).

| Ord | Name | Pops | What it does here |
|---|---|---|---|
| 1 | `inicom(DCB FAR *)` | 4 | opens the port the DCB's Id names; 0 or an IE_ error |
| 2 | `setcom(DCB FAR *)` | 4 | the port set up from the DCB; 0 or an IE_ error |
| 3 | `setque(cid, qdb FAR *)` | 6 | the receive and transmit queues (USER's memory) |
| 4 | `reccom(cid)` | 2 | a received byte; -2 none, -1 none with an error pending |
| 5 | `sndcom(cid, ch)` | 4 | a byte queued; 0, else the error word |
| 6 | `ctx(cid, ch)` | 4 | a byte sent next (TransmitCommChar); 0, 4000h busy |
| 7 | `trmcom(cid)` | 2 | sends what is queued, closes; 0, -2 time-out |
| 8 | `stacom(cid, COMSTAT FAR *)` | 6 | the error word (then cleared), the status |
| 9 | `cextfcn(cid, fcn)` | 4 | the escapes (DWORD) |
| 10 | `cflush(cid, queue)` | 4 | empties the transmit (0) or receive (1) queue |
| 11 | `cevt(cid, mask)` | 4 | the event mask; returns the event word's address |
| 12 | `cevtGet(cid, mask)` | 4 | the event word, then the mask's bits cleared in it |
| 13 | `csetbrk(cid)` | 2 | break on |
| 14 | `cclrbrk(cid)` | 2 | break off |
| 15 | `getdcb(cid)` | 2 | the port's DCB's address |
| 16 | `WEP(int)` | 2 | returns 1 (resident name; not called by CM1: the DDK's signature) |
| 17 | `SuspendOpenCommPorts()` | 0 | nothing (below) |
| 18 | `ReactivateOpenCommPorts()` | 0 | every open port set up again |
| 19 | `CommWriteString(cid, LPSTR, n)` | 8 | bytes queued; their count |
| 20 | `ReadCommString(cid, LPSTR, n)` | 8 | bytes read; their count |
| 100 | `EnableNotification(cid, hwnd, in, out)` | 8 | WM_COMMNOTIFY; TRUE |
| 101 | (no name, not flagged exported) | 0 | nothing: AX as it was |

A port id is 0-3 (COM1-COM4) or 80h-82h (LPT1-LPT3): Windows 3.1's driver
takes no others (inicom IE_BADID; GETMAXCOM 3, GETMAXLPT 82h), so neither
does this one: the bound is the interface's. For an id that is no port:
inicom and setcom -1 (IE_BADID), reccom -1, setque, sndcom, ctx, trmcom,
stacom, cextfcn, cflush, csetbrk and cclrbrk 8000h (cextfcn's DX the
code), cevt and getdcb a null pointer, cevtGet, CommWriteString,
ReadCommString and EnableNotification 0.

### Opening, the DCB, the UART

- **Where the port is** (DDK "Base Address and IRQ Selection"): the BIOS
  data area's address (0040:0000 for COM, 0040:0008 for LPT); for a COM
  port it has none of, `SYSTEM.INI [386Enh] COMnBase` (hexadecimal), else
  3E8h for COM3; the IRQ from `COMnIrq`, else 4, 3, 4, 3. CM1: in DOSBox
  (COM1 3F8h, COM2 2F8h, nothing for COM3 and COM4) COM3 opens at 3E8h,
  IRQ 4, with no UART there; COM4 is IE_HARDWARE (-10), as are LPT2 and
  LPT3 (GETBASEIRQ: 4/3F8h, 3/2F8h, 4/3E8h, -1/-1, LPT 0/0). There is no
  presence test.
- **Validation**, in this order (CM1, fields wrong two at a time): baud
  rate (IE_BAUDRATE -12), parity 0-4 (IE_DEFAULT -5), byte size 5-8
  (IE_BYTESIZE -11), stop bits 0-2, 1 (1.5) only with 5-bit bytes
  (IE_DEFAULT). setcom checks the same and changes nothing on an error;
  on a closed port that was open before it sets the UART up all the same,
  interrupts included, as Windows 3.1's driver does.
  inicom on a port already open succeeds (USER's OpenComm is what returns
  IE_OPEN); CM1 does not do it, because with Windows 3.1's driver SETXON
  and trmcom did not return afterwards.
- **Baud rate**: the divisor is 115200 / BaudRate, truncated (110 gives
  1047, 134 gives 859); 0 and 1 are refused. With a high byte of FFh it
  is an index (DDK "Baud-Rate Indexes"): CBR_110 ... CBR_19200 (FF10h-
  FF18h), CBR_38400 (FF1Bh) and CBR_56000 (FF1Fh) are taken, the others
  (FF19h, FF1Ah, FF1Ch, CBR_128000, CBR_256000, FF28h ... FFFFh) refused;
  FF00h-FF0Fh give divisor 1. All computed as 115200 / rate except
  CBR_14400, which Windows 3.1's driver sets to divisor 9 (12800 baud):
  observed, and done the same. The DCB keeps BaudRate as given.
- **Line control**: byte size - 5, stop bit 04h when StopBits is 2 (1.5
  stop bits with 5-bit bytes set nothing), parity 08h/18h/28h/38h for
  odd/even/mark/space whether fParity is set or not.
- **FIFO**: a 16550's FIFO is on (FCR C7h: 14-byte trigger, UNVERIFIED,
  the register cannot be read back) when the rate is 4800 or more and
  `[386Enh] COMnFIFO` is not 0 (DDK "16550a UART FIFO Buffer"); off
  otherwise (CM1: off at 3600 and below and for FF00h/FF0Fh, on from
  4800 and CBR_4800).
- **Modem control**: DTR and RTS on unless fDtrDisable/fRtsDisable; OUT2
  on. Interrupts: receive, line status, modem status (IER 0Dh); transmit
  while there is something to send.
- **The DCB** is kept as given (dummy bits too), except that fParity is
  cleared when Parity is 0; getdcb returns its address in the driver's
  data segment, also for a port not open.
- **Closing** (trmcom) waits for the queue to go and the transmitter to
  empty (at 2 baud that takes Windows 3.1's driver 5.5 s too); output held
  by XOFF made Windows 3.1's CloseComm take 30 s, so a queue that does not
  move for 30 s ends the wait (-2). Then: IER 0; MCR 0 and then DTR and
  RTS as they were, OUT2 off (commhost sees the lines drop and come back,
  as with Windows 3.1's driver); the FIFO as it was before the open.

### Data, flow control, errors

- **Transmit**: one byte per transmit interrupt, FIFO or not (CM1: right
  after a 300-byte write Windows 3.1's driver had 298 left), and only
  into an empty holding register. XON/XOFF go first; ctx's byte next,
  then the queue; ctx's byte waits for an XOFF hold like the queue
  (status 48h until released; a second ctx 4000h). setcom leaves an
  enabled FIFO alone (w16's first version reset it there and lost a byte
  of the data in it).
- **XON/XOFF out** (fOutX): XOFF received holds the output (status 08h),
  XON releases it; neither is stored. SETXOFF/SETXON (escapes 1, 2) do
  the same. **CTS/DSR out** (fOutxCtsFlow, fOutxDsrFlow): the output
  waits while the line is off (status 01h, 02h).
- **CtsTimeout, DsrTimeout, RlsTimeout** (CM1 with commhost's timing):
  when not 0, a byte is queued only if the line is on or comes on within
  that many ms; FFFFh waits however long it takes (the write itself
  waits), any other value drops the byte with CE_CTSTO/CE_DSRTO/CE_RLSDTO.
  No hold shows in the status.
- **Input flow** (fInX, fRtsflow, fDtrflow): when the receive queue
  holds size - XoffLim bytes, XOFF goes out (status 10h) and/or RTS and
  DTR drop; when it is down to XonLim, XON and the lines again (CM1, byte
  by byte: a 1024-byte queue with XoffLim 200 sent XOFF at the 824th
  byte, XonLim 100 sent XON when a read left 100).
- **Receive**: fNull drops NULs; fPeChar replaces bytes with parity
  errors by PeChar; XON/XOFF with fOutX are not stored; a full queue
  drops the byte with CE_RXOVER (the first `size` bytes stay). Outside
  binary mode the EofChar ends the input: not stored, status 20h, and
  from then on every byte is refused as CE_RXOVER until the port is
  opened again (setcom, cflush do not end it), and with the queue empty
  reccom returns the EofChar, ReadCommString fills the buffer with it
  (Windows 3.1's driver does all that; ReadComm then never returns 0).
- **Errors**: overrun CE_OVERRUN, parity CE_RXPARITY, framing CE_FRAME
  (each also EV_ERR), break CE_BREAK and EV_BREAK (its NUL is stored);
  a full transmit queue CE_TXFULL (sndcom returns the error word, 0100h;
  CommWriteString the count it took). stacom returns and clears the
  word; cflush, csetbrk and cclrbrk return it as it is.
- **Break**: csetbrk sets LCR bit 6 and holds the output; cclrbrk clears
  it, and what was queued meanwhile goes with the next write (so did
  Windows 3.1's driver).

### Events and notification

- The event word holds only events in the mask; a new mask (cevt) leaves
  what is in the word. A byte queued takes EV_TXEMPTY out of it, a byte
  read takes EV_RXCHAR out while CN_RECEIVE notification is on (CM1,
  C10 against C10b: the word after a mask change, a write and a read).
  EV_RXCHAR for
  every byte stored; EV_RXFLAG for EvtChar (fChEvt or not); EV_TXEMPTY
  when the queue's last byte goes; EV_CTS, EV_DSR, EV_RLSD on a change,
  EV_RING with the ring line on, EV_RingTe on its trailing edge; EV_CTSS,
  EV_DSRS, EV_RLSDS the lines' states at each change (CM1: CTS off and
  DSR on gave 080Ch with EV_TXEMPTY, both on 0C1Ch); EV_ERR, EV_BREAK
  above; EV_PERR for printer errors.
- **WM_COMMNOTIFY** (EnableNotification; wParam the id, lParam the
  code, one message per code; checked from a SYSTEM.DRV timer every 100
  ms, `CreateSystemTimer` as Windows 3.1's driver imports it):
  CN_EVENT when an event comes that was not seen since cevtGet last
  cleared it (nothing for the events already in the word when
  notification was enabled; EV_TXEMPTY again after a write does not
  count), EV_RXCHAR not counting while CN_RECEIVE is on and EV_TXEMPTY
  not while CN_TRANSMIT is; CN_TRANSMIT when
  the transmit queue, having reached the out trigger, falls below it
  (nothing on enabling with an empty queue); CN_RECEIVE when the receive
  queue reaches the in trigger (again only after it was below it), or
  below the trigger once for bytes that came followed by 100 ms of
  silence (UNVERIFIED: the time). A trigger of -1 means never.
  EnableNotification answers TRUE for a port that is not open too.
  USER's PostMessage is found when notification is first enabled.

### Escapes (cextfcn)

COM: SETXOFF 1, SETXON 2, SETRTS 3, CLRRTS 4, SETDTR 5, CLRDTR 6: 0;
RESETDEV 7: 0, nothing done; GETMAXLPT 8: 82h; GETMAXCOM 9: 3;
GETBASEIRQ 10 (and 11, which answers the same on 3.1): DX the IRQ, AX
the base, -1/-1 for no port; anything else 0 (the DDK says negative; CM1
saw 0 for 0 and 12). A closed port gets 0 and nothing done (Windows
3.1's driver acts on it and leaves AX as it was: not compared). LPT: 0
for every code except RESETDEV (INT 17h AH=1; AX the error bits).

### Parallel ports

Byte by byte through the port itself, nothing queued: the status port
(base + 1) first, waiting while the printer is busy; error (bit 3 low)
CE_IOE, not selected (bit 4 low) CE_DNS, paper out (bit 5) CE_OOP, still
busy after 1 s (UNVERIFIED: the time) CE_PTO, each with EV_PERR and an
error result (sndcom 8000h, ctx 4000h, CommWriteString the count
printed); else the byte to the data port and a strobe pulse on the
control port. RESETDEV pulses INIT and answers the status's error bits
(also put in the error word). Windows 3.1's driver reads the port too: in
DOSBox 0.74, whose LPT1 status port reads 87h and whose BIOS reports a
time-out, it gave CE_IOE | CE_DNS (0C00h), which the BIOS does not give.
Observed (CM1 part D): in DOSBox 0.74 a write CE_IOE | CE_DNS, WriteComm
0, TransmitCommChar 4000h, RESETDEV 0C00h, SetCommBreak and FlushComm
the error word, ReadComm 0, SetCommEventMask a null pointer, every
escape but RESETDEV 0:0 (GETMAXLPT and GETMAXCOM too), LPT2 IE_HARDWARE,
LPT4 IE_BADID; in DOSBox-X with `parallel1=file` (`tests/commprobe.sh
-x -p 9`) the text arrives in the printer's file byte for byte, the same
with both drivers. getdcb's pointer for a parallel port points at no DCB
on Windows 3.1 (only its Id is compared). The parallel port's event word
on Windows 3.1 (0087h after the errors) is not understood: not compared.

### Leaving Windows for a DOS program

WINOLDAP calls SuspendOpenCommPorts before a DOS program and
ReactivateOpenCommPorts after (DDK). In Standard mode Windows 3.1's
driver changed nothing at Suspend: the UART kept its interrupts and
bytes that came meanwhile were in the queue after Reactivate (CM1,
part C12). This driver does nothing at Suspend either, and at Reactivate
sets each open port up again from its DCB (in case the DOS program
changed it).

## How it was observed (CM1)

`tests/commprobe.sh` runs CM1 (`tests/apps/cm1.c`) as the shell of
Windows 3.1 (Microsoft's KRNL286, DOSX, USER) in headless DOSBox, once
with Windows 3.1's COMM.DRV and once with w16's, and compares the logs.

- **The serial link, headless**: DOSBox's `nullmodem` serial device
  connects to a TCP port (`serial1=nullmodem server:127.0.0.1 port:N`,
  given through `tests/dropin.sh`'s `DROPIN_CONF`). Its far end is
  `tests/commhost.py`, a TCP server on the host: it records every byte
  and every line change the guest makes, and on in-band commands from
  CM1 ("#P200,5;" send 200 bytes, "#X13;" send XOFF, "#C2;" set the lines
  CM1 sees as CTS/DSR, "#B300;" a break, "#W1500;" wait) sends data,
  changes the lines and breaks, so data flows both ways, flow control is
  exercised from both sides and the host's record of what came down the
  wire is compared too. The nullmodem protocol (not transparent): data
  bytes as they are, FFh doubled, FFh then a state byte (bit 0 RTS, bit 1
  DTR, bit 2 break); found by driving the UART from a DOS program. COM2
  is a second nullmodem port with a recording-only commhost. Carrier
  detect and ring cannot be signalled this way.
- **Logged**: only what the driver returns (AX, DX, the bytes popped),
  what the interface defines behind its pointers (the DCB, the COMSTAT,
  the event word, data read), the UART's registers read by CM1 itself
  (IER, LCR, MCR, the divisor, the FIFO bits of IIR), and the far end's
  record. Never other memory behind a pointer: getdcb's pointer for a
  parallel port does not point at a DCB on Windows 3.1, so only its Id
  is logged.
- **Part A**: the entries, the bytes they pop, the answers for ids that
  are no port. **B**: COM2 directly: every baud rate, byte size, parity,
  stop bits, flag, id, the DCB and UART after each; setcom; the escapes;
  break; close. **C**: COM1 through USER with commhost: data both ways,
  UngetCommChar, events, XON/XOFF both ways, CTS/DSR handshaking and
  time-outs, RTS/DTR by escape and DCB, break, input flow thresholds
  byte by byte, overflow, fNull, EOF, WM_COMMNOTIFY, CommWriteString /
  ReadCommString / sndcom / ctx / reccom directly, Suspend/Reactivate,
  closing with output held. **D**: LPT1. **E**: fParity, setcom on a
  closed port, ordinal 101.
- Things Windows 3.1's driver did that CM1 avoids (and this driver does
  not copy): trmcom on a port not open did not return; after inicom on an
  open port, SETXON and trmcom did not return; escapes on a closed port
  leave AX as it was (logged, not compared); bytes written during a
  break stayed queued until the next write after cclrbrk, and in some
  runs the second of three was lost (this driver sends them in order;
  CM1 writes after the break); inicom and setcom take 220 ms each (4
  timer ticks: purpose unknown; this driver does not wait).
- Timing-dependent values are logged as "~" or avoided: the bytes the
  queue takes while it is draining (CM1 holds the output with SETXOFF
  for those counts), the emulator's line states in its first second
  (commhost takes them as the start).

### Timing in CM1's comparison

- How much of a write is still queued a moment after it depends on how
  fast the emulated machine runs against the line: CM1 logs that count
  as "~" (Windows 3.1's driver left 298 or 297 of 300; so does w16's).
- Windows 3.1's driver sometimes loses the second byte of a write that
  starts the transmitter again: its first byte goes alone, then a pause,
  then the rest without the second (commhost's "#W150;" arrives as
  "#150;"), in most runs on a busy host, after the break test and once
  after XON. w16's driver loses nothing. `tests/commprobe.sh` and
  `tests/commusr.sh` compare commhost's record with that byte put back.
- The close's 30-second time-out (trmcom, and the CtsTimeout/DsrTimeout
  waits) is the sum of the steps between readings of GetSystemMsecCount,
  a step back or of more than 5 seconds not counted: once in a few runs
  on a busy host the close ended after 2 seconds with -2, a reading out
  of step (UNVERIFIED cause: CM2 saw SYSTEM.DRV's count go neither back
  nor jump in 3 runs of 20 s and one across 65536 ms, without the
  driver's system-timer procedure reading it at the same time).
- Now and then commhost recorded a lone data byte FFh at the start of a
  run, with either driver, on a port the run may not even open: not the
  guest's. DOSBox's nullmodem device sends three line states when it
  connects, and the first state byte is whatever its variable held (00,
  0Eh, 6Eh, FFh seen in commhost's timed records); FFh after the escape
  read as a data byte FFh. commhost now takes every byte after an
  escape in its first second as a state.

## Verified

- `tests/commprobe.sh` (all parts, DOSBox 0.74 on the build host): CM1's
  log (670 OBS lines, all but the "~" ones: timing, addresses, values
  Windows 3.1's driver leaves to chance) and commhost's records for COM1
  (173 lines: every byte and line change that came down the cable) and
  COM2 identical with w16's driver and Windows 3.1's.
- `tests/commprobe.sh -x -p 9` (DOSBox-X, LPT1 a printer writing to a
  file): CM1's parts A and D and the printer's output identical.
- `make boot-test` case `comm`: CM1's part C (the exchange through USER)
  with w16's COMM.DRV against Windows 3.1's.
- The install tree (`build/w16/SYSTEM/COMM.DRV`).

## Not verified / not done

- 386 Enhanced mode: the driver runs under Windows 3.1's WIN386 and w16's
  (`tests/vcdcmp.sh` with VCDPROBE_FILES, four scenarios, the same log),
  but does not use VCD's API (ARCHITECTURE.md 12.32) as Windows 3.1's
  does: it contends for the port through its registers, and is not told
  when a DOS box takes the port. No bimodal interrupt handler: a busy DOS
  box can cost bytes at high rates. `[386Enh] COMnBuffer` (COMBUFF.386)
  is for DOS boxes.
- Carrier detect and ring (EV_RLSD, EV_RING, EV_RingTe, RlsTimeout with
  RLSD on, CS_RLSDHOLD): DOSBox's nullmodem cannot signal them; parity,
  framing and overrun errors other than a break's.
- The FIFO trigger level; the receive time-out of CN_RECEIVE; the order
  of CN_ codes posted in the same 100 ms; trmcom's time-out.
- Parallel ports with a printer that works; RESETDEV; whether 3.1's
  driver uses INT 17h.
- `[386Enh] COMnBase`, `COMnIrq` and `COMnFIFO` (read, not exercised).
- More than one port on an IRQ at once (handled: every open port of the
  IRQ is serviced until none has anything pending).
