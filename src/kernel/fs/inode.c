/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"
#include "../proc/type.h"
#include "../proc/method.h"

extern super_block_t sb;

/* 内存中的inode资源集合 */
static inode_t inode_cache[N_INODE];
static spinlock_t lk_inode_cache;

#define INDEX_PER_BLOCK (BLOCK_SIZE / sizeof(uint32))

/* inode_cache初始化 */
void inode_init()
{
    spinlock_init(&lk_inode_cache, "inode_cache");

    for (int i = 0; i < N_INODE; i++) {
        inode_cache[i].inode_num = 0;
        inode_cache[i].ref = 0;
        inode_cache[i].valid_info = false;
        memset(&inode_cache[i].disk_info, 0, sizeof(inode_disk_t));
        sleeplock_init(&inode_cache[i].slk, "inode");
    }
}

/* 申请一个已清零的数据块, 失败返回0 */
static uint32 alloc_zero_block(void)
{
    uint32 block_num = bitmap_alloc_block();
    if (block_num == BLOCK_NUM_UNUSED)
        return 0;

    buffer_t *buf = buffer_get(block_num);
    memset(buf->data, 0, BLOCK_SIZE);
    buffer_write(buf);
    buffer_put(buf);
    return block_num;
}

/*--------------------关于inode->index的增删查操作-----------------*/

/*
    供free_data_blocks使用
    递归释放inode->index中的一个元素
    返回是否遇到空block_num (文件末尾)
*/
static bool __free_data_blocks(uint32 block_num, uint32 level)
{
    if (block_num == 0)
        return true;

    if (level == 0) {
        bitmap_free_block(block_num);
        return false;
    }

    buffer_t *buf = buffer_get(block_num);
    uint32 *index = (uint32 *)buf->data;
    bool meet_empty = false;

    for (uint32 i = 0; i < INDEX_PER_BLOCK; i++) {
        meet_empty = __free_data_blocks(index[i], level - 1);
        if (meet_empty)
            break;
    }

    buffer_put(buf);
    bitmap_free_block(block_num);
    return false;
}

/* 释放inode管理的所有数据块和索引块 */
static void free_data_blocks(uint32 *inode_index)
{
    uint32 i;
    bool meet_empty;

    for (i = 0; i < INODE_INDEX_1; i++) {
        meet_empty = __free_data_blocks(inode_index[i], 0);
        if (meet_empty)
            return;
    }

    for (; i < INODE_INDEX_2; i++) {
        meet_empty = __free_data_blocks(inode_index[i], 1);
        if (meet_empty)
            return;
    }

    for (; i < INODE_INDEX_3; i++) {
        meet_empty = __free_data_blocks(inode_index[i], 2);
        if (meet_empty)
            return;
    }

    /* 文件正好用到最后一个index槽位时不会遇到空的block_num, 属正常情况 */
}

