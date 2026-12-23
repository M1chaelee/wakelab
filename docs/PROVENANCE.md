# 代码来源与迁移边界

[文档目录](README.md) · [Lab 9 代码导读](history/COURSE_README.md) · [修复与迁移记录](history/FIXES.md) · [成员贡献](CONTRIBUTIONS.md#成员贡献)

## 课程任务与实际代码起点

课程实验采用 OSLab 2026 学生骨架。当前版本以本队完成的 Lab 9（`dbdd8bc`）为基础。进程调度、内存管理、文件系统和设备来自这份课程实现。WakeLab 在上面增加了实验通道、等待队列、事件追踪和教学用例。

迁移前的 WakeLab 曾以课程参考答案 Lab 9 为内核基线。等待队列和实验工具是在那一阶段开发的。迁移时我们从本队 Lab 9 重新接入这些功能，保留了原来的开发历史。课程材料、代码和文档的许可见[许可范围](LICENSE-DOCS.md)。

## 课程框架与本队实现

我们按课程进度分批导入实验框架，最早一批见 Lab 1。文件头标注了 OSLab 2026 · Lab 9 学生骨架中的对应文件。要查一段代码最早在哪次实验中引入，还需查看本队课程仓库的提交历史。

以补充来源注释前的 `b6173b1` 为准。统一换行符后，`src/` 下的 89 个文件可以分为四组。

| 文件数 | 与课程框架、本队 Lab 9 的关系 | 示例 |
| ---: | --- | --- |
| 21 | 与学生骨架及本队 Lab 9 内容相同。其中 1 个逐字节相同，20 个只差换行 | [启动汇编](../src/kernel/boot/entry.S)、[VirtIO 驱动](../src/kernel/fs/virtio.c) |
| 33 | 与骨架有差异，直接沿用本队 Lab 9 的版本 | [进程装载](../src/kernel/proc/exec.c)、[设备初始化](../src/kernel/fs/device.c) |
| 17 | 在本队 Lab 9 上继续修改，文件头注明具体用途 | [调度](../src/kernel/proc/proc.c)、[实验调用](../src/kernel/syscall/sysfunc.c) |
| 18 | 课程仓库没有对应文件，来自 WakeLab 实验层 | [等待队列](../src/kernel/proc/waitq.c)、[双消费者实验](../src/user/lab_t04.c) |

前 71 个文件以及 `Makefile`、`common.mk` 和 `.gdbinit.tmpl-riscv` 均在文件头注明课程来源，路径与课程框架相同。这些文件保留了课程的启动环境、接口、构建方式和测试程序。课程框架许可、本队 Lab 9 许可和旧版参考答案许可均为 GPL v2，工程保留[许可全文](../LICENSE)。表中只统计文件差异，不能据此推断版权归属。

## 哪些文件沿用，哪些做了修改

以文件路径和 Git 中保存的内容为准，对比 `dbdd8bc` 与 `622d2a6`。下表统计 `src/`，不含文档、脚本和测试目录。

| 范围 | 课程文件 | 原样保留 | 修改 | 新增 | 迁移后 |
| --- | ---: | ---: | ---: | ---: | ---: |
| `src/kernel/` | 56 | 47 | 9 | 6 | 62 |
| `src/user/` | 11 | 4 | 7 | 12 | 23 |
| `src/mkfs/` | 2 | 1 | 1 | 0 | 2 |
| `src/loader/` | 2 | 2 | 0 | 0 | 2 |
| 合计 | 71 | 54 | 17 | 18 | 89 |

这里的“新增”只表示该路径没有出现在本队 Lab 9 中。比如 [waitq.c](../src/kernel/proc/waitq.c) 相对 Lab 9 是新增文件，和迁移前的 WakeLab 则逐字节相同。核对这部分工作的开发时间，可查[成员贡献](CONTRIBUTIONS.md#成员贡献)中的原始提交。

| 部分 | 课程实现和 WakeLab 的分工 |
| --- | --- |
| 启动与内存 | 沿用课程的启动、页表、陷阱、自旋锁和文件系统代码。在 [main.c](../src/kernel/main.c) 的 `proc_init` 之后初始化队列和实验通道，创建首进程前运行队列自检。 |
| 进程 | 保留 Lab 9 的进程上下文和调度循环。[进程结构](../src/kernel/proc/type.h)新增队列指针和代次，[调度路径](../src/kernel/proc/proc.c)增加切换断言、追踪和回收检查。 |
| 实验层 | [通道](../src/kernel/lab/channel.c)、[追踪](../src/kernel/lab/trace.c)和等待队列沿用旧版 WakeLab。模块头按本队内核的依赖关系接入。 |
| 系统调用 | 保留 Lab 9 的 1–22 号调用和[分发表](../src/kernel/syscall/syscall.c)，追加 23–34 号调用。用户实验按课程约定使用 32 位变量接收 `wait` 的退出状态。 |
| 构建与测试 | [Makefile](../Makefile)默认单核，加入实验模块、构建开关和依赖跟踪。[制盘程序](../src/mkfs/mkfs.c)使用稀疏镜像。测试四在内核创建设备后检查磁盘副本。 |
| 关卡和工具 | `lessons/`、`tools/`、`tests/perf/` 沿用旧版。调整了运行、课程回归、场景检查和性能报告脚本。固定输入只用于回归，当前性能另行采样。 |

### 逐文件来源标注

下列 21 个文件在 `b6173b1` 中与学生骨架的同路径文件一致（忽略换行差异）。比对使用的是添加来源注释前的版本。`0c6453c` 在文件头注明了原路径、课程提交和许可。

- `src/kernel/arch/mod.h`、`src/kernel/boot/entry.S`、`src/kernel/fs/virtio.c`、`src/kernel/lib/cpu.c`、`src/kernel/lib/mod.h`、`src/kernel/lock/method.h`、`src/kernel/lock/mod.h`、`src/kernel/lock/type.h`、`src/kernel/mem/mod.h`、`src/kernel/mem/type.h`、`src/kernel/proc/swtch.S`
- `src/kernel/trap/method.h`、`src/kernel/trap/mod.h`、`src/kernel/trap/trampoline.S`、`src/kernel/trap/trap.S`、`src/kernel/trap/type.h`、`src/loader/user.ld`、`src/user/help.c`、`src/user/sys.h`、`src/user/syscall_arch.h`、`src/user/test_2.c`

其余 50 个同路径源文件保留本队实现，文件头给出课程参照路径，并标出 WakeLab 在相应文件上的改动。文件内容相同不能证明最初的取得途径，局部沿用的代码、文字和图片也需按各自来源核查授权。

## 在来源仓库中复核

公开版保留技术变更记录、代码许可和历史测量数据，省略个人署名、所属单位及相关仓库地址。课程骨架为 `a5b97aa`，本队 Lab 9 基线为 `dbdd8bc`，旧版课程参考答案为 `19e61f0`。历史提交号用于标识原始版本和测量批次，不能在这份独立快照中直接检出。

### 在教学包中复核

教学包没有 Git 历史。先在包根读取 `SOURCE_COMMIT`，再执行 `sha256sum --quiet -c SHA256SUMS`。校验能发现文件与导出清单不一致。核查继承关系需要回到来源仓库。作答后要保留改过的文件，单凭来源提交号无法还原作答内容。

## AI 工具使用与历史记录

12 月 7 日的初版开发和修复均使用 Claude Code 接入 DeepSeek API。根据队员回忆，模型应为 DeepSeek V4.1 Flash，未留存逐次调用日志。旧文档曾把模型名写成确定值，此处以可核实的记录和队员回忆为准。修复提交 1bed482记载了工具名，文档提交 d6c845d记载了服务名。

历史材料把 12 月 1 日的环境搭建记为 GPT-6 系列、基线修复记为 GPT-6-astra。其余 Codex 工作按已有记录标为 GPT-6 系列，未能核实每次调用的具体版本。下表按工作阶段列出采用的内容和复核方法。

| 阶段 | 工具与用途 | 采用的修改 | 如何核对 |
| --- | --- | --- | --- |
| 12 月 1 日 | OpenAI Codex，搭建环境和调试旧内核 | `cbd252b` 修复锁交接、启动和文件系统问题 | 旧版修复记录中的课程用例 |
| 12 月 7 日 | Claude Code 和 DeepSeek API，实现并调试初版实验 | `22ffa0f` 加入等待队列、事件追踪和故障变体，`1bed482` 修订丢失计数、T06、T08 和性能统计 | [串口解析回归](../scripts/check_lablog.py)、[固定性能样本](../tests/perf/README.md) |
| 12 月 12 日 | OpenAI Codex，执行回归与采样 | 在 `ac727e2` 上跑课程、实验、压力和性能测试 | 当次记录和同批离线复算 |
| 12 月 18–20 日 | OpenAI Codex，检查交付和修订教学材料 | `c690058` 核对双版本归档和失败恢复，`3496225` 补署名，`3aa77e5` 增加双核选做题 | 对照归档索引、导出包和批改说明。双核题仅作推演 |
| 12 月 22 日 | OpenAI Codex，核查课程用例与实验四 | `47efb15` 加强输入回显和硬链接读回检查，`57706d1` 检查生产者、通道与进程代次 | [课程检查](../scripts/check.py)与实验四反例 |
| Lab 9 迁移 | OpenAI Codex，对照内核接口，调整设备验证和退出状态 | `622d2a6` 发布迁移版，`c5c5cee` 合入比赛仓库 | [两轮自动复验](CONTRIBUTIONS.md#自动复验记录)和[性能复算](PERFORMANCE.md#复算与边界) |
| 12 月 23 日终检复核 | DeepSeek Harness（运行环境标注 `deepseek-flash`），复现终检报告中的问题 | `0c6453c`、`8d8a7dd` 修订判题、追踪、归档、性能报告和来源说明 | [复核记录](history/REVIEW_2026-12-23.md)中的故障样本、冻结探针、交付和教学验收 |
| 提交前整理 | OpenAI Codex，比较课程框架、核对来源、整理教学与参赛说明。使用 humanizer-zh 审校中文 | `de8ed0a` 补实测文档，`b6173b1` 清理旧配置，本版补文件头和增量说明 | 按本页固定版本核对代码，导出两套教学包，检查链接、清单和[验收命令](ENVIRONMENT.md#复验与归档) |

自动测试与成员个人试做分开统计，队内分工见[成员贡献](CONTRIBUTIONS.md#成员贡献)。
