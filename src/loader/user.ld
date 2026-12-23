/* 来源：OSLab 2026 学生骨架 Lab 9，a5b97aafb732c9a2650ab79a21aa1d69ba32d34e，
 * src/loader/user.ld。本队 Lab 9（dbdd8bc）与本版原样沿用，未改内容。
 * 课程框架 · GPL v2；见 docs/PROVENANCE.md。
 */
OUTPUT_ARCH( "riscv" )
ENTRY( main )

SECTIONS
{
    . = 0x1000;

    .text : {
        *(.text .text.*)
    }

    .rodata : {
        . = ALIGN(16);
        *(.srodata .srodata.*)
        . = ALIGN(16);
        *(.rodata .rodata.*)
        . = ALIGN(0x1000);
    }

    .data : {
        . = ALIGN(16);
        *(.sdata .sdata.*)
        . = ALIGN(16);
        *(.data .data.*)
    }

    .bss : {
        . = ALIGN(16);
        *(.sbss .sbss.*)
        . = ALIGN(16);
        *(.bss .bss.*)
    }
}
