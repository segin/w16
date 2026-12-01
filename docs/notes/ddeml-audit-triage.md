# DDEML.DLL: triage of an outside audit

An outside correctness and 80286-performance audit of `shell/ddeml/`
listed 28 findings (4 critical, 7 high, 8 medium, 9 low) and 6
performance items. Each was checked against the code and, where it can
be seen from outside, against Windows 3.1's DDEML.DLL run black-box with
DM.EXE (`tests/ddeml/dm.c`) on the reference install
(`tests/ddemlscen.sh -n NAME`: Microsoft's DDEML only;
ARCHITECTURE.md 18.2 has what was seen). The probes are
`tests/ddeml/scripts/xaud1.dm` to `xaud10.dm` (explorations, not
compared) and `audit1.dm`, `audit2.dm`, `audit3.dm` (compared with
Microsoft's DDEML in every client/server combination: boot-test case
ddeml, parts `audit1` ... `audit3+x`). New DM.EXE commands for them:
`rpokenull`, `rdflags`, `rcheck` (is a block the raw window posted, or
refused, still allocated), `ITEM -` (no item) in `rreq`/`runadv`,
`cbdo MONITOR` with `freemon`, `uninitq`, `infocb`, `qstrcp`,
`freehszx`, `ret ... opairs:`, and `bench`/`benchconn`/`benchpost` for
timing (`xbench.dm`).

Verdicts: REAL (a bug, fixed), FALSE (not a bug), 3.1-BEHAVIOUR (3.1 does
the same: kept), HARDENING (no 3.1 evidence either way; made safe),
PARTLY (some of it holds), UNSURE. Performance: WORTHWHILE or
NOT-WORTHWHILE, measured. Commits: b0f83925 (the probes), d556a35d
(every fix below, and the compared scenarios).

## Critical

