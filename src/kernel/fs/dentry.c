/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"
#include "../proc/type.h"
#include "../proc/method.h"

/*
    目录的简化约定:
    1. type == INODE_TYPE_DIR 时只使用 index[0], 目录最多占一个block
    2. size 表示目录中已经使用到的字节数, 允许中间存在空洞
    3. name[0] == '\0' 表示该dentry槽位空闲
*/

/*----------------dentry的查找、增加、删除操作-----------------*/

/* 在目录ip中查找name, 返回inode_num或INVALID_INODE_NUM */
uint32 dentry_search(inode_t *ip, char *name)
{
    assert(sleeplock_holding(&ip->slk), "dentry_search: slk not held");
    assert(ip->disk_info.type == INODE_TYPE_DIR, "dentry_search: not dir");
    assert(name != NULL, "dentry_search: NULL name");

    if (ip->disk_info.index[0] == 0)
        return INVALID_INODE_NUM;

    buffer_t *buf = buffer_get(ip->disk_info.index[0]);
    dentry_t *de;
    uint32 result = INVALID_INODE_NUM;

    for (de = (dentry_t *)buf->data;
         de < (dentry_t *)(buf->data + BLOCK_SIZE); de++) {
        if (de->name[0] != '\0' &&
            strncmp(de->name, name, MAXLEN_FILENAME) == 0) {
            result = de->inode_num;
            break;
        }
    }

    buffer_put(buf);
    return result;
}

/*
    在目录ip中查找 inode_num 对应的目录项, 把名字复制到name.
    返回目录项偏移, 找不到返回INVALID_INODE_NUM.
*/
uint32 dentry_search_2(inode_t *ip, uint32 inode_num, char *name)
{
    assert(sleeplock_holding(&ip->slk), "dentry_search_2: slk not held");
    assert(ip->disk_info.type == INODE_TYPE_DIR, "dentry_search_2: not dir");

    if (ip->disk_info.index[0] == 0)
        return INVALID_INODE_NUM;

    buffer_t *buf = buffer_get(ip->disk_info.index[0]);
    dentry_t *de;
    uint32 result = INVALID_INODE_NUM;

    for (de = (dentry_t *)buf->data;
         de < (dentry_t *)(buf->data + BLOCK_SIZE); de++) {
        if (de->name[0] == '\0' || de->inode_num != inode_num)
            continue;
        if (strncmp(de->name, ".", MAXLEN_FILENAME) == 0 ||
            strncmp(de->name, "..", MAXLEN_FILENAME) == 0)
            continue;

        uint32 n = strlen(de->name);
        if (n >= MAXLEN_FILENAME)
            n = MAXLEN_FILENAME - 1;
        memmove(name, de->name, n);
        name[n] = '\0';
        result = (uint32)((uint8 *)de - buf->data);
        break;
    }

    buffer_put(buf);
    return result;
}

/* 在目录ip中插入新dentry, 成功返回偏移量, 失败返回-1 */
uint32 dentry_create(inode_t *ip, uint32 inode_num, char *name)
{
    assert(sleeplock_holding(&ip->slk), "dentry_create: slk not held");
    assert(ip->disk_info.type == INODE_TYPE_DIR, "dentry_create: not dir");

    if (ip == NULL || name == NULL || inode_num == INVALID_INODE_NUM)
        return -1;

    uint32 name_len = strlen(name);
    if (name_len == 0 || name_len >= MAXLEN_FILENAME)
        return -1;

    /* 目录还没有数据块时先申请一个 */
    if (ip->disk_info.index[0] == 0) {
        uint32 block_num = bitmap_alloc_block();
        if (block_num == BLOCK_NUM_UNUSED)
            return -1;

        ip->disk_info.index[0] = block_num;
        ip->disk_info.size = 0;

        buffer_t *new_buf = buffer_get(block_num);
        memset(new_buf->data, 0, BLOCK_SIZE);
        buffer_write(new_buf);
        buffer_put(new_buf);
    }

    /* 不允许重名 */
    if (dentry_search(ip, name) != INVALID_INODE_NUM)
        return -1;

    buffer_t *buf = buffer_get(ip->disk_info.index[0]);
    dentry_t *de;
    uint32 offset = (uint32)-1;

    for (de = (dentry_t *)buf->data;
         de < (dentry_t *)(buf->data + BLOCK_SIZE); de++) {
        if (de->name[0] == '\0') {
            offset = (uint32)((uint8 *)de - buf->data);
            break;
        }
    }

    if (offset == (uint32)-1) {
        buffer_put(buf);
        return -1;
    }

    memmove(de->name, name, name_len);
    de->name[name_len] = '\0';
    de->inode_num = inode_num;

    if (ip->disk_info.size < offset + sizeof(dentry_t))
        ip->disk_info.size = offset + sizeof(dentry_t);

    buffer_write(buf);
    buffer_put(buf);

    inode_rw(ip, true);
    return offset;
}