/*
    把逻辑块号翻译成物理块号.
    add == true 且目标块尚未分配时, 分配并清零它.
    失败或不存在时返回0 (0不是合法的数据块号).
*/
static uint32 locate_block(uint32 *inode_index, uint32 logical_block_num, bool add)
{
    uint32 index_block_num, index_index_block_num;
    uint32 block_num;
    uint32 index_offset;
    uint32 index_block_offset;
    uint32 block_offset;
    buffer_t *buf;
    uint32 *index;

    /* 直接映射 */
    if (logical_block_num < INODE_BLOCK_INDEX_1) {
        block_num = inode_index[logical_block_num];
        if (block_num == 0 && add) {
            block_num = alloc_zero_block();
            if (block_num != 0)
                inode_index[logical_block_num] = block_num;
        }
        return block_num;
    }

    /* 一级间接映射: index[10], index[11], 各管理1024个数据块 */
    if (logical_block_num < INODE_BLOCK_INDEX_2) {
        index_offset = logical_block_num - INODE_BLOCK_INDEX_1;
        index_block_offset = index_offset / INDEX_PER_BLOCK;
        block_offset = index_offset % INDEX_PER_BLOCK;
        index_block_num = inode_index[INODE_INDEX_1 + index_block_offset];

        if (index_block_num == 0) {
            if (!add)
                return 0;
            index_block_num = alloc_zero_block();
            if (index_block_num == 0)
                return 0;
            inode_index[INODE_INDEX_1 + index_block_offset] = index_block_num;
        }

        buf = buffer_get(index_block_num);
        index = (uint32 *)buf->data;
        block_num = index[block_offset];

        if (block_num == 0 && add) {
            block_num = alloc_zero_block();
            if (block_num != 0) {
                index[block_offset] = block_num;
                buffer_write(buf);
            }
        }
        buffer_put(buf);
        return block_num;
    }

    /* 二级间接映射: index[12] -> 一级索引块 -> 数据块 */
    if (logical_block_num < INODE_BLOCK_INDEX_3) {
        index_offset = logical_block_num - INODE_BLOCK_INDEX_2;
        index_block_offset = index_offset / INDEX_PER_BLOCK;
        block_offset = index_offset % INDEX_PER_BLOCK;
        index_index_block_num = inode_index[INODE_INDEX_2];

        if (index_index_block_num == 0) {
            if (!add)
                return 0;
            index_index_block_num = alloc_zero_block();
            if (index_index_block_num == 0)
                return 0;
            inode_index[INODE_INDEX_2] = index_index_block_num;
        }

        buf = buffer_get(index_index_block_num);
        index = (uint32 *)buf->data;
        index_block_num = index[index_block_offset];

        if (index_block_num == 0) {
            if (!add) {
                buffer_put(buf);
                return 0;
            }
            index_block_num = alloc_zero_block();
            if (index_block_num == 0) {
                buffer_put(buf);
                return 0;
            }
            index[index_block_offset] = index_block_num;
            buffer_write(buf);
        }
        buffer_put(buf);

        buf = buffer_get(index_block_num);
        index = (uint32 *)buf->data;
        block_num = index[block_offset];

        if (block_num == 0 && add) {
            block_num = alloc_zero_block();
            if (block_num != 0) {
                index[block_offset] = block_num;
                buffer_write(buf);
            }
        }
        buffer_put(buf);
        return block_num;
    }

    return 0;
}

/*---------------------关于inode的管理: get dup lock unlock put----------------------*/

/* 磁盘inode <-> 内存inode; 调用者持有ip->slk */
void inode_rw(inode_t *ip, bool write)
{
    assert(sleeplock_holding(&ip->slk), "inode_rw: slk not held");
    assert(ip->inode_num < sb.total_inodes, "inode_rw: invalid inode_num");

    uint32 block_num = sb.inode_firstblock + ip->inode_num / INODE_PER_BLOCK;
    uint32 offset = (ip->inode_num % INODE_PER_BLOCK) * sizeof(inode_disk_t);

    buffer_t *buf = buffer_get(block_num);
    assert(buf != NULL, "inode_rw: cannot get inode block");

    if (write) {
        memmove(buf->data + offset, &ip->disk_info, sizeof(inode_disk_t));
        buffer_write(buf);
    } else {
        memmove(&ip->disk_info, buf->data + offset, sizeof(inode_disk_t));
        ip->valid_info = true;
    }
    buffer_put(buf);
}

