/* 来源：OSLab 2026 学生骨架 Lab 9，a5b97aafb732c9a2650ab79a21aa1d69ba32d34e，
 * src/kernel/lock/method.h。本队 Lab 9（dbdd8bc）与本版原样沿用，未改内容。
 * 课程框架 · GPL v2；见 docs/PROVENANCE.md。
 */
#pragma once

/* spinlock.c: 中断开关与自旋锁 */

void push_off();
void pop_off();

void spinlock_init(spinlock_t *lk, char *name);
bool spinlock_holding(spinlock_t *lk);
void spinlock_acquire(spinlock_t *lk);
void spinlock_release(spinlock_t *lk);

/* sleeplock.c: 睡眠锁 */

void sleeplock_init(sleeplock_t *lk, char *name);
bool sleeplock_holding(sleeplock_t *lk);
void sleeplock_acquire(sleeplock_t *lk);
void sleeplock_release(sleeplock_t *lk);
