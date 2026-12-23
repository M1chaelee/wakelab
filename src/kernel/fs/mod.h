/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#pragma once
#include "type.h"
#include "method.h"
#include "../lock/mod.h"
#include "../lib/mod.h"

/* 文件系统依赖的内核接口 (避免与其他模块头文件循环包含) */
void *pmem_alloc(bool in_kernel);
void pmem_free(uint64 page, bool in_kernel);
pte_t *vm_getpte(pgtbl_t pgtbl, uint64 va, bool alloc);
void uvm_copyin(pgtbl_t pgtbl, uint64 dst, uint64 src, uint32 len);
void uvm_copyout(pgtbl_t pgtbl, uint64 dst, uint64 src, uint32 len);
void proc_sleep(void *sleep_space, spinlock_t *lk);
void proc_wakeup(void *sleep_space);
