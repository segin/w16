# Cardfile audit triage

An outside, read-only audit of `shell/cardfile/` (written by another AI
model; not in the repository) listed 4 Critical, 10 High, 11 Medium and 4
Low findings and 8 80286 performance items (C1-C4, H1-H10, M1-M11, L1-L4,
P1-P8 here, in its order). Each was checked against the code (w16's own
build disassembled with `wdis` where layout mattered) and, wherever a
user could see it, against Windows 3.1's CARDFILE.EXE black-box: SNAP
scripts run on the reference 3.1 with Microsoft's Cardfile and with
w16's, side by side (`tests/cfrun.sh`), card files made for the purpose
by the new `tools/mkcrd.py` (1100 to 65535 cards, files cut short, a 3.0
picture whose header lies), 1.44 MB floppy images made with mtools
(full, one cluster free, a read-only file), COM1 written to a file
(DOSBox-X) for Autodial, Generic / Text Only printing to a file, and
timings on an emulated 80286 (DOSBox-X, `REFRUN_CPU=286
REFRUN_CYCLES="fixed 3000"`, SNAP's `sendtime`: the ms a SendMessage
took, by GetTickCount, 55 ms steps). Nothing of Microsoft's was
disassembled, hex-read or resource-listed.

Verdicts: **REAL** (confirmed; fixed), **PARTLY** (part holds; that part
fixed), **FALSE**, **3.1-BEHAVIOUR** (3.1 does the same: kept),
**HARDENING** (no visible effect, or none that could be made; fixed when
cheap), **UNSURE**; performance **WORTHWHILE** / **NOT-WORTHWHILE**.

The fixes are in the commit that adds this note. Status: every finding
has a verdict and is closed (2026-12-01).

## 3.1's card limit

3.1's Cardfile opens at most **1260 cards**: files of 1100 and 1260 open
and save back byte for byte; 1261, 1500, 2000, 3000, 4000, 16000, 32767
and 65535 give "Not enough memory to perform this operation." and an
untitled card, and Add at 1260 gives the same message (1260 = 65535 /
52: an index of 52-byte entries in one segment). That bound is 3.1's
implementation, not the format's (a WORD count). By the zero-one-infinity
rule w16 keeps only the format's bound, 65535: files 3.1 refuses open in
w16 (1261 and 65535 tested: opened, Go To, Ctrl+Shift+letter, Add
refused at 65535 with 3.1's message, saved back byte for byte). w16 had
no 1024-card limit; its blocks of 1024 headers grow with the cards.

## Critical

| ID | Verdict | Evidence | Action |
|---|---|---|---|
| C1 | REAL (the GPF: FALSE) | `wdis`: `imul ax,0x0042`, a 66-byte header (the DWORD after the 41-byte index field padded under -zp2), 1024 to a 64K block: header 992 ran past offset FFFFh and, the offset wrapping, onto headers 0 and 1. No fault (far pointers wrap), silent damage: a 1100-card file gave "Not enough memory to read card." at once (card 0's body offset overwritten) where 3.1 opens it; at 65535 cards the index lines were empty and Save failed. | DWORDs before the index field: 64 bytes (`shl ax,6`), a compile-time size check. bigdeck (1100 cards: every screen and file as 3.1's), 65535 cards (above). |
| C2 | REAL | An in-place save wrote the new file to TEMP and copied it over the old one; a failure deleted the *old* file. Reproduced: a body cut short (savebad) and TEMP on a full floppy (savetmp): X.CRD deleted, where 3.1 kept it (and with TEMP full saved fine); one cluster free (savemid): X.CRD left cut short at 513 bytes. 3.1 never harmed the old file: full floppy and read-only file "Cardfile cannot save B:\X.CRD." (string 54, full path); Save As to a full floppy string 55; a failure part way or a body that cannot be read "Not enough disk space to save file." then Save As with the name in the box, the caret at the card's start. | The new file is written beside the old one under a scratch name and replaces it by a DOS rename once complete; a read-only target, no free cluster (DOS free space, as 3.1 checks before writing) or a file that cannot be made: string 54/55; a later failure: string 26 and Save As; the object counter restored. Also: the index is written, not skipped by a seek past the end of the file (DOSBox's FAT floppy refuses that: every save to B: failed); the read-only test uses the DOS attribute (DOSBox lets such a file be opened for writing). All seven save probes: files as 3.1's, messages as 3.1's (but below). savebad scenario. |
| C3 | REAL | A 3.0 picture whose header claims 2000 x 2000 over 4 bytes: w16 hung (CreateBitmap read past the bits; the run timed out with no screen); 3.1: "This card cannot be viewed. Delete the card." (string 261), the card empty, the next card fine, Save As refused with the same message and no file. | The header is checked against the bits; a body that cannot be read says string 261 (string 35, "Not enough memory to read card.", only when memory ran out), shown after the window and stack as 3.1 does; such a card stops a save with string 261. badpic scenario (all 4 screens and the file identical). |
| C4 | REAL | `reg_text` read a value of up to its caller's size (200 for the verb's menu text) into an 80-byte buffer: with Paintbrush's verb made 150 characters long (`REGEDIT /S`), w16 hung at the Edit menu (no screen, timed out). | The value is read into the caller's buffer, its size given. Also found (the control probe, the registry as installed): 3.1 grays "&Object" in Text mode even with an object on the card, where w16 offered the verb; now Picture mode only. Probes longverb, longverb0, longverb2: no hang, every Edit menu as 3.1's in both modes, long verb or not. |

