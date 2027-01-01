#ifndef TEST_H
#define TEST_H

#include <stdio.h>
#include <string.h>
#include "sim.h"

typedef struct test {
	const char *name;
	void (*fn)(void);
	struct test *next;
} test_t;

void test_register(test_t *t);
void test_fail(const char *file, int line, const char *msg);

/* 每个用例在单独的进程里运行，固件状态互不影响 */
#define TEST(id)                                                                 \
	static void id(void);                                                        \
	static test_t id##_t = { #id, id, 0 };                                       \
	__attribute__((constructor)) static void id##_reg(void) { test_register(&id##_t); } \
	static void id(void)

#define CHECK(cond) do { if (!(cond)) test_fail(__FILE__, __LINE__, #cond); } while (0)
#define CHECK_EQ(a, b) do {                                                      \
	long a_ = (long)(a), b_ = (long)(b);                                         \
	if (a_ != b_) {                                                              \
		char m_[256];                                                            \
		snprintf(m_, sizeof m_, "%s == %s (%ld != %ld)", #a, #b, a_, b_);        \
		test_fail(__FILE__, __LINE__, m_);                                       \
	}                                                                            \
} while (0)

extern int test_update_golden;

#endif
