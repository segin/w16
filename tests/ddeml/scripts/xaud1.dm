; audit probes (raw DDE against DDEML): a POKE with no data handle, a
; REQUEST answer without fRelease, advise data refused, DATA to a dead
; client, messages to a dead server, UNADVISE with no format / no item
start B
start R
B: init 0
B: ns Svc reg
R: rinit Svc Topic
R: rpokenull Item
wait 300
R: rpoke Item CF_TEXT afterpoke
wait 300
R: rterm
; a DDEML client and a raw server: REQUEST answers with and without fRelease
R: rserve RawSvc RawTopic
init 0
conn RawSvc RawTopic
R: rdflags 1000
xact c1 request Item CF_TEXT - 2000
freedata d1
R: rcheck
R: rdflags 3000
xact c1 request Item CF_TEXT - 2000
freedata d2
R: rcheck
R: rdflags 1000
xact c1 request Item CF_TEXT - async
wait 300
R: rcheck
R: rdflags 0
; advise data with fAckReq and fRelease: acked, refused, busy
xact c1 advstart+ackreq ItemA CF_TEXT - 2000
R: rdflags A000
R: radvdata ItemA CF_TEXT acked
wait 300
R: rcheck
ret ADVDATA nack
R: radvdata ItemA CF_TEXT refused
wait 300
R: rcheck
ret ADVDATA busy
R: radvdata ItemA CF_TEXT busy
wait 300
R: rcheck
ret ADVDATA ack
; fAckReq without fRelease, refused
R: rdflags 8000
ret ADVDATA nack
R: radvdata ItemA CF_TEXT keep
wait 300
R: rcheck
ret ADVDATA ack
; DATA to a client that has terminated (the raw server holds back its
; answer): with fRelease, without
R: rnoterm 1
disc c1
R: rdflags 2000
R: radvdata ItemA CF_TEXT late1
R: rdflags 8000
R: radvdata ItemA CF_TEXT late2
R: rdflags 0
wait 300
R: rcheck
R: atomq ItemA
R: rterm
uninit
R: rdflags 0
; a raw client and a DDEML server that has terminated: messages after
; its TERMINATE (the raw window holds back its answer)
R: rinit Svc Topic
R: rnoterm 1
B: disc c2
R: rreq DeadReq CF_TEXT
R: rpoke DeadPoke CF_TEXT deadpoke
R: rexec [dead]
R: radv DeadAdv CF_TEXT 0
wait 300
R: atomq DeadReq
R: atomq DeadPoke
R: atomq DeadAdv
R: rcheck
R: rterm
; UNADVISE with no format, with no item
R: rinit Svc Topic
R: radv One CF_TEXT 0
R: radv One Private 0
R: radv Two CF_TEXT 0
R: radv Three CF_TEXT 0
R: runadv One 0
wait 300
B: postadv Topic 0
wait 300
R: runadv - 0
wait 300
B: postadv Topic 0
wait 300
R: runadv - CF_TEXT
wait 300
R: rterm
B: uninit
quit B
quit R
