; timer_irq.s - the same steps as samples_soc/01_wb_timer_irq.c, written by hand. Expected: SOC:3003,1,0,240,5,5,1,1
; data: 0 ticks, 1 bank seen in the handler, 2 cause
        LIT.S 1
        LIT.S 61477
        STORE.W
        LIT.S 0
        LIT.S 61472
        STORE.W
        LIT.S isr
        SET.TH
        LIT.S 0
        LIT.S 61458
        STORE.W
        LIT.S 1200
        LIT.S 61457
        STORE.W
        LIT.S 0
        LIT.S 61456
        STORE.W
        LIT.S 1
        LIT.S 61460
        STORE.W
        LIT.S 7
        LIT.S 61459
        STORE.W
        IRQ.EN
        ALIAS.MAP 3 ADD
        LIT.0
loop:   LIT.P1
        @SLOT 3
        LIT.S 0
        LOAD.W
        LIT.S 5
        CMP
        LIT.P1
        ADD
        BR.Z loop
        DROP
        IRQ.DIS
        LIT.S 0
        LIT.S 61459
        STORE.W
        LIT.S msg
        SYS 5
        LIT.S 61440
        CALL showc
        LIT.S 61449
        CALL showc
        LIT.S 1
        CALL showc
        LIT.S 2
        CALL showc
        LIT.S 0
        CALL showc
        LIT.S 61472
        CALL showc
        LIT.S 61441
        LOAD.W
        SGN
        SYS 3
        LIT.S 44
        SYS 1
        LIT.S 61443
        LOAD.W
        SGN
        SYS 3
        SYS 6
        HALT
showc:  LOAD.W
        SYS 3
        LIT.S 44
        SYS 1
        RET
isr:    CTX.GET.CAUSE
        LIT.S 2
        STORE.W
        LIT.S 61449
        LOAD.W
        LIT.S 1
        STORE.W
        LIT.S 61460
        LOAD.W
        BR.Z done
        LIT.P1
        LIT.S 61460
        STORE.W
        LIT.S 0
        LOAD.W
        LIT.P1
        ADD
        DUP
        LIT.S 0
        STORE.W
        LIT.S 61472
        STORE.W
done:   RET.TRAP
        .data
        .word 0 -1 0
msg:    .str "SOC:"
