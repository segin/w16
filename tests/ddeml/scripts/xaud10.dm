; audit probes, fifth round: when does the "Progman" atom DDEML adds at
; its first DdeInitialize go; a string handle freed by another instance
; and then freed once too often
atomq Progman
init 0
atomq Progman
uninit
atomq Progman
init 0
atomq Progman
hsz Owned
inst 1
init 0
freehszx Owned
atomq Progman
hsz Owned
freehszx Owned
atomq Progman
freehszx Owned
atomq Progman
uninit
atomq Progman
inst 0
uninit
atomq Progman
atomq Who
