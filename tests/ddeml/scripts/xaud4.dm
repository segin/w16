; audit probes: a monitor freeing its event's handle in XTYP_MONITOR,
; then a monitor that uninitialises itself in XTYP_MONITOR
start M
start N
M: init 7F000001
N: init 7F000001
init 0
M: cbdo MONITOR freemon
hsz Mon1
hsz Mon2
hsz Mon3
M: uninit
M: init 7F000001
M: cbdo MONITOR uninit
hsz Mon4
hsz Mon5
hsz Mon6
N: uninit
uninit
quit M
quit N
