; exploration: audit2.dm with the global atoms listed between its parts
; DDEML both sides, the cases of an outside audit
; (docs/notes/ddeml-audit-triage.md, in git history): DdeEnableCallback(0) while a
; callback ends a conversation; XACT_COMPLETE on a disabled conversation;
; DdeReconnect and the advise loops; DdeQueryConvInfo with a small cb;
; DdeQueryString's code pages; a string handle freed twice; DdeGetData on
; a no-data handle; XTYP_WILDCONNECT with an application-owned handle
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
atoms
B: conn Svc Topic
B: enable c. off
B: xact c. request Blocked CF_TEXT - async
B: xact c. poke Item CF_TEXT text:p async
B: xact c. exec 0 CF_TEXT text:[e] async
wait 500
B: enable c. query
B: enable c. one
wait 300
B: cbdo XACT_COMPLETE getdata d2 10
B: enable c. all
wait 300
atoms
B: xact c. advstart+nodata N1 CF_TEXT - 2000
B: xact c. advstart+ackreq A1 CF_TEXT - 2000
B: xact c. advstart+ackreq+nodata AN1 CF_TEXT - 2000
B: xact c. advstart P1 Private - 2000
B: cbdo DISCONNECT reconn c.
disc c3
wait 300
B: info c.
postadv Topic 0
wait 300
atoms
B: infocb c. 8
B: infocb c. 20
B: infocb c. 200
hsz QStr
qstrcp QStr 0
qstrcp QStr 1004
qstrcp QStr 850
qstrcp QStr 1200
atoms
hsz Owned
atomq Owned
inst 1
init 0
freehszx Owned
lasterr
atomq Owned
hsz Owned
freehszx Owned
freehszx Owned
lasterr
atomq Owned
uninit
inst 0
B: uninit
C: uninit
uninit
atoms
start D
D: init 0
D: ns Svc reg
D: ret WILDCONNECT opairs:Svc/TopA,Svc/TopB
init 0
conn Svc 0
D: getdata d1
D: freedata d1
D: lasterr
D: ret WILDCONNECT pairs:Svc/TopC
conn Svc 0
D: freedata d2
D: lasterr
uninit
D: uninit
quit B
quit C
quit D
