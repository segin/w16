; audit probes (DDEML both sides): DdeEnableCallback(0) while a callback
; ends a conversation, XACT_COMPLETE on a disabled conversation,
; DdeReconnect and advise loops, DdeQueryConvInfo with a small cb,
; DdeQueryString code pages, freeing a string handle another instance
; made, DdeNameService in a monitor
start B
start C
init 0
ns Svc reg
B: init 0
C: init 0
B: conn Svc Topic
C: conn Svc Topic
enable 0 off
B: xact c1 request ItemB CF_TEXT - async
C: xact c1 request ItemC CF_TEXT - async
wait 300
cbdo REQUEST B: disc c1
enable 0 all
wait 500
enable 0 query
C: disc c1
wait 300
; XACT_COMPLETE on a disabled client conversation
B: conn Svc Topic
B: enable c. off
B: xact c. request Blocked CF_TEXT - async
wait 500
B: enable c. query
B: enable c. all
wait 300
; DdeReconnect after the server ended it: are the advise loops back
B: xact c. advstart Hot CF_TEXT - 2000
B: xact c. advstart+ackreq Hot2 CF_TEXT - 2000
B: info c.
B: cbdo DISCONNECT reconn c.
disc c3
wait 300
B: info c.
postadv Topic 0
wait 300
; CONVINFO with a small cb, and a large one
B: infocb c. 8
B: infocb c. 20
B: infocb c. 200
; DdeQueryString with code pages
hsz QStr
qstrcp QStr 0
qstrcp QStr 1004
qstrcp QStr 850
qstrcp QStr 1200
lasterr
; a string handle of another instance
hsz Owned
atomq Owned
inst 1
init 0
freehszx Owned
lasterr
atomq Owned
hsz Owned
atomq Owned
freehszx Owned
freehszx Owned
lasterr
atomq Owned
uninit
inst 0
atomq Owned
B: uninit
C: uninit
uninit
; DdeNameService in a monitor instance
init 00000001
ns MonSvc reg
lasterr
ns MonSvc unreg
lasterr
uninit
quit B
quit C
