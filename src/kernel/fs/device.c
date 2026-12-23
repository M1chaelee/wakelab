/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"
#include "../proc/mod.h"
#include "../mem/mod.h"

#define STR_MAXLEN 127

device_t device_table[N_DEVICE];

/*--------------------------- 六种设备 ---------------------------*/

static uint32 device_stdin_read(uint32 len, uint64 dst, bool is_user_dst)
{
    return cons_read(len, dst, is_user_dst);
}

static uint32 device_stdout_write(uint32 len, uint64 src, bool is_user_src)
{
    return cons_write(len, src, is_user_src);
}

static uint32 device_stderr_write(uint32 len, uint64 src, bool is_user_src)
{
    cons_write(7, (uint64)"ERROR: ", false);
    return cons_write(len, src, is_user_src);
}

static uint32 device_zero_read(uint32 len, uint64 dst, bool is_user_dst)
{
    char zeros[64] = {0};
    proc_t *p = myproc();
    uint32 done = 0;

    while (done < len) {
        uint32 n = MIN(len - done, sizeof(zeros));
        if (is_user_dst)
            uvm_copyout(p->pgtbl, dst + done, (uint64)zeros, n);
        else
            memmove((void *)(dst + done), zeros, n);
        done += n;
    }
    return done;
}

static uint32 device_null_read(uint32 len, uint64 dst, bool is_user_dst)
{
    (void)len;
    (void)dst;
    (void)is_user_dst;
    return 0;
}

static uint32 device_null_write(uint32 len, uint64 src, bool is_user_src)
{
    (void)src;
    (void)is_user_src;
    return len;
}

/* 彩蛋: 笨蛋版 GPT */
static uint32 device_gpt0_write(uint32 len, uint64 src, bool is_user_src)
{
    char tmp[STR_MAXLEN + 1];
    proc_t *p = myproc();

    if (len > STR_MAXLEN)
        len = STR_MAXLEN;

    if (is_user_src)
        uvm_copyin(p->pgtbl, (uint64)tmp, src, len);
    else
        memmove(tmp, (void *)src, len);
    tmp[len] = '\0';

    if (strncmp(tmp, "Hello", 5) == 0) {
        char msg[] = "Hi, I am gpt0!\n";
        cons_write(strlen(msg), (uint64)msg, false);
    } else if (strncmp(tmp, "Guess who I am", 14) == 0) {
        printf("Your procid is %d and name is %s.\n", p->pid, p->name);
    } else if (strncmp(tmp, "How many free memory left", 25) == 0) {
        uint32 kern_free = 0, user_free = 0;
        pmem_stat(&kern_free, &user_free);
        printf("We have %d free pages in kernel space, %d free pages in user space!\n",
               kern_free, user_free);
    } else if (strncmp(tmp, "Good job", 8) == 0) {
        char msg[] = "Thanks for your kind words!\n";
        cons_write(strlen(msg), (uint64)msg, false);
    } else {
        char msg[] = "Sorry, I can not understand it.\n";
        cons_write(strlen(msg), (uint64)msg, false);
    }

    return len;
}

static void device_register(uint32 index, char *name,
                            uint32 (*read)(uint32, uint64, bool),
                            uint32 (*write)(uint32, uint64, bool))
{
    assert(index < N_DEVICE, "device_register: index out of range");
    uint32 n = strlen(name);
    memmove(device_table[index].name, name, n + 1);
    device_table[index].read = read;
    device_table[index].write = write;
}

/*--------------------------- 对外接口 ---------------------------*/

void device_init()
{
    for (int i = 0; i < N_DEVICE; i++) {
        memset(device_table[i].name, 0, MAXLEN_FILENAME);
        device_table[i].read = NULL;
        device_table[i].write = NULL;
    }

    device_register(INODE_MAJOR_STDIN,  "stdin",  device_stdin_read,  NULL);
    device_register(INODE_MAJOR_STDOUT, "stdout", NULL, device_stdout_write);
    device_register(INODE_MAJOR_STDERR, "stderr", NULL, device_stderr_write);
    device_register(INODE_MAJOR_ZERO,   "zero",   device_zero_read,  NULL);
    device_register(INODE_MAJOR_NULL,   "null",   device_null_read,  device_null_write);
    device_register(INODE_MAJOR_GPT0,   "gpt0",   NULL, device_gpt0_write);

    /* 确保 /dev 以及六个设备文件存在于磁盘上 */
    inode_t *dev = path_to_inode("/dev");
    if (dev == NULL) {
        dev = path_create_inode("/dev", INODE_TYPE_DIR,
                                INODE_MAJOR_DEFAULT, INODE_MINOR_DEFAULT);
        assert(dev != NULL, "device_init: cannot create /dev");
    }
    inode_put(dev);

    struct {
        const char *name;
        uint16 major;
    } files[] = {
        {"stdin",  INODE_MAJOR_STDIN},
        {"stdout", INODE_MAJOR_STDOUT},
        {"stderr", INODE_MAJOR_STDERR},
        {"zero",   INODE_MAJOR_ZERO},
        {"null",   INODE_MAJOR_NULL},
        {"gpt0",   INODE_MAJOR_GPT0},
    };

    for (uint32 i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        char path[MAXLEN_FILENAME + 8] = "/dev/";
        uint32 base = strlen(path);
        uint32 n = strlen(files[i].name);
        memmove(path + base, files[i].name, n + 1);

        inode_t *ip = path_to_inode(path);
        if (ip == NULL) {
            ip = path_create_inode(path, INODE_TYPE_DIVICE,
                                   files[i].major, INODE_MINOR_DEFAULT);
            assert(ip != NULL, "device_init: cannot create device file");
        }
        inode_put(ip);
    }
}

bool device_open_check(uint16 major, uint32 open_mode)
{
    if (major >= N_DEVICE || device_table[major].name[0] == '\0')
        return false;

    if ((open_mode & FILE_OPEN_READ) && device_table[major].read == NULL)
        return false;
    if ((open_mode & FILE_OPEN_WRITE) && device_table[major].write == NULL)
        return false;

    return true;
}

uint32 device_read_data(uint16 major, uint32 len, uint64 dst, bool is_user_dst)
{
    if (major >= N_DEVICE || device_table[major].read == NULL)
        return 0;
    return device_table[major].read(len, dst, is_user_dst);
}

uint32 device_write_data(uint16 major, uint32 len, uint64 src, bool is_user_src)
{
    if (major >= N_DEVICE || device_table[major].write == NULL)
        return 0;
    return device_table[major].write(len, src, is_user_src);
}
