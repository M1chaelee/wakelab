# 在 Ubuntu 上搭建 WakeLab

[项目首页](../README.md) · [实验指导书](teaching/实验指导书.md) · [教师手册](teaching/README.md)

推荐使用 **Ubuntu 22.04 64 位**。本项目用宿主 GCC 生成文件系统镜像，用 RISC-V 交叉工具链构建内核和用户程序，再用 QEMU 模拟单核、128 MiB 的 `virt` 机器。宿主机无需 RISC-V 硬件。初次下载依赖需要网络，装好后可离线完成实验。

## 1　放好工程

可以直接使用含 `scripts/check_env.sh` 的 Git 检出目录，也可以把源码归档、整套题目版或参考答案包解压到普通用户可写的 Linux 本地目录。打开工程根目录，应能同时看到 `Makefile`、`src/`、`scripts/`、`lessons/` 和 `docs/`。如果只有题目 Markdown，请重新取完整工程。

构建会在 `/tmp` 或 `TMPDIR` 下新建工作目录，[制盘程序](../src/mkfs/mkfs.c)用稀疏文件生成镜像。当前每块 4096 字节，65536 个数据块共 256 MiB，另有 20 个元数据块。所在分区需要允许执行宿主程序。不要直接在只读目录、Windows 共享盘或不支持稀疏文件的分区构建。

## 2　安装或检查依赖

**首次安装**用普通用户执行下列命令。脚本列出依赖，仅在缺包时通过 sudo 更新 APT 索引并安装缺失项，不会主动升级已有软件。已是 root 时直接调用 APT。安装完成后会自动运行离线检查。

```bash
bash scripts/setup_env.sh
```

只想预览安装计划时执行 `bash scripts/setup_env.sh --dry-run`。它使用本机已有的 APT 索引，无需 sudo，不更改软件包。若软件源尚未初始化，先由管理员刷新索引。脚本适用于 Ubuntu。其他 Linux 发行版可按下表准备同等工具，再直接进行第 3 步。

| 用途 | Ubuntu 包 | 检查要点 |
| --- | --- | --- |
| 宿主编译、镜像与 initcode | `build-essential`、`xxd` | gcc、make、xxd |
| RV64 交叉编译 | `gcc-riscv64-linux-gnu`、`binutils-riscv64-linux-gnu`、`libc6-dev-riscv64-cross` | 前缀为 `riscv64-linux-gnu-` 的 gcc、ld、objcopy、objdump 和 nm |
| 系统模拟 | `qemu-system-misc` | `qemu-system-riscv64` 支持 virt 机型 |
| 测试与教学包 | `python3`、`git`、`tar`、`gzip`、`coreutils`、`findutils`、`grep`、`sed`、`diffutils` | Python 3.10 及以上，只使用标准库。Git 用于导出和应用补丁 |

## 3　从工具检查到第一次启动

在同一个终端里运行下面的命令。第一条只编译一个小探针、检查文件系统，并显示工具的实际路径和版本。第二条还会构建内核、启动 QEMU，跑完 demo 后自动退出。已经装好依赖的话，直接运行第二条就行。

```bash
set -euo pipefail
bash scripts/check_env.sh
bash scripts/check_env.sh --smoke
```

通过时，demo 一行应含 `PASS`、`COMPLETE` 和 `dropped` 为 0。最后一行给出本次证据目录。进入其中的 `demo/`，对照 `serial.log`、`events.jsonl` 和 `report.html`。完整检查见[指导书](teaching/实验指导书.md)。

本版在 Ubuntu 22.04 的 RISC-V GCC 11.4 环境运行。以每次测试 manifest 中的 QEMU 版本为准。课程测试四用独立磁盘副本启动，待内核建立 /dev 后检查设备，其他场景使用快照。

## 4　手动查看串口（可选）

```bash
set -euo pipefail
work=$(bash scripts/build.sh)
bash scripts/run.sh "$work"
```

默认运行 `test_1`。看到 `INPUT:` 后输入一行短文本并按回车。键盘字符可能重复显示，请以随后两行 `OUTPUT: …` 和 `ERROR: …` 为准。后者是向标准错误写入同一行文本的预期输出。看到 `test sucess` 后按 Ctrl+A，松开后按 X 退出。每次修改源码后重新构建。

