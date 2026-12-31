/*
 * Makes the harness take the paths a slow machine takes: preloaded, it runs
 * the program's clock SLOW times as fast and its waits as much shorter, so
 * every piece of work looks SLOW times as long to it. The time budgets in
 * NetSurf and the bindings are what decide whether a page is restyled in
 * place or built again, now or later, and a fast machine never reaches them.
 *
 *   cc -shared -fPIC -O2 -o slow-clock.so tests/harness/slow-clock.c -ldl
 *   SLOW=6 LD_PRELOAD=$PWD/slow-clock.so tests/run.sh PAGE
 *
 * A server's answers look late by as much: past some 10, sites' own timeouts
 * end their requests.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/select.h>
#include <sys/time.h>
#include <time.h>

static long long times = 1;
static struct timespec began[2];
static int (*real_gettime)(clockid_t, struct timespec *);

__attribute__((constructor)) static void begin(void)
{
	const char *slow = getenv("SLOW");

	if (real_gettime != NULL)
		return;
	real_gettime = dlsym(RTLD_NEXT, "clock_gettime");
	real_gettime(CLOCK_REALTIME, &began[0]);
	real_gettime(CLOCK_MONOTONIC, &began[1]);
	if (slow != NULL && atol(slow) > 1)
		times = atol(slow);
}

int clock_gettime(clockid_t id, struct timespec *t)
{
	const struct timespec *from;
	long long ns;
	int r;

	begin();
	r = real_gettime(id, t);
	switch (id) {
	case CLOCK_REALTIME:
	case CLOCK_REALTIME_COARSE:
		from = &began[0];
		break;
	case CLOCK_MONOTONIC:
	case CLOCK_MONOTONIC_RAW:
	case CLOCK_MONOTONIC_COARSE:
		from = &began[1];
		break;
	default:
		return r;	/* processor time is as it is */
	}
	if (r != 0)
		return r;
	ns = ((t->tv_sec - from->tv_sec) * 1000000000LL +
			(t->tv_nsec - from->tv_nsec)) * times + from->tv_nsec;
	t->tv_sec = from->tv_sec + ns / 1000000000LL;
	t->tv_nsec = ns % 1000000000LL;
	if (t->tv_nsec < 0) {
		t->tv_nsec += 1000000000;
		t->tv_sec--;
	}
	return 0;
}

int gettimeofday(struct timeval *tv, void *tz)
{
	struct timespec t;

	(void) tz;
	clock_gettime(CLOCK_REALTIME, &t);
	tv->tv_sec = t.tv_sec;
	tv->tv_usec = t.tv_nsec / 1000;
	return 0;
}

time_t time(time_t *out)
{
	struct timespec t;

	clock_gettime(CLOCK_REALTIME, &t);
	if (out != NULL)
		*out = t.tv_sec;
	return t.tv_sec;
}

int poll(struct pollfd *fds, nfds_t n, int ms)
{
	static int (*real)(struct pollfd *, nfds_t, int);

	begin();
	if (real == NULL)
		real = dlsym(RTLD_NEXT, "poll");
	return real(fds, n, ms > 0 ? (int) ((ms + times - 1) / times) : ms);
}

int select(int n, fd_set *r, fd_set *w, fd_set *e, struct timeval *tv)
{
	static int (*real)(int, fd_set *, fd_set *, fd_set *,
			struct timeval *);
	struct timeval less;
	long long us;

	begin();
	if (real == NULL)
		real = dlsym(RTLD_NEXT, "select");
	if (tv == NULL)
		return real(n, r, w, e, NULL);
	us = (tv->tv_sec * 1000000LL + tv->tv_usec) / times;
	less.tv_sec = us / 1000000;
	less.tv_usec = us % 1000000;
	return real(n, r, w, e, &less);
}

int nanosleep(const struct timespec *want, struct timespec *left)
{
	static int (*real)(const struct timespec *, struct timespec *);
	struct timespec less;
	long long ns;

	begin();
	if (real == NULL)
		real = dlsym(RTLD_NEXT, "nanosleep");
	ns = (want->tv_sec * 1000000000LL + want->tv_nsec) / times;
	less.tv_sec = ns / 1000000000LL;
	less.tv_nsec = ns % 1000000000LL;
	return real(&less, left);
}
