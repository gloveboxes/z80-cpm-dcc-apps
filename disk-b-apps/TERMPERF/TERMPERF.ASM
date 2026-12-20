; altair-z80 standalone
; TERMPERF - terminal output throughput test.
;
; Prints the same lines as this MBASIC program, as fast as the console takes
; them:
;   10 FOR I = 0 TO 100000000#
;   20 PRINT "The quick brown fox jumps over the lazy dog #";I
;   30 NEXT I
;
; TERMPERF N=n prints n lines, 0 to n-1 (n is 1-999999999); without an
; argument it prints the 100000001 lines of the BASIC loop.
;
; Characters go straight to BIOS CONOUT, so the run measures the BIOS,
; Pico terminal path and terminal rather than BDOS or an interpreter.
; The counter is kept as ASCII digits and incremented in place.
; Ctrl-C or ESC stops the run; console status is checked once per line.
; At the end it prints lines, characters, elapsed time and throughput,
; timed by port-23 stopwatch 0 in milliseconds.
TIMER   equ 17h                 ; independent timer port
PRELEN  equ 46                  ; length of the PREFIX text

        cseg
START:
        ld (SAVESP),sp
        ld sp,STACK
        ld hl,(0001h)           ; BIOS warm boot entry (BIOS+3)
        ld de,3
        add hl,de
        ld (CONST+1),hl         ; BIOS+6
        add hl,de
        ld (CONIN+1),hl         ; BIOS+9
        add hl,de
        ld (CONOUT+1),hl        ; BIOS+12
        ld hl,QUO               ; QUO accumulates the N= digits
        ld b,8
        xor a
CLRQ:
        ld (hl),a
        inc hl
        djnz CLRQ
        ld hl,0080h             ; command tail: length, then the text
        ld b,(hl)
        inc hl
        call SKIPSP
        jr z,TIMEGO             ; no argument: keep the default count
        cp 'N'
        jp nz,USAGE
        call NEXT
        jp z,USAGE
        ld a,(hl)
        cp '='
        jp nz,USAGE
        call NEXT
        jp z,USAGE
        ld c,0                  ; digits seen
PDIG:
        ld a,(hl)
        sub '0'
        cp 10
        jr nc,PEND
        inc c
        ld a,c
        cp 10
        jp nc,USAGE             ; more than 9 digits
        push hl
        push bc
        call MUL10
        pop bc
        pop hl
        ld a,(hl)
        sub '0'
        push hl
        push bc
        ld hl,QUO
        call ADDA8
        pop bc
        pop hl
        call NEXT
        jr nz,PDIG
        jr PCHK
PEND:
        call SKIPSP
        jp nz,USAGE             ; trailing text after the digits
PCHK:
        ld a,c
        or a
        jp z,USAGE
        ld hl,QUO
        ld de,LEFT
        ld bc,4
        ldir
        call LEFT0
        jp z,USAGE              ; N=0
TIMEGO:
        in a,(TIMER)            ; recover the port-23 parser
        xor a
        out (TIMER),a
        ld a,40h                ; reset stopwatch 0
        out (TIMER),a
LINE:
        ld hl,PREFIX
        call PUTS
        ld hl,(FIRST)           ; digits, then " ",CR,LF
        call PUTS
        ld hl,DIGITS+9          ; count this line's characters
        ld de,(FIRST)
        or a
        sbc hl,de
        ld a,l
        add a,PRELEN+3
        ld hl,CHARS
        call ADDA8
        ld a,1
        ld hl,LINES
        call ADDA8
        ld hl,LEFT              ; one line fewer to go
        ld b,4
DECL:
        ld a,(hl)
        sub 1
        ld (hl),a
        jr nc,DECD
        inc hl
        djnz DECL
DECD:
        call LEFT0
        jr z,DONE
        call CONST
        or a
        jr z,COUNT
        call CONIN
        cp 03h
        jr z,DONE
        cp 1Bh
        jr z,DONE
COUNT:
        ld hl,DIGITS+8
CARRY:
        ld a,(hl)
        inc a
        cp '9'+1
        jr c,STORE
        ld (hl),'0'
        dec hl
        jr CARRY
STORE:
        ld (hl),a
        ld de,(FIRST)           ; a carry into a new digit lengthens the number
        push hl
        or a
        sbc hl,de
        pop hl
        jr nc,LINE
        ld (FIRST),hl
        jr LINE

DONE:
        ld a,60h                ; latch stopwatch 0 milliseconds
        out (TIMER),a
        ld hl,MS
        ld b,4
RDMS:
        in a,(TIMER)
        ld (hl),a
        inc hl
        djnz RDMS
        ld hl,(MS)              ; avoid dividing by zero
        ld de,(MS+2)
        ld a,h
        or l
        or d
        or e
        jr nz,REPORT
        inc a
        ld (MS),a
REPORT:
        ld hl,MLINES
        call PUTS
        ld hl,LINES
        call LDQ
        call PNUM
        ld hl,MCHARS
        call PUTS
        ld hl,CHARS
        call LDQ
        call PNUM
        ld hl,MTIME             ; seconds, then three millisecond digits
        call PUTS
        call LDMS
        ld hl,K1000
        call LDDVS
        call DIV64
        ld hl,REM
        ld de,FRAC
        ld bc,4
        ldir
        call PNUM
        ld hl,FRAC
        call LDQ4
        ld hl,K10
        call LDDVS
        ld hl,FRACD+2
        ld b,3
