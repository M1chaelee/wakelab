/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"

// mmap_region_node_t 仓库(单向链表) + 链表头节点(不可分配) + 保护仓库的自旋锁
static mmap_region_node_t node_list[N_MMAP];
static mmap_region_node_t list_head;
static spinlock_t list_lk;

// 初始化上述三个数据结构
void mmap_init()
{
    spinlock_init(&list_lk,"mmap_list");

    list_head.next = NULL;
    for(int i = N_MMAP - 1; i >= 0; i--){
        node_list[i].next = list_head.next;
        list_head.next = &node_list[i];
    }
}

// 从仓库申请一个 mmap_region_t
// 若仓库空了则返回 NULL
mmap_region_t *mmap_region_alloc()
{
    spinlock_acquire(&list_lk);

    mmap_region_node_t *node = list_head.next;
    if (node == NULL)
    {
        spinlock_release(&list_lk);
        return NULL;
    }

    // 从链表头摘下这个节点
    list_head.next = node->next;

    spinlock_release(&list_lk);

    // 已经被本进程独占, 可以安全地清空字段
    node->next = NULL;
    node->mmap.begin = 0;
    node->mmap.npages = 0;
    node->mmap.next = NULL;

    return &node->mmap;
}

// 向仓库归还一个 mmap_region_t
void mmap_region_free(mmap_region_t *mmap)
{
    if(mmap == NULL){
        return;
    }

    mmap_region_node_t *node = (mmap_region_node_t *)mmap;
    assert(node >= &(node_list[0]) && node < &(node_list[N_MMAP]),"mmap_region_free: mmap is not in mmap list");

    spinlock_acquire(&list_lk);

    node -> mmap.begin = 0;
    node -> mmap.npages = 0;
    node -> mmap.next = NULL;

    node->next = list_head.next;
    list_head.next = node;
    spinlock_release(&list_lk);
}

// 输出可用的 mmap_region_node_t 链
// for debug
void mmap_show_nodelist()
{
    spinlock_acquire(&list_lk);

    mmap_region_node_t *tmp = list_head.next;
    int node = 0, index = 0;
    while (tmp)
    {
        index = tmp - &(node_list[0]);
        printf("node %d index = %d\n", node++, index);
        tmp = tmp->next;
    }

    spinlock_release(&list_lk);
}