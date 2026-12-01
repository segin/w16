; audit probes, third round: what sets INVALIDPARAMETER around a no-data
; XACT_COMPLETE handle; advise data with fRelease and no fAckReq refused;
; what a monitor sees of an UNADVISE with no format and no item
start B
start R
start M
M: init 21000001
B: init 0
B: ns Svc reg
init 0
conn Svc Topic
cbdo XACT_COMPLETE lasterr
xact c1 poke Item CF_TEXT text:p async
wait 300
cbdo XACT_COMPLETE getdata d2 0
xact c1 poke Item CF_TEXT text:p async
wait 300
cbdo XACT_COMPLETE getdata d3 10
xact c1 poke Item CF_TEXT text:p async
wait 300
disc c1
uninit
; a raw server's advise data, fRelease without fAckReq, refused
R: rserve RawSvc RawTopic
init 0
conn RawSvc RawTopic
xact c. advstart Item CF_TEXT - 2000
R: rdflags 2000
ret ADVDATA nack
R: radvdata Item CF_TEXT refused
wait 300
R: rcheck
ret ADVDATA ack
R: radvdata Item CF_TEXT taken
wait 300
R: rcheck
R: rdflags 0
R: rterm
uninit
; UNADVISE with no format, with no item: the monitor's link and string
; events
R: rinit Svc Topic
R: radv One CF_TEXT 0
R: radv One Private 0
R: radv One CF_OEMTEXT 0
R: radv Two CF_TEXT 0
R: runadv One 0
wait 300
R: runadv - 0
wait 300
R: rterm
B: uninit
M: uninit
quit B
quit R
quit M
