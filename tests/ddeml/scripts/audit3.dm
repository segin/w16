; instances, the cases of an outside audit
; (docs/notes/ddeml-audit-triage.md, in git history): a WM_QUIT posted before
; DdeUninitialize; a monitor freeing its event's handle, then one that
; uninitialises in XTYP_MONITOR; XTYP_REGISTER to an instance that
; uninitialises in it
start B
start C
B: init 0
B: uninitq 7
C: init 0
C: ns Svc reg
B: init 0
B: conn Svc Topic
B: uninitq 9
B: init 0
B: ns Self reg
B: conn Self Topic
B: uninitq 11
C: uninit
start M
start N
M: init 7F000001
N: init 7F000001
init 0
M: cbdo MONITOR freemon
hsz Mon1
hsz Mon2
M: uninit
M: init 7F000001
M: cbdo MONITOR uninit
hsz Mon4
hsz Mon5
N: uninit
uninit
quit M
quit N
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