/* 删除目录ip下名为name的dentry, 返回其inode_num */
uint32 dentry_delete(inode_t *ip, char *name)
{
    assert(sleeplock_holding(&ip->slk), "dentry_delete: slk not held");
    assert(ip->disk_info.type == INODE_TYPE_DIR, "dentry_delete: not dir");

    if (ip == NULL || name == NULL || ip->disk_info.index[0] == 0)
        return INVALID_INODE_NUM;

    buffer_t *buf = buffer_get(ip->disk_info.index[0]);
    dentry_t *de;
    uint32 result = INVALID_INODE_NUM;

    for (de = (dentry_t *)buf->data;
         de < (dentry_t *)(buf->data + BLOCK_SIZE); de++) {
        if (de->name[0] != '\0' &&
            strncmp(de->name, name, MAXLEN_FILENAME) == 0) {
            result = de->inode_num;
            de->name[0] = '\0';
            de->inode_num = 0;
            buffer_write(buf);
            break;
        }
    }

    buffer_put(buf);

    if (result != INVALID_INODE_NUM)
        inode_rw(ip, true);

    return result;
}

/* 把目录中的有效目录项紧凑地复制到 dst, 返回复制字节数 */
uint32 dentry_transmit(inode_t *ip, uint64 dst, uint32 len, bool is_user_dst)
{
    assert(sleeplock_holding(&ip->slk), "dentry_transmit: slk not held");
    assert(ip->disk_info.type == INODE_TYPE_DIR, "dentry_transmit: not dir");

    if (ip->disk_info.index[0] == 0)
        return 0;

    proc_t *p = myproc();
    buffer_t *buf = buffer_get(ip->disk_info.index[0]);
    dentry_t *de;
    uint32 copied = 0;

    for (de = (dentry_t *)buf->data;
         de < (dentry_t *)(buf->data + BLOCK_SIZE); de++) {
        if (de->name[0] == '\0')
            continue;
        if (copied + sizeof(dentry_t) > len)
            break;

        if (is_user_dst)
            uvm_copyout(p->pgtbl, dst + copied, (uint64)de, sizeof(dentry_t));
        else
            memmove((void *)(dst + copied), de, sizeof(dentry_t));
        copied += sizeof(dentry_t);
    }

    buffer_put(buf);
    return copied;
}

/* 输出目录中所有有效目录项的信息 (for debug) */
void dentry_print(inode_t *ip)
{
    assert(sleeplock_holding(&ip->slk), "dentry_print: slk");
    assert(ip->disk_info.type == INODE_TYPE_DIR, "dentry_print: not dir");
    assert(ip->disk_info.index[0] != 0, "dentry_print: invalid index[0]");

    printf("inode_num = %d, dentries:\n", ip->inode_num);

    buffer_t *buf = buffer_get(ip->disk_info.index[0]);
    dentry_t *de;
    for (de = (dentry_t *)buf->data;
         de < (dentry_t *)(buf->data + BLOCK_SIZE); de++) {
        if (de->name[0] != '\0') {
            printf("dentry: offset = %d, inode_num = %d, name = %s\n",
                   (uint32)((uint8 *)de - buf->data), de->inode_num, de->name);
        }
    }
    buffer_put(buf);

    printf("\n");
}

/*------------------从文件名到文件路径-----------------*/

/*
    Examples:
    get_element("a/bb/c", name) = "bb/c" + name = "a"
    get_element("///aa//bb", name) = "bb" + name = "aa"
    get_element("aaa", name) = "" + name = "aaa"
    get_element("", name) = NULL + name = ""
    get_element("//", name) = NULL + name = ""
*/
static char *get_element(char *path, char *name)
{
    while (*path == '/')
        path++;

    if (*path == 0) {
        name[0] = 0;
        return NULL;
    }

    char *start = path;
    while (*path != '/' && *path != 0)
        path++;

    int len = path - start;
    len = MIN(len, MAXLEN_FILENAME - 1);
    memmove(name, start, len);
    name[len] = 0;

    while (*path == '/')
        path++;

    return path;
}

/* 绝对路径从根开始, 相对路径从进程cwd开始 */
static inode_t *path_start_inode(char *path)
{
    if (path[0] == '/')
        return inode_get(ROOT_INODE);

    proc_t *p = myproc();
    if (p != NULL && p->cwd != NULL)
        return inode_dup(p->cwd);
    return inode_get(ROOT_INODE);
}

