/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"

extern super_block_t sb;

static buffer_node_t buf_cache[N_BUFFER];
static buffer_node_t buf_head_active, buf_head_inactive;
static spinlock_t lk_buf_cache;

/* 双向循环链表: 从当前位置摘下 */
static void list_remove(buffer_node_t *node)
{
    node->prev->next = node->next;
    node->next->prev = node->prev;
}

/* 插入到head之后(最近使用端) */
static void list_insert_head(buffer_node_t *head, buffer_node_t *node)
{
    node->next = head->next;
    node->prev = head;
    head->next->prev = node;
    head->next = node;
}

/* 插入到head之前(最久未使用端) */
static void list_insert_tail(buffer_node_t *head, buffer_node_t *node)
{
    node->prev = head->prev;
    node->next = head;
    head->prev->next = node;
    head->prev = node;
}

/*
    buffer系统初始化:
    所有buffer初始都在非活跃链表, 按数组顺序插入尾部,
    因此buf_cache[0]最后位于buf_head_inactive.next.
*/
void buffer_init()
{
    spinlock_init(&lk_buf_cache, "buf_cache");

    buf_head_active.next = buf_head_active.prev = &buf_head_active;
    buf_head_inactive.next = buf_head_inactive.prev = &buf_head_inactive;

    for (int i = 0; i < N_BUFFER; i++) {
        buffer_node_t *node = &buf_cache[i];
        node->next = node->prev = NULL;

        node->buf.block_num = BLOCK_NUM_UNUSED;
        node->buf.ref = 0;
        node->buf.data = NULL;
        node->buf.disk = false;
        sleeplock_init(&node->buf.slk, "buffer");

        list_insert_tail(&buf_head_inactive, node);
    }
}

/* 磁盘读取: block -> buf, 调用者持有slk */
static void buffer_read(buffer_t *buf)
{
    virtio_disk_rw(buf, false);
}

/* 磁盘写入: buf -> block, 调用者持有slk */
void buffer_write(buffer_t *buf)
{
    assert(buf != NULL, "buffer_write: NULL");
    assert(sleeplock_holding(&buf->slk), "buffer_write: slk not held");
    virtio_disk_rw(buf, true);
}

/* 从buf_cache中获取一个buf, 成功返回时持有其slk */
buffer_t* buffer_get(uint32 block_num)
{
    if (sb.total_blocks != 0 && block_num >= sb.total_blocks)
        return NULL;

    spinlock_acquire(&lk_buf_cache);

    buffer_node_t *node;

    /* 1. 命中活跃链表: 移到表头 */
    for (node = buf_head_active.next; node != &buf_head_active; node = node->next) {
        if (node->buf.block_num == block_num) {
            list_remove(node);
            list_insert_head(&buf_head_active, node);
            node->buf.ref++;
            spinlock_release(&lk_buf_cache);
            sleeplock_acquire(&node->buf.slk);
            return &node->buf;
        }
    }

    /* 2. 命中非活跃链表: 移到活跃链表表头 */
    for (node = buf_head_inactive.next; node != &buf_head_inactive; node = node->next) {
        if (node->buf.block_num == block_num) {
            list_remove(node);
            list_insert_head(&buf_head_active, node);
            node->buf.ref++;
            spinlock_release(&lk_buf_cache);
            sleeplock_acquire(&node->buf.slk);
            return &node->buf;
        }
    }

    /* 3. 未命中: 取非活跃链表尾部(最久未使用)的槽位 */
    if (buf_head_inactive.next == &buf_head_inactive) {
        spinlock_release(&lk_buf_cache);
        return NULL;
    }

    node = buf_head_inactive.prev;
    list_remove(node);

    if (node->buf.data == NULL)
        node->buf.data = (uint8 *)pmem_alloc(true);

    node->buf.block_num = block_num;
    node->buf.ref = 1;
    node->buf.disk = false;

    list_insert_head(&buf_head_active, node);
    spinlock_release(&lk_buf_cache);

    sleeplock_acquire(&node->buf.slk);
    buffer_read(&node->buf);
    return &node->buf;
}

/* 向buf_cache归还一个buf, 释放其slk并递减引用数 */
void buffer_put(buffer_t *buf)
{
    if (buf == NULL)
        return;

    sleeplock_release(&buf->slk);

    spinlock_acquire(&lk_buf_cache);

    buffer_node_t *node;
    for (node = buf_head_active.next; node != &buf_head_active; node = node->next) {
        if (&node->buf == buf) {
            assert(node->buf.ref > 0, "buffer_put: ref underflow");
            node->buf.ref--;
            if (node->buf.ref == 0) {
                list_remove(node);
                list_insert_head(&buf_head_inactive, node);
            }
            spinlock_release(&lk_buf_cache);
            return;
        }
    }

    spinlock_release(&lk_buf_cache);
    panic("buffer_put: buf not active");
}

/*
    从后向前遍历非活跃链表, 释放buffer_count个buffer持有的物理内存(data)
    返回成功释放的buffer数量
*/
uint32 buffer_freemem(uint32 buffer_count)
{
    uint32 freed = 0;

    spinlock_acquire(&lk_buf_cache);

    buffer_node_t *node = buf_head_inactive.prev;
    while (node != &buf_head_inactive && freed < buffer_count) {
        buffer_node_t *prev = node->prev;

        if (node->buf.data != NULL) {
            pmem_free((uint64)node->buf.data, true);
            node->buf.data = NULL;
            node->buf.block_num = BLOCK_NUM_UNUSED;
            node->buf.disk = false;
            freed++;
        }

        node = prev;
    }

    spinlock_release(&lk_buf_cache);
    return freed;
}

/* 输出buffer_cache的信息 (for test) */
void buffer_print_info()
{
    buffer_node_t *node;

    assert(N_BUFFER == N_BUFFER_TEST, "buffer_print_info: invalid N_BUFFER");

    spinlock_acquire(&lk_buf_cache);

    printf("buffer_cache information:\n");

    printf("1.active list:\n");
    for (node = buf_head_active.next; node != &buf_head_active; node = node->next) {
        printf("buffer %d(ref = %d): page(pa = %p) -> block[%d]\n",
               (int)(node - buf_cache), node->buf.ref,
               (uint64)node->buf.data, node->buf.block_num);
    }
    printf("over!\n");

    printf("2.inactive list:\n");
    for (node = buf_head_inactive.next; node != &buf_head_inactive; node = node->next) {
        printf("buffer %d(ref = %d): page(pa = %p) -> block[%d]\n",
               (int)(node - buf_cache), node->buf.ref,
               (uint64)node->buf.data, node->buf.block_num);
    }
    printf("over!\n");

    spinlock_release(&lk_buf_cache);
}
