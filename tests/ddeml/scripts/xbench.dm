; timing (not compared): synchronous requests, connects, DdePostAdvise;
; then the same with a monitor watching everything
start B
B: init 0
B: ns Svc reg
init 0
conn Svc Topic
bench c1 200 Item
benchconn Svc Topic 50
xact c1 advstart Hot CF_TEXT - 2000
xact c1 advstart Hot2 CF_TEXT - 2000
B: benchpost Topic Hot 200
start M
M: init 7F000001
bench c1 300 Item
benchconn Svc Topic 40
M: uninit
quit M
disc c1
uninit
B: uninit
quit B
