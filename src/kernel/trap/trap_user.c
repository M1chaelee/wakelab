/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"

// in trampoline.S
extern char trampoline[];  // 内核和用户切换的代码
extern char user_vector[]; // 用户触发陷阱进入内核
extern char user_return[]; // 内核处理完毕返回用户

// in trap.S
extern char kernel_vector[]; // 内核态trap处理流程, 进入内核后应当切换中断处理入口

// in trap_kernel.c
extern char *interrupt_info[16]; // 中断错误信息
extern char *exception_info[16]; // 异常错误信息

// 在user_vector()里面调用
// 用户态trap处理的核心逻辑
void trap_user_handler()
{
    // 进入内核后立刻把stvec换成内核入口:
    // 这样trap处理过程中若再发生trap, 走kernel_vector, 而不是用户入口
    w_stvec((uint64)kernel_vector);

    proc_t *p = myproc();

    // 硬件把发生trap时的PC保存在sepc里, 先抄进trapframe
    // 返回用户态时trap_user_return会把它装回sepc
    p->tf->user_to_kern_epc = r_sepc();

    uint64 scause = r_scause();
    int trap_id = scause & 0xf;

    if (scause & SCAUSE_INTERRUPT)
    {
        // 1-中断: 处理逻辑与lab3的内核态中断相同
        switch (trap_id)
        {
        case IRQ_S_SOFT: // 时钟中断(M-mode转发来的S-mode软件中断)
            timer_interrupt_handler();
            break;

        case IRQ_S_EXT: // 外设中断(串口)
            external_interrupt_handler();
            break;

        default:
            printf("\nunexpected interrupt: %s\n", interrupt_info[trap_id]);
            panic("trap_user_handler: unexpected interrupt");
        }
    }
    else
    {
        // 2-异常
        switch (trap_id)
        {
        case 8: // Environment call from U-mode: 系统调用
        {
            // ecall是同步异常, 硬件保存的是ecall这条指令自己的地址
            // 必须先+4跳过它, 否则sret回去会再次执行同一条ecall, 无限重复
            // 注意: 中断不能这样做, 否则会凭空跳过一条用户指令
            //
            // 放在syscall()之前还有一个原因: proc_fork会复制父进程的trapframe
            // 此时epc必须已经指向ecall的下一条指令, 子进程才能正常返回用户态
            p->tf->user_to_kern_epc += 4;

            // 交给系统调用分发函数, 由它按a7中的调用号查表执行
            syscall();

            break;
        }

        case 13:
        case 15:
        {
            uint64 fault_addr = r_stval();
            uint64 new_npage = uvm_ustack_grow(p->pgtbl, p->ustack_npage, fault_addr);

            if (new_npage == (uint64)-1)
            {
                printf("\nunexpected page fault: trap_id = %d, stval = %p\n",
                       trap_id, fault_addr);
                panic("trap_user_handler: unexpected page fault");
            }

            printf("page fault occured! trap id = %d\n", trap_id);
            printf("ustack_npage: %d -> %d\n", (int)p->ustack_npage, (int)new_npage);
            p->ustack_npage = new_npage;
            break;
        }

        default:
            printf("\nunexpected exception: %s\n", exception_info[trap_id]);
            panic("trap_user_handler: unexpected exception");
        }
    }

    // 处理完毕, 返回用户态
    trap_user_return();
}

// 调用user_return()
// 内核态返回用户态
void trap_user_return()
{
    // 关键: 必须在改动stvec之前就关中断
    // 首次进入用户态时(trap_kernel_inithart已开中断)SIE=1, 一旦下面把stvec
    // 换成user_vector, 这段窗口里到来的中断会被错送进用户入口; 而首次返回前
    // sscratch还是0, user_vector会写到未映射的地址, 导致死循环
    intr_off();

    proc_t *p = myproc();
    trapframe_t *tf = p->tf;

    // 准备下一次"用户陷入内核"时内核需要的信息
    tf->user_to_kern_satp = r_satp(); // 此刻satp就是内核页表
    tf->user_to_kern_sp = p->kstack;  // 进程的内核栈顶
    tf->user_to_kern_trapvector = (uint64)trap_user_handler;
    tf->user_to_kern_hartid = r_tp();

    // stvec指向跳板里的user_vector: 用户态发生的trap都从这里进入
    // 用跳板页的虚拟地址 + 相对偏移, 保证切换页表后仍能执行
    w_stvec(TRAMPOLINE + ((uint64)user_vector - (uint64)trampoline));

    // 返回用户态后要执行的PC
    w_sepc(tf->user_to_kern_epc);

    // sret会根据SPP决定回到U-mode, 并根据SPIE决定返回后是否开中断
    uint64 sstatus = r_sstatus();
    sstatus &= ~SSTATUS_SPP; // SPP=0: 返回到U-mode
    sstatus |= SSTATUS_SPIE; // SPIE=1: 返回用户态后开中断(时钟/串口)
    w_sstatus(sstatus);

    // 通过跳板返回用户态: user_return(trapframe, 用户页表satp)
    // 第一个参数必须是用户页表里TRAPFRAME处的虚拟地址,
    // 不能用p->tf(物理地址), 因为下一句就要切到用户页表
    void (*user_return_fn)(uint64, uint64) =
        (void (*)(uint64, uint64))(TRAMPOLINE + ((uint64)user_return - (uint64)trampoline));

    user_return_fn(TRAPFRAME, MAKE_SATP(p->pgtbl));
}
