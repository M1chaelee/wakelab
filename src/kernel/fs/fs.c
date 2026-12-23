/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"
#include "../proc/type.h"
#include "../proc/method.h"

super_block_t sb; /* 超级块 */

file_t file_table[N_FILE];
static spinlock_t lk_file_table;

/* 基于superblock输出磁盘布局信息 (for debug) */
static void sb_print()
{
    printf("\ndisk layout information:\n");
    printf("1. super block:  block[0]\n");
    printf("2. inode bitmap: block[%d - %d]\n", sb.inode_bitmap_firstblock,
           sb.inode_bitmap_firstblock + sb.inode_bitmap_blocks - 1);
    printf("3. inode region: block[%d - %d]\n", sb.inode_firstblock,
           sb.inode_firstblock + sb.inode_blocks - 1);
    printf("4. data bitmap:  block[%d - %d]\n", sb.data_bitmap_firstblock,
           sb.data_bitmap_firstblock + sb.data_bitmap_blocks - 1);
    printf("5. data region:  block[%d - %d]\n", sb.data_firstblock,
           sb.data_firstblock + sb.data_blocks - 1);
    printf("block size = %d Byte, total size = %d MB, total inode = %d\n\n",
           sb.block_size,
           (int)((unsigned long long)sb.total_blocks * sb.block_size / 1024 / 1024),
           sb.total_inodes);
}

/*----------------------------- file -----------------------------*/

void file_init()
{
    spinlock_init(&lk_file_table, "file_table");

    for (int i = 0; i < N_FILE; i++) {
        file_table[i].ref = 0;
        file_table[i].ip = NULL;
        file_table[i].offset = 0;
        file_table[i].readable = false;
        file_table[i].writbale = false;
    }
}

file_t *file_alloc()
{
    spinlock_acquire(&lk_file_table);

    for (int i = 0; i < N_FILE; i++) {
        if (file_table[i].ref == 0) {
            file_t *file = &file_table[i];
            file->ref = 1;
            file->ip = NULL;
            file->offset = 0;
            file->readable = false;
            file->writbale = false;
            spinlock_release(&lk_file_table);
            return file;
        }
    }

    spinlock_release(&lk_file_table);
    return NULL;
}

/* 打开文件; 失败返回NULL */
file_t *file_open(char *path, uint32 open_mode)
{
    if (path == NULL)
        return NULL;

    inode_t *ip = path_to_inode(path);

    if (ip == NULL) {
        if (!(open_mode & FILE_OPEN_CREATE))
            return NULL;
        ip = path_create_inode(path, INODE_TYPE_DATA,
                               INODE_MAJOR_DEFAULT, INODE_MINOR_DEFAULT);
        if (ip == NULL)
            return NULL;
    }

    inode_lock(ip);

    bool ok = true;
    switch (ip->disk_info.type) {
    case INODE_TYPE_DATA:
        break;
    case INODE_TYPE_DIR:
        /* 目录只允许以只读方式打开 */
        if (open_mode & FILE_OPEN_WRITE)
            ok = false;
        break;
    case INODE_TYPE_DIVICE:
        if (!device_open_check(ip->disk_info.major, open_mode))
            ok = false;
        break;
    default:
        ok = false;
        break;
    }

    file_t *file = ok ? file_alloc() : NULL;
    if (file != NULL) {
        file->ip = ip;
        file->offset = 0;
        file->readable = (open_mode & FILE_OPEN_READ) != 0;
        file->writbale = (open_mode & FILE_OPEN_WRITE) != 0;
    }

    inode_unlock(ip);

    if (file == NULL)
        inode_put(ip);

    return file;
}

void file_close(file_t *file)
{
    if (file == NULL)
        return;

    spinlock_acquire(&lk_file_table);

    if (file->ref == 0) {
        spinlock_release(&lk_file_table);
        return;
    }

    file->ref--;
    inode_t *ip = NULL;
    if (file->ref == 0) {
        ip = file->ip;
        file->ip = NULL;
        file->offset = 0;
        file->readable = false;
        file->writbale = false;
    }

    spinlock_release(&lk_file_table);

    if (ip != NULL)
        inode_put(ip);
}

