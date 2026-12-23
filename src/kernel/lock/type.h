/* 来源：OSLab 2026 学生骨架 Lab 9，a5b97aafb732c9a2650ab79a21aa1d69ba32d34e，
 * src/kernel/lock/type.h。本队 Lab 9（dbdd8bc）与本版原样沿用，未改内容。
 * 课程框架 · GPL v2；见 docs/PROVENANCE.md。
 */
#pragma once
#include "../arch/type.h"

/* 自旋锁 */
typedef struct spinlock
{
    int locked; // 是否上锁
    char *name; // 锁的名字
    int cpuid;  // 持有该锁的CPU
} spinlock_t;

/* 睡眠锁 */
typedef struct sleeplock
{
    spinlock_t lock; // 保护下面的字段
    int locked; // 是否上锁
    char *name; // 锁的名字
    int pid; // 持有该锁的进程ID
} sleeplock_t;
