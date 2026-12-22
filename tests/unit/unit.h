/**
  * Minimal unit test helpers. Only failing checks are printed.
 **/
#ifndef UNIT_H
#define UNIT_H

#include <stdio.h>

static int unit_failed = 0;
static int unit_passed = 0;

#define CHECK(cond, msg) do { \
	if(cond) { unit_passed++; } \
	else { unit_failed++; printf("  FAIL (%s:%d): %s\n", __FILE__, __LINE__, msg); } \
} while(0)

static inline int unit_result(const char *name)
{
	printf("%s: %d passed, %d failed\n", name, unit_passed, unit_failed);
	return unit_failed ? 1 : 0;
}

#endif //UNIT_H
