/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"
#include "../proc/method.h"

/*-------------------- 工作在M-mode --------------------*/

// in trap.S M-mode时钟中断处理流程()
extern void timer_vector();

// 每个CPU在时钟中断中需要的临时空间
static uint64 mscratch[NCPU][5];

// 时钟初始化
void timer_init()
{
    // 获取当前cpuid
    int hartid = r_tp();

    // 设置初始值 cmp_time = cur_time + time_interval
    *(uint64*)CLINT_MTIMECMP(hartid) = *(uint64*)CLINT_MTIME + INTERVAL;

    // cur_mscratch 指向当前CPU的msrcatch数组
    uint64* cur_mscratch = mscratch[hartid];

    // cur_mscratch[1] [2] [3]先空着, 在trap.S里使用
    cur_mscratch[3] = CLINT_MTIMECMP(hartid); // cmp_time
    cur_mscratch[4] = INTERVAL;               // interval

    // 存放到临时寄存器, 便于与trap.S中的timer_vector协作
    w_mscratch((uint64)cur_mscratch);

    // 设置 M-mode 中断处理函数
    w_mtvec((uint64)timer_vector);

    // 打开 M-mode 中断总开关
    w_mstatus(r_mstatus() | MSTATUS_MIE);

    // 打开 M-mode 时钟中断分开关
    w_mie(r_mie() | MIE_MTIE);
}

/*--------------------- 工作在S-mode --------------------*/

// 全局系统时钟
// 所有CPU看到的是同一份数据, 由sys_timer.lk保护
static timer_t sys_timer;

// 时钟创建 (只需调用一次, 在trap_kernel_init中)
void timer_create()
{
    spinlock_init(&sys_timer.lk, "sys_timer");
    sys_timer.ticks = 0;
}

// 时钟更新: 每发生一次时钟中断, ticks加1
// 多个CPU都会收到时钟中断, 因此只让CPU-0调用本函数
void timer_update()
{
    spinlock_acquire(&sys_timer.lk);
    sys_timer.ticks++;
    spinlock_release(&sys_timer.lk);

    // 系统时钟前进了, 唤醒所有以sys_timer为等待对象的进程
    // 它们醒来后会重新检查自己是否已经睡够
    proc_wakeup(&sys_timer);
}

// 获取滴答数量 (不把sys_timer暴露出去, 只提供安全的访问接口)
uint64 timer_get_ticks()
{
    spinlock_acquire(&sys_timer.lk);
    uint64 ticks = sys_timer.ticks;
    spinlock_release(&sys_timer.lk);
    return ticks;
}

// 让进程睡眠ntick个时钟周期
void timer_wait(uint64 ntick)
{
    spinlock_acquire(&sys_timer.lk);

    // ntick是"还要等多少", 不是绝对时刻, 所以要按当前ticks算目标值
    uint64 target = sys_timer.ticks + ntick;

    while (sys_timer.ticks < target)
    {
        // 条件锁与等待对象一起传入:
        // 检查"ticks是否够"和进入睡眠在同一个临界区里完成, 不会丢失唤醒
        proc_sleep(&sys_timer, &sys_timer.lk);
    }

    spinlock_release(&sys_timer.lk);
}