/*
    解析路径.
    find_parent_inode == true 返回父目录, 并把最后一级名字写入name;
    否则返回目标inode.
    失败返回NULL.
*/
static inode_t *__path_to_inode(char *path, char *name, bool find_parent_inode)
{
    if (path == NULL || name == NULL)
        return NULL;

    inode_t *cur = path_start_inode(path);
    if (cur == NULL)
        return NULL;
    inode_lock(cur);

    char component[MAXLEN_FILENAME];
    char *rest = path;

    for (;;) {
        rest = get_element(rest, component);

        /* 路径结束: 空路径或根目录 */
        if (component[0] == '\0') {
            inode_unlock(cur);
            if (find_parent_inode) {
                inode_put(cur);
                return NULL;
            }
            return cur;
        }

        bool last = (rest == NULL || rest[0] == '\0');

        if (strncmp(component, ".", MAXLEN_FILENAME) == 0) {
            if (last && find_parent_inode) {
                memmove(name, ".", 2);
                inode_unlock(cur);
                return cur;
            }
            if (last) {
                inode_unlock(cur);
                return cur;
            }
            continue;
        }

        if (strncmp(component, "..", MAXLEN_FILENAME) == 0) {
            uint32 parent_num = dentry_search(cur, "..");
            if (parent_num == INVALID_INODE_NUM) {
                inode_unlock(cur);
                inode_put(cur);
                return NULL;
            }

            inode_t *parent = inode_get(parent_num);
            inode_unlock(cur);
            inode_put(cur);
            if (parent == NULL)
                return NULL;

            if (last && find_parent_inode) {
                memmove(name, "..", 3);
                return parent;
            }
            if (last)
                return parent;

            cur = parent;
            inode_lock(cur);
            continue;
        }

        if (last && find_parent_inode) {
            uint32 n = strlen(component);
            if (n >= MAXLEN_FILENAME)
                n = MAXLEN_FILENAME - 1;
            memmove(name, component, n);
            name[n] = '\0';
            inode_unlock(cur);
            return cur;
        }

        uint32 next_num = dentry_search(cur, component);
        if (next_num == INVALID_INODE_NUM) {
            inode_unlock(cur);
            inode_put(cur);
            return NULL;
        }

        if (last) {
            inode_unlock(cur);
            inode_put(cur);
            return inode_get(next_num);
        }

        inode_t *next = inode_get(next_num);
        if (next == NULL) {
            inode_unlock(cur);
            inode_put(cur);
            return NULL;
        }

        inode_unlock(cur);
        inode_put(cur);

        cur = next;
        inode_lock(cur);
    }
}

/* 基于path寻找inode, 失败返回NULL */
inode_t *path_to_inode(char *path)
{
    char name[MAXLEN_FILENAME];
    return __path_to_inode(path, name, false);
}

/* 基于path寻找父目录, 并把最后一级名字写入name */
inode_t *path_to_parent_inode(char *path, char *name)
{
    return __path_to_inode(path, name, true);
}

/* 获取目录ip的绝对路径, 返回写入长度; 失败返回0 */
uint32 inode_to_path(inode_t *ip, char *path, uint32 len)
{
    static char names[32][MAXLEN_FILENAME];
    uint32 depth = 0;
    inode_t *cur;

    if (ip == NULL || path == NULL || len < 2)
        return 0;

    cur = inode_dup(ip);
    inode_lock(cur);

    while (cur->inode_num != ROOT_INODE) {
        if (depth >= 32) {
            inode_unlock(cur);
            inode_put(cur);
            return 0;
        }

        uint32 cur_num = cur->inode_num;
        uint32 parent_num = dentry_search(cur, "..");
        if (parent_num == INVALID_INODE_NUM) {
            inode_unlock(cur);
            inode_put(cur);
            return 0;
        }

        inode_unlock(cur);
        inode_put(cur);

        inode_t *parent = inode_get(parent_num);
        if (parent == NULL)
            return 0;
        inode_lock(parent);

        char name[MAXLEN_FILENAME];
        if (dentry_search_2(parent, cur_num, name) == INVALID_INODE_NUM) {
            inode_unlock(parent);
            inode_put(parent);
            return 0;
        }

        uint32 n = strlen(name);
        memmove(names[depth], name, n + 1);
        depth++;

        cur = parent;
    }

    inode_unlock(cur);
    inode_put(cur);

    uint32 pos = 0;
    path[pos++] = '/';
    while (depth > 0) {
        depth--;
        uint32 n = strlen(names[depth]);
        if (pos + n + 2 > len)
            return 0;
        memmove(path + pos, names[depth], n);
        pos += n;
        path[pos++] = '/';
    }
    if (pos > 1)
        pos--;          /* 去掉末尾多余的 '/' */
    path[pos] = '\0';
    return pos;
}

