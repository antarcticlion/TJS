; console.s - every console path: SYS PUTS / PUTI / PUTT / PUTC / NL and direct writes to the UART register
        LIT.S msg
        SYS 5
        LIT.S -265720
        SYS 3
        LIT.S 44
        SYS 1
        LIT.S 12345
        SYS 3
        LIT.S 44
        SYS 1
        LIT.S 100
        SYS 4
        LIT.S 44
        SYS 1
        LIT.ERR
        SYS 3
        LIT.S 44
        SYS 1
        LIT.S 77
        LIT.S 61488
        STORE.W
        LIT.S 87
        LIT.S 61488
        STORE.W
        SYS 6
        HALT
        .data
msg:    .str "TJS V3: "