FRDIG:
        push bc
        push hl
        call DIV64
        pop hl
        pop bc
        ld a,(REM)
        add a,'0'
        ld (hl),a
        dec hl
        djnz FRDIG
        ld hl,MSECS
        call PUTS
        ld hl,MRATE
        call PUTS
        ld hl,CHARS
        call RATE
        ld hl,MCPS
        call PUTS
        ld hl,LINES
        call RATE
        ld hl,MLPS
        call PUTS
        ld sp,(SAVESP)
        ret                     ; back to the resident CCP

USAGE:
        ld hl,MUSAGE
        call PUTS
        ld sp,(SAVESP)
        ret

SKIPSP:                         ; skip spaces: Z at the end, else A = char
        ld a,b
        or a
        ret z
        ld a,(hl)
        cp ' '
        ret nz
        call NEXT
        jr SKIPSP

NEXT:                           ; advance the tail pointer: Z at the end
        inc hl
        dec b
        ret

LEFT0:                          ; Z when LEFT is zero
        ld hl,(LEFT)
        ld a,h
        or l
        ld hl,(LEFT+2)
        or h
        or l
        ret

RATE:                           ; print the count at HL * 1000 / MS
        call LDQ
        call MUL10
        call MUL10
        call MUL10
        ld hl,MS
        call LDDVS
        call DIV64
        jp PNUM

PUTS:                           ; print the 0-terminated string at HL
        ld a,(hl)
        or a
        ret z
        ld c,a
        push hl
        call CONOUT
        pop hl
        inc hl
        jr PUTS

ADDA8:                          ; 64-bit (HL) += A
        add a,(hl)
        ld (hl),a
        ret nc
        ld b,7
ADC1:
        inc hl
        ld a,(hl)
        adc a,0
        ld (hl),a
        ret nc
        djnz ADC1
        ret

LDMS:                           ; QUO = MS
        ld hl,MS
LDQ4:                           ; QUO = 32-bit (HL)
        ld de,QUO
        ld bc,4
        ldir
        xor a
        ld b,4
LDQ4Z:
        ld (de),a
        inc de
        djnz LDQ4Z
        ret

LDQ:                            ; QUO = 64-bit (HL)
        ld de,QUO
        ld bc,8
        ldir
        ret

LDDVS:                          ; DVS = 32-bit (HL)
        ld de,DVS
        ld bc,4
        ldir
        ret

SHLQ:                           ; QUO <<= 1
        ld hl,QUO
        ld b,8
        or a
SHL1:
        rl (hl)
        inc hl
        djnz SHL1
        ret

MUL10:                          ; QUO *= 10
        ld hl,QUO
        ld de,TMP
        ld bc,8
        ldir
        call SHLQ
        call SHLQ
        ld hl,TMP
        ld de,QUO
        ld b,8
        or a
MULADD:
        ld a,(de)
        adc a,(hl)
        ld (de),a
        inc hl
        inc de
        djnz MULADD
        jr SHLQ

DIV64:                          ; QUO /= DVS, REM = remainder
        ld hl,0
        ld (REM),hl
        ld (REM+2),hl
        ld b,64
DIVBIT:
        push bc
        call SHLQ               ; carry = next dividend bit
        ld hl,REM
        ld b,4
DIVREM:
        rl (hl)
        inc hl
        djnz DIVREM
        sbc a,a                 ; C = FFh when the remainder reached bit 32
        ld c,a
        ld hl,DVS
        ld de,REM
        ld b,4
        or a
DIVSUB:
        ld a,(de)
        sbc a,(hl)
        ld (de),a
        inc hl
        inc de
        djnz DIVSUB
        jr nc,DIVONE
        ld a,c
        or a
        jr nz,DIVONE
        ld hl,DVS               ; it did not fit: restore the remainder
        ld de,REM
        ld b,4
DIVADD:
        ld a,(de)
        adc a,(hl)
        ld (de),a
        inc hl
        inc de
        djnz DIVADD
        jr DIVNXT
DIVONE:
        ld hl,QUO
        set 0,(hl)
DIVNXT:
        pop bc
        djnz DIVBIT
        ret

PNUM:                           ; print QUO in decimal (destroys it)
        ld hl,K10
        call LDDVS
        ld hl,NUMEND
PNDIG:
        push hl
        call DIV64
        pop hl
        dec hl
        ld a,(REM)
        add a,'0'
        ld (hl),a
        push hl
        ld hl,QUO
        ld b,8
        xor a
PNZERO:
        or (hl)
        inc hl
        djnz PNZERO
        pop hl
        jr nz,PNDIG
        jp PUTS

CONST:  jp 0                    ; targets patched from the BIOS jump table
CONIN:  jp 0
CONOUT: jp 0

PREFIX: db 'The quick brown fox jumps over the lazy dog # ',0
DIGITS: db '000000000'
        db ' ',13,10,0
FIRST:  dw DIGITS+8
SAVESP: dw 0
LEFT:   db 01h,0E1h,0F5h,05h    ; lines to print, default 100000001
LINES:  db 0,0,0,0,0,0,0,0
CHARS:  db 0,0,0,0,0,0,0,0
MS:     db 0,0,0,0
K10:    db 10,0,0,0
K1000:  db 0E8h,3,0,0
MUSAGE: db 'Usage: TERMPERF [N=lines]  (1-999999999)',13,10,0
MLINES: db 13,10,'Lines: ',0
MCHARS: db 13,10,'Characters: ',0
MTIME:  db 13,10,'Elapsed: ',0
MSECS:  db '.'
FRACD:  db '000 s',0
MRATE:  db 13,10,'Throughput: ',0
MCPS:   db ' chars/s, ',0
MLPS:   db ' lines/s',13,10,0
QUO:    ds 8
TMP:    ds 8
DVS:    ds 4
REM:    ds 4
FRAC:   ds 4
NUMBUF: ds 20
NUMEND: db 0
        ds 128
STACK:
        end START
