/* 32KB の RAM にプログラム・データ・スタックをすべて置く */
MEMORY { RAM (rwx) : ORIGIN = 0x00000000, LENGTH = 32K }

SECTIONS {
    .text : {
        KEEP(*(.text.start))
        *(.text .text.*)
        *(.rodata .rodata.* .srodata .srodata.*)
    } > RAM
    .data : {
        *(.data .data.* .sdata .sdata.*)
    } > RAM
    .bss (NOLOAD) : {
        . = ALIGN(4);
        _bss_start = .;
        *(.bss .bss.* .sbss .sbss.* COMMON)
        . = ALIGN(4);
        _bss_end = .;
    } > RAM
    _stack_top = ORIGIN(RAM) + LENGTH(RAM);
    /* スタックに最低 2KB は残す */
    ASSERT(_bss_end <= _stack_top - 2048, "RAM が足りない（スタック 2KB を残せない）")
}
