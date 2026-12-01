; audit probes, second round: XTYP_ADVSTOP's dwData2 for UNADVISE with
; no format or no item; a DDEML server's advise data refused by a raw
; client (fAckReq, fRelease); DdeReconnect with NODATA and ACKREQ links;
; XACT_COMPLETE of a POKE on a disabled conversation; XTYP_REGISTER to an
; instance that uninitialises in it; a POKE with no handle again
start B
start R
B: init 0
B: ns Svc reg
R: rinit Svc Topic
R: radv One CF_TEXT 0
R: radv One Private 0
R: radv One CF_OEMTEXT 0
R: radv Two CF_TEXT 0
R: radv Three CF_TEXT 0
R: radv Four Private 0
R: runadv One 0
wait 300
R: runadv - CF_TEXT
wait 300
R: runadv Four Private
wait 300
R: radv Five CF_TEXT 0
R: radv Six CF_TEXT 0
R: runadv - 0
wait 300
R: rpokenull Item
wait 300
; advise data refused by the raw client
R: radv Ack CF_TEXT A000
R: rack neg
B: postadv Topic Ack
wait 300
R: rcheck
R: rack busy
B: postadv Topic Ack
wait 300
R: rcheck
R: rack pos
R: rterm
; DdeReconnect: NODATA and ACKREQ links come back as what
init 0
conn Svc Topic
xact c1 advstart+nodata N1 CF_TEXT - 2000
xact c1 advstart+ackreq A1 CF_TEXT - 2000
xact c1 advstart+ackreq+nodata AN1 CF_TEXT - 2000
xact c1 advstart P1 Private - 2000
cbdo DISCONNECT reconn c.
B: disc c2
wait 300
info c.
B: postadv Topic 0
wait 300
; XACT_COMPLETE of a POKE, an EXECUTE on a disabled conversation
enable c. off
xact c. poke Item CF_TEXT text:p async
xact c. exec 0 CF_TEXT text:[e] async
wait 300
enable c. query
enable c. one
wait 300
enable c. all
wait 300
disc c.
uninit
B: uninit
; REGISTER: an instance that uninitialises in it, others after it
start C
C: init 0
B: init 0
init 0
B: cbdo REGISTER uninit
ns NewSvc reg
wait 300
C: uninit
uninit
quit B
quit C
quit R
