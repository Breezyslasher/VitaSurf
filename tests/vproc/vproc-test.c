/*
 * vproc's test suite (vproc_tests.c), natively; run-native.sh runs it in
 * every configuration, and CMakeLists.txt here builds it as a Vita app:
 *
 *   gcc -std=gnu99 -fsanitize=address,undefined -Ivita/vproc \
 *       -o /tmp/vproc-test tests/vproc/vproc-test.c \
 *       tests/vproc/vproc_tests.c vita/vproc/vproc.c -lpthread && /tmp/vproc-test
 *
 * Synthetic fixtures only: opening, whole and partial reads, several handles
 * on one file, offsets, EOF, closing, invalid descriptors, directories,
 * providers coming and going, the fd table filling up, threads, and real
 * files passing through untouched. It must print "all passed".
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "vproc_tests.h"

static void say(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	putchar('\n');
}

int main(void)
{
	char dir[] = "/tmp/vproc-test-XXXXXX";
	char path[64];
	int fails;

	if (!mkdtemp(dir)) {
		perror("mkdtemp");
		return 2;
	}
	fails = vproc_run_tests(say, dir);
	snprintf(path, sizeof path, "%s/vproc_real.txt", dir);
	unlink(path);
	rmdir(dir);
	puts(fails ? "FAILED" : "all passed");
	return fails != 0;
}
