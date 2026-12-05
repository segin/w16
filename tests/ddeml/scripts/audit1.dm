; DDEML against raw DDE, the cases of an outside audit
; (docs/notes/ddeml-audit-triage.md, in git history): who frees a DATA block (a
; REQUEST's answer with and without fRelease, advise data acked,
; refused, busy, with and without fAckReq, DATA after the client's
; TERMINATE); messages to a server after its TERMINATE; UNADVISE with
; no format and with no item
start B
start R
B: init 0
B: ns Svc reg
R: rinit Svc Topic
R: rpoke Item CF_TEXT afterpoke
R: rterm
R: rserve RawSvc RawTopic
init 0
conn RawSvc RawTopic
R: rcheck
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
xact c1 advstart+ackreq ItemA CF_TEXT - 2000
xact c1 advstart ItemR CF_TEXT - 2000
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
R: rdflags 8000
ret ADVDATA nack
R: radvdata ItemA CF_TEXT keep
wait 300
R: rcheck
R: rdflags 2000
R: radvdata ItemR CF_TEXT refused
wait 300
R: rcheck
ret ADVDATA ack
R: radvdata ItemR CF_TEXT taken
wait 300
R: rcheck
R: atomq ItemA
R: rnoterm 1
disc c1
R: rdflags 2000
R: radvdata ItemA CF_TEXT late1
R: rdflags 8000
R: radvdata ItemA CF_TEXT late2
R: rdflags 0
wait 300
R: rcheck
R: rterm
R: atomq ItemA
uninit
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
R: rinit Svc Topic
R: radv One CF_TEXT 0
R: radv One Private 0
R: radv One CF_OEMTEXT 0
R: radv Two CF_TEXT 0
R: radv Three CF_TEXT 0
R: radv Four Private 0
R: runadv One 0
R: runadv - CF_TEXT
R: runadv Four Private
R: runadv - CF_TEXT
R: radv Five CF_TEXT 0
R: radv Six CF_TEXT 0
R: runadv - 0
B: postadv Topic 0
R: rterm
B: uninit
quit B
quit R
