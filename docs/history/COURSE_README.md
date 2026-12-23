# 从本队 Lab 9 读到 WakeLab

[文档目录](../README.md) · 课程原文 · [迁移与修复](FIXES.md)

Lab 9 要把进程、内存、文件系统和系统调用连起来，让内核能从磁盘启动用户程序。WakeLab 继续使用这条启动路径。串口打印 `LAB_KERNEL` 时，队列已经建好。第一个等待者要到用户程序调用 `lab_consume` 时才会出现。

## 从上电到第一个用户进程

1. QEMU 以 `-bios none` 启动。[start.c](../../src/kernel/boot/start.c) 配置时钟和物理内存保护，再进入 S 模式。地址布局见[链接脚本](../../src/loader/kernel.ld)。
2. [main.c](../../src/kernel/main.c) 初始化物理内存、页表、磁盘和进程表。WakeLab 在这里调用 `waitq_init_all` 和 `lab_init`。看到 `WAITQ_SELFTEST_OK` 说明启动自检已通过，此时还没有运行用户实验。
3. [proc_make_first](../../src/kernel/proc/proc.c) 把内嵌的 [initcode](../../src/user/initcode.c) 放进首进程。调度器第一次切入后，`proc_return` 先释放进程锁。磁盘读取可能让进程睡眠，文件系统初始化要放在释放锁之后。
4. PID 1 调用 [fs_init](../../src/kernel/fs/fs.c)。[device_init](../../src/kernel/fs/device.c) 注册设备，按需创建 `/dev` 和六个节点。首进程设置工作目录和标准流，才进入用户态。

## 哪个程序会运行

默认入口是 `./test_1`。`initcode` 调用 `fork`，子进程用 `exec` 加载指定程序。课程的 [exec.c](../../src/kernel/proc/exec.c) 负责处理 ELF 和用户栈。父进程通过 `wait` 核对子进程身份与退出值。串口中的 `test sucess` 是代码保留的原始拼写。

[课程检查](../../scripts/check.py)在构建副本中逐项替换启动程序。[实验检查](../../scripts/check_lab.py)也使用构建目录，按用例运行演示和实验程序。直接执行 `bash scripts/run.sh "$work"` 时，如果看到 `INPUT:`，当前运行的是课程测试一。运行单消费者演示用 `bash scripts/check_env.sh --smoke`。

## 一次消费如何进入内核

[用户封装](../../src/user/syscall.c)传入通道号，[用户编号表](../../src/user/syscall_num.h)定义 `SYS_lab_consume=24`。陷阱进入内核后，[分发函数](../../src/kernel/syscall/syscall.c)从 `a7` 读取调用号，在表中找到 [sys_lab_consume](../../src/kernel/syscall/sysfunc.c)，并把返回值写回 `a0`。

如果通道为空，[lab_consume](../../src/kernel/lab/channel.c) 选择当前构建的等待路径。W1 登记到该通道的队列，B1 记录睡眠地址。两条路径最终都由课程调度器切换进程。恢复后要重新取得条件锁，才能判断这次是否有数据可读。下一步可对照[锁交接与事件编号](../DESIGN.md)阅读串口。

## 课程回归覆盖到哪里

测试一检查参数和标准流，测试二覆盖普通文件与目录操作，测试三核对硬链接读回，测试四检查设备。WakeLab 另加 [test_baseline.c](../../tests/test_baseline.c)，把进程回收、相对路径和硬链接放在一次运行里。各用例的判断条件见[课程回归的改动](../CONTRIBUTIONS.md#课程回归的改动)。
