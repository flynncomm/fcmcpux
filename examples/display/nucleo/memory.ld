/* STM32F746ZG. Keep all data, including the LTDC layer, in system SRAM.
 * The 64 KiB DTCM at 0x20000000 is deliberately outside this region. */
ENTRY(Reset_Handler)
MEMORY {
    FLASH (rx)  : ORIGIN = 0x08000000, LENGTH = 1M
    SRAM  (rwx) : ORIGIN = 0x20010000, LENGTH = 256K
}
_estack = ORIGIN(SRAM) + LENGTH(SRAM);
SECTIONS {
    .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
    .text : {
        *(.text*) *(.rodata*) KEEP(*(.init)) KEEP(*(.fini))
    } > FLASH
    .ARM.exidx : { *(.ARM.exidx*) } > FLASH
    .preinit_array : {
        __preinit_array_start = .; KEEP(*(.preinit_array*)) __preinit_array_end = .;
    } > FLASH
    .init_array : {
        __init_array_start = .; KEEP(*(.init_array*)) __init_array_end = .;
    } > FLASH
    .data : {
        . = ALIGN(4); _sdata = .; *(.data*) . = ALIGN(4); _edata = .;
    } > SRAM AT > FLASH
    _sidata = LOADADDR(.data);
    .bss (NOLOAD) : {
        . = ALIGN(4); _sbss = .; *(.bss*) *(COMMON) . = ALIGN(8); _ebss = .;
    } > SRAM
    end = _ebss;
    ASSERT(_estack - _ebss >= 4096, "reserve 4 KiB for stack")
}
