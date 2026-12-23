/* 来源：OSLab 2026 学生骨架 Lab 9，a5b97aafb732c9a2650ab79a21aa1d69ba32d34e，
 * src/kernel/lib/cpu.c。本队 Lab 9（dbdd8bc）与本版原样沿用，未改内容。
 * 课程框架 · GPL v2；见 docs/PROVENANCE.md。
 */
#include "mod.h"

static cpu_t cpus[NCPU];

cpu_t *mycpu(void)
{
    int hartid = r_tp();
    return &cpus[hartid];
}

int mycpuid(void)
{
    int hartid = r_tp();
    return hartid;
}

proc_t *myproc(void)
{
    int hartid = r_tp();
    return cpus[hartid].proc;
}
