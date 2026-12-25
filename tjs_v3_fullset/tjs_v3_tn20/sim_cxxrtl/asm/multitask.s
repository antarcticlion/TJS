; multitask.s - the same steps as samples_soc/02_multitask_8bank.c, written by hand. Expected: MT:3003,1,2,30,30,90,1
; data: 0 current task, 1-2 saved EPC, 3-4 saved SP pack, 5 switches, 6 count A, 7 count B, 8 bank seen by B, 9 SPI byte
        LIT.S 256
        LIT.S 61506
        STORE.W
        LIT.S 90
        LIT.S 61504
        STORE.W
spiw:   LIT.S 61505
        LOAD.W
        LIT.S 2
        CMP
        BR.NZ spiw
        LIT.S 61504
        LOAD.W
        LIT.S 9
        STORE.W
        LIT.S 257
        LIT.S 61506
        STORE.W
        LIT.S taskb
        LIT.S 2
        STORE.W
        LIT.S -59049
        LIT.S 4
        STORE.W
        LIT.S sched
        SET.TH
        LIT.S 0
        LIT.S 61458
        STORE.W
        LIT.S 1500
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
loopa:  LIT.S 6
        CALL bump
        LIT.S 6
        LOAD.W
        LIT.S 7
        LOAD.W
        ADD
        LIT.S 60
        CMP
        BR.NZ loopa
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
        LIT.S 8
        CALL showc
        LIT.S 6
        CALL showc
        LIT.S 7
        CALL showc
        LIT.S 9
        CALL showc
        LIT.S 5
        LOAD.W
        LIT.P1
        CMP
        SYS 3
        SYS 6
        HALT
showc:  LOAD.W
        SYS 3
        LIT.S 44
        SYS 1
        RET
bump:   DUP             ; ( addr -- ) add 1 while below 30
        LOAD.W
        DUP
        LIT.S 30
        CMP
        BR.Z full
        LIT.P1
        ADD
        SWAP
        STORE.W
        RET
full:   DROP
        DROP
        RET
taskb:  LIT.S 61449
        LOAD.W
        LIT.S 8
        STORE.W
loopb:  LIT.S 7
        CALL bump
        JMP loopb
sched:  LIT.P1
        LIT.S 61460
        STORE.W
        CTX.GET.EPC
        LIT.S 0
        LOAD.W
        LIT.P1
        ADD
        STORE.W
        CTX.GET.SP
        LIT.S 0
        LOAD.W
        LIT.S 3
        ADD
        STORE.W
        LIT.P1
        LIT.S 0
        LOAD.W
        SUB
        DUP
        LIT.S 0
        STORE.W
        DUP
        LIT.P1
        ADD
        LOAD.W
        CTX.SET.EPC
        LIT.S 3
        ADD
        LOAD.W
        CTX.SET.SP
        LIT.S 5
        LOAD.W
        LIT.P1
        ADD
        LIT.S 5
        STORE.W
        RET.TRAP
        .data
        .word 0 0 0 0 0 0 0 0 -1 0
msg:    .str "MT:"
