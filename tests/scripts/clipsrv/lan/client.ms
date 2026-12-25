run NETDDE.EXE: 1
try 1 150 \\SRVA\NDDE$ CLPBK$: ok
req 1 Topics 1: bytes:$Links<tab>*Private<tab>$Shared
adv 1 Topics 1: ack 8000
try 2 10 \\SRVA\NDDE$ $Shared: ok
req 2 FormatList 1: bytes:&Text<tab>&OEM Text<tab>Clipbook Preview
req 2 &Text 1: bytes:Hello page
try 4 10 \\SRVA\NDDE$ $Links: ok
req 4 FormatList 1: bytes:Link<tab>ObjectLink<tab>&Text<tab>&OEM Text<tab>LnkCpy<tab>ObjLnkCpy<tab>Clipbook Preview
req 4 &Text 1: bytes:a line
req 4 Link 0: bytes: 5c 5c 53 52 56 41 5c 4e 44 44 45 24 00 24 4c 69 6e 6b 73 2e 64 64 65 00
req 4 LnkCpy 0: bytes: 57 69 6e 57 6f 72 64 00 43 3a 5c 41 5c 42 2e 44 4f 43 00 49 54 45 4d 00
req 4 ObjectLink 0: bytes: 5c 5c 53 52 56 41 5c 4e 44 44 45 24 00 24 4c 69 6e 6b 73 2e 6f 6c 65 00
req 4 ObjLnkCpy 0: bytes: 6f 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
try 3 10 \\SRVA\NDDE$ *Private: ok
req 3 FormatList 1: bytes:&Text<tab>&OEM Text<tab>Clipbook Preview
req 3 &Text 1: bytes:not for you
text from the other one: ok
exec 1 [paste]$Mine:   [advise Topics: bytes:$Mine<tab>$Links<tab>*Private<tab>$Shared
ack 8000
req 1 Topics 1: bytes:$Mine<tab>$Links<tab>*Private<tab>$Shared
exec 1 [markunshared]$Shared:   [advise Topics: bytes:$Mine<tab>$Links<tab>*Private<tab>*Shared
ack 8000
req 1 Topics 1: bytes:$Mine<tab>$Links<tab>*Private<tab>*Shared
exec 1 [delete]$Links:   [advise Topics: bytes:$Mine<tab>*Private<tab>*Shared
ack 8000
req 1 Topics 1: bytes:$Mine<tab>*Private<tab>*Shared
