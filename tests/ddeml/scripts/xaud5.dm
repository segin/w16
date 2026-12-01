; audit probes: XTYP_WILDCONNECT answered with an application-owned
; handle; DdePostAdvise while an ADVREQ callback ends its conversation;
; XTYP_REGISTER to an instance that uninitialises in it
start B
start C
init 0
B: init 0
B: ns Svc reg
B: ret WILDCONNECT opairs:Svc/TopA,Svc/TopB
conn Svc 0
info c.
B: getdata d1
B: freedata d1
B: lasterr
B: ret WILDCONNECT 0
conn Svc TopX
C: init 0
C: conn Svc TopX
xact c. advstart One CF_TEXT - 2000
xact c. advstart Two CF_TEXT - 2000
C: xact c1 advstart One CF_TEXT - 2000
C: xact c1 advstart Two CF_TEXT - 2000
B: cbdo ADVREQ C: disc c1
B: postadv TopX 0
wait 500
B: postadv TopX 0
wait 500
B: uninit
C: uninit
uninit
; REGISTER: an instance that uninitialises in it, others after it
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