如需自动验证，运行 `python3 scripts/check.py "$work"`。脚本负责测试一的输入和测试四的四轮问答。只运行演示可用 `bash scripts/check_env.sh --smoke`。

## 复验与归档

正式归档请使用干净的 Git 检出和新批次。以下命令在同一个 Bash 会话中执行。先运行 W1、M1、压力和性能对照，再补齐扫描版的课程与实验回归。

```bash
set -euo pipefail
bash scripts/check_all.sh --with-perf --with-stress
b1=$(bash scripts/build.sh --b1)
python3 scripts/check.py "$b1"
python3 scripts/check_lab.py "$b1"
out=$(mktemp -d)
bash scripts/collect_evidence.sh "$out/evidence"
(cd "$out/evidence" && sha256sum --quiet -c SHA256SUMS)
echo "$out/evidence"
```

这里的 `--with-perf` 只测两种基础负载。要重做[九组实测](PERFORMANCE.md)，按[分析任务](teaching/题目版/分析_B1与W1代价对比.md)另跑 `--extended --runs 10`，不要把两批样本混在一起。交付检查和教学包验收也需在源仓库分别运行 `python3 scripts/check_delivery.py`、`bash scripts/check_teaching.sh`。

归档保留各批次目录名，在 `index.json` 中标出提交、版本和类别。默认读取 `logs/` 下所有相关批次。若已有历史批次，使用 `--commit` 指定完整提交号，用多个 `--batch` 逐一列出本次日志子目录名。缺少完整套件、版本不符、工作树有修改、恢复构建失败或目标已存在时，归档会失败。用例结果保存在 `results.json`，实验套件的恢复结果单独保存在 `restore.json`。若显示 `RESTORE_FAILURE`，请先查看 `restore-build.log` 并重新构建。

**怎样确认跑的是哪一版**

第一次构建时，脚本把构建选项写入 `build-config.mk`，并用 `build-config.sha256` 记录校验值，防止修改标志后只重编部分文件。核对结果时，构建配置、内核启动标记 `LAB_KERNEL` 和轨迹头中的版本应当一致。

在 Git 检出目录中，脚本用临时索引生成 `source.patch`。补丁包含未跟踪文件，但排除 `docs/evidence`。构建目录里的 `source.sha256` 和 `source.patch.sha256` 分别记录源码和补丁的校验值。

普通 Git 归档通过 `.git_archival.txt` 标识版本。若缺少提交号，脚本会提示 `unknown` 并记录源码指纹。这样的副本可以运行实验，不能用于正式归档。教学包从 `SOURCE_COMMIT` 读取来源，标识无效时应重新导出。没有 Git 历史的副本会生成空补丁，作答后请把改过的文件和测试记录一起提交。

每次启动后保留包含 manifest、串口日志、判定结果、事件和 HTML 报告的目录。用例没有要求导出轨迹时，状态为 `NOT_REQUESTED`。T10 专门测试溢出，即使按预期检出了溢出，轨迹仍标为 `INCOMPLETE`。

## 排错

| 现象 | 处理方式 |
| --- | --- |
| APT 找不到交叉工具链 | 核对 Ubuntu 版本和软件源，确认启用了 universe 且索引可用，再运行安装脚本 |
| 提示缺少命令或目标架构错误 | 核对自检列出的路径，使用 Linux GNU 交叉编译器。`riscv64-unknown-elf-` 与项目默认前缀不同 |
| 无执行权限、共享盘很慢，或镜像写满磁盘 | 将工程复制到本地 Linux 分区。用 `df -h /tmp` 检查空间，需要时先执行 `export TMPDIR=$(mktemp -d "$HOME/wakelab.XXXXXXXX")` |
| 只见构建日志路径，没有启动 | 打开本次 `logs/build.*.log`，从第一条编译或链接错误查起，检查源码完整性及可写权限 |
| QEMU 6.2 无串口输出 | 确认使用本版 [启动代码](../src/kernel/boot/start.c)并重新构建。`-bios none` 下由内核在进入 S 模式前配置物理内存保护。本次迁移分别在 QEMU 5.1.0 和 6.2.0 验证过 |
| demo 超时、失败或事件缺失 | 先核对 `manifest.json` 的版本和串口末尾。参见[判定说明](teaching/实验指导书.md)，不要把超时当成成功复现 |
