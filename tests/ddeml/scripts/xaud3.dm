; audit probes: a WM_QUIT posted before DdeUninitialize (no
; conversation; a conversation; a conversation to itself)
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
quit B
quit C
