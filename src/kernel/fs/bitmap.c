/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"

extern super_block_t sb;

/*
    查询一个block中的所有bit, 找到空闲bit, 设置1并返回
    如果没有空闲bit, 返回BLOCK_NUM_UNUSED
*/
static uint32 bitmap_search_and_set(uint32 bitmap_block_num, uint32 max_bits)
{
    buffer_t *buf = buffer_get(bitmap_block_num);
    if (buf == NULL)
        return BLOCK_NUM_UNUSED;

    uint8 *data = buf->data;
    uint32 total_bytes = (max_bits + BIT_PER_BYTE - 1) / BIT_PER_BYTE;

    for (uint32 byte = 0; byte < total_bytes; byte++) {
        if (data[byte] == 0xFF)
            continue;

        for (uint32 bit = 0; bit < BIT_PER_BYTE; bit++) {
            uint32 bit_index = byte * BIT_PER_BYTE + bit;
            if (bit_index >= max_bits)
                break;

            if (!(data[byte] & (1U << bit))) {
                data[byte] |= (uint8)(1U << bit);
                buffer_write(buf);
                buffer_put(buf);
                return bit_index;
            }
        }
    }

    buffer_put(buf);
    return BLOCK_NUM_UNUSED;
}

/*
    将block中第index个bit设为0
*/
static void bitmap_clear(uint32 bitmap_block_num, uint32 index)
{
    buffer_t *buf = buffer_get(bitmap_block_num);
    if (buf == NULL)
        return;

    uint32 byte = index / BIT_PER_BYTE;
    uint32 bit = index % BIT_PER_BYTE;
    buf->data[byte] &= (uint8)~(1U << bit);
    buffer_write(buf);
    buffer_put(buf);
}

/* 获取一个空闲block, 返回其在全局block数组中的序号 */
uint32 bitmap_alloc_block()
{
    for (uint32 i = 0; i < sb.data_bitmap_blocks; i++) {
        uint32 max_bits = BIT_PER_BLOCK;
        uint32 remaining = sb.data_blocks - i * BIT_PER_BLOCK;
        if (remaining < BIT_PER_BLOCK)
            max_bits = remaining;

        uint32 bit = bitmap_search_and_set(sb.data_bitmap_firstblock + i, max_bits);
        if (bit != BLOCK_NUM_UNUSED)
            return sb.data_firstblock + i * BIT_PER_BLOCK + bit;
    }
    return BLOCK_NUM_UNUSED;
}

/* 获取一个空闲inode, 返回inode序号 */
uint32 bitmap_alloc_inode()
{
    for (uint32 i = 0; i < sb.inode_bitmap_blocks; i++) {
        uint32 max_bits = BIT_PER_BLOCK;
        uint32 remaining = sb.total_inodes - i * BIT_PER_BLOCK;
        if (remaining < BIT_PER_BLOCK)
            max_bits = remaining;

        uint32 bit = bitmap_search_and_set(sb.inode_bitmap_firstblock + i, max_bits);
        if (bit != BLOCK_NUM_UNUSED)
            return i * BIT_PER_BLOCK + bit;
    }
    return INVALID_INODE_NUM;
}

/* 释放一个block */
void bitmap_free_block(uint32 block_num)
{
    if (block_num < sb.data_firstblock ||
        block_num >= sb.data_firstblock + sb.data_blocks)
        return;

    uint32 offset = block_num - sb.data_firstblock;
    bitmap_clear(sb.data_bitmap_firstblock + offset / BIT_PER_BLOCK,
                 offset % BIT_PER_BLOCK);
}

/* 释放一个inode */
void bitmap_free_inode(uint32 inode_num)
{
    if (inode_num >= sb.total_inodes)
        return;

    bitmap_clear(sb.inode_bitmap_firstblock + inode_num / BIT_PER_BLOCK,
                 inode_num % BIT_PER_BLOCK);
}

/* 打印某个bitmap中所有分配出去的bit */
void bitmap_print(bool print_data_bitmap)
{
    uint32 first_block, bitmap_blocks, total_bits;
    uint32 global_base, current_bit = 0;

    if (print_data_bitmap) {
        printf("data bitmap alloced bits:\n");
        first_block = sb.data_bitmap_firstblock;
        bitmap_blocks = sb.data_bitmap_blocks;
        total_bits = sb.data_blocks;
        global_base = sb.data_firstblock;
    } else {
        printf("inode bitmap alloced bits:\n");
        first_block = sb.inode_bitmap_firstblock;
        bitmap_blocks = sb.inode_bitmap_blocks;
        total_bits = sb.total_inodes;
        global_base = 0;
    }

    for (uint32 block = 0; block < bitmap_blocks; block++) {
        uint32 bits_in_this_block = BIT_PER_BLOCK;
        if (current_bit + BIT_PER_BLOCK > total_bits)
            bits_in_this_block = total_bits - current_bit;

        buffer_t *buf = buffer_get(first_block + block);
        if (buf == NULL)
            continue;

        for (uint32 bit = 0; bit < bits_in_this_block; bit++) {
            uint32 byte = bit / BIT_PER_BYTE;
            uint32 shift = bit % BIT_PER_BYTE;
            if (buf->data[byte] & (uint8)(1U << shift))
                printf("%d ", global_base + current_bit);
            current_bit++;
        }
        buffer_put(buf);
    }
    printf("over!\n\n");
}
