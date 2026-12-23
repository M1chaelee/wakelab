# WakeLab 文档目录

[项目首页](../README.md) · [实验指导书](teaching/实验指导书.md) · [教师手册](teaching/README.md)

第一次运行时，按[环境搭建](ENVIRONMENT.md)执行 `bash scripts/check_env.sh --smoke`。打开输出目录里的 `demo/report.html`，找到消费者睡眠、就绪和取走 42 的记录。再看[双消费者时序](teaching/实验指导书.md)，追踪第一次醒来却没读到数据的进程。

| 想核对的问题 | 从这里读 |
| --- | --- |
| 谁持有条件锁，调度器何时接手进程锁？ | [内核设计与接口](DESIGN.md)，第 4 节对照睡眠和唤醒，第 7 节解释串口字段 |
| 同一轮通知会唤醒几个进程？ | [实验四题目](teaching/题目版/实验四_多消费者条件循环.md) · 正确和错误轨迹 |
| 少查进程槽能省多少时间？ | [九种负载实测](PERFORMANCE.md) · [自己采样与复算](teaching/题目版/分析_B1与W1代价对比.md) |
| 怎么让学生独立完成实验，教师如何批改？ | [题目目录](teaching/题目版/) · [导出与复验](teaching/README.md#教师导出与复验) |
| 哪些代码来自课程，哪些由队员开发？ | [参照版本与增量贡献](DESIGN.md#参照版本与增量贡献) · [Lab 9 代码导读](history/COURSE_README.md) · [迁移与修复](history/FIXES.md) · [来源与工具记录](PROVENANCE.md) · [成员贡献](CONTRIBUTIONS.md#成员贡献) |
| 如何复核提交版本和测试结果？ | [自动复验记录](CONTRIBUTIONS.md#自动复验记录) · [复验与归档](ENVIRONMENT.md#复验与归档) · [12 月 23 日复核记录](history/REVIEW_2026-12-23.md) · [代码与文档许可](LICENSE-DOCS.md) |

## 两组容易混淆的数字

[lab_t04.c](../src/user/lab_t04.c) 写入 `100` 和 `101`，重点检查两次回收、两次消费和累计三人次就绪。[lab_m1.c](../src/user/lab_m1.c) 的修正版用 `30` 和 `31` 重现这段交错，错误版 M1-2 只写一次 `30`。两组程序展示同一个问题，核对日志时要先看程序名。

教师导出包可离线使用。上表的实测归档保存在比赛仓库，教学包只保留实验材料和回归所需的固定样本。包的来源版本见根目录 `SOURCE_COMMIT`。
