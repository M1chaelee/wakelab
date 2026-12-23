# WakeLab 内核设计与接口

[项目首页](../README.md) · [实验原理与时序图](teaching/实验指导书.md) · [环境搭建](ENVIRONMENT.md)

两个子进程都拿到了预期的值，第一次写入时却可能只唤醒了一个等待者。要检查广播是否正确，得把三个时刻分开看。进程何时就绪？调度器何时选中它？最后是谁取走了数据？

## 参照版本与增量贡献

### 哪些能力来自课程

OSLab 2026 学生骨架提供课程接口、起始代码和测试程序。我们在本队 Lab 9 的进程管理、内存、陷阱处理和文件系统上运行 WakeLab。首进程怎样从磁盘启动用户程序，见[课程导读](history/COURSE_README.md)。

旧版 WakeLab `e3e87e9` 曾使用 课程参考答案 作为内核基线。队伍当时开发的通道、追踪器和等待队列随实验层一起迁移。现版沿用本队 Lab 9 的调度上下文和系统调用表，按它的 32 位退出状态回收进程，设备检查也改到内核创建 `/dev` 之后。

### 我们怎样验证一次唤醒

| 课程已有的行为 | WakeLab 的改动 | 在哪里验证 |
| --- | --- | --- |
| 睡眠进程按等待地址匹配，唤醒时扫描进程表 | W1 把等待者挂到对应通道，B1 保留同接口的扫描路径。两版都唤醒所有匹配者 | [九种负载](PERFORMANCE.md)分别记录槽数、节点数和时间 |
| 调度器挑选可运行进程 | 为进程槽增加代次，分开记录就绪、调度和消费 | T04 检查三人次就绪，T08 检查槽位复用。见[场景判定](../scripts/check_lab.py) |
| 消费者在持锁期间检查条件 | M1-1 故意在放锁后沿用旧判断，M1-2 在唤醒后跳过复查 | [故障复现](../scripts/check_m1.py)检查事件次序和计数，超时本身不能证明错误已复现 |
| 课程程序用退出状态报告结果 | 增加轨迹完整性检查、实验二与三的独立评分和两套可构建的教学包 | [实验指导书](teaching/实验指导书.md#相对现有实验的改进与创新点)及[教师手册](teaching/README.md) |

以迁移快照 `622d2a6` 为准，课程仓库的 71 个源文件中 54 个保留原内容，17 个有修改，另增 18 个文件。新增文件包含从旧版移植的实验代码。后续来源注释不计入这组数字。课程骨架、本队课程实现和旧版参考内核各自的代码许可均为 GPL v2。源文件头标明课程来源，逐项比较方法见[来源说明](PROVENANCE.md)。自编教学文档按 [CC BY-SA 4.0](LICENSE-DOCS.md) 发布。

## AI 使用说明

12 月 7 日，队伍使用 Claude Code 接入 DeepSeek API 开发初版实验、修复故障。队员回忆当天使用的模型应为 DeepSeek V4.1 Flash，现有记录只能核实工具和服务名称。OpenAI Codex 辅助调试、移植和测试。12 月 23 日，队伍用 DeepSeek Harness 复核终检报告，运行环境标注的模型为 `deepseek-flash`。各阶段采用了哪些修改，见[工具使用清单](PROVENANCE.md#ai-工具使用与历史记录)。

以实验四为例，先在 23 份正确轨迹的副本上保留两次消费的值，分别改动通道、生产者代次或调度记录，检查脚本能否拒绝这 69 个反例。终检时又发现，即使通知人数或累计消费数不合理，原有判定仍可能通过。修订后的检查见[12 月 23 日复核记录](history/REVIEW_2026-12-23.md)。

## 1. 版本边界

| 版本 | 提交或构建方式 | 用途 |
| --- | --- | --- |
| B0 | `dbdd8bc` | 团队课程仓库的 Lab 9 快照 |
| 移植前版本 | `e3e87e9` | WakeLab 实验功能的来源，GitLab 保留该提交供追溯 |
| W1 | 默认构建 | 实验资源使用等待队列；其余通道仍走 B1 路径 |
| B1 对照 | `bash scripts/build.sh --b1` | 与 W1 相同接口、相同 `wake_all` 语义，但用扫描唤醒做性能对照 |
| M1-1 | `bash scripts/build.sh --m1=1` | 教学错误：依据释放条件锁前的过期判断入睡 |
| M1-2 | `bash scripts/build.sh --m1=2` | 教学错误：唤醒后不复查条件（`if` 代替 `while`） |
| W1-L2 | `bash scripts/build.sh --lesson=2` | 仅实验二。真实生产者在释放条件锁的窗口内写入，恢复函数由学生实现 |
| W1-L3 | `bash scripts/build.sh --lesson=3` | 仅实验三。基础结构检查后的只读审计及用户态探针由学生实现 |

W1、W1-L2 和 W1-L3 的轨迹里，variant 都是 0。单看这个值分不清三个版本，评分时还要看 build-config 和 manifest 中的 kernel_version。作答版只运行指定场景，其他教学错误变体和性能对照版本单独编译。

本版在单核 QEMU `virt` 上运行。共享缓冲区只能放 1 个值。3 个实验队列都是静态的，采用 `wake_all` 语义，运行期间不销毁。

### 启动前提

[启动入口](../src/kernel/boot/start.c)通过 PMP 允许 S 模式访问物理内存，分页权限由页表控制。仅在 QEMU virt、单核、128 MiB、无 BIOS 的配置验证。

## 2. 模块与文件

| 文件 | 责任 |
| --- | --- |
| [main.c](../src/kernel/main.c) | 初始化进程表后调用 `waitq_init_all`、`lab_init` 和 `waitq_selftest`，再创建首进程 |
| `src/kernel/proc/waitq.c` | 队列登记/摘除、睡眠、全部唤醒、结构检查、启动自检 |
| `src/kernel/proc/type.h` | `waitq_t`；`proc` 增加 `waitq`/`wait_prev`/`wait_next`/`generation` |
| `src/kernel/proc/proc.c` | 槽位代次；回收断言；调度与退出事件 |
| `src/kernel/lab/channel.c` | 容量 1 缓冲区、生产/消费、B1 对照路径、M1 变体、统计 |
| `src/kernel/lab/trace.c` | 定长事件缓冲区、序号、丢失计数、冻结与串口导出 |
| `src/kernel/lab/type.h` | 事件编号、48 字节记录、状态快照 |
| `src/kernel/syscall/*` | 系统调用 23–34 的声明、实现与分发 |
| `src/user/lab_*.c` | T01–T12 场景程序与性能程序 |
| `scripts/check_lab.py`、`check_m1.py`、`perf_lab.py` | 自动回归、错误变体验证、性能对照 |
| `tools/lablog.py`、`report.py`、`metrics.py` | 串口解析、离线报告、指标汇总 |

## 3. 数据结构

```c
struct waitq {            // 静态队列，首版运行期不销毁
    uint32 id;            // 稳定编号
    proc_t *head, *tail;
    uint32 count;         // 等待者数量
};

struct proc {
    /* ...既有字段... */
    waitq_t *waitq;       // NULL 表示不在任何队列
    struct proc *wait_prev, *wait_next;
    uint32 generation;    // 槽位每次复用递增
};

struct lab_channel {      // 容量为 1
    spinlock_t cond_lock; // 条件锁
    waitq_t *q;
    uint64 value, produced, consumed;
    uint32 count;         // 0 或 1
    uint32 id;
};
```

## 4. 锁顺序与调度交接

统一获取顺序：**条件锁 → 等待子系统锁 `wait_lock` → 目标进程锁 `p->lk`**。

- `waitq_sleep(q, cond_lock)`：
  1. 断言持有 `cond_lock`；
  2. 获取 `wait_lock`；若当前进程已登记则**明确拒绝**（返回 -1，不睡眠）；
  3. 获取 `p->lk`，登记入队，置 `SLEEPING`，`sleep_space = NULL`；
  4. 先在已登记状态下释放 `cond_lock`，再释放 `wait_lock`；
  5. 调用 `proc_sched()`：此时只持有 `p->lk`，中断关闭，`noff == 1`；
  6. 恢复后释放 `p->lk`，重新获取 `cond_lock` 返回。
- `waitq_wake_all(q)`：调用者持有 `cond_lock`；获取 `wait_lock`，逐个获取 `p->lk`，仅当 `p->waitq == q && state == SLEEPING` 时摘链、清空指针、置 `RUNNABLE`；先保存 `next` 再摘链。
- 调度器在切换前获取 `p->lk`，进程恢复后释放。`proc_sched` 还会检查进程已经离开 `RUNNING`，并在 `swtch` 前后保存和恢复 `cpu->origin`。详见[调度切换](history/FIXES.md#调度切换时保存什么)。
- 条件锁保护资源条件；生产者在同一条件锁内完成“改条件 + 通知”，正常路径中消费者从检查条件到登记完成一直持有条件锁。
- 统计口径：`notifies` 是通知调用次数；`ready` 是实际被置为 `RUNNABLE` 的等待者数；`visits` 是 W1 唤醒路径遍历的等待节点数（每访问一个节点就计数，不只看成功摘链）；`scanned` 是 B1 扫描的进程槽数。B1 的 `proc_wakeup_on` 返回实际唤醒人数，供 `ready` 累加。普通 `proc_wakeup` 也调用它，但不返回人数。B1 的通知事件不读取 W1 队列长度。

## 5. 接口

### 内核

```c
void waitq_init_all(void);
waitq_t *waitq_get(uint32 id);
int  waitq_sleep(waitq_t *q, spinlock_t *cond_lock);
void waitq_wake_all(waitq_t *q);
uint32 waitq_waiter_count(waitq_t *q);
int  waitq_check(waitq_t *q);      // 0 通过
int  waitq_selftest(void);         // 启动期，0 通过并打印 WAITQ_SELFTEST_OK

void trace_record(uint16 event, uint16 qid, uint32 pid, uint32 gen,
                  uint8 state, uint64 a0, uint64 a1);
void trace_here(uint16 event, uint16 qid, uint64 a0, uint64 a1);
void trace_freeze(void);
int  trace_export(void);
```

### 系统调用（用户编号 23–34）

| 编号 | 名称 | 语义 |
| --- | --- | --- |
| 23 | `lab_produce(ch, value)` | 成功 0；通道非法或已满 -1，不覆盖 |
| 24 | `lab_consume(ch)` | 成功返回 64 位数据，失败返回 -1。数据全为 1 时与错误返回值的位模式相同，仅凭返回值无法区分，实验避开该值 |
| 25 | `lab_status(ch, addr)` | 拷贝通道状态快照 |
| 26 | `lab_trace_freeze()` | 冻结缓冲区 |
| 27 | `lab_trace_export()` | 串口导出，返回记录数 |
| 28 | `lab_checkpoint(tag, value)` | 记录检查点事件 |
| 29 | `lab_check_queue(ch)` | 结构检查，0 通过 |
| 30 | `lab_ticks()` | 系统 tick（粗粒度） |
| 31 | `lab_variant()` | W1=0、B1=10、M1=1/2 |
| 32 | `lab_trace_enable(on)` | 0 关闭，1 全记录，2 开启就绪与调度性能窗口（每次启动一个）。返回先前状态；冻结后调用返回 -1 且保持原记录 |
| 33 | `lab_generation()` | 当前进程槽位代次 |
| 34 | `lab_yield()` | 背景进程主动让出 CPU，自 `ac727e2` 起提供 |

## 6. 不变量与实现位置

| 编号 | 不变量 | 实现/检查 |
| --- | --- | --- |
| I01 | 一个进程最多在一个队列，节点不重复 | `enqueue_checked_locked` 拒绝重复；`waitq_selftest`；`waitq_check` |
| I02 | 队列成员必须是 `SLEEPING` | `waitq_wake_all` 条件判断；`waitq_check` 逐节点检查 |
| I03 | 变 `RUNNABLE` 前已摘链并清空指针 | `dequeue_locked` 先执行，再置状态 |
| I04 | 回收前没有等待节点；复用使用新代次 | `proc_free` 检查 `waitq`、`wait_prev`、`wait_next` 均为空；`proc_alloc` 递增 `generation` |
| I05 | 条件与资源只在条件锁内检查/更新 | `lab_produce`/`lab_consume` 在访问资源时持有 `cond_lock`，等待期间由睡眠协议交接 |
| I06 | 进入 `proc_sched` 不持有业务锁 | `waitq_sleep` 先释放条件锁与等待锁；`proc_sched` 断言 |
| I07 | 队列计数与节点一致、链表无环 | `waitq_check` 双向校验与 N_PROC 上限防环 |

## 7. 事件协议

记录固定 48 字节（编译期断言）：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| seq | u64 | 单调序号，从 0 开始 |
| time | u64 | schema 2 的 CLINT mtime，flags bit0=1 |
| pid / generation | u32 / u32 | 进程与槽位代次 |
| queue_id / event | u16 / u16 | 资源编号 / 事件类型 |
| state / cpu / flags | u8 / u8 / u16 | 进程状态 / CPU / 标志 |
| arg0 / arg1 | u64 / u64 | 事件专用参数 |

`pid`/`generation` 通常记录当前进程；`WAKE_READY` 和 `DISPATCH` 记录被唤醒或即将调度的目标。解析按字段名读取；串口把 `time` 放在行尾，C 结构体把它排在第二位。

事件：`CONDITION_CHECK(1)`、`WAIT_ENQUEUE(2)`、`SLEEP(3)`、`PRODUCE(4)`、`WAKE_ATTEMPT(5)`、`WAKE_READY(6)`、`DISPATCH(7)`、`CONSUME(8)`、`EXIT(9)`、`CHECKPOINT(10)`、`ASSERT_FAIL(11)`。

写入期间用 `push_off/pop_off` 短暂关闭本核中断，不分配内存、不打印，也不获取业务锁。缓冲区最多存 4096 条事件。写满后只增加 `dropped`，保留已有记录。

冻结前，`lab_trace_enable(2)` 会清空计数与序号，开始记录就绪和调度事件。冻结后，所有 `lab_trace_enable` 调用都返回 -1，快照保持不变。需要重采时重新启动 QEMU。导出在进程上下文中执行，不持有业务锁。串口格式如下。

```
LAB_BEGIN schema_version=2 variant=<0|10|1|2> count=<N> dropped=<D>
LAB_EVENT seq=<n> pid=<n> gen=<n> q=<n> ev=<n> st=<n> cpu=<n> fl=<n> a0=<0x..> a1=<0x..> time=<0x..>
...
LAB_END count=<N> dropped=<D>
```

`tools/lablog.py` 检查 `seq` 是否连续，核对 `LAB_BEGIN` 和 `LAB_END` 中的 `count` 与 `dropped` 是否一致，还要看实际收到的事件数能否对上结束标记。字段缺失、取值非法或首尾矛盾时，解析器会报告出错的行号，并在结果中标明 `complete=false`。

即使首尾的 `dropped` 相等，只要它大于 0，就说明确实发生了溢出。解析器会保留实际丢失数，仍将轨迹判为不完整。`scripts/check_lablog.py` 的固定用例涵盖完整记录、溢出、缺少结束标记、缺少中间事件、首尾 `dropped` 不一致，以及字段缺失或取值非法。

内核 `printf` 持打印锁，用户态输出可能分多次系统调用。性能行使用单次 `sys_write`。

系统调用沿用 Lab 9 的陷阱处理路径。[跳转表](../src/kernel/syscall/syscall.c)用 `a7` 选择服务函数，将返回值放入 `a0`。[返回用户态的汇编](../src/kernel/trap/trampoline.S)恢复寄存器后执行 `sret`。

### 读取判定

最终 `status` 由程序状态、场景身份与次序检查、轨迹完整性和版本一致性共同决定；`trace_status` 单独说明记录本身。未要求轨迹且没有记录为 `NOT_REQUESTED`，要求导出却缺失、解析失败或发生丢失为 `INCOMPLETE`。`COMPLETE` 只表示头尾、字段、数量、序号与丢失检查都通过，角色、次序和程序结果仍由场景检查与 `status` 表示。T10 故意填满缓冲区，只有首尾一致、记录齐全、溢出标记和正丢失数等均符合预期才通过，其时轨迹仍不完整。

按 seq 排序，按 (pid,gen) 跟踪进程。ev=1 的 a0 是元素数，ev=4、8 分别记录写入和取出的值。ev=5 记录通知前的队列长度（B1 填零），ev=6 标识就绪目标，ev=7 标识调度对象。调度事件的 q 不表示通道。

## 8. 测试映射

| 编号 | 场景 | 程序/脚本 |
| --- | --- | --- |
| T01 | 生产者先写 | `lab_t01_t02` |
| T02 | 消费者先等 | `lab_t01_t02` |
| T03 | 空队列 `wake_all` | `lab_t03_t06` |
| T04 | 两消费者一元素 | `lab_t04`、`lab_m1`（variant 0/10） |
| T05 | 两队列隔离 | `lab_t05` |
| T06 | 重复 `wake_all`、满不覆盖；真实等待者摘链后重复通知只就绪一次 | `lab_t03_t06` |
| T07 | 1000 轮生产消费 | `lab_t07` |
| T08 | 真实睡眠/唤醒/退出/回收后的槽位复用与 generation | `lab_t08` |
| T09 | 重复入队拒绝（启动自检 + 结构检查） | `lab_t09` + `WAITQ_SELFTEST_OK` |
| T10 | 追踪溢出与不完整判定 | `lab_t10` + `lablog.py` |
| T11 | [四项课程用例和一项基线回归](CONTRIBUTIONS.md#课程回归的改动)，含启动参数、双路回显与硬链接读回 | `scripts/check.py` |
| T12 | 教学错误变体 | `scripts/check_m1.py` |
| 观察 | 教学演示与完整轨迹 | `lab_demo`（`check_lab.py` 的 demo 用例校验 `complete=true`、记录数>0 并核对同一 PID 和代次的 SLEEP → WAKE_READY → DISPATCH → CONSUME，W1 另需 WAIT_ENQUEUE。核对通道 0、生产者身份、值 42、唤醒后调度与条件复查，实验二额外检查首次登记前的第二次条件读取） |
| 重复 | 关键交错各 20 次独立启动 | `scripts/stress_lab.py` |

**怎样核对 W1 和 B1 的结果**

把两个构建目录分别传给 `scripts/check_lab.py`。T01/T02 和 T03/T06 各自列出子项。T04 与 m1_fixed 都要求两次通知累计就绪 3 人次。T05 第一次通知只能让一个进程就绪。T08 要同时比对实际槽号和代次。

B1 每次通知扫描 32 个进程槽，不访问队列节点。查询等待人数时，B1 持有条件锁，跳过当前进程，逐个获取其余进程锁，只统计 sleep_space 匹配且未挂链的 SLEEPING 进程。查询开销不计入 scanned 和通知时间。

W1 在条件锁下读取等待队列。在正常场景中，扫描槽数为零，访问的节点数等于实际就绪人次。I01、I02 和 I07 中的链表约束只适用于队列实现。两版都保留启动自检和 T09。普通内核通道不产生实验事件。

**还需要检查哪些细节**

- T04 在第一次 `wait` 返回并核对退出值 100 后才写入 101，第二次退出值必须为 101。修正版同理，依次为 30、31。两次回收的子进程必须不同，任一子进程都可以先完成。
- T04 额外校验 `wake_ready`：第一次通知必须把两个等待者都置为 `RUNNABLE`（排除 `wake_one` 实现），补足第二个数据后总数为 3。
- T05 在通知队列 1 后**立即**读取队列 0 的 `waiters`/`consumed`；跨队列误唤醒会在被唤醒者重新登记前暴露。
- 启动自检会构造 `count` 与实际节点不一致的队列，确认 `waitq_check` 返回 -1（I07 检出能力），随后修复并复查。
- M1 验证包含默认构建的负对照，并要求 3 次独立启动均复现相同事件顺序（`CONDITION_CHECK(a0=0) → PRODUCE → WAIT_ENQUEUE`，且 `WAKE_ATTEMPT a0=0`；variant 2 为 1 次 PRODUCE、2 次 WAKE_READY、2 次 CONSUME）。

从工程根目录单独复查各项时，构建和运行须在同一个 Bash 会话中完成。将构建行改为 `work=$(bash scripts/build.sh --b1)` 可对照前两条检查，后面的脚本会各自构建。

```bash
set -euo pipefail
work=$(bash scripts/build.sh)
python3 scripts/check.py "$work"       # T11
python3 scripts/check_lab.py "$work"   # T01-T10 + M1 修正版
python3 scripts/check_m1.py            # T12（自动构建 m1=1/2）
python3 scripts/stress_lab.py          # 关键交错各 20 次独立启动
python3 scripts/perf_lab.py --report "$(mktemp -d)/perf.md"  # 新批次独立报告
```

### 教学验收

题目版和参考答案版共用一套工程，通过构建开关和场景程序区分，避免两套代码各自演变。导出和整套验收步骤见[教师手册](teaching/README.md)。在任一版本的包根目录运行 `bash scripts/check_all.sh` 都能检查普通回归。学生尚未作答时，下面的独立评分仍应能完成构建，并检出缺失的实现。

- `bash scripts/grade.sh 2` 检查 T01/T02 附加的跨通道握手、T04、demo 和 m1_fixed。通道 2 的观察、写入、通知、重新观察、检查点和消费必须属于正确角色，检查点 a0=0xE202，a1 为本次恢复中的睡眠次数。
- `bash scripts/grade.sh 3` 检查 T04 探针和 T08/T09，并核对每次启动的健康、混用、重复和恢复样本。基础链表检查先在 wait_lock 下排除非法遍历。注入仅发生在该作答版本的启动自检。
- W1 和 B1 的 `m1_fixed` 必须导出完整轨迹。[判定函数](../scripts/check_lab.py)核对通道 0、同一生产者的两次写入与通知、两个不同消费者的取值及三次就绪。每次就绪后，必须先看到该进程同一代次的调度，才能复查条件。允许复查前多次调度。
- 首轮未取得 30 的进程必须在 30 被取走后复查到空，在写入 31 前再次睡眠。W1 有重新入队事件，B1 按进程表扫描，无入队事件。M1 的正确对照沿用 W1 的判定。

### 性能判定

[分析任务](teaching/题目版/分析_B1与W1代价对比.md)按相同 runs 和模式复算当前串口。每次独立启动须匹配版本、场景、轮数、退出、机制计数及对应计时约束。B1 每通知扫描 32 槽，W1 扫描为零且健康场景 visits=ready。扩展 trace 只记录就绪与调度，按身份和序号配对。计时无效、丢失或未配对时不得引用相应结果。脚本非零退出时保留证据，检查报错样本后另测。每次通知均值、窗口吞吐和客体 tick 分开报告，扫描数无法换算加速比。

## 9. 教学错误变体

- **M1-1 过期判断**：`lab_consume` 在条件锁内读到空后释放锁，经 `timer_wait(2)` 的合法控制点让生产者写入并通知，再重新获取条件锁并**依据旧判断**登记入睡。监督进程检测“缓冲区有数据且仍有等待者”，打印 `M1_STALE_DETECTED` 并导出轨迹。
- **M1-2 不复查**：唤醒后不重新检查条件，第二个消费者消费空缓冲区。监督进程检测 `consumed > produced`，打印 `M1_DOUBLE_CONSUME`。
- 两者只通过编译开关进入，仅用于教学与测试，不参与正常性能比较。

## 10. 限制

- 正确性测试只在单核上运行。尚未覆盖多核、锁竞争压力、磁盘耗尽、掉电一致性和任意非法用户地址。
- `sys_lab_status` 在 copyout 前逐页校验目标区间已映射、属于用户且可写（`V/U/W`），非法地址返回 -1；课程遗留的其他系统调用（如 `proc_wait` 的 copyout、`sys_exec` 的参数字符串）仍沿用基线行为，未做同等加固。
- 无 Git 的教学包和源码归档中，构建生成的 `source.patch` 为空。仅凭提交号无法复原学生改过的文件，作答时需要一并提交这些文件。详见[复验与归档](ENVIRONMENT.md#复验与归档)。
- 本版缓冲区代码在获取睡眠锁前释放缓存自旋锁。单核验证不能排除多核并发问题。
- 不支持强制销毁仍等待的进程；实验结束由监督进程检测并终止整次 QEMU。
- schema 2 的 time 来自已映射的 CLINT mtime。计数器读数回退、无进展或轨迹丢失时对应指标为 UNVERIFIED。旧 schema 1 仅支持顺序分析。
- `N_PROC=32` 固定；扫描代价与容量相关，不等于活跃任务数。
