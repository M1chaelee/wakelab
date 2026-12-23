/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "../arch/mod.h"
#include "../trap/mod.h"

// 每个CPU在运行操作系统时需要一个初始的函数栈
__attribute__((aligned(16))) uint8 CPU_stack[4096 * NCPU];

extern void main();

void start()
{
    // 暂时不开启分页，使用物理地址
    w_satp(0);

    // 切换到S-mode后无法访问M-mode的寄存器
    // 所以需要将hartid存到可访问的寄存器tp
    // 之后可以用mycpuid函数访问它
    int id = r_mhartid();
    w_tp(id);

    // 委托S-mode处理所有trap
    // 异常: 把能委托的异常全部交给S-mode处理
    // (M-mode ecall等异常按RISC-V规定无法委托, 不在这里设置)
    w_medeleg((1 << CAUSE_MISALIGNED_FETCH) |
              (1 << CAUSE_FETCH_ACCESS) |
              (1 << CAUSE_ILLEGAL_INSTRUCTION) |
              (1 << CAUSE_BREAKPOINT) |
              (1 << CAUSE_MISALIGNED_LOAD) |
              (1 << CAUSE_LOAD_ACCESS) |
              (1 << CAUSE_MISALIGNED_STORE) |
              (1 << CAUSE_STORE_ACCESS) |
              (1 << CAUSE_USER_ECALL) |
              (1 << CAUSE_SUPERVISOR_ECALL) |
              (1 << CAUSE_FETCH_PAGE_FAULT) |
              (1 << CAUSE_LOAD_PAGE_FAULT) |
              (1 << CAUSE_STORE_PAGE_FAULT));

    // 中断: 只委托软件中断和S-mode外设中断
    // S-mode软件中断用于接收M-mode转发来的时钟滴答
    // S-mode外设中断用于接收PLIC转发的UART中断
    // 注意: S-mode时钟中断(IRQ_S_TIMER)不委托, 它由M-mode的timer_vector处理
    w_mideleg((1 << IRQ_S_SOFT) | (1 << IRQ_S_EXT));

    // 时钟中断初始化 (唯一需要在M-mode处理的中断)
    // 必须在进入S-mode前设置好MTIMECMP、mtvec和mscratch
    timer_init();

    // 修改mstatus寄存器，假装上一个状态是S-mode
    uint64 status = r_mstatus();
    status &= ~MSTATUS_MPP_MASK;
    status |= MSTATUS_MPP_S;
    w_mstatus(status);

    // 配置PMP：允许S-mode访问全部物理内存
    w_pmpaddr0(0x3fffffffffffffull);
    w_pmpcfg0(0xf);

    // 设置M-mode的返回地址
    w_mepc((reg)main);
    // 触发状态迁移，回到上一个状态（M-mode->S-mode）
    asm volatile("mret");
}