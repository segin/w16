; wm.asm - WM.COM: a text screen of known size for the windowed DOS box's
; tests (tests/woaobs.sh, ARCHITECTURE.md 12.11): sets a text mode with
; 25, 28, 43 or 50 rows and fills it so that every cell tells where it is.
;
;   WM mm [rr] [h]  mm = the BIOS text mode in hex (00-03, 07); rr = rows:
;                 25 (default), 28 (the 8x14 font), 43 (350 scan lines and
;                 the 8x8 font), 50 (the 8x8 font); h: the cursor hidden
;                 (no blinking caret in a window's screenshots)
;
; Row r: "rr" (decimal) and then letters, cell c of row r 'A' + (r + c) mod
; 26, attribute 07h but every eighth row 1Fh; the last column '|', the
; last row '='. The cursor is left at row 2, column 4. It waits for keys:
; "q" ends it (the mode is left), any other key is written through the
; BIOS (teletype) at the cursor.

        bits 16
        cpu 8086
        org 100h

start:
        mov si, 81h
        call skip
        call hexbyte
        mov [mode], al
        call skip
        call decbyte
        or al, al
        jnz .r
        mov al, 25
.r:     mov [rows], al
        call skip
        cmp byte [si], 'h'
        jne .noh
        mov byte [hide], 1
.noh:
        cmp al, 43
        jne .set
        mov ax, 1201h           ; 350 scan lines (before the mode set)
        mov bl, 30h
        int 10h
.set:   xor ah, ah
        mov al, [mode]
        int 10h
        mov al, [rows]
        cmp al, 28
        jne .n28
        mov ax, 1111h
        xor bl, bl
        int 10h
        jmp .drawn
.n28:   cmp al, 25
        je .drawn
        mov ax, 1112h           ; the 8x8 font: 43 or 50 rows
        xor bl, bl
        int 10h
.drawn:
        ; the screen's size from the BIOS's data
        push ds
        xor ax, ax
        mov ds, ax
        mov al, [484h]
        inc al
        mov bx, [44Ah]
        pop ds
        mov [nrows], al
        mov [ncols], bx
        mov ax, 0B800h
        cmp byte [mode], 7
        jne .seg
        mov ax, 0B000h
.seg:   mov es, ax
        xor di, di
        xor dx, dx              ; dl = row
.row:   xor cx, cx              ; cx = column
.col:   ; the character
        mov al, dl
        add al, cl
        xor ah, ah
        push dx
        mov bl, 26
        div bl
        pop dx
        mov al, ah
        add al, 'A'
        cmp cx, 0
        jne .c1
        mov al, dl
        xor ah, ah
        mov bl, 10
        div bl
        add al, '0'
        jmp .put
.c1:    cmp cx, 1
        jne .c2
        mov al, dl
        xor ah, ah
        mov bl, 10
        div bl
        mov al, ah
        add al, '0'
        jmp .put
.c2:    mov bx, [ncols]
        dec bx
        cmp cx, bx
        jne .c3
        mov al, '|'
        jmp .put
.c3:    mov bl, [nrows]
        dec bl
        cmp dl, bl
        jne .put
        mov al, '='
.put:   mov ah, 07h
        test dl, 7
        jnz .att
        mov ah, 1Fh
.att:   stosw
        inc cx
        cmp cx, [ncols]
        jb .col
        inc dl
        cmp dl, [nrows]
        jb .row
        ; the cursor: row 2, column 4
        mov ah, 2
        xor bh, bh
        mov dx, 0204h
        int 10h
        cmp byte [hide], 0
        je keys
        mov ah, 1
        mov cx, 2000h
        int 10h
keys:   xor ah, ah
        int 16h
        cmp al, 'q'
        je .q
        mov ah, 0Eh
        xor bh, bh
        int 10h
        jmp keys
.q:     mov ax, 4C00h
        int 21h

skip:   cmp byte [si], ' '
        jne .x
        inc si
        jmp skip
.x:     ret

hexbyte:
        xor ah, ah
.n:     mov al, [si]
        call hexdig
        jc .e
        shl ah, 1
        shl ah, 1
        shl ah, 1
        shl ah, 1
        or ah, al
        inc si
        jmp .n
.e:     mov al, ah
        ret
hexdig: cmp al, '0'
        jb .no
        cmp al, '9'
        jbe .d
        or al, 20h
        cmp al, 'a'
        jb .no
        cmp al, 'f'
        ja .no
        sub al, 'a' - 10
        clc
        ret
.d:     sub al, '0'
        clc
        ret
.no:    stc
        ret

decbyte:
        xor ah, ah
.n:     mov al, [si]
        cmp al, '0'
        jb .e
        cmp al, '9'
        ja .e
        sub al, '0'
        mov bl, al
        mov al, ah
        mov bh, 10
        mul bh
        add al, bl
        mov ah, al
        inc si
        jmp .n
.e:     mov al, ah
        ret

mode    db 3
hide    db 0
rows    db 25
nrows   db 25
ncols   dw 80