/* 按path创建新inode; 成功返回ref=1且未上锁的inode */
inode_t *path_create_inode(char *path, uint16 type, uint16 major, uint16 minor)
{
    char name[MAXLEN_FILENAME];
    inode_t *parent = path_to_parent_inode(path, name);

    if (parent == NULL)
        return NULL;

    inode_lock(parent);
    if (parent->disk_info.type != INODE_TYPE_DIR ||
        dentry_search(parent, name) != INVALID_INODE_NUM) {
        inode_unlock(parent);
        inode_put(parent);
        return NULL;
    }

    uint32 parent_num = parent->inode_num;
    inode_t *ip = inode_create(type, major, minor);
    if (ip == NULL) {
        inode_unlock(parent);
        inode_put(parent);
        return NULL;
    }

    if (dentry_create(parent, ip->inode_num, name) == (uint32)-1) {
        inode_unlock(parent);
        inode_put(parent);

        inode_lock(ip);
        ip->disk_info.nlink = 0;
        inode_unlock(ip);
        inode_put(ip);
        return NULL;
    }

    inode_unlock(parent);
    inode_put(parent);

    /* 新目录需要自己的 "." 和 ".." */
    if (type == INODE_TYPE_DIR) {
        inode_lock(ip);
        dentry_create(ip, ip->inode_num, ".");
        dentry_create(ip, parent_num, "..");
        inode_unlock(ip);
    }

    return ip;
}

/* 建立硬链接 */
uint32 path_link(char *old_path, char *new_path)
{
    inode_t *ip = path_to_inode(old_path);
    if (ip == NULL)
        return (uint32)-1;

    char name[MAXLEN_FILENAME];
    inode_t *parent = path_to_parent_inode(new_path, name);
    if (parent == NULL) {
        inode_put(ip);
        return (uint32)-1;
    }

    inode_lock(ip);
    inode_lock(parent);

    uint32 ret = (uint32)-1;
    if (parent->disk_info.type == INODE_TYPE_DIR &&
        dentry_search(parent, name) == INVALID_INODE_NUM &&
        dentry_create(parent, ip->inode_num, name) != (uint32)-1) {
        ip->disk_info.nlink++;
        inode_rw(ip, true);
        ret = 0;
    }

    inode_unlock(parent);
    inode_unlock(ip);
    inode_put(parent);
    inode_put(ip);

    return ret;
}

/* 删除目录项并减少链接数 */
uint32 path_unlink(char *path)
{
    char name[MAXLEN_FILENAME];
    inode_t *parent = path_to_parent_inode(path, name);
    if (parent == NULL)
        return (uint32)-1;

    inode_lock(parent);

    uint32 inode_num = dentry_search(parent, name);
    if (inode_num == INVALID_INODE_NUM) {
        inode_unlock(parent);
        inode_put(parent);
        return (uint32)-1;
    }

    inode_t *ip = inode_get(inode_num);
    if (ip == NULL) {
        inode_unlock(parent);
        inode_put(parent);
        return (uint32)-1;
    }
    inode_lock(ip);

    /* 目录必须为空 (只允许 "." 和 "..") 才能删除 */
    if (ip->disk_info.type == INODE_TYPE_DIR && ip->disk_info.index[0] != 0) {
        buffer_t *buf = buffer_get(ip->disk_info.index[0]);
        dentry_t *de;
        for (de = (dentry_t *)buf->data;
             de < (dentry_t *)(buf->data + BLOCK_SIZE); de++) {
            if (de->name[0] == '\0')
                continue;
            if (strncmp(de->name, ".", MAXLEN_FILENAME) == 0 ||
                strncmp(de->name, "..", MAXLEN_FILENAME) == 0)
                continue;
            buffer_put(buf);
            inode_unlock(ip);
            inode_put(ip);
            inode_unlock(parent);
            inode_put(parent);
            return (uint32)-1;
        }
        buffer_put(buf);
    }

    if (dentry_delete(parent, name) == INVALID_INODE_NUM) {
        inode_unlock(ip);
        inode_put(ip);
        inode_unlock(parent);
        inode_put(parent);
        return (uint32)-1;
    }

    ip->disk_info.nlink--;
    inode_rw(ip, true);

    inode_unlock(ip);
    inode_unlock(parent);

    inode_put(ip);
    inode_put(parent);
    return 0;
}
