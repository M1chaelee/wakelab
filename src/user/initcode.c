/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 基于本队 Lab 9（dbdd8bc）。WakeLab 修改：核对启动参数、回收的子进程与退出状态。 */
// lab9: fork + exec + wait，启动 /test_1 ~ /test_4
#include "sys.h"

int main()
{
	char path[] = "./test_1";
	char arg0[] = "test_1";
	char arg1[] = "111";
	char arg2[] = "222";
	char arg3[] = "333";
	char *argv[] = {arg0, arg1, arg2, arg3, 0};

	char str_fork[] = "initcode: fork fail!\n";
	char str_start[] = "\n======== test start  ========\n\n";
	char str_ok[] = "\n======== test sucess ========\n";
	char str_fail[] = "\n======== test fail   ========\n";
	char str_exec[] = "initcode: exec fail!\n";

	int ret, pid = syscall(SYS_fork);

	if (pid < 0) {
		syscall(SYS_write, 1, sizeof(str_fork), str_fork);
	} else if (pid == 0) {
		syscall(SYS_write, 1, 4, "run ");
		syscall(SYS_write, 1, sizeof(path) - 1, path);
		for (int i = 0; argv[i] != 0; i++) {
			syscall(SYS_write, 1, 1, " ");
			unsigned len = 0;
			while (argv[i][len]) ++len;
			syscall(SYS_write, 1, len, argv[i]);
		}
		syscall(SYS_write, 1, 1, "\n");
		syscall(SYS_write, 1, sizeof(str_start), str_start);
		ret = (int)syscall(SYS_exec, path, argv);
		if (ret != 0) {
			syscall(SYS_write, 1, sizeof(str_exec), str_exec);
			syscall(SYS_exit, 1);
		}
	} else {
		unsigned exit_state = 1;
		int child = syscall(SYS_wait, &exit_state);
		if (child == pid && exit_state == 0)
			syscall(SYS_write, 1, sizeof(str_ok), str_ok);
		else
			syscall(SYS_write, 1, sizeof(str_fail), str_fail);
	}

	while (1);
	return 0;
}
