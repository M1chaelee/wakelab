/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"

// 内核空间和用户空间的可分配物理页分开描述
static alloc_region_t kern_region, user_region;

static void region_init(alloc_region_t *ar, uint64 begin,uint64 end,char *name)
{
    ar->begin = begin;
    ar->end = end;
    ar->allocable = (end - begin) / PGSIZE;
    ar->list_head.next = NULL;

    spinlock_init(&ar->lk, name);

    page_node_t *tail = &ar->list_head;
    for (uint64 pa = begin; pa < end;pa += PGSIZE)
    {
        page_node_t *node = (page_node_t *)pa;
        tail->next = node;
        tail = node;
    }
    tail->next = NULL;
}

// 物理内存的初始化
// 本质上就是填写kern_region和user_region, 包括基本数值和空闲链表
void pmem_init(void)
{
    uint64 kern_begin = (uint64)ALLOC_BEGIN;
    uint64 kern_end = kern_begin + KERN_PAGES * PGSIZE;
    region_init(&kern_region, kern_begin, kern_end, "kern_region");
    region_init(&user_region, kern_end, (uint64)ALLOC_END, "user_region");
}

// 尝试返回一个可分配的清零后的物理页
// 失败则panic锁死
void* pmem_alloc(bool in_kernel)
{
    page_node_t *page;
    alloc_region_t *ar = in_kernel ? &kern_region : &user_region;

    spinlock_acquire(&ar->lk);
    page = ar->list_head.next;
    if (page == NULL)
        panic("pmem_alloc:out of memory");

    ar->list_head.next = page->next;
    ar->allocable--;

    spinlock_release(&ar->lk);
    memset(page, 0, PGSIZE);
    return (void*)page;
}

// 获取当前两类物理内存的剩余页面数
void pmem_stat(uint32 *free_pages_in_kernel, uint32 *free_pages_in_user)
{
    if (free_pages_in_kernel != NULL) {
        spinlock_acquire(&kern_region.lk);
        *free_pages_in_kernel = kern_region.allocable;
        spinlock_release(&kern_region.lk);
    }
    if (free_pages_in_user != NULL) {
        spinlock_acquire(&user_region.lk);
        *free_pages_in_user = user_region.allocable;
        spinlock_release(&user_region.lk);
    }
}

// 释放一个物理页
// 失败则panic锁死
void pmem_free(uint64 page, bool in_kernel)
{
    alloc_region_t *ar = in_kernel ? &kern_region : &user_region;
    page_node_t *node = (page_node_t *)page;

    assert(page % PGSIZE == 0, "pmem_free: page not aligned");
    assert(page >= ar->begin && page < ar->end, "pmem_free: page out of region");

    spinlock_acquire(&ar->lk);

    node->next = ar->list_head.next; // 插回链表最前面
    ar->list_head.next = node;
    ar->allocable++;

    spinlock_release(&ar->lk);
}
