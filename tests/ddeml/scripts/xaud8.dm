; audit probes, fourth round: INVALIDPARAMETER around the no-data
; XACT_COMPLETE handles of ADVSTART, ADVSTOP, POKE (and whether
; DdeQueryConvInfo clears the error); a client's references to an advise
; item, step by step
start B
start R
B: init 0
B: ns Svc reg
init 0
conn Svc Topic
cbdo XACT_COMPLETE lasterr
xact c1 advstart Adv CF_TEXT - async
wait 300
cbdo XACT_COMPLETE lasterr
xact c1 advstop Adv CF_TEXT - async
wait 300
cbdo XACT_COMPLETE lasterr
xact c1 exec 0 CF_TEXT text:[e] async
wait 300
xact c1 poke Item CF_TEXT text:p async
wait 300
info c1
lasterr
xact c1 poke Item CF_TEXT text:p async
wait 300
status c1
lasterr
xact c1 poke Item CF_TEXT text:p async
wait 300
lasterr
disc c1
uninit
R: rserve RawSvc RawTopic
init 0
R: atomq ItemA
conn RawSvc RawTopic
xact c. advstart+ackreq ItemA CF_TEXT - 2000
R: atomq ItemA
R: rdflags A000
R: radvdata ItemA CF_TEXT acked
R: atomq ItemA
ret ADVDATA nack
R: radvdata ItemA CF_TEXT refused
R: atomq ItemA
ret ADVDATA busy
R: radvdata ItemA CF_TEXT busy
R: atomq ItemA
R: rdflags 8000
ret ADVDATA nack
R: radvdata ItemA CF_TEXT keep
R: atomq ItemA
ret ADVDATA ack
R: rdflags 0
R: rnoterm 1
disc c.
R: atomq ItemA
R: rterm
R: atomq ItemA
uninit
R: atomq ItemA
B: uninit
quit B
quit R
