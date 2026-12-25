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

struct run {
	test_t *t;
	pid_t pid;
	FILE *out;
};

static struct run start(test_t *t)
{
	struct run r = { t, 0, tmpfile() };
	fflush(stdout);
	r.pid = fork();
	if (r.pid == 0) {
		dup2(fileno(r.out), 1);
		dup2(fileno(r.out), 2);
		alarm(120);
		t->fn();
		fflush(stdout);
		_exit(failures ? 1 : 0);
	}
	return r;
}

/* 打印结果，返回是否失败 */
static int report(struct run *r, int st)
{
	int ok = WIFEXITED(st) && WEXITSTATUS(st) == 0, c;
	rewind(r->out);
	while ((c = fgetc(r->out)) != EOF)
		putchar(c);
	fclose(r->out);
	printf("%s %s", ok ? "ok  " : "FAIL", r->t->name);
	if (WIFSIGNALED(st))
		printf(" (signal %d)", WTERMSIG(st));
	printf("\n");
	return !ok;
}

int main(int argc, char **argv)
{
	enum { MAX_JOBS = 16 };
	struct run jobs[MAX_JOBS];
	const char *filter = "";
	int total = 0, failed = 0, running = 0;
	long max = sysconf(_SC_NPROCESSORS_ONLN);

	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-u"))
			test_update_golden = 1;
		else
			filter = argv[i];
	}
	max = max < 1 ? 1 : max > MAX_JOBS ? MAX_JOBS : max;

	for (test_t *t = tests; t || running;) {
		if (t && !strstr(t->name, filter)) {
			t = t->next;
			continue;
		}
		if (t && running < max) {
			jobs[running++] = start(t);
			total++;
			t = t->next;
			continue;
		}
		int st;
		pid_t pid = wait(&st);
		for (int i = 0; i < running; i++) {
			if (jobs[i].pid == pid) {
				failed += report(&jobs[i], st);
				jobs[i] = jobs[--running];
				break;
			}
		}
	}
	printf("%d of %d failed\n", failed, total);
	return failed || !total;
}
