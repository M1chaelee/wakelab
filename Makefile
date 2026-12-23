# 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
# 基于本队 Lab 9（dbdd8bc）。WakeLab 修改：加入单核实验配置、实验模块和依赖跟踪。
# 引入通用配置文件
include common.mk

# 配置CPU核心数量
.DEFAULT_GOAL := build
-include build-config.mk
CFLAGS += -Isrc/kernel $(EXTRA_CFLAGS)
CPUNUM = 1

# 定义目标文件输出目录
TARGET = target

# 定义各模块路径
KernelPath = src/kernel
UserPath   = src/user
MKFSPath   = src/mkfs
LoaderPath = src/loader

# 链接脚本
KERNEL_LD = $(LoaderPath)/kernel.ld
USER_LD   = $(LoaderPath)/user.ld

# 定义目标文件路径
ELFKernel  = $(TARGET)/kernel/kernel-qemu.elf
INITCODE_H = $(UserPath)/initcode.h
DISKIMG    = $(TARGET)/mkfs/disk.img

# 收集内核源文件 (.c .S，包括子目录)
KernelSourceFile = $(wildcard $(KernelPath)/*.c) $(wildcard $(KernelPath)/*.S)
KernelSourceFile += $(wildcard $(KernelPath)/*/*.c) $(wildcard $(KernelPath)/*/*.S)

KernelOBJ = $(patsubst $(KernelPath)/%.S, $(TARGET)/kernel/%.o, $(filter %.S, $(KernelSourceFile)))
KernelOBJ += $(patsubst $(KernelPath)/%.c, $(TARGET)/kernel/%.o, $(filter %.c, $(KernelSourceFile)))

# 用户程序: 启动程序 + 公共库 + 测试程序
USER_INIT_C = $(UserPath)/initcode.c
USER_LIB_C  = $(UserPath)/syscall.c $(UserPath)/help.c
USER_TEST_C = $(filter-out $(USER_INIT_C) $(USER_LIB_C), $(wildcard $(UserPath)/*.c))

USER_INIT_OBJ = $(TARGET)/user/initcode.o
USER_LIB_OBJ  = $(USER_LIB_C:$(UserPath)/%.c=$(TARGET)/user/%.o)
USER_TEST_OBJ = $(USER_TEST_C:$(UserPath)/%.c=$(TARGET)/user/%.o)
USER_TEST_ELF = $(USER_TEST_C:$(UserPath)/%.c=$(TARGET)/user/%.elf)

.SECONDARY: $(USER_LIB_OBJ) $(USER_TEST_OBJ)

# QEMU模拟器配置
QEMU     = qemu-system-riscv64
QEMUOPTS = -snapshot -machine virt -bios none -kernel $(ELFKernel)
QEMUOPTS += -m 128M -smp $(CPUNUM) -nographic
QEMUOPTS += -drive file=$(DISKIMG),if=none,format=raw,id=x0
QEMUOPTS += -device virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0

# 调试相关配置
GDBPORT = $(shell expr `id -u` % 5000 + 25000)
QEMUGDB = $(shell if $(QEMU) -help | grep -q '^-gdb'; \
	then echo "-gdb tcp::$(GDBPORT)"; \
	else echo "-s -p $(GDBPORT)"; fi)

.gdbinit: .gdbinit.tmpl-riscv
	sed "s/:1234/:$(GDBPORT)/" < $^ > $@

# 创建输出目录
.PHONY: $(TARGET)
$(TARGET):
	@mkdir -p $(TARGET)/kernel/lab $(TARGET)/kernel/arch $(TARGET)/kernel/boot $(TARGET)/kernel/lock \
		$(TARGET)/kernel/lib $(TARGET)/kernel/mem $(TARGET)/kernel/trap \
		$(TARGET)/kernel/proc $(TARGET)/kernel/syscall $(TARGET)/kernel/fs \
		$(TARGET)/user $(TARGET)/mkfs

# 内核编译规则
$(TARGET)/kernel/%.o: $(KernelPath)/%.S
	$(CC) $(CFLAGS) -c -o $@ $<

$(TARGET)/kernel/%.o: $(KernelPath)/%.c
	$(CC) $(CFLAGS) -c -o $@ $<

# 内核内嵌initcode, 用户程序变化时重新编译proc.c
$(TARGET)/kernel/proc/proc.o: $(INITCODE_H)

# 用户程序编译规则
$(USER_INIT_OBJ): $(USER_INIT_C) $(UserPath)/sys.h $(UserPath)/syscall_num.h
	$(CC) $(CFLAGS) -march=rv64g -I. -c -o $@ $<

$(TARGET)/user/%.o: $(UserPath)/%.c
	$(CC) $(CFLAGS) -I. -c -o $@ $<

# 普通用户程序链接到 0x1000
$(TARGET)/user/%.elf: $(TARGET)/user/%.o $(USER_LIB_OBJ) $(USER_LD)
	$(LD) $(LDFLAGS) -T $(USER_LD) $< $(USER_LIB_OBJ) -o $@

# 生成内核内嵌的裸initcode镜像
$(INITCODE_H): $(USER_INIT_OBJ)
	$(LD) $(LDFLAGS) -N -e main -Ttext 0 -o $(TARGET)/user/initcode.out $<
	$(OBJCOPY) -S -O binary $(TARGET)/user/initcode.out $(TARGET)/user/initcode
	xxd -i $(TARGET)/user/initcode > $@

# 链接内核
$(ELFKernel): $(KernelOBJ) $(KERNEL_LD)
	$(LD) $(LDFLAGS) -T $(KERNEL_LD) $(KernelOBJ) -o $@

# 生成磁盘映像（包含所有普通用户程序）
$(DISKIMG): $(MKFSPath)/mkfs.c $(MKFSPath)/mkfs.h $(USER_TEST_ELF) | $(TARGET)
	gcc -Werror -Wall -I$(MKFSPath) -o $(TARGET)/mkfs/mkfs $(MKFSPath)/mkfs.c
	$(TARGET)/mkfs/mkfs $(DISKIMG) $(USER_TEST_ELF)

# 构建目标
.PHONY: build
build: $(TARGET) $(INITCODE_H) $(USER_TEST_ELF) $(ELFKernel) $(DISKIMG)
	@echo "===== make success! ====="

# 运行目标
.PHONY: run
run: build
	$(QEMU) $(QEMUOPTS)

# 调试目标
.PHONY: debug
debug: build .gdbinit
	$(QEMU) $(QEMUOPTS) -S $(QEMUGDB)

# 清理目标
.PHONY: clean
clean:
	rm -rf $(TARGET)
	rm -f $(INITCODE_H)
	rm -f .gdbinit

-include $(KernelOBJ:.o=.d) $(USER_INIT_OBJ:.o=.d) $(USER_LIB_OBJ:.o=.d) $(USER_TEST_OBJ:.o=.d)