| # | Finding | Verdict | Evidence | Done |
|---|---|---|---|---|
| C1 | NULL dereference on WM_DDE_POKE with no data handle | REAL | The format was read through `GlobalLock(NULL)`. 3.1's DDEML does the same: under DOSBox, which does not fault on a null selector, both libraries' callbacks got fmt F000 (the INT 0 vector's segment at 0000:0002; `xaud1.dm`, `xaud6.dm`); on a real CPU that is a GP fault. 3.1 otherwise calls XTYP_POKE with no data and ACKs 8000. | Format read only through a pointer GlobalLock returned (0 otherwise); the extra lock across the callback is gone. Not in the compared scripts: the F000 is DOSBox's. |
| C2 | `x` used after free in DdeClientTransaction | REAL | `x->abandoned` was read after `xact_drop` freed `x`; with an MF_ERRORS monitor, `seterr` allocates in between and can reuse the block. | Read before the free. |
| C3 | `c->incb` written after the callback may free `c` | REAL | DdeDisconnect with the partner gone, DdeUninitialize, or a TERMINATE dispatched inside the callback free the conversation; `incb` was never read. | Field and writes removed. |
| C4 | DdePostAdvise / advise_send use freed pointers | REAL | An ADVREQ callback that makes the client end the conversation (`xaud5.dm`): 3.1's own DdePostAdvise stops there (the log ends after the callback), w16's did too. | The links to serve are listed (conversation handle, topic, item, format) before the first callback, each found again before its turn; advise_send finds the link again after XTYP_ADVREQ (gone: the block is freed, no DATA). |

## High

| # | Finding | Verdict | Evidence | Done |
|---|---|---|---|---|
| H1 | WM_DDE_DATA fRelease and negative-ACK ownership | PARTLY | (1) REQUEST answer without fRelease: 3.1 leaves the server's block allocated after the client frees its handle and after XACT_COMPLETE (`xaud1.dm`, `audit1.dm`); w16 freed it. REAL. (2) Advise data with fAckReq+fRelease refused (NACK, busy): 3.1 leaves the block; w16 freed it. REAL. A DDEML server whose advise data is refused frees nothing either (`xaud6.dm`): w16's server already did not. (3) DATA reaching a client after its own TERMINATE: 3.1 frees neither the block nor the item, fRelease or not (`xaud1.dm`, `audit1.dm`); w16 freed both. The audit's fix (honour fRelease) would not match 3.1: 3.1-BEHAVIOUR. | (1) the transaction gets a copy, the server's block stays; (2) freed only when fRelease and (no fAckReq or a positive ACK); (3) left alone, as 3.1. |
| H2 | Monitor event handle lacks DF_TEMP | REAL | `xaud4.dm`: a monitor that frees its event's handle: 3.1 returns 1 and its events go on; w16 freed the instance's event block (no more events for it, then a double GlobalFree at DdeUninitialize). | DF_TEMP. |
| H3 | XTYP_WILDCONNECT: underflow, freeing an app-owned handle, dangling pointers | PARTLY | Underflow: FALSE (a handle with a header has a block of 4 bytes or more; one with no block gives GlobalLock NULL and was skipped). App-owned handle freed: REAL; 3.1 frees neither an owned nor an unowned answer (the application can still read it and DdeFreeDataHandle it: 1, where a double free crashes 3.1; `xaud5.dm`, `audit2.dm`). Pointers across server_accept: HARDENING. | Handle left to the application (DdeUninitialize frees what is left); pairs read one at a time with the handle found again; the client's mode and CONVCONTEXT copied first. |
| H4 | DdeEnableCallback(id, 0, cmd) skips a conversation | REAL | `xaud2.dm`: a REQUEST callback inside DdeEnableCallback(0, EC_ENABLEALL) whose client ends: 3.1 goes on with the next conversation's REQUEST; w16 skipped it (and could follow a freed `next`). | Handles of the conversations listed first (8 on the stack, more in a heap block), each found again. |
| H5 | mon.c deliver reads a freed instance | REAL | `xaud4.dm`: a monitor that uninitialises in XTYP_MONITOR: in 3.1 the monitors after it do not see that event; w16 read `in->next` from the freed instance (it happened to stop). | The instance is found again after each delivery; gone: the round ends, as 3.1. |
| H6 | DdeUninitialize: WM_QUIT, reentrancy, names unlinked late | PARTLY | (1) REAL: 3.1 leaves a WM_QUIT for the application with its wParam, with no conversation, one, or one to itself (`xaud3.dm`, `audit3.dm`); w16 dispatched it away. (2) HARDENING: a second call from a callback or a dispatched message freed everything under the first. (3) HARDENING: a callback in the UNREGISTER broadcast could free the name being unlinked. | (1) taken WM_QUIT posted again at the end; (2) a call for an instance already ending returns FALSE; (3) name unlinked before the broadcast. |
| H7 | Leaks on disconnect and failure paths | PARTLY | DdeClientTransaction's failed nalloc/PostMessage leaked the block and the item: REAL, fixed. A conversation freed with transactions pending (`x->sent`): freeing a block the partner has not acknowledged can free memory it still reads: not changed. Messages held for, or reaching, a conversation that has ended: 3.1 frees nothing of them (`xaud1.dm`: atoms keep their reference, blocks stay): 3.1-BEHAVIOUR. server_msg when the callback ended the conversation: UNSURE, not changed. | post_undo on the failure paths. |

## Medium

| # | Finding | Verdict | Evidence | Done |
|---|---|---|---|---|
| M1 | Re-initialising ignores APPCMD_FILTERINITS, skips mon_update | PARTLY | APPCMD_FILTERINITS: FALSE (w16 filters by default, the audit's own exclusion). A monitor re-initialised with new MF_ flags got no hooks or event block: REAL. | mon_update, and the event block made if missing. |
| M2 | DdeAddData 32-bit overflow | HARDENING | `off + cb + 4` past 4 GB passed the size check. | MEMORY_ERROR. |
| M3 | Nested DdeAccessData leaks a lock | HARDENING | A second access locked again; DdeUnaccessData unlocks once. | Locked once. |
| M4 | DdeReconnect: `c->inst` after free, advise loops not brought back | REAL | `xaud2.dm`, `xaud6.dm`, `audit2.dm`: 3.1 posts a plain asynchronous ADVSTART per link (newest first; NODATA and ACKREQ dropped: flags 2000), each ending in XACT_COMPLETE (dwData2 8000, a size-0 handle); its CONVINFO keeps the connect's fields. | Done so; instance cached. |
| M5 | WM_DDE_UNADVISE wildcards | REAL | `xaud1.dm`, `xaud6.dm`, `xaud7.dm`: 3.1 stops every match (no format: every format of the item; no item: every link of the format, or all), the monitors see the links go first (newest first), then XTYP_ADVSTOP per link with the newest match last and only that one carrying the message's item in dwData2; ACK 8000. w16 NACKed no item and called back once for no format. | Done as 3.1. |
| M6 | XTYP_XACT_COMPLETE not blocked | REAL | `xaud2.dm`, `xaud6.dm`: on a disabled conversation 3.1 holds it (EC_QUERYWAITING 1; EC_ENABLEONE gives one, EC_ENABLEALL the rest). | ACK or answer of an asynchronous transaction held in the conversation's queue while blocked. |
| M7 | DdeInitialize succeeds without its window | HARDENING | CreateWindow failing (USER's heap full) left an instance without DMGClass. | DMLERR_SYS_ERROR, instance freed. |
| M8 | broadcast_reg stops when a receiver destroys its window | 3.1-BEHAVIOUR | `xaud6.dm`: an instance uninitialising in XTYP_REGISTER: 3.1 gives the instances after it nothing; w16 the same. | Kept (comment says so). |

## Low

| # | Finding | Verdict | Evidence | Done |
|---|---|---|---|---|
| L1 | DdeQueryString ignores the code page | REAL | `xaud2.dm`: 850 and 1200 give 0, INVALIDPARAMETER, the buffer untouched. | Same check as DdeCreateStringHandle. |
| L2 | DdeQueryConvInfo writes cb = sizeof(CONVINFO) into a smaller one | REAL | `xaud2.dm`: cb 8 and 20 come back as given, 200 as 58. | cb = bytes copied. |
| L3 | DdeNameService in a monitor; atom 0 inserted | 3.1-BEHAVIOUR / FALSE | `xaud2.dm`: 3.1 registers a monitor's name (REGISTER to itself, 1). An atom 0 entry never matches and is never deleted: harmless. | Kept. |
| L4 | DdeFreeStringHandle decrements unowned atoms | PARTLY | `xaud2.dm`: 3.1 lets another instance free a string (1, the atom gone): 3.1-BEHAVIOUR. Freeing it once more: 3.1 0, no error; w16 1: REAL. | FALSE for a string that is gone. |
| L5 | WM_QUIT during a synchronous transaction drops `x` | REAL | The late answer then found no record: its block and atom leaked. | Record kept as abandoned (a late answer is freed). |
| L6 | WM_DMG_RUN post failure stalls advise data | REAL | With the queue full the held DATA waited for another message. | Run at once when the post fails. |
| L7 | DdePostAdvise out of memory without an error | REAL | | MEMORY_ERROR (only past 8 links does it allocate now). |
| L8 | str_add wrap at 16384 entries | REAL | Doubling 16384 entries asked for 0 bytes (16-bit wrap) and wrote past them; there was no explicit cap. A failed growth left the handle untracked. | Grows by half up to what the 64K heap can hold; failure gives MEMORY_ERROR and the atom back. |
| L9 | Dead code | REAL | `modal`, `ddeml_syncs`, `incb`, `order[1]`, a `GetWindowWord` whose result was overwritten. | Removed. |

## Performance (80286)

Measured with `xbench.dm` on an emulated 80286 (DOSBox-X, `REFRUN_CPU=286
REFRUN_CYCLES="fixed 4000"`, Standard mode, both copies on w16's DDEML;
master's DDEML against this branch's, two runs each, identical times):

| Run | before | after |
|---|---|---|
| 200 synchronous REQUESTs | 3570 ms | 3570 ms |
| 50 DdeConnect + DdeDisconnect | 1812 ms | 1812 ms |
| 200 DdePostAdvise (one link) | 4943 ms | 4943 ms |
| 300 REQUESTs, a monitor watching everything | 11754 ms | 11535 ms (-1.9%) |
| 40 connects, a monitor watching everything | 6756 ms | 6481 ms (-4.1%) |

Without a monitor the times are the same to the millisecond: DDEML's own
code is not what bounds a transaction (the task switches and USER's
message traffic are).

| # | Item | Verdict | Done |
|---|---|---|---|
| P1 | bcopy/bzero byte loops | WORTHWHILE | rep movsw / rep stosw (inline, 8086 instructions). The monitor rows above: every event clears and copies its block. |
| P2 | wanted() walked per event | PARTLY | mon_msg tests the mask before clearing its block (every INITIATE to an instance window paid for it). Caching the mask: NOT-WORTHWHILE (a walk of a few instances; nothing to measure). |
| P3 | Linear conversation lookups in the window procedures | NOT-WORTHWHILE | Unmonitored REQUEST rate unchanged by anything in DDEML; the lists are a few entries. |
| P4 | GetClassName + lstrcmpi in local_window | NOT-WORTHWHILE | Not on the transaction path; connect rate unchanged. |
| P5 | DdeQueryString's 556 bytes of stack | WORTHWHILE (stack) | One 264-byte buffer, the length from GlobalGetAtomName, one copy: 292 bytes less of the caller's stack (DDEML runs on it). |
| P6 | DdePostAdvise's LocalAlloc and counting | PARTLY | With the C4 fix: up to 8 links on the stack, a heap block beyond (no fixed limit); counting is over the links being served. 200 calls: same time. |

## Also found by the probes, and done

- DdeGetData with a buffer on a no-data XACT_COMPLETE handle: 0,
  INVALIDPARAMETER (`xaud7.dm`, `xaud8.dm`).
- DdeQueryConvInfo clears the instance's last error (`xaud8.dm`), and
  so does DdeClientTransaction (`transact.dm`: none is left there from
  the no-data handle above).
- An asynchronous transaction leaves CONVINFO's item, format and type as
  they were (`xaud8.dm`).
- The last DdeUninitialize lets go of the "Progman" atom the first
  DdeInitialize added (`xaud9.dm`, `xaud10.dm`): later atoms get 3.1's
  values again.

## Also found, not done

- A burst of DDE messages (several ADVISEs, several ACKs: DdeReconnect
  with four links, `xaud6.dm`) is taken from the queue whole before 3.1
  makes the first callback; w16 calls back for each as it comes.
- DdeDisconnect: 3.1 lets go of the client's link items at once
  (`xaud8.dm`); w16 when the partner's TERMINATE comes back.
