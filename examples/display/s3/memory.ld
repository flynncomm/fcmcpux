/* ESP32-S3 ROM download mode. The first 96 KiB of shared SRAM is
 * addressed as instructions; its data alias ends at 0x3fca0000.
 * Keep clear of the ROM loader's buffers and stack in upper SRAM. */
ENTRY(_start)
MEMORY {
    iram (rx) : ORIGIN = 0x40378000, LENGTH = 96K
    dram (rw) : ORIGIN = 0x3fca0000, LENGTH = 160K
}
SECTIONS {
    .text : {
        *(.literal .literal.*)
        *(.text .text.*)
        . = ALIGN(4);
    } > iram
    .data : {
        *(.rodata .rodata.* .data .data.* .sdata .sdata.*)
        . = ALIGN(4);
    } > dram
    .bss (NOLOAD) : {
        _bss_start = .;
        *(.bss .bss.* .sbss .sbss.* COMMON)
        . = ALIGN(4);
        _bss_end = .;
    } > dram
    _stack_top = ORIGIN(dram) + LENGTH(dram);
    ASSERT(_bss_end + 8192 <= _stack_top, "No room for S3 stack")
}
