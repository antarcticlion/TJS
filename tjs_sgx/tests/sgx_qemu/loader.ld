MEMORY { RAM (rwx) : ORIGIN = 0x10000000, LENGTH = 4M  PSRAM (rwx) : ORIGIN = 0x80000000, LENGTH = 16M }
ENTRY(reset_handler)
SECTIONS {
    .text : { KEEP(*(.vectors)) *(.text*) *(.rodata*) . = ALIGN(8); } > RAM
    .ARM.exidx : { *(.ARM.exidx*) } > RAM
    .data : { *(.data*) . = ALIGN(8); } > RAM
    .bss (NOLOAD) : { __bss_start = .; *(.bss*) *(COMMON) . = ALIGN(8); __bss_end = .; } > RAM
    .stack (NOLOAD) : { . = ALIGN(8); . += 32K; __stack_top = .; } > RAM
    .psram (NOLOAD) : { *(.psram*) . = ALIGN(16); end = .; } > PSRAM
}