/* 在inode_cache中获取一个inode, 引用数+1; 失败返回NULL */
inode_t *inode_get(uint32 inode_num)
{
    if (inode_num >= sb.total_inodes)
        return NULL;

    spinlock_acquire(&lk_inode_cache);

    inode_t *free_ip = NULL;
    for (int i = 0; i < N_INODE; i++) {
        inode_t *ip = &inode_cache[i];
        if (ip->ref > 0 && ip->inode_num == inode_num) {
            ip->ref++;
            spinlock_release(&lk_inode_cache);
            return ip;
        }
        if (free_ip == NULL && ip->ref == 0)
            free_ip = ip;
    }

    if (free_ip == NULL) {
        spinlock_release(&lk_inode_cache);
        return NULL;
    }

    free_ip->inode_num = inode_num;
    free_ip->ref = 1;
    free_ip->valid_info = false;
    memset(&free_ip->disk_info, 0, sizeof(inode_disk_t));

    spinlock_release(&lk_inode_cache);
    return free_ip;
}

/* 在磁盘上创建新inode; 返回时未上锁, ref已为1 */
inode_t *inode_create(uint16 type, uint16 major, uint16 minor)
{
    uint32 inode_num = bitmap_alloc_inode();
    if (inode_num == INVALID_INODE_NUM)
        return NULL;

    inode_t *ip = inode_get(inode_num);
    if (ip == NULL) {
        bitmap_free_inode(inode_num);
        return NULL;
    }

    inode_lock(ip);

    memset(&ip->disk_info, 0, sizeof(inode_disk_t));
    ip->disk_info.type = type;
    ip->disk_info.major = major;
    ip->disk_info.minor = minor;
    ip->disk_info.nlink = 1;
    ip->disk_info.size = 0;
    ip->valid_info = true;
    inode_rw(ip, true);

    inode_unlock(ip);
    return ip;
}

/* 引用数+1 */
inode_t *inode_dup(inode_t *ip)
{
    if (ip == NULL)
        return NULL;

    spinlock_acquire(&lk_inode_cache);
    ip->ref++;
    spinlock_release(&lk_inode_cache);
    return ip;
}

/* 锁住inode; 首次使用时从磁盘载入disk_info */
void inode_lock(inode_t *ip)
{
    assert(ip != NULL, "inode_lock: NULL");
    sleeplock_acquire(&ip->slk);
    if (!ip->valid_info)
        inode_rw(ip, false);
}

void inode_unlock(inode_t *ip)
{
    assert(ip != NULL, "inode_unlock: NULL");
    sleeplock_release(&ip->slk);
}

/* 释放引用; 当ref和nlink都归零时删除磁盘inode */
void inode_put(inode_t *ip)
{
    if (ip == NULL)
        return;

    spinlock_acquire(&lk_inode_cache);
    assert(ip->ref > 0, "inode_put: ref underflow");
    ip->ref--;

    /* valid_info为false说明disk_info尚未从磁盘载入, 不能据此判断nlink */
    bool destroy = (ip->ref == 0 && ip->valid_info &&
                    ip->disk_info.nlink == 0);
    if (destroy)
        ip->ref = 1; /* 删除期间占住cache槽位 */
    spinlock_release(&lk_inode_cache);

    if (destroy) {
        inode_lock(ip);
        inode_delete(ip);
        inode_unlock(ip);

        spinlock_acquire(&lk_inode_cache);
        ip->ref = 0;
        ip->inode_num = 0;
        ip->valid_info = false;
        spinlock_release(&lk_inode_cache);
    }
}

/* 删除磁盘inode及其数据块; 调用者持有ip->slk */
void inode_delete(inode_t *ip)
{
    assert(sleeplock_holding(&ip->slk), "inode_delete: slk not held");

    free_data_blocks(ip->disk_info.index);
    bitmap_free_inode(ip->inode_num);

    memset(&ip->disk_info, 0, sizeof(inode_disk_t));
    ip->valid_info = true;
    inode_rw(ip, true);
    ip->valid_info = false;
}

/*----------------------基于inode的数据读写操作--------------------*/

