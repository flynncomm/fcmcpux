/* Never return to the ROM loader. Use the flat call0 ABI throughout,
 * with interrupts masked and register windows disabled. */
    .text
    .literal_position
    .align 4
    .global _start
_start:
    movi a2, 15
    wsr.ps a2
    rsync
    movi a1, _stack_top
    movi a2, _bss_start
    movi a3, _bss_end
    movi a4, 0
1:
    bgeu a2, a3, 2f
    s32i a4, a2, 0
    addi a2, a2, 4
    j 1b
2:
    call0 s3_main
3:
    j 3b