## High

| ID | Verdict | Evidence | Action |
|---|---|---|---|
| H1 | REAL | The third of five cards given "A new first": 3.1 sorts it first; w16 left it third (the search stepped over the moved card by dropping the half below it). | The search leaves the moved card out of a range one shorter. resort scenario (screens and file identical). |
| H2 | REAL | `reserve` locked the pointers' block again on every card added (never unlocked; the lock count is a byte) and, when GlobalAlloc failed after the block had grown, left it unlocked but in use. | A fixed local block (its handle is its address): nothing locked, grows with the cards; the new segment is allocated first. |
| H3 | HARDENING | `_lread`/`_lwrite` of 0xFFFF bytes: a failure (HFILE_ERROR, FFFFh) reads as success. Only a 65535-byte text or picture reaches it. | f_read/f_write in pieces of at most 32K. |
| H4 | REAL | The front card's object was never released before OleRevokeClientDoc, which then fails with OLE_ERROR_NOT_EMPTY (ARCHITECTURE.md 16.2); a 3.0 picture's bitmap outlived the task (3.1's GDI does not free a task's objects). | `pic_free(&g_pic)` in WM_DESTROY. |
| H5 | REAL | Merge of a file cut short in its index: w16 said the file was not a card file and kept two cards whose bodies it then read from the wrong file (a save failed). 3.1: "This card cannot be viewed. Delete the card." once, nothing merged. Cut in its last body: 3.1 the same message, the cards before it merged, that one left out, and a merged card before the deck's own of the same index line (w16 blank card, after). | The first merged card that cannot be read goes with the merged ones after it; the message once; merged cards placed before equal index lines; a memory failure while reading the index takes no card (as 3.1 refuses 1261). mergecut, mergeend scenarios (all screens and files identical). |
| H6 | PARTLY | A clipboard text of 64K or more without a NUL in its first segment: `s_len` (an int) looped for ever; 32K-64K measured negative but ended in the right message; GlobalLock not checked; an unopened clipboard pasted unchecked. | Length bounded by the block's size; lock checked; no clipboard, no paste (the control could not paste either). |
| H7 | REAL | Print, then Print again: w16 "Cannot print." (PrintDlg with PD_RETURNDEFAULT and the handles kept from the first print); 3.1 prints twice, and after Print Setup. | Print Setup's printer by CreateDC from its DEVNAMES/DEVMODE, else PD_RETURNDEFAULT with NULL handles (as w16's Notepad). Probe printtw: 4 screens identical. |
| H8 | REAL | Replacing the verbs' popup by ModifyMenu then destroying it: 3.1's ModifyMenu destroys a popup it replaces (SDK), so DestroyMenu destroyed it twice (only for an object with several verbs, e.g. Sound). Also found: w16's USER's ModifyMenu does not destroy the replaced popup (a USER difference; not changed here). | DeleteMenu (which destroys the popup on both USERs) and InsertMenu. |
| H9 | HARDENING | OleObjectConvert (Cancel Link) and printing the front card made a second object of the same name; the SDK wants names unique per document, but Microsoft's OLECLI took it (Cancel Link worked). | The static copy is made as "Object #-1" and renamed (OleRename) once the link is gone; printing uses the loaded picture. |
| H10 | HARDENING | Three parts, none seen: messages dispatched while a release is waited for could draw or release the object again; WM_QUIT taken by that wait was lost; ole_load read the stream's end after dispatching messages. | The object is taken from the picture before the wait; WM_QUIT is posted again; the position is read first. |

## Medium

