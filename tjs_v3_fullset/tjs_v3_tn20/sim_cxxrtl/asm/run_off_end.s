; run_off_end.s - the program runs past its last instruction. The ILLEGAL trap must report that place and keep the stack.
; Expected: 244,0,1   (cause 0xF0+4; EPC minus the end of the code; 1: the saved stack depth is 3)
        LIT.S isr
        SET.TH
        LIT.P1
        LIT.P1
        JMP tail
isr:    CTX.GET.CAUSE
        SYS 3
        LIT.S 44
        SYS 1
        CTX.GET.EPC
        LIT.S last
        SUB
        SYS 3
        LIT.S 44
        SYS 1
        CTX.GET.SP
        LIT.S 0
        STORE.W
        LIT.S 0
        LOAD.T          ; the low 6 bits of the packed SP; depth 3 is the bit pair 11, which is ERR
        IS.ERR
        SYS 3
        SYS 6
        HALT
tail:   LIT.P1
last:
        .data
        .word 0