/* 从inode管理的逻辑数据区读取 [offset, offset+len) 到dst */
uint32 inode_read_data(inode_t *ip, uint32 offset, uint32 len, void *dst, bool is_user_dst)
{
    assert(sleeplock_holding(&ip->slk), "inode_read_data: slk not held");

    if (ip == NULL || dst == NULL || len == 0)
        return 0;
    if (offset >= ip->disk_info.size)
        return 0;
    if (len > ip->disk_info.size - offset)
        len = ip->disk_info.size - offset;

    uint32 done = 0;
    while (done < len) {
        uint32 cur = offset + done;
        uint32 logical = cur / BLOCK_SIZE;
        uint32 block_offset = cur % BLOCK_SIZE;
        uint32 chunk = BLOCK_SIZE - block_offset;
        if (chunk > len - done)
            chunk = len - done;

        uint32 block_num = locate_block(ip->disk_info.index, logical, false);
        if (block_num == 0)
            break;

        buffer_t *buf = buffer_get(block_num);
        if (buf == NULL)
            break;

        if (is_user_dst)
            uvm_copyout(myproc()->pgtbl, (uint64)dst + done,
                        (uint64)(buf->data + block_offset), chunk);
        else
            memmove((uint8 *)dst + done, buf->data + block_offset, chunk);
        buffer_put(buf);

        done += chunk;
    }
    return done;
}

/* 将src的数据写入inode管理的逻辑数据区 [offset, offset+len) */
uint32 inode_write_data(inode_t *ip, uint32 offset, uint32 len, void *src, bool is_user_src)
{
    assert(sleeplock_holding(&ip->slk), "inode_write_data: slk not held");

    if (ip == NULL || src == NULL || len == 0)
        return 0;
    if (offset > INODE_MAX_SIZE)
        return 0;
    if (len > INODE_MAX_SIZE - offset)
        len = INODE_MAX_SIZE - offset;

    uint32 done = 0;
    while (done < len) {
        uint32 cur = offset + done;
        uint32 logical = cur / BLOCK_SIZE;
        uint32 block_offset = cur % BLOCK_SIZE;
        uint32 chunk = BLOCK_SIZE - block_offset;
        if (chunk > len - done)
            chunk = len - done;

        uint32 block_num = locate_block(ip->disk_info.index, logical, true);
        if (block_num == 0)
            break;

        buffer_t *buf = buffer_get(block_num);
        if (buf == NULL)
            break;

        if (is_user_src)
            uvm_copyin(myproc()->pgtbl, (uint64)(buf->data + block_offset),
                       (uint64)src + done, chunk);
        else
            memmove(buf->data + block_offset, (uint8 *)src + done, chunk);
        buffer_write(buf);
        buffer_put(buf);

        done += chunk;
    }

    if (offset + done > ip->disk_info.size)
        ip->disk_info.size = offset + done;
    inode_rw(ip, true);

    return done;
}

static char *inode_type_list[] = {"DATA", "DIR", "DEVICE"};

/* 输出inode信息(for debug) */
void inode_print(inode_t *ip, char *name)
{
    assert(sleeplock_holding(&ip->slk), "inode_print: slk");

    spinlock_acquire(&lk_inode_cache);

    printf("inode %s:\n", name);
    printf("ref = %d, inode_num = %d, valid_info = %d\n",
           ip->ref, ip->inode_num, ip->valid_info);
    printf("type = %s, major = %d, minor = %d, nlink = %d, size = %d\n",
           inode_type_list[ip->disk_info.type], ip->disk_info.major,
           ip->disk_info.minor, ip->disk_info.nlink, ip->disk_info.size);

    printf("index_list = [ ");
    for (int i = 0; i < INODE_INDEX_1; i++)
        printf("%d ", ip->disk_info.index[i]);
    printf("] [ ");
    for (int i = INODE_INDEX_1; i < INODE_INDEX_2; i++)
        printf("%d ", ip->disk_info.index[i]);
    printf("] [ ");
    for (int i = INODE_INDEX_2; i < INODE_INDEX_3; i++)
        printf("%d ", ip->disk_info.index[i]);
    printf("]\n\n");

    spinlock_release(&lk_inode_cache);
}
