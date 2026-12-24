/* 用法：sim_tests [-u] [名称片段]     -u 重新生成界面基准文件 */
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>
#include "test.h"

static test_t *tests;
static int failures;
int test_update_golden;

void test_register(test_t *t)
{
	test_t **p = &tests;
	while (*p && strcmp((*p)->name, t->name) < 0)
		p = &(*p)->next;
	t->next = *p;
	*p = t;
}

void test_fail(const char *file, int line, const char *msg)
{
	const char *base = strrchr(file, '/');
	printf("    %s:%d: %s\n", base ? base + 1 : file, line, msg);
	failures++;
}

int main(int argc, char **argv)
{
	const char *filter = "";
	int total = 0, failed = 0;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-u"))
			test_update_golden = 1;
		else
			filter = argv[i];
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	for (test_t *t = tests; t; t = t->next) {
		if (!strstr(t->name, filter))
			continue;
		total++;
		pid_t pid = fork();
		if (pid == 0) {
			alarm(120);
			t->fn();
			fflush(stdout);
			_exit(failures ? 1 : 0);
		}
		int st = 0;
		waitpid(pid, &st, 0);
		int ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;
		printf("%s %s", ok ? "ok  " : "FAIL", t->name);
		if (WIFSIGNALED(st))
			printf(" (signal %d)", WTERMSIG(st));
		printf("\n");
		failed += !ok;
	}
	printf("%d of %d failed\n", failed, total);
	return failed || !total;
}