| ID | Verdict | Evidence | Action |
|---|---|---|---|
| M1 | PARTLY | Only `body_copy`'s conversions (Save in the other format, a merge's conversion) left a bitmap or object behind when the text after it could not be read; the front card and printing freed it. | body_read frees what it read when it fails. |
| M2 | PARTLY | Saving while an embedded object is open in its server: 3.1 first asks "Update Embedded object?" (string 777; Yes, No, Cancel; no icon); w16 failed the save with "Not enough disk space". OleRenameClientDoc/OleSavedClientDoc: OLECLI sends nothing for objects not open (ARCHITECTURE.md 16.2); their effect on an open server not observed. | The question (Yes: OleUpdate), then the save; after it OleRenameClientDoc when the name changed and OleSavedClientDoc; OleRenameClientDoc also on Open and New (what Copy puts on the clipboard names the document: 3.1's Paste Special showed "Cardfile%OBJ.CRD%...", w16's "(Untitled)"). Probe rename2: the question as 3.1's. Also found: such a save writes the open object's rectangle as 0,0,0,0 on 3.1, 0,0,237,164 on w16 (not changed: the rule not known). |
| M3 | REAL | From 32768 cards `(int)g_ncards` is negative: only the front card drawn (seen at 65535). | Compared as WORD; the stack drawn at 65535. |
| M4 | REAL | `for (k = 1; k <= g_ncards; k++)` with a WORD k never ends at 65535 cards: Ctrl+Shift+letter and Go To (the same loop, not in the report) without a match hung. | DWORD k; at 65535 cards Go To "zzz" says "Cannot find" and Ctrl+Shift+Q returns. |
| M5 | HARDENING | A bitmap the clipboard refused was left behind, and Cut deleted the picture even when Copy failed. | pic_copy reports failure; Cut deletes only after a copy. |
| M6 | REAL | COM1 captured: 3.1 sends `ATDT5551234;` CR, then after "Pick up the phone." `ATH0` CR and a NUL; for "(555) 123-4567" `ATDT5551234567;`. w16 sent `ATDT555-1234` CR and then only `A`: FlushComm(c, 0) emptied the transmit queue under the hang-up. | No transmit flush (CloseComm sends what is queued); the hang-up with its NUL; blanks, dashes and parentheses left out and `;` added, as 3.1 (the prefix the same way: UNVERIFIED). Probes autodial, autodial2: the bytes on COM1 and the screens as 3.1's. |
| M7 | REAL | Paste Special with "Picture" chosen (an embedded Paintbrush picture copied): 3.1 pastes a static object of the metafile (class METAFILEPICT); w16 pasted the embedded object whatever was chosen. Also: 3.1 names the type "Paintbrush Picture Object" and fills Source (class name, owner's document and item); w16 "Object" and nothing. | Each type carries what pasting it makes; the object type named after its class; Source filled from OwnerLink (its document now the open file's name: M2). Probe pastesp2: the pasted object as 3.1's (static, METAFILEPICT, same size) but 26 bytes of the stream OLECLI writes (a handle field and 24 bytes of a colour table: UNVERIFIED why); the dialog differs only in the object's name in Source, "Object #0" against 3.1's "Object #1" (3.1 names an object read from a file by the file's counter; not followed). |
| M8 | PARTLY | Activate/Edit in the Link dialog ran OleActivate before the dialog was gone. 3.1's "Link unavailable." comes with the Link dialog closed. | Activation after DialogBox returns. Also found, not done: 3.1's "Link unavailable." dialog (template 115) for a link whose source item is not there (w16 shows nothing); 3.1's Link dialog lists the link (class, document, item), and its Cancel Link only grays the dialog's controls until OK (Cancel undoes it); w16's ends the dialog at once. |
| M9 | PARTLY | As Notepad audit 2's M1: after a failed NEWFRAME GDI has ended the job, so nothing more is to be sent; a Cancel between pages wants ABORTDOC (SDK). Not observable on 3.1. | ENDDOC only when every page went out, ABORTDOC for Cancel between pages, nothing after a failed page. |
| M10 | REAL (as a different defect) | No overflow could print wrongly, but w16's int refused 400 and 3000 inches and took 700 as 44.64. 3.1 without a printer takes 700, 400, 32.8 and 3000 (and an empty margin); with Generic / Text Only it refuses them, as it refuses "abc" and "-1". | A long, saturating; empty is 0; margins must leave room on the printer's page (Notepad's rule, UNVERIFIED for Cardfile beyond these values); printing clamps them to the page. Probes margins, margins2: as 3.1. |
| M11 | HARDENING | OLE_WARN_DELETE_DATA from OleGetData was taken as failure (and the data leaked); Paintbrush's objects gave OLE_OK. | Accepted, the data freed. |

## Low

| ID | Verdict | Evidence | Action |
|---|---|---|---|
| L1 | REAL | A double-click right of the front card at its index line's height: w16 opened Index; 3.1 does nothing (and opens it on the line). | The front card's horizontal bounds checked too. Probe dblclk: both screens identical. |
| L2 | HARDENING | A drag whose capture was taken away kept moving the picture on later moves. | A move without the capture ends the drag. |
| L3 | HARDENING | A `Modem=` value shorter than four characters left `b[3]` unread (uninitialised). | Its length checked. |
| L4 | FALSE | `wdis` of StreamGet/StreamPut: the selector past a block's end stays in DI and is never loaded into a segment register (the loop ends first). | None. |

## 80286 performance

Emulated 80286 (`fixed 3000`), GetTickCount (55 ms steps):

| Operation | 3.1's Cardfile | w16 before | w16 after |
|---|---|---|---|
| Find Next, Up, over a 460-byte card (its only match at the start) | 55 ms | 13841 ms | under 55 ms |
| the same over a 2000-byte card | 55 ms | 262212 ms | 165 ms |
| Save in place, 223 KB (450 cards of 440 bytes) | 2526 ms | 1812 ms | 1428 ms |
| Duplicate, 450 cards (Card view) | under 55 ms | 219 ms | 109 ms |
| WM_INITMENU in Picture mode, Paintbrush object (w16: before every key), 8 times | under 55 ms each | under 55 ms each | (unchanged) |

| ID | Verdict | Evidence | Action |
|---|---|---|---|
| P1 | WORTHWHILE | Above: Find Up searched the whole rest of the text from every place, two far calls to AnsiUpper per character. Find Up behaves as 3.1's (findup: 6 screens identical before and after). | `match_at` at each place once, characters upper-cased by a table made once from AnsiUpperBuff. findup scenario. |
| P2 | NOT-WORTHWHILE | The menu update w16 makes before every key (OLECLI's data, the registry's verbs) took under one tick each of 8 times with the object on the card, as 3.1's WM_INITMENU; 60 keys typed on that card left SNAP's busy count where it was. A fix (keys updating only the accelerated items) was written, measured and taken out. | None. |
| P3 | WORTHWHILE (in part) | Save above. The 512-byte buffer mattered for the copy over the old file (436 reads and writes for 223 KB), which the rename replaces; bodies are copied one by one, mostly under 512 bytes. | Copies of more than 512 bytes through a 32K global block; the index written ten entries a call. |
| P4 | WORTHWHILE | Duplicate above: the list (hidden in Card view) refilled card by card at every change. | Card view marks the list stale; List view fills it. |
| P5 | WORTHWHILE (with P4) | The headers moved a byte at a time (64 bytes each, 450 per Duplicate). | mem_cpy/mem_set as `_fmemcpy`/`_fmemset`, inlined `rep movsw`/`rep stosw` (no C library). |
| P6 | NOT-WORTHWHILE | Mouse moves are coalesced: one repaint per move the program takes; a pen and brush per stack paint cost nothing measurable. | None. |
| P7 | WORTHWHILE (counted) | Ctrl+Shift+letter made an AnsiUpper call and a 32-bit division per card (65535 at most). | The table, and the index stepped with a wrap (done with M4). |
| P8 | NOT-WORTHWHILE | The registry is walked once more only when Insert Object's OK is pressed (a few dozen keys). | None. |

## Not followed

- After "Cardfile cannot save" on a full floppy or over a read-only
  file, 3.1 also says "This card cannot be viewed. Delete the card." and
  shows card 3's text on the front card (which then saves wrongly). w16
  keeps the card as it was.
- 3.1's 1260-card limit (above).

## Tests

- New Cardfile scenarios (`tests/scripts/cf/`, run by
  `tests/cardscenarios.sh` against 3.1's Cardfile; their card files made
  by `tools/mkcrd.py` from `; mkcrd:` lines): resort (H1), mergecut and
  mergeend (H5), badpic (C3), savebad (C2), findup (P1) and bigdeck
  (C1). Before the fixes resort, mergecut, mergeend, badpic, savebad and
  bigdeck fail (files or screens differ, or w16 hangs); after them every
  screen and file is 3.1's.
- The probes that need a floppy image, a printer, COM1 or a registry
  change ran by hand with `tests/cfrun.sh` (saves on full, nearly full
  and read-only floppies, TEMP on a full floppy, Save As to a full
  floppy, printing twice, margins with and without a printer, Autodial
  twice, the long verb, Paste Special, Link, the double-click, 1100,
  1260, 1261 and 65535 cards, the 80286 timings): all as 3.1's but where
  this note says otherwise.
- `tests/cardscenarios.sh`, all 17 scenarios, on 3.1's COMMDLG and with
  `CF_COMMDLG=w16`: every file identical, every screen 0 pixels but the
  known baseline entries; dialogs/D_ABOUT moved from 415 to 420 pixels:
  the About box's free-memory figure (15,019 KB on 3.1, 14,920 on w16),
  not the dialog (master's Cardfile gave 432 in the same set-up); on
  w16's COMMDLG savebad/S2 is 329 pixels, the Save As dialog's own art,
  as D_SAVE and D_OPEN.
- `make test` (with `tools/cpucheck.py`): pass. Boot-test cases picked
  by `tools/cases.py --changed master` (pestart, deskver, cardfile,
  missingdll, runassoc, runpe, olecli, swapesc): all pass.