uint32 file_read(file_t *file, uint32 len, uint64 dst, bool is_user_dst)
{
    if (file == NULL || file->ip == NULL || len == 0 || dst == 0)
        return 0;
    if (!file->readable)
        return 0;

    inode_lock(file->ip);

    inode_t *ip = file->ip;
    uint32 result = 0;

    switch (ip->disk_info.type) {
    case INODE_TYPE_DATA: {
        if (file->offset < ip->disk_info.size) {
            uint32 n = ip->disk_info.size - file->offset;
            if (n > len)
                n = len;
            result = inode_read_data(ip, file->offset, n, (void *)dst, is_user_dst);
            file->offset += result;
        }
        break;
    }
    case INODE_TYPE_DIR:
        result = dentry_transmit(ip, dst, len, is_user_dst);
        break;
    case INODE_TYPE_DIVICE:
        result = device_read_data(ip->disk_info.major, len, dst, is_user_dst);
        break;
    default:
        break;
    }

    inode_unlock(ip);
    return result;
}

uint32 file_write(file_t *file, uint32 len, uint64 src, bool is_user_src)
{
    if (file == NULL || file->ip == NULL || len == 0 || src == 0)
        return 0;
    if (!file->writbale)
        return 0;

    inode_lock(file->ip);

    inode_t *ip = file->ip;
    uint32 result = 0;

    switch (ip->disk_info.type) {
    case INODE_TYPE_DATA:
        result = inode_write_data(ip, file->offset, len, (void *)src, is_user_src);
        file->offset += result;
        break;
    case INODE_TYPE_DIVICE:
        result = device_write_data(ip->disk_info.major, len, src, is_user_src);
        break;
    default:
        break;
    }

    inode_unlock(ip);
    return result;
}

uint32 file_lseek(file_t *file, uint32 lseek_offset, uint32 lseek_flag)
{
    if (file == NULL)
        return (uint32)-1;

    switch (lseek_flag) {
    case FILE_LSEEK_SET:
        file->offset = lseek_offset;
        break;
    case FILE_LSEEK_ADD:
        file->offset += lseek_offset;
        break;
    case FILE_LSEEK_SUB:
        file->offset = lseek_offset > file->offset
                           ? 0 : file->offset - lseek_offset;
        break;
    default:
        return (uint32)-1;
    }

    return file->offset;
}

file_t *file_dup(file_t *file)
{
    if (file == NULL)
        return NULL;

    spinlock_acquire(&lk_file_table);
    if (file->ref > 0) {
        file->ref++;
        spinlock_release(&lk_file_table);
        return file;
    }
    spinlock_release(&lk_file_table);
    return NULL;
}

uint32 file_get_stat(file_t *file, uint64 user_dst)
{
    if (file == NULL || file->ip == NULL || user_dst == 0)
        return (uint32)-1;

    file_stat_t st;
    memset(&st, 0, sizeof(st));

    inode_lock(file->ip);
    st.type = file->ip->disk_info.type;
    st.nlink = file->ip->disk_info.nlink;
    st.size = file->ip->disk_info.size;
    st.inode_num = file->ip->inode_num;
    inode_unlock(file->ip);

    st.offset = file->offset;

    proc_t *p = myproc();
    if (p == NULL)
        return (uint32)-1;

    uvm_copyout(p->pgtbl, user_dst, (uint64)&st, sizeof(file_stat_t));
    return 0;
}

/* 文件系统初始化: 缓冲系统 -> 超级块 -> inode缓存 -> 设备文件 -> 文件表 */
void fs_init()
{
    buffer_init();

    buffer_t *buf = buffer_get(FS_SB_BLOCK);
    assert(buf != NULL, "fs_init: cannot read superblock");

    memmove(&sb, buf->data, sizeof(super_block_t));
    buffer_put(buf);

    assert(sb.magic_num == FS_MAGIC, "fs_init: bad filesystem magic");
    assert(sb.block_size == BLOCK_SIZE, "fs_init: bad block size");

    sb_print();
    inode_init();
    device_init();
    file_init();
}
