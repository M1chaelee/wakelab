/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 基于本队 Lab 9（dbdd8bc）。WakeLab 修改：检查输入和标准输出、标准错误两路回显。 */
/*
	测试一 基本能力
	1. 测试stdin stdout stderr fprintf的输入输出
	2. 测试exec的传参正确性
*/
#include "help.h"

void test(void)
{
    char input[MAXLEN_STR];
    fprintf(STDOUT, "INPUT: ");
    uint32 n = stdin(input, sizeof(input));
    if (!n || n > sizeof(input) || input[n - 1] != '\n')
        sys_exit(1);
    fprintf(STDOUT, "OUTPUT: ");
    if (stdout(input, n) != n || stderr(input, n) != n)
        sys_exit(1);
}

void main(int argc, char *argv[])
{
	fprintf(STDOUT, "get %d argument:\n", argc);
	for (uint32 i = 0; i < argc; i++)
		fprintf(STDOUT, "arg %d = %s\n", i, argv[i]);

	test();

	sys_exit(0);
}