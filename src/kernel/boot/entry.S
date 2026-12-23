/* 来源：OSLab 2026 学生骨架 Lab 9，a5b97aafb732c9a2650ab79a21aa1d69ba32d34e，
 * src/kernel/boot/entry.S。本队 Lab 9（dbdd8bc）与本版原样沿用，未改内容。
 * 课程框架 · GPL v2；见 docs/PROVENANCE.md。
 */
# kernel.ld 将_entry作为整个OS的起点放置到0x80000000处
# qemu会自动跳转到0x80000000处并开始执行
# 注意: 此时是M-mode

.section .text
.global _entry
_entry:
        # CPU_stack 定义于start.c中
        # sp = CPU_stack + ((hartid + 1) * 4096)
        # 将sp置于当前CPU的内核栈的栈顶
        la sp, CPU_stack
        li a0, 4096
        csrr a1, mhartid
        addi a1, a1, 1
        mul a0, a0, a1
        add sp, sp, a0
        # 跳转到start
        call start
spin:
        j spin
