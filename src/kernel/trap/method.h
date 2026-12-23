/* 来源：OSLab 2026 学生骨架 Lab 9，a5b97aafb732c9a2650ab79a21aa1d69ba32d34e，
 * src/kernel/trap/method.h。本队 Lab 9（dbdd8bc）与本版原样沿用，未改内容。
 * 课程框架 · GPL v2；见 docs/PROVENANCE.md。
 */
#pragma once

// PLIC相关

void plic_init(void);        // 设置中断优先级
void plic_inithart(void);    // 使能中断开关
int plic_claim(void);        // 获取中断号
void plic_complete(int irq); // 告知中断响应完成

// CLINT相关 (时钟中断)

void timer_init();             // 时钟初始化
void timer_create();           // 时钟创建
void timer_update();           // 时钟更新(ticks++)
uint64 timer_get_ticks();      // 获取时钟的tick
void timer_wait(uint64 ntick); // 等待ntick

// trap的初始化和处理逻辑

void trap_kernel_init();
void trap_kernel_inithart();
void trap_kernel_handler();
void trap_user_handler();
void trap_user_return();

// 辅助函数: 外设中断和时钟中断处理

void external_interrupt_handler();
void timer_interrupt_handler();
