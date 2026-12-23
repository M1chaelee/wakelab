/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 基于本队 Lab 9（dbdd8bc）。WakeLab 修改：启动时初始化实验通道、追踪器和等待队列，运行队列自检。 */
#include "lab/mod.h"
#include "arch/mod.h"
#include "lib/mod.h"
#include "mem/mod.h"
#include "trap/mod.h"
#include "proc/mod.h"
#include "fs/mod.h"

volatile static int started = 0;

int main()
{
    int cpuid = r_tp();

    if (cpuid == 0) {

        print_init();
        printf("cpu %d is booting!\n", cpuid);

        pmem_init();
        kvm_init();
        kvm_inithart();
        mmap_init();
        virtio_disk_init();
        proc_init();
        waitq_init_all();
        lab_init();
        assert(waitq_selftest() == 0, "waitq selftest");
        printf("WAITQ_SELFTEST_OK\n");
        printf("LAB_KERNEL variant=%u\n", (uint32)LAB_VARIANT);
        proc_make_first();
        trap_kernel_init();
        trap_kernel_inithart();

        __sync_synchronize();
        started = 1;

    } else {

        while (started == 0)
            ;
        __sync_synchronize();
        printf("cpu %d is booting!\n", cpuid);
        kvm_inithart();
        trap_kernel_inithart();
    }

    proc_scheduler();

    panic("main: never back!");
    return 0;
}
