/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * glibc for a Linux ARM module (VitaSurf); see glibc_shim.h.
 *
 * Each function takes and gives glibc's types for 32-bit ARM with hard
 * floats (EABI): an int and a pointer are 32 bits, time_t is 32 bits but
 * for the *64 functions, struct timespec two 32-bit words. Where this
 * system's newlib has a function of the same ABI (memcpy, strlen, the
 * maths), the resolver gives it as it is; everything else is a g_
 * function here. errno holds glibc's numbers. pthread objects are glibc's sizes, zero when made
 * by a static initialiser, so each holds a pointer to this system's own
 * object in its first word, made at first use.
 */

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#ifdef __vita__
#include <psp2/kernel/error.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/rng.h>
#include <psp2/kernel/threadmgr.h>
#if defined(VITASURF_KUBRIDGE) && defined(VITASURF_TAIHEN)
#include <taihen.h>
#endif
#else
#include <sys/random.h>
#include <sys/syscall.h>
#endif

#include "cdm_log.h"
#include "elf_arm.h"
#include "glibc_shim.h"
#include "vproc.h"

/* glibc's errno numbers on Linux */
#define G_EPERM 1
#define G_EFAULT 14
#define G_ENOENT 2
#define G_EINTR 4
#define G_EBADF 9
#define G_EAGAIN 11
#define G_ENOMEM 12
#define G_EACCES 13
#define G_EBUSY 16
#define G_EINVAL 22
#define G_EMFILE 24
#define G_ENOTTY 25
#define G_EDEADLK 35
#define G_ENOSYS 38
#define G_EOVERFLOW 75
#define G_EILSEQ 84
#define G_ETIMEDOUT 110

/* aligned memory: newlib on the Vita has memalign and no posix_memalign */
#ifdef __vita__
#include <malloc.h>
static int host_memalign(void **p, size_t align, size_t size)
{
	*p = memalign(align, size);
	return *p != NULL ? 0 : ENOMEM;
}
#else
static int host_memalign(void **p, size_t align, size_t size)
{
	return posix_memalign(p, align, size);
}
#endif

static void (*fatal_cb)(const char *why);
static unsigned int refusals;

void glibc_shim_set_fatal(void (*fatal)(const char *why))
{
	fatal_cb = fatal;
}

unsigned int glibc_shim_refusals(void)
{
	return refusals;
}

static void die(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
static void die(const char *fmt, ...)
{
	char buf[160];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (fatal_cb != NULL)
		fatal_cb(buf);
	abort();
}

/* a refusal, logged the first few times for each kind */
static void refused(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void refused(const char *fmt, ...)
{
	char buf[120];
	va_list ap;

	refusals++;
	if (refusals > 200)
		return;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	cdm_log("cdm: refused: %s", buf);
}

/* ---- errno ----
 * This thread's own, so that what strtol, malloc or pow set here reaches the
 * module. Those give ENOMEM, EINVAL, EDOM and ERANGE, which are the same
 * numbers in newlib as in glibc; the numbers that differ are only ever set by
 * the functions of this file, as glibc's (set_errno). */
static int *g___errno_location(void)
{
	return &errno;
}

static void set_errno(int e)
{
	*g___errno_location() = e;
}

int glibc_shim_errno(void)
{
	return *g___errno_location();
}

/* this system's error number as glibc's */
static int gerr(int e)
{
	switch (e) {
	case 0: return 0;
	case EPERM: return G_EPERM;
	case ENOENT: return G_ENOENT;
	case EINTR: return G_EINTR;
	case EBADF: return G_EBADF;
	case EAGAIN: return G_EAGAIN;
	case ENOMEM: return G_ENOMEM;
	case EACCES: return G_EACCES;
	case EBUSY: return G_EBUSY;
	case EINVAL: return G_EINVAL;
	case EDEADLK: return G_EDEADLK;
	case ENOSYS: return G_ENOSYS;
	case ETIMEDOUT: return G_ETIMEDOUT;
	default: return e;
	}
}

/* ---- time ---- */
struct g_timespec32 { int32_t sec; int32_t nsec; };
struct g_timespec64 { int64_t sec; int32_t nsec; int32_t pad; };
struct g_timeval32 { int32_t sec; int32_t usec; };
struct g_tm {
	int32_t sec, min, hour, mday, mon, year, wday, yday, isdst;
	int32_t gmtoff;
	const char *zone;
};

static int64_t mono_ns(void)
{
#ifdef __vita__
	return (int64_t)sceKernelGetProcessTimeWide() * 1000;
#else
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
#endif
}

static int64_t real_ns(void)
{
	struct timeval tv;

	gettimeofday(&tv, NULL);
	return (int64_t)tv.tv_sec * 1000000000 + (int64_t)tv.tv_usec * 1000;
}

/* glibc's clock ids */
static bool clock_ns(int32_t id, int64_t *ns)
{
	switch (id) {
	case 0: case 5:		/* REALTIME, REALTIME_COARSE */
		*ns = real_ns();
		return true;
	case 1: case 4: case 6: case 7:	/* MONOTONIC, _RAW, _COARSE, BOOTTIME */
		*ns = mono_ns();
		return true;
	case 2: case 3:		/* the process's and the thread's time */
		*ns = mono_ns();
		return true;
	default:
		return false;
	}
}

static int g_clock_gettime(int32_t id, struct g_timespec32 *ts)
{
	int64_t ns;

	if (!clock_ns(id, &ns)) {
		set_errno(G_EINVAL);
		return -1;
	}
	ts->sec = (int32_t)(ns / 1000000000);
	ts->nsec = (int32_t)(ns % 1000000000);
	return 0;
}

static int g_clock_gettime64(int32_t id, struct g_timespec64 *ts)
{
	int64_t ns;

	if (!clock_ns(id, &ns)) {
		set_errno(G_EINVAL);
		return -1;
	}
	ts->sec = ns / 1000000000;
	ts->nsec = (int32_t)(ns % 1000000000);
	ts->pad = 0;
	return 0;
}

static int g_clock_getres(int32_t id, struct g_timespec32 *ts)
{
	(void)id;
	if (ts != NULL) {
		ts->sec = 0;
		ts->nsec = 1000;
	}
	return 0;
}

static int g_gettimeofday(struct g_timeval32 *tv, void *tz)
{
	int64_t ns = real_ns();

	(void)tz;
	if (tv != NULL) {
		tv->sec = (int32_t)(ns / 1000000000);
		tv->usec = (int32_t)((ns % 1000000000) / 1000);
	}
	return 0;
}

static int32_t g_time(int32_t *t)
{
	int32_t v = (int32_t)(real_ns() / 1000000000);

	if (t != NULL)
		*t = v;
	return v;
}

static int64_t g_time64(int64_t *t)
{
	int64_t v = real_ns() / 1000000000;

	if (t != NULL)
		*t = v;
	return v;
}

static int32_t g_clock(void)
{
	return (int32_t)(mono_ns() / 1000);	/* CLOCKS_PER_SEC is a million */
}

/* the civil date of a count of seconds, in UTC: the device's zone is
 * not known here */
static struct g_tm *civil(int64_t t, struct g_tm *tm)
{
	int64_t days = t / 86400, secs = t % 86400, y, era, doe, yoe, doy, mp;
	static const int cum[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243,
				     273, 304, 334 };

	if (secs < 0) {
		secs += 86400;
		days--;
	}
	tm->hour = (int32_t)(secs / 3600);
	tm->min = (int32_t)(secs / 60 % 60);
	tm->sec = (int32_t)(secs % 60);
	tm->wday = (int32_t)((days % 7 + 11) % 7);	/* 1970-01-01 a Thursday */
	days += 719468;
	era = (days >= 0 ? days : days - 146096) / 146097;
	doe = days - era * 146097;
	yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	y = yoe + era * 400;
	doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	mp = (5 * doy + 2) / 153;
	tm->mday = (int32_t)(doy - (153 * mp + 2) / 5 + 1);
	tm->mon = (int32_t)(mp < 10 ? mp + 2 : mp - 10);
	if (tm->mon <= 1)
		y++;
	tm->year = (int32_t)(y - 1900);
	tm->yday = cum[tm->mon] + tm->mday - 1;
	if (tm->mon > 1 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0))
		tm->yday++;
	tm->isdst = 0;
	tm->gmtoff = 0;
	tm->zone = "UTC";
	return tm;
}

static struct g_tm *g_gmtime_r(const int32_t *t, struct g_tm *tm)
{
	return civil(*t, tm);
}

static struct g_tm *g_gmtime64_r(const int64_t *t, struct g_tm *tm)
{
	return civil(*t, tm);
}

static struct g_tm *g_gmtime(const int32_t *t)
{
	static struct g_tm tm;

	return civil(*t, &tm);
}

static int64_t days_from_civil(int64_t y, int64_t m, int64_t d)
{
	int64_t era, yoe, doy, doe;

	y -= m <= 2;
	era = (y >= 0 ? y : y - 399) / 400;
	yoe = y - era * 400;
	doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + doe - 719468;
}

static int32_t g_timegm(struct g_tm *tm)
{
	int64_t mon = tm->mon, year = (int64_t)tm->year + 1900;

	year += mon / 12;
	mon %= 12;
	if (mon < 0) {
		mon += 12;
		year--;
	}
	return (int32_t)(days_from_civil(year, mon + 1, tm->mday) * 86400 +
			 (int64_t)tm->hour * 3600 + (int64_t)tm->min * 60 + tm->sec);
}

static void sleep_ns(int64_t ns)
{
	if (ns <= 0)
		return;
#ifdef __vita__
	sceKernelDelayThread((SceUInt)(ns / 1000));
#else
	{
		struct timespec ts = { (time_t)(ns / 1000000000),
				       (long)(ns % 1000000000) };
		nanosleep(&ts, NULL);
	}
#endif
}

static int g_nanosleep(const struct g_timespec32 *req, struct g_timespec32 *rem)
{
	sleep_ns((int64_t)req->sec * 1000000000 + req->nsec);
	if (rem != NULL)
		rem->sec = rem->nsec = 0;
	return 0;
}

static int g_usleep(uint32_t us)
{
	sleep_ns((int64_t)us * 1000);
	return 0;
}

static uint32_t g_sleep(uint32_t s)
{
	sleep_ns((int64_t)s * 1000000000);
	return 0;
}

static int g_sched_yield(void)
{
#ifdef __vita__
	sceKernelDelayThread(0);
#else
	sched_yield();
#endif
	return 0;
}

/* ---- randomness ---- */
static bool random_fill(void *buf, size_t len)
{
	uint8_t *p = buf;

	while (len > 0) {
		size_t n = len > 64 ? 64 : len;
#ifdef __vita__
		if (sceKernelGetRandomNumber(p, n) < 0)
			return false;
#else
		if (getrandom(p, n, 0) != (ssize_t)n)
			return false;
#endif
		p += n;
		len -= n;
	}
	return true;
}

static int32_t g_getrandom(void *buf, uint32_t len, uint32_t flags)
{
	(void)flags;
	if (!random_fill(buf, len)) {
		set_errno(G_EAGAIN);
		return -1;
	}
	return (int32_t)len;
}

static int g_getentropy(void *buf, uint32_t len)
{
	if (len > 256 || !random_fill(buf, len)) {
		set_errno(G_EINVAL);
		return -1;
	}
	return 0;
}

/* ---- threads ---- */
struct gthread {
	pthread_t host;
	void *(*fn)(void *);
	void *arg;
	bool ours;
};

static pthread_key_t self_key;
static pthread_once_t self_once = PTHREAD_ONCE_INIT;

static void self_key_make(void)
{
	pthread_key_create(&self_key, NULL);
}

static struct gthread *thread_self(void)
{
	struct gthread *t;

	pthread_once(&self_once, self_key_make);
	t = pthread_getspecific(self_key);
	if (t == NULL) {
		t = calloc(1, sizeof(*t));
		if (t == NULL)
			die("no memory for a thread's record");
		t->host = pthread_self();
		pthread_setspecific(self_key, t);
	}
	return t;
}

static void *thread_start(void *p)
{
	struct gthread *t = p;

	pthread_once(&self_once, self_key_make);
	pthread_setspecific(self_key, t);
	elf_thread_enter();
	return t->fn(t->arg);
}

/* glibc's pthread_attr_t is 36 bytes: ours, in its first words */
struct gattr { uint32_t magic, stack, detached; };
#define GATTR_MAGIC 0x56544154u

static int g_pthread_attr_init(struct gattr *a)
{
	memset(a, 0, 36);
	a->magic = GATTR_MAGIC;
	return 0;
}

static int g_pthread_attr_destroy(struct gattr *a)
{
	(void)a;
	return 0;
}

static int g_pthread_attr_setstacksize(struct gattr *a, uint32_t size)
{
	a->stack = size;
	return 0;
}

static int g_pthread_attr_getstacksize(const struct gattr *a, uint32_t *size)
{
	*size = a->stack ? a->stack : (1u << 20);
	return 0;
}

static int g_pthread_attr_setdetachstate(struct gattr *a, int state)
{
	a->detached = state == 1;	/* PTHREAD_CREATE_DETACHED */
	return 0;
}

static int g_pthread_attr_ignore(void *a, int v)
{
	(void)a;
	(void)v;
	return 0;
}

static int g_pthread_create(uint32_t *out, const struct gattr *a,
			    void *(*fn)(void *), void *arg)
{
	pthread_attr_t ha;
	struct gthread *t = calloc(1, sizeof(*t));
	size_t stack = 1u << 20;
	int r;

	if (t == NULL)
		return G_EAGAIN;
	t->fn = fn;
	t->arg = arg;
	t->ours = true;
	if (a != NULL && a->magic == GATTR_MAGIC && a->stack > stack)
		stack = a->stack;
	pthread_attr_init(&ha);
	pthread_attr_setstacksize(&ha, stack);
	if (a != NULL && a->magic == GATTR_MAGIC && a->detached)
		pthread_attr_setdetachstate(&ha, PTHREAD_CREATE_DETACHED);
	r = pthread_create(&t->host, &ha, thread_start, t);
	pthread_attr_destroy(&ha);
	if (r != 0) {
		free(t);
		return gerr(r);
	}
	cdm_log("cdm: the module made a thread with a %u KB stack",
		(unsigned int)(stack >> 10));
	*out = (uint32_t)(uintptr_t)t;
	return 0;
}

static int g_pthread_join(uint32_t th, void **ret)
{
	struct gthread *t = (struct gthread *)(uintptr_t)th;

	int r = pthread_join(t->host, ret);

	if (r == 0)
		free(t);
	return gerr(r);
}

static int g_pthread_detach(uint32_t th)
{
	struct gthread *t = (struct gthread *)(uintptr_t)th;

	return gerr(pthread_detach(t->host));
}

static uint32_t g_pthread_self(void)
{
	return (uint32_t)(uintptr_t)thread_self();
}

static int g_pthread_equal(uint32_t a, uint32_t b)
{
	return a == b;
}

static int g_pthread_setname_np(uint32_t th, const char *name)
{
	(void)th;
	cdm_log("cdm: the module named a thread %s", name);
	return 0;
}

static void g_pthread_exit(void *ret)
{
	pthread_exit(ret);
}

/* a lazily made object in a glibc pthread object's first word */
static void *lazy_get(void *g, void *(*make)(void *g), void (*drop)(void *))
{
	void **slot = g;
	void *p = __atomic_load_n(slot, __ATOMIC_ACQUIRE), *expect = NULL;

	if (p != NULL)
		return p;
	p = make(g);
	if (p == NULL)
		die("no memory for a lock");
	if (!__atomic_compare_exchange_n(slot, &expect, p, false,
					 __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
		drop(p);
		return expect;
	}
	return p;
}

/* mutexes: 24 bytes; glibc's static initialisers keep the kind at 12 */
struct gmutex { pthread_mutex_t m; };

static struct gmutex *gmutex_new(int kind)
{
	struct gmutex *p = malloc(sizeof(*p));
	pthread_mutexattr_t at;

	if (p == NULL)
		return NULL;
	pthread_mutexattr_init(&at);
	pthread_mutexattr_settype(&at, kind == 1 ? PTHREAD_MUTEX_RECURSIVE :
				  kind == 2 ? PTHREAD_MUTEX_ERRORCHECK :
				  PTHREAD_MUTEX_NORMAL);
	pthread_mutex_init(&p->m, &at);
	pthread_mutexattr_destroy(&at);
	return p;
}

static void *mutex_make(void *g)
{
	int32_t kind;

	memcpy(&kind, (uint8_t *)g + 12, 4);
	return gmutex_new(kind & 3);
}

static void mutex_drop(void *p)
{
	pthread_mutex_destroy(&((struct gmutex *)p)->m);
	free(p);
}

static pthread_mutex_t *gm(void *g)
{
	return &((struct gmutex *)lazy_get(g, mutex_make, mutex_drop))->m;
}

static int g_pthread_mutexattr_init(int32_t *a) { *a = 0; return 0; }
static int g_pthread_mutexattr_destroy(int32_t *a) { (void)a; return 0; }
static int g_pthread_mutexattr_settype(int32_t *a, int t) { *a = t & 3; return 0; }

static int g_pthread_mutex_init(void *g, const int32_t *a)
{
	struct gmutex *p = gmutex_new(a ? *a & 3 : 0);

	if (p == NULL)
		return G_ENOMEM;
	memset(g, 0, 24);
	memcpy(g, &p, sizeof(p));
	return 0;
}

static int g_pthread_mutex_destroy(void *g)
{
	void *p;

	memcpy(&p, g, sizeof(p));
	if (p != NULL)
		mutex_drop(p);
	memset(g, 0, 24);
	return 0;
}

static int g_pthread_mutex_lock(void *g) { return gerr(pthread_mutex_lock(gm(g))); }
static int g_pthread_mutex_unlock(void *g) { return gerr(pthread_mutex_unlock(gm(g))); }
static int g_pthread_mutex_trylock(void *g) { return gerr(pthread_mutex_trylock(gm(g))); }

/* condition variables: 48 bytes, and the clock their waits count by */
struct gcond { pthread_cond_t c; int32_t clock; };

static void *cond_make(void *g)
{
	struct gcond *p = malloc(sizeof(*p));

	(void)g;
	if (p == NULL)
		return NULL;
	pthread_cond_init(&p->c, NULL);
	p->clock = 0;
	return p;
}

static void cond_drop(void *p)
{
	pthread_cond_destroy(&((struct gcond *)p)->c);
	free(p);
}

static struct gcond *gc(void *g)
{
	return lazy_get(g, cond_make, cond_drop);
}

static int g_pthread_condattr_init(int32_t *a) { *a = 0; return 0; }
static int g_pthread_condattr_destroy(int32_t *a) { (void)a; return 0; }
static int g_pthread_condattr_setclock(int32_t *a, int32_t c) { *a = c; return 0; }

static int g_pthread_cond_init(void *g, const int32_t *a)
{
	struct gcond *p = cond_make(g);

	if (p == NULL)
		return G_ENOMEM;
	p->clock = a ? *a : 0;
	memset(g, 0, 48);
	memcpy(g, &p, sizeof(p));
	return 0;
}

static int g_pthread_cond_destroy(void *g)
{
	void *p;

	memcpy(&p, g, sizeof(p));
	if (p != NULL)
		cond_drop(p);
	memset(g, 0, 48);
	return 0;
}

static int g_pthread_cond_wait(void *g, void *mu)
{
	return gerr(pthread_cond_wait(&gc(g)->c, gm(mu)));
}

static int cond_wait_until(struct gcond *c, pthread_mutex_t *m, int64_t abs_ns)
{
	int64_t now, left, host;
	struct timespec ts;

	if (!clock_ns(c->clock, &now))
		now = real_ns();
	left = abs_ns - now;
	if (left < 0)
		left = 0;
	host = real_ns() + left;
	ts.tv_sec = (time_t)(host / 1000000000);
	ts.tv_nsec = (long)(host % 1000000000);
	return gerr(pthread_cond_timedwait(&c->c, m, &ts));
}

static int g_pthread_cond_timedwait(void *g, void *mu,
				    const struct g_timespec32 *abs)
{
	return cond_wait_until(gc(g), gm(mu),
			       (int64_t)abs->sec * 1000000000 + abs->nsec);
}

static int g_pthread_cond_timedwait64(void *g, void *mu,
				      const struct g_timespec64 *abs)
{
	return cond_wait_until(gc(g), gm(mu), abs->sec * 1000000000 + abs->nsec);
}

static int g_pthread_cond_signal(void *g) { return gerr(pthread_cond_signal(&gc(g)->c)); }
static int g_pthread_cond_broadcast(void *g) { return gerr(pthread_cond_broadcast(&gc(g)->c)); }

/* read-write locks: 32 bytes */
static void *rw_make(void *g)
{
	pthread_rwlock_t *p = malloc(sizeof(*p));

	(void)g;
	if (p != NULL)
		pthread_rwlock_init(p, NULL);
	return p;
}

static void rw_drop(void *p)
{
	pthread_rwlock_destroy(p);
	free(p);
}

static pthread_rwlock_t *grw(void *g)
{
	return lazy_get(g, rw_make, rw_drop);
}

static int g_pthread_rwlock_init(void *g, const void *a)
{
	void *p = rw_make(g);

	(void)a;
	if (p == NULL)
		return G_ENOMEM;
	memset(g, 0, 32);
	memcpy(g, &p, sizeof(p));
	return 0;
}

static int g_pthread_rwlock_destroy(void *g)
{
	void *p;

	memcpy(&p, g, sizeof(p));
	if (p != NULL)
		rw_drop(p);
	memset(g, 0, 32);
	return 0;
}

static int g_pthread_rwlock_rdlock(void *g) { return gerr(pthread_rwlock_rdlock(grw(g))); }
static int g_pthread_rwlock_wrlock(void *g) { return gerr(pthread_rwlock_wrlock(grw(g))); }
static int g_pthread_rwlock_unlock(void *g) { return gerr(pthread_rwlock_unlock(grw(g))); }
static int g_pthread_rwlock_tryrdlock(void *g) { return gerr(pthread_rwlock_tryrdlock(grw(g))); }
static int g_pthread_rwlock_trywrlock(void *g) { return gerr(pthread_rwlock_trywrlock(grw(g))); }

/* pthread_once: 0 not run, 1 running, 2 done; one lock for them all,
 * recursive, as one initialiser may run another */
static pthread_mutex_t once_lock;
static pthread_once_t once_lock_once = PTHREAD_ONCE_INIT;

static void once_lock_make(void)
{
	pthread_mutexattr_t at;

	pthread_mutexattr_init(&at);
	pthread_mutexattr_settype(&at, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&once_lock, &at);
	pthread_mutexattr_destroy(&at);
}

static int g_pthread_once(int32_t *ctl, void (*fn)(void))
{
	if (__atomic_load_n(ctl, __ATOMIC_ACQUIRE) == 2)
		return 0;
	pthread_once(&once_lock_once, once_lock_make);
	pthread_mutex_lock(&once_lock);
	if (*ctl == 0) {
		*ctl = 1;
		fn();
		__atomic_store_n(ctl, 2, __ATOMIC_RELEASE);
	}
	pthread_mutex_unlock(&once_lock);
	return 0;
}

/* keys: glibc's is a number, this system's whatever it is */
#define KEYS_MAX 256
static pthread_key_t keys[KEYS_MAX];
static bool key_used[KEYS_MAX];
static pthread_mutex_t keys_lock = PTHREAD_MUTEX_INITIALIZER;

static int g_pthread_key_create(uint32_t *key, void (*dtor)(void *))
{
	unsigned int i;

	pthread_mutex_lock(&keys_lock);
	for (i = 0; i < KEYS_MAX; i++) {
		if (!key_used[i]) {
			if (pthread_key_create(&keys[i], dtor) != 0)
				break;
			key_used[i] = true;
			pthread_mutex_unlock(&keys_lock);
			*key = i;
			return 0;
		}
	}
	pthread_mutex_unlock(&keys_lock);
	return G_EAGAIN;
}

static int g_pthread_key_delete(uint32_t key)
{
	if (key >= KEYS_MAX || !key_used[key])
		return G_EINVAL;
	pthread_mutex_lock(&keys_lock);
	pthread_key_delete(keys[key]);
	key_used[key] = false;
	pthread_mutex_unlock(&keys_lock);
	return 0;
}

static void *g_pthread_getspecific(uint32_t key)
{
	return key < KEYS_MAX && key_used[key] ? pthread_getspecific(keys[key]) : NULL;
}

static int g_pthread_setspecific(uint32_t key, const void *v)
{
	if (key >= KEYS_MAX || !key_used[key])
		return G_EINVAL;
	return gerr(pthread_setspecific(keys[key], v));
}

/* ---- futex, which code built on Linux may call through syscall() ---- */
#define FUTEX_BUCKETS 64
static pthread_mutex_t futex_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t futex_cond[FUTEX_BUCKETS];
static pthread_once_t futex_once = PTHREAD_ONCE_INIT;

static void futex_make(void)
{
	unsigned int i;

	for (i = 0; i < FUTEX_BUCKETS; i++)
		pthread_cond_init(&futex_cond[i], NULL);
}

static int32_t futex(int32_t *addr, int32_t op, int32_t val,
		     const struct g_timespec32 *ts)
{
	unsigned int b = (unsigned int)(((uintptr_t)addr >> 2) % FUTEX_BUCKETS);
	int cmd = op & 127;

	pthread_once(&futex_once, futex_make);
	switch (cmd) {
	case 0:	/* FUTEX_WAIT, a relative timeout */
	case 9: { /* FUTEX_WAIT_BITSET, an absolute one */
		int r = 0;

		pthread_mutex_lock(&futex_lock);
		if (__atomic_load_n(addr, __ATOMIC_SEQ_CST) != val) {
			pthread_mutex_unlock(&futex_lock);
			set_errno(G_EAGAIN);
			return -1;
		}
		if (ts == NULL) {
			pthread_cond_wait(&futex_cond[b], &futex_lock);
		} else {
			int64_t ns = (int64_t)ts->sec * 1000000000 + ts->nsec, host;
			struct timespec h;

			if (cmd == 9) {
				int64_t now;

				clock_ns((op & 256) ? 0 : 1, &now);
				ns -= now;
			}
			host = real_ns() + (ns > 0 ? ns : 0);
			h.tv_sec = (time_t)(host / 1000000000);
			h.tv_nsec = (long)(host % 1000000000);
			r = pthread_cond_timedwait(&futex_cond[b], &futex_lock, &h);
		}
		pthread_mutex_unlock(&futex_lock);
		if (r == ETIMEDOUT) {
			set_errno(G_ETIMEDOUT);
			return -1;
		}
		return 0;
	}
	case 1:	/* FUTEX_WAKE: every waiter of the bucket, which re-checks */
	case 10:
		pthread_mutex_lock(&futex_lock);
		pthread_cond_broadcast(&futex_cond[b]);
		pthread_mutex_unlock(&futex_lock);
		return val;
	default:
		refused("futex operation %d", (int)op);
		set_errno(G_ENOSYS);
		return -1;
	}
}

static int32_t g_gettid(void)
{
#ifdef __vita__
	return sceKernelGetThreadId();
#else
	return (int32_t)syscall(SYS_gettid);
#endif
}

static int32_t g_getpid(void)
{
#ifdef __vita__
	return sceKernelGetProcessId();
#else
	return (int32_t)getpid();
#endif
}

/* Linux ARM uname ABI: six fixed 65-byte fields. */
struct g_utsname {
	char sysname[65];
	char nodename[65];
	char release[65];
	char version[65];
	char machine[65];
	char domainname[65];
};

/* syscall(): ARM EABI's numbers. Also used by the raw-svc exception
 * handler: some module code issues Linux syscalls with `svc #0` directly
 * (not through our imported symbols), which faults on the Vita. */
/* Raw Linux ARM syscalls issued by module code via `svc #0`.
 * On Vita an SVC is a CPU exception, not a Linux kernel entry; kubridge
 * lets us catch it and emulate the small set the Widevine module uses. */
static int32_t g_syscall6(int32_t n, uint32_t a1, uint32_t a2, uint32_t a3,
			  uint32_t a4, uint32_t a5, uint32_t a6);
/* forward decls for syscall emulation */
static int32_t g_read(int fd, void *buf, uint32_t n);
static int32_t g_write(int fd, const void *buf, uint32_t n);
static int g_open(const char *path, int32_t flags, ...);
static int g_close(int fd);
static int g_openat(int32_t dirfd, const char *path, int32_t flags, ...);
static int32_t g_getrandom(void *buf, uint32_t len, uint32_t flags);
static int g_gettimeofday(struct g_timeval32 *tv, void *tz);
static int g_clock_gettime(int32_t id, struct g_timespec32 *ts);
static int g_clock_getres(int32_t id, struct g_timespec32 *ts);
static int g_fcntl(int fd, int cmd, ...);
static void *g_mmap(void *addr, uint32_t len, int32_t prot, int32_t flags,
		    int32_t fd, int32_t off);
static int32_t g_gettid(void);
static int32_t g_getpid(void);
static int32_t futex(int32_t *addr, int32_t op, int32_t val,
		     const struct g_timespec32 *ts);
#if defined(__vita__) && defined(VITASURF_KUBRIDGE) && defined(VITASURF_TAIHEN)
/*
 * The kernel bridge's copy of an interrupted module context.  This layout
 * is shared with svc_bridge_kernel.S; keep the fields in this order.
 */
struct svc_bridge_context {
	uint32_t r[13];
	uint32_t sp, lr, pc;
	uint64_t vfp[32];
	uint32_t spsr, fpscr, fpexc, fsr, far, type;
};

struct svc_bridge_config {
	uint32_t handler;
	uint32_t bootstrap;
	uint32_t return_svc;
	uint32_t lo, hi;
	uint32_t pid;
};

/* The assembly reads these layouts directly. */
typedef char svc_ctx_sp_at_0x34[
	offsetof(struct svc_bridge_context, sp) == 0x34 ? 1 : -1];
typedef char svc_ctx_pc_at_0x3c[
	offsetof(struct svc_bridge_context, pc) == 0x3c ? 1 : -1];
typedef char svc_ctx_vfp_at_0x40[
	offsetof(struct svc_bridge_context, vfp) == 0x40 ? 1 : -1];
typedef char svc_ctx_spsr_at_0x140[
	offsetof(struct svc_bridge_context, spsr) == 0x140 ? 1 : -1];
typedef char svc_ctx_size_0x158[
	sizeof(struct svc_bridge_context) == 0x158 ? 1 : -1];
typedef char svc_cfg_size_24[
	sizeof(struct svc_bridge_config) == 24 ? 1 : -1];

extern int vitasurf_svc_configure(const struct svc_bridge_config *cfg);
extern void vitasurf_svc_bootstrap(void);
extern char vitasurf_svc_bootstrap_return[];

#define SVC_BRIDGE_MODULE "vitasurf_cdm.skprx"
#define SVC_BRIDGE_APP_PATH "app0:/" SVC_BRIDGE_MODULE
#define SVC_BRIDGE_UX_PATH "ux0:data/VitaSurf/cdm/" SVC_BRIDGE_MODULE

/* Runs in the interrupted module thread, in user mode, with the module's
 * registers in ctx.  It answers the Linux syscall and leaves the context
 * to resume at the instruction after svc #0. */
static void svc_bridge_handler(struct svc_bridge_context *ctx)
{
	int saved;
	int32_t r;

	if (ctx == NULL)
		return;
	/* Linux syscalls return -errno on error, while the shim's functions
	 * return -1 with errno set (as glibc's syscall() wrapper does).
	 * Convert back to the raw kernel convention, without leaving the
	 * shim's errno behind in the module's. */
	saved = *g___errno_location();
	set_errno(0);
	r = g_syscall6((int32_t)ctx->r[7], ctx->r[0], ctx->r[1], ctx->r[2],
		       ctx->r[3], ctx->r[4], ctx->r[5]);
	if (r == -1) {
		int e = *g___errno_location();

		if (e != 0)
			r = -e;
	}
	set_errno(saved);
	ctx->r[0] = (uint32_t)r;
	ctx->pc += (ctx->spsr & 0x20u) ? 2u : 4u;
}

static bool svc_bridge_copy_module(void)
{
	FILE *in, *out;
	char buf[4096];
	size_t n;
	bool ok = true;

	in = fopen(SVC_BRIDGE_APP_PATH, "rb");
	if (in == NULL) {
		cdm_log("cdm: no raw-syscall bridge at %s", SVC_BRIDGE_APP_PATH);
		return false;
	}
	out = fopen(SVC_BRIDGE_UX_PATH, "wb");
	if (out == NULL) {
		fclose(in);
		cdm_log("cdm: cannot write the raw-syscall bridge at %s",
			SVC_BRIDGE_UX_PATH);
		return false;
	}
	while ((n = fread(buf, 1, sizeof(buf), in)) != 0) {
		if (fwrite(buf, 1, n, out) != n) {
			ok = false;
			break;
		}
	}
	if (ferror(in))
		ok = false;
	fclose(in);
	if (fclose(out) != 0)
		ok = false;
	if (!ok)
		cdm_log("cdm: could not copy the raw-syscall bridge");
	return ok;
}
#endif

bool glibc_shim_install_syscall_bridge(uint32_t lo, uint32_t hi)
{
#if defined(__vita__) && defined(VITASURF_KUBRIDGE) && defined(VITASURF_TAIHEN)
	tai_module_args_t args;
	struct svc_bridge_config cfg;
	SceUID uid;

	if (!svc_bridge_copy_module())
		return false;
	memset(&args, 0, sizeof(args));
	args.size = sizeof(args);
	args.pid = KERNEL_PID;
	uid = taiLoadStartKernelModuleForUser(SVC_BRIDGE_UX_PATH, &args);
	if (uid < 0 &&
	    uid != (SceUID)SCE_KERNEL_ERROR_MODULEMGR_OLD_LIB &&
	    uid != (SceUID)SCE_KERNEL_ERROR_MODULEMGR_IN_USE) {
		cdm_log("cdm: could not load the raw-syscall bridge "
			"(0x%08x)", (unsigned int)uid);
		return false;
	}
	cfg.handler = (uint32_t)(uintptr_t)&svc_bridge_handler;
	cfg.bootstrap = (uint32_t)(uintptr_t)&vitasurf_svc_bootstrap;
	cfg.return_svc = (uint32_t)(uintptr_t)&vitasurf_svc_bootstrap_return[0];
	cfg.lo = lo;
	cfg.hi = hi;
	cfg.pid = (uint32_t)sceKernelGetProcessId();
	if (vitasurf_svc_configure(&cfg) != 0) {
		cdm_log("cdm: the raw-syscall bridge did not answer");
		return false;
	}
	cdm_log("cdm: raw Linux syscalls (svc) will be answered by the "
		"kernel bridge; the module stays as it came");
	return true;
#else
	(void)lo;
	(void)hi;
#ifdef __vita__
	return false;
#else
	return true;
#endif
#endif
}

static int32_t g_syscall6(int32_t n, uint32_t a1, uint32_t a2, uint32_t a3,
			  uint32_t a4, uint32_t a5, uint32_t a6)
{
	(void)a5;
	(void)a6;
	switch (n) {
	case 3:		/* read */
		return g_read((int)a1, (void *)(uintptr_t)a2, a3);
	case 4:		/* write */
		return g_write((int)a1, (const void *)(uintptr_t)a2, a3);
	case 5:		/* open */
		return g_open((const char *)(uintptr_t)a1, (int32_t)a2);
	case 6:		/* close */
		return g_close((int)a1);
	case 20:
		return g_getpid();
	case 45:	/* brk: no growable brk, fail as ENOMEM */
		set_errno(G_ENOMEM);
		return -1;
	case 78:	/* gettimeofday */
		return g_gettimeofday((struct g_timeval32 *)(uintptr_t)a1,
				      (void *)(uintptr_t)a2);
	case 122: {	/* uname */
		struct g_utsname *u = (struct g_utsname *)(uintptr_t)a1;
		if (u == NULL) { set_errno(G_EFAULT); return -1; }
		memset(u, 0, sizeof(*u));
		strcpy(u->sysname, "Linux");
		strcpy(u->nodename, "localhost");
		strcpy(u->release, "4.4.0");
		strcpy(u->version, "#1 SMP");
		strcpy(u->machine, "armv7l");
		return 0;
	}
	case 125:	/* mprotect: our memory is already rwx/rw as mapped */
		return 0;
	case 146:	/* writev is not implemented by this shim */
		refused("writev syscall is not implemented");
		set_errno(G_ENOSYS);
		return -1;
	case 175:	/* rt_sigprocmask */
		return 0;
	case 192:	/* mmap2 */
		return (int32_t)(uintptr_t)g_mmap((void *)(uintptr_t)a1, a2,
			(int32_t)a3, (int32_t)a4, (int32_t)a5, (int32_t)(a6 * 4096u));
	case 195: case 196: case 197:	/* stat64 family is not implemented */
		refused("stat64 syscall %d is not implemented", (int)n);
		set_errno(G_ENOSYS);
		return -1;
	case 199: case 200: case 201: case 202: /* getuid/euid/gid/egid32 */
		return 1000;
	case 214:	/* getgid? (old) / setgid32 etc - harmless */
		return 1000;
	case 221:	/* fcntl64 */
		return g_fcntl((int)a1, (int)a2, (void *)(uintptr_t)a3);
	case 224:
		return g_gettid();
	case 240:
		return futex((int32_t *)(uintptr_t)a1, (int32_t)a2, (int32_t)a3,
			     (const struct g_timespec32 *)(uintptr_t)a4);
	case 263:	/* clock_gettime */
		return g_clock_gettime((int32_t)a1,
				       (struct g_timespec32 *)(uintptr_t)a2);
	case 265:	/* clock_getres */
		return g_clock_getres((int32_t)a1,
				      (struct g_timespec32 *)(uintptr_t)a2);
	case 281: {	/* getdents64 - not supported */
		set_errno(G_ENOSYS);
		return -1;
	}
	case 322:	/* openat */
		return g_openat((int32_t)a1, (const char *)(uintptr_t)a2,
				(int32_t)a3, a4);
	case 327:	/* fstatat64 is not implemented */
		refused("fstatat64 syscall is not implemented");
		set_errno(G_ENOSYS);
		return -1;
	case 334:	/* faccessat */
		set_errno(0);
		return 0;
	case 384:
		return g_getrandom((void *)(uintptr_t)a1, a2, a3);
	case 403:	/* clock_gettime64 */
		return g_clock_gettime((int32_t)a1,
				       (struct g_timespec32 *)(uintptr_t)a2);
	default:
		refused("system call %d", (int)n);
		set_errno(G_ENOSYS);
		return -1;
	}
}

static int32_t g_syscall(int32_t n, ...)
{
	va_list ap;
	uint32_t a[6];
	int i;

	va_start(ap, n);
	for (i = 0; i < 6; i++)
		a[i] = va_arg(ap, uint32_t);
	va_end(ap);
	return g_syscall6(n, a[0], a[1], a[2], a[3], a[4], a[5]);
}

/* ---- memory ---- */
static int g_posix_memalign(void **p, uint32_t align, uint32_t size)
{
	return gerr(host_memalign(p, align < sizeof(void *) ? sizeof(void *) :
				   align, size));
}

static void *g_memalign(uint32_t align, uint32_t size)
{
	void *p = NULL;

	if (host_memalign(&p, align < sizeof(void *) ? sizeof(void *) : align,
			   size) != 0)
		return NULL;
	return p;
}

static void *g_valloc(uint32_t size)
{
	return g_memalign(4096, size);
}

extern size_t malloc_usable_size(void *);

static void *g_new(uint32_t n) { void *p = malloc(n ? n : 1); if (!p) die("operator new: no memory for %u bytes", (unsigned int)n); return p; }
static void *g_new_nothrow(uint32_t n, const void *t) { (void)t; return malloc(n ? n : 1); }
static void *g_new_aligned(uint32_t n, uint32_t a) { void *p = g_memalign(a, n ? n : 1); if (!p) die("operator new: no memory"); return p; }
static void g_delete(void *p) { free(p); }
static void g_delete_sized(void *p, uint32_t n) { (void)n; free(p); }

/* mmap: anonymous private memory only, as aligned allocations */
#define MAPS_MAX 1024
static struct { void *p; uint32_t len; } maps[MAPS_MAX];
static pthread_mutex_t maps_lock = PTHREAD_MUTEX_INITIALIZER;

static void *g_mmap(void *addr, uint32_t len, int32_t prot, int32_t flags,
		    int32_t fd, int32_t off)
{
	void *p = NULL;
	unsigned int i;

	(void)off;
	if (fd != -1 || !(flags & 0x20) || (flags & 0x10) || (prot & 4)) {
		refused("mmap of %u bytes (prot %d, flags 0x%x, fd %d)",
			(unsigned int)len, (int)prot, (unsigned int)flags,
			(int)fd);
		set_errno(G_EACCES);
		return (void *)-1;
	}
	(void)addr;
	if (host_memalign(&p, 4096, len) != 0) {
		refused("mmap of %u bytes: no memory", (unsigned int)len);
		set_errno(G_ENOMEM);
		return (void *)-1;
	}
	memset(p, 0, len);
	pthread_mutex_lock(&maps_lock);
	for (i = 0; i < MAPS_MAX; i++) {
		if (maps[i].p == NULL) {
			maps[i].p = p;
			maps[i].len = len;
			break;
		}
	}
	pthread_mutex_unlock(&maps_lock);
	if (i == MAPS_MAX)
		cdm_log("cdm: more than %d mappings; this one is never "
			"unmapped", MAPS_MAX);
	return p;
}

static int g_munmap(void *p, uint32_t len)
{
	unsigned int i;

	pthread_mutex_lock(&maps_lock);
	for (i = 0; i < MAPS_MAX; i++) {
		if (maps[i].p == p) {
			if (len != maps[i].len)
				cdm_log("cdm: a part of a mapping unmapped "
					"(%u of %u bytes); the whole kept",
					(unsigned int)len,
					(unsigned int)maps[i].len);
			else {
				free(p);
				maps[i].p = NULL;
			}
			break;
		}
	}
	pthread_mutex_unlock(&maps_lock);
	return 0;
}

static int g_mprotect(void *p, uint32_t len, int32_t prot)
{
	if (prot & 4) {
		refused("mprotect of %u bytes to run code", (unsigned int)len);
		set_errno(G_EACCES);
		return -1;
	}
	(void)p;
	return 0;
}

/* madvise: advice is only advice, and none is acted on here, but what
 * Linux refuses is refused as Linux refuses it: an advice value it does
 * not know (EINVAL; BoringSSL asks with -1 to learn whether madvise is
 * real), the two that need CAP_SYS_ADMIN (EPERM), and an address not on
 * a page (EINVAL), in that order */
static int g_madvise(void *p, uint32_t len, int32_t advice)
{
	(void)len;
	if (advice == 100 || advice == 101) {	/* HWPOISON, SOFT_OFFLINE */
		set_errno(G_EPERM);
		return -1;
	}
	/* NORMAL 0 to DONTNEED 4, FREE 8 to COLLAPSE 25 (Linux 6.1) */
	if (advice < 0 || (advice > 4 && advice < 8) || advice > 25) {
		set_errno(G_EINVAL);
		return -1;
	}
	if (((uintptr_t)p & 4095u) != 0) {
		set_errno(G_EINVAL);
		return -1;
	}
	return 0;
}

/* ---- files: the random devices, /proc/cpuinfo, and vproc's /proc ---- */
#define FD_RANDOM 1000

/* the /proc files a module is given from vproc: whatever else vproc serves,
 * to VitaSurf's own code, a module is refused */
static bool proc_for_module(const char *path)
{
	const char *base = strrchr(path, '/');
	size_t n = strlen(path);

	return strcmp(base, "/maps") == 0 ||
		(n > 9 && strcmp(path + n - 9, "/net/unix") == 0);
}

/* vita/vproc answers /proc/self/maps (this process's modules, the
 * module's own segments and the thread's stack, as the Vita has them) and
 * /proc/net/unix (no AF_UNIX sockets: the header alone); any other /proc
 * path is refused, as is every other file */
static int proc_open(const char *path, int32_t flags)
{
	int fd;

	if (strncmp(path, "/proc/", 6) != 0)
		return -2;
	if ((flags & 3) != 0) {
		refused("open %s for writing (flags 0x%x)", path,
			(unsigned int)flags);
		set_errno(G_EACCES);
		return -1;
	}
	errno = ENOENT;
	fd = proc_for_module(path) ? vproc_open(path, 0) : -1;
	if (fd >= 0 && !vproc_is_virtual_fd(fd)) {
		vproc_close(fd);
		fd = -1;
		errno = ENOENT;
	}
	if (fd < 0) {
		int e = errno;

		refused("open %s (flags 0x%x)", path, (unsigned int)flags);
		set_errno(e == EMFILE ? G_EMFILE : e == ENOMEM ? G_ENOMEM :
			  e == EACCES ? G_EACCES : G_ENOENT);
		return -1;
	}
	cdm_log("cdm: the module opened %s", path);
	return fd;
}

/* /proc/cpuinfo as Linux writes it for this CPU on 32-bit ARM: a Cortex-A9
 * (implementer 0x41, part 0xc09), the features getauxval's AT_HWCAP gives,
 * and the three cores sysconf reports. The variant and revision are 0:
 * MIDR cannot be read outside the kernel here, so they are not known. */
#define CPUINFO_CORE(n) \
	"processor\t: " #n "\n" \
	"model name\t: ARMv7 Processor rev 0 (v7l)\n" \
	"Features\t: half thumb fastmult vfp edsp neon vfpv3 tls vfpd32\n" \
	"CPU implementer\t: 0x41\n" \
	"CPU architecture: 7\n" \
	"CPU variant\t: 0x0\n" \
	"CPU part\t: 0xc09\n" \
	"CPU revision\t: 0\n\n"
static const char cpuinfo_text[] = CPUINFO_CORE(0) CPUINFO_CORE(1)
	CPUINFO_CORE(2) "Hardware\t: PlayStation Vita\n";

/* each open of /proc/cpuinfo is a descriptor of its own with its own place */
#define FD_CPUINFO 1001
#define CPUINFO_OPENS 8
static struct { bool open; uint32_t at; } cpuinfo_fds[CPUINFO_OPENS];
static pthread_mutex_t cpuinfo_lock = PTHREAD_MUTEX_INITIALIZER;

static int cpuinfo_slot(int fd)
{
	return fd >= FD_CPUINFO && fd < FD_CPUINFO + CPUINFO_OPENS ?
		fd - FD_CPUINFO : -1;
}

static int cpuinfo_open(int32_t flags)
{
	int i;

	if ((flags & 3) != 0) {		/* O_WRONLY or O_RDWR */
		set_errno(G_EACCES);
		return -1;
	}
	pthread_mutex_lock(&cpuinfo_lock);
	for (i = 0; i < CPUINFO_OPENS; i++)
		if (!cpuinfo_fds[i].open) {
			cpuinfo_fds[i].open = true;
			cpuinfo_fds[i].at = 0;
			break;
		}
	pthread_mutex_unlock(&cpuinfo_lock);
	if (i == CPUINFO_OPENS) {
		set_errno(G_EMFILE);
		return -1;
	}
	return FD_CPUINFO + i;
}

/* -1 with errno for a descriptor that is not an open one of these */
static int32_t cpuinfo_read(int fd, void *buf, uint32_t n)
{
	int i = cpuinfo_slot(fd);
	uint32_t len = sizeof(cpuinfo_text) - 1, at;

	pthread_mutex_lock(&cpuinfo_lock);
	if (i < 0 || !cpuinfo_fds[i].open) {
		pthread_mutex_unlock(&cpuinfo_lock);
		set_errno(G_EBADF);
		return -1;
	}
	at = cpuinfo_fds[i].at;
	if (n > len - at)
		n = len - at;
	memcpy(buf, cpuinfo_text + at, n);
	cpuinfo_fds[i].at = at + n;
	pthread_mutex_unlock(&cpuinfo_lock);
	return (int32_t)n;
}

/* the same at a place of the caller's, the descriptor's own left alone */
static int32_t cpuinfo_pread(int fd, void *buf, uint32_t n, int64_t off)
{
	int i = cpuinfo_slot(fd);
	uint32_t len = sizeof(cpuinfo_text) - 1;
	bool open;

	pthread_mutex_lock(&cpuinfo_lock);
	open = i >= 0 && cpuinfo_fds[i].open;
	pthread_mutex_unlock(&cpuinfo_lock);
	if (!open || off < 0) {
		set_errno(open ? G_EINVAL : G_EBADF);
		return -1;
	}
	if (off >= (int64_t)len)
		return 0;
	if (n > len - (uint32_t)off)
		n = len - (uint32_t)off;
	memcpy(buf, cpuinfo_text + (uint32_t)off, n);
	return (int32_t)n;
}

static int g_open(const char *path, int32_t flags, ...)
{
	int fd;

	if (strcmp(path, "/dev/urandom") == 0 || strcmp(path, "/dev/random") == 0)
		return FD_RANDOM;
	if (strcmp(path, "/proc/cpuinfo") == 0)
		return cpuinfo_open(flags);
	fd = proc_open(path, flags);
	if (fd != -2)
		return fd;
	refused("open %s (flags 0x%x)", path, (unsigned int)flags);
	set_errno(G_ENOENT);
	return -1;
}

static int g_openat(int32_t dirfd, const char *path, int32_t flags, ...)
{
	(void)dirfd;
	return g_open(path, flags);
}

static int32_t g_read(int fd, void *buf, uint32_t n)
{
	if (fd == FD_RANDOM)
		return g_getrandom(buf, n, 0);
	if (vproc_is_virtual_fd(fd)) {
		int32_t r = (int32_t)vproc_read(fd, buf, n);

		if (r < 0)
			set_errno(gerr(errno));
		return r;
	}
	return cpuinfo_read(fd, buf, n);
}

static int32_t g_lseek(int fd, int32_t off, int whence)
{
	off_t r;

	if (!vproc_is_virtual_fd(fd)) {
		set_errno(fd == FD_RANDOM ? G_EINVAL : G_EBADF);
		return -1;
	}
	r = vproc_lseek(fd, off, whence);
	if (r < 0)
		set_errno(G_EINVAL);
	return (int32_t)r;
}

static int64_t g_lseek64(int fd, int64_t off, int whence)
{
	if (off < INT32_MIN || off > INT32_MAX) {
		set_errno(G_EINVAL);
		return -1;
	}
	return g_lseek(fd, (int32_t)off, whence);
}

static int32_t g_write(int fd, const void *buf, uint32_t n)
{
	if (fd == 1 || fd == 2) {
		cdm_log("cdm: the module wrote: %.*s", (int)(n > 100 ? 100 : n),
			(const char *)buf);
		return (int32_t)n;
	}
	set_errno(G_EBADF);
	return -1;
}

static int g_close(int fd)
{
	int i = cpuinfo_slot(fd);

	if (vproc_is_virtual_fd(fd)) {
		int r = vproc_close(fd);

		if (r < 0)
			set_errno(gerr(errno));
		return r;
	}
	if (i >= 0) {
		pthread_mutex_lock(&cpuinfo_lock);
		cpuinfo_fds[i].open = false;
		pthread_mutex_unlock(&cpuinfo_lock);
	}
	return 0;
}

static int g_access(const char *path, int32_t mode)
{
	int32_t may = -1;	/* 4 to read, 2 to write, 1 to run */

	if (strcmp(path, "/dev/urandom") == 0 || strcmp(path, "/dev/random") == 0)
		may = 6;
	else if (strcmp(path, "/proc/cpuinfo") == 0)
		may = 4;
	if (may >= 0) {
		if ((mode & ~7) == 0 && (mode & ~may) == 0)
			return 0;
		set_errno((mode & ~7) != 0 ? G_EINVAL : G_EACCES);
		return -1;
	}
	refused("access %s (mode %d)", path, (int)mode);
	set_errno(G_ENOENT);
	return -1;
}

/* struct stat is 88 bytes and struct stat64 is 104; st_mode is at 16 in
 * both, and all that is not 0 here */
#define STAT_SIZE 88
#define STAT64_SIZE 104

static int fill_stat_random(void *st, size_t size)
{
	uint32_t mode = 0020666;	/* a character device */

	memset(st, 0, size);
	memcpy((uint8_t *)st + 16, &mode, 4);
	return 0;
}

/* a file of /proc: regular, read-only, and of size 0 as Linux reports */
static int fill_stat_proc(void *st, size_t size)
{
	uint32_t mode = 0100444;

	memset(st, 0, size);
	memcpy((uint8_t *)st + 16, &mode, 4);
	return 0;
}

static int stat_path(const char *path, void *st, size_t size)
{
	if (strcmp(path, "/dev/urandom") == 0)
		return fill_stat_random(st, size);
	if (strcmp(path, "/proc/cpuinfo") == 0)
		return fill_stat_proc(st, size);
	refused("stat %s", path);
	set_errno(G_ENOENT);
	return -1;
}

static int stat_fd(int fd, void *st, size_t size)
{
	if (fd == FD_RANDOM)
		return fill_stat_random(st, size);
	if (vproc_is_virtual_fd(fd) ||
	    (cpuinfo_slot(fd) >= 0 && cpuinfo_fds[cpuinfo_slot(fd)].open))
		return fill_stat_proc(st, size);
	set_errno(G_EBADF);
	return -1;
}

static int g_stat(const char *path, void *st) { return stat_path(path, st, STAT_SIZE); }
static int g_stat64(const char *path, void *st) { return stat_path(path, st, STAT64_SIZE); }
static int g_fstat(int fd, void *st) { return stat_fd(fd, st, STAT_SIZE); }
static int g_fstat64(int fd, void *st) { return stat_fd(fd, st, STAT64_SIZE); }
static int g_xstat(int ver, const char *path, void *st) { (void)ver; return g_stat(path, st); }
static int g_xstat64(int ver, const char *path, void *st) { (void)ver; return g_stat64(path, st); }
static int g_fxstat(int ver, int fd, void *st) { (void)ver; return g_fstat(fd, st); }
static int g_fxstat64(int ver, int fd, void *st) { (void)ver; return g_fstat64(fd, st); }

/* ---- printf ----
 * glibc's, and not this system's: newlib's refuses a size past INT_MAX,
 * which is what the fortified sprintf gives for a buffer it does not know the
 * size of, and may have been built without the 64-bit and size_t formats. */
struct gout {
	char *d;
	size_t cap;	/* bytes at d, its NUL one of them; 0 for none */
	size_t len;	/* the whole text's length, written or not */
};

static void put_n(struct gout *o, const char *s, size_t n)
{
	if (o->len < o->cap) {
		size_t room = o->cap - o->len;

		memcpy(o->d + o->len, s, n < room ? n : room);
	}
	o->len = n > SIZE_MAX - o->len ? SIZE_MAX : o->len + n;
}

static void put_run(struct gout *o, char c, int n)
{
	char run[32];

	memset(run, c, sizeof(run));
	for (; n > 0; n -= (int)sizeof(run))
		put_n(o, run, n < (int)sizeof(run) ? (size_t)n : sizeof(run));
}

struct gspec {
	bool left, plus, space, alt, zero;
	int width, prec;	/* prec -1 for none given */
};

/* a prefix (a sign, 0x), zeros and the text, padded to the width */
static void put_field(struct gout *o, const struct gspec *f,
		      const char *prefix, int zeros, const char *text, size_t n)
{
	size_t plen = strlen(prefix), have = plen + (size_t)zeros + n;
	int pad = f->width > 0 && (size_t)f->width > have ?
		(int)((size_t)f->width - have) : 0;

	if (!f->left)
		put_run(o, ' ', pad);
	put_n(o, prefix, plen);
	put_run(o, '0', zeros);
	put_n(o, text, n);
	if (f->left)
		put_run(o, ' ', pad);
}

static void put_int(struct gout *o, const struct gspec *f, uint64_t v,
		    bool neg, bool is_signed, char conv)
{
	char digits[24];
	const char *set = conv == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
	const char *prefix = "";
	unsigned int base = conv == 'o' ? 8 : conv == 'x' || conv == 'X' || conv == 'p' ?
		16 : 10;
	size_t at = sizeof(digits), n;
	int zeros = 0;
	bool nonzero = v != 0;

	if (is_signed)
		prefix = neg ? "-" : f->plus ? "+" : f->space ? " " : "";
	else if (base == 16 && f->alt && nonzero)
		prefix = conv == 'X' ? "0X" : conv != 'p' ? "0x" :
			f->plus ? "+0x" : f->space ? " 0x" : "0x";
	while (v != 0) {
		digits[--at] = set[v % base];
		v /= base;
	}
	n = sizeof(digits) - at;
	if (f->prec >= 0)
		zeros = (size_t)f->prec > n ? f->prec - (int)n : 0;
	else if (!nonzero)
		zeros = 1;
	if (base == 8 && f->alt && zeros == 0)
		zeros = 1;
	if (f->zero && !f->left && f->prec < 0) {
		size_t have = strlen(prefix) + (size_t)zeros + n;

		if (f->width > 0 && (size_t)f->width > have)
			zeros += (int)((size_t)f->width - have);
	}
	put_field(o, f, prefix, zeros, digits + at, n);
}

/* a double, as this system writes it; a long double is one on 32-bit ARM */
static bool put_double(struct gout *o, const struct gspec *f, double v, char conv)
{
	char spec[16], some[400], *all = some;
	int n, at = 0;

	spec[at++] = '%';
	if (f->left) spec[at++] = '-';
	if (f->plus) spec[at++] = '+';
	if (f->space) spec[at++] = ' ';
	if (f->alt) spec[at++] = '#';
	if (f->zero) spec[at++] = '0';
	spec[at++] = '*';
	spec[at++] = '.';
	spec[at++] = '*';
	spec[at++] = conv;
	spec[at] = '\0';
	/* a precision under 0 counts as none given */
	n = snprintf(some, sizeof(some), spec, f->width, f->prec, v);
	if (n >= (int)sizeof(some)) {
		all = malloc((size_t)n + 1);
		if (all == NULL)
			return false;
		n = snprintf(all, (size_t)n + 1, spec, f->width, f->prec, v);
	}
	if (n > 0)
		put_n(o, all, (size_t)n);
	if (all != some)
		free(all);
	return n >= 0;
}

static int spec_number(const char **p)
{
	int n = 0;

	while (**p >= '0' && **p <= '9') {
		n = n > 100000000 ? n : n * 10 + (**p - '0');
		(*p)++;
	}
	return n;
}

/* a format with numbered arguments (%1$s), which this system reads */
static bool numbered_args(const char *fmt)
{
	const char *p = fmt;

	while ((p = strchr(p, '%')) != NULL) {
		p++;
		if (*p == '%') {
			p++;
			continue;
		}
		while (*p >= '0' && *p <= '9')
			p++;
		if (*p == '$')
			return true;
	}
	return false;
}

static int g_vsnprintf(char *d, size_t cap, const char *fmt, va_list ap)
{
	enum { L_HH, L_H, L_NONE, L_L, L_LL, L_Z } len;
	struct gout o = { d, cap, 0 };
	const char *p = fmt, *q;
	int was = errno;

	if (numbered_args(fmt))
		return vsnprintf(d, cap > INT32_MAX ? INT32_MAX : cap, fmt, ap);
	for (;;) {
		struct gspec f = { false, false, false, false, false, 0, -1 };
		bool more = true;
		char c;

		for (q = p; *q != '\0' && *q != '%'; q++)
			;
		put_n(&o, p, (size_t)(q - p));
		if (*q == '\0')
			break;
		p = q + 1;
		while (more) {
			switch (*p) {
			case '-': f.left = true; break;
			case '+': f.plus = true; break;
			case ' ': f.space = true; break;
			case '#': f.alt = true; break;
			case '0': f.zero = true; break;
			case '\'': case 'I': break;	/* nothing in the C locale */
			default: more = false; continue;
			}
			p++;
		}
		if (*p == '*') {
			f.width = va_arg(ap, int);
			if (f.width < 0) {
				f.left = true;
				f.width = f.width == INT32_MIN ? 0 : -f.width;
			}
			p++;
		} else {
			f.width = spec_number(&p);
		}
		if (*p == '.') {
			p++;
			if (*p == '*') {
				f.prec = va_arg(ap, int);
				p++;
			} else {
				f.prec = spec_number(&p);
			}
			if (f.prec < 0)
				f.prec = -1;
		}
		len = L_NONE;
		switch (*p) {
		case 'h':
			len = L_H;
			if (*++p == 'h') {
				len = L_HH;
				p++;
			}
			break;
		case 'l':
			len = L_L;
			if (*++p == 'l') {
				len = L_LL;
				p++;
			}
			break;
		case 'j': case 'q': case 'L':
			len = L_LL;
			p++;
			break;
		case 'z': case 't': case 'Z':
			len = L_Z;
			p++;
			break;
		default:
			break;
		}
		c = *p;
		if (c == '\0') {
			set_errno(G_EINVAL);
			return -1;
		}
		p++;
		switch (c) {
		case 'd': case 'i': {
			int64_t v = len == L_LL ? va_arg(ap, int64_t) :
				va_arg(ap, int32_t);

			if (len == L_H)
				v = (int16_t)v;
			else if (len == L_HH)
				v = (int8_t)v;
			put_int(&o, &f, v < 0 ? 0 - (uint64_t)v : (uint64_t)v,
				v < 0, true, c);
			break;
		}
		case 'u': case 'o': case 'x': case 'X': {
			uint64_t v = len == L_LL ? va_arg(ap, uint64_t) :
				va_arg(ap, uint32_t);

			if (len == L_H)
				v = (uint16_t)v;
			else if (len == L_HH)
				v = (uint8_t)v;
			put_int(&o, &f, v, false, false, c);
			break;
		}
		case 'p': {
			uint32_t v = (uint32_t)(uintptr_t)va_arg(ap, void *);

			f.alt = true;
			f.prec = -1;
			if (v == 0)
				put_field(&o, &f, "", 0, "(nil)", 5);
			else
				put_int(&o, &f, v, false, false, 'p');
			break;
		}
		case 'c': case 'C': {
			uint32_t v = va_arg(ap, uint32_t);
			char ch = (char)v;

			if ((c == 'C' || len == L_L) && v >= 128) {
				set_errno(G_EILSEQ);
				return -1;
			}
			put_field(&o, &f, "", 0, &ch, 1);
			break;
		}
		case 's':
			if (len != L_L) {
				const char *s = va_arg(ap, const char *);
				size_t n;

				if (s == NULL)
					s = f.prec >= 0 && f.prec < 6 ? "" : "(null)";
				n = f.prec >= 0 ? strnlen(s, (size_t)f.prec) : strlen(s);
				put_field(&o, &f, "", 0, s, n);
				break;
			}
			/* fall through */
		case 'S': {
			static const uint32_t null[] = { '(', 'n', 'u', 'l', 'l',
							 ')', 0 };
			const uint32_t *s = va_arg(ap, const uint32_t *);
			size_t n = 0, i;
			int pad;

			if (s == NULL)
				s = null;
			while ((f.prec < 0 || n < (size_t)f.prec) && s[n] != 0) {
				if (s[n] >= 128) {
					set_errno(G_EILSEQ);
					return -1;
				}
				n++;
			}
			pad = f.width > 0 && (size_t)f.width > n ?
				f.width - (int)n : 0;
			if (!f.left)
				put_run(&o, ' ', pad);
			for (i = 0; i < n; i++) {
				char ch = (char)s[i];

				put_n(&o, &ch, 1);
			}
			if (f.left)
				put_run(&o, ' ', pad);
			break;
		}
		case 'f': case 'F': case 'e': case 'E':
		case 'g': case 'G': case 'a': case 'A':
			if (!put_double(&o, &f, va_arg(ap, double), c)) {
				set_errno(G_ENOMEM);
				return -1;
			}
			break;
		case 'm': {
			char text[24];

			put_field(&o, &f, "", 0, text,
				  (size_t)snprintf(text, sizeof(text), "error %d", was));
			break;
		}
		case 'n': {
			void *at = va_arg(ap, void *);

			if (len == L_LL) {
				int64_t v = (int64_t)o.len;
				memcpy(at, &v, 8);
			} else if (len == L_H) {
				int16_t v = (int16_t)o.len;
				memcpy(at, &v, 2);
			} else if (len == L_HH) {
				int8_t v = (int8_t)o.len;
				memcpy(at, &v, 1);
			} else {
				int32_t v = (int32_t)o.len;
				memcpy(at, &v, 4);
			}
			break;
		}
		case '%':
			put_n(&o, "%", 1);
			break;
		default:	/* not a conversion: as it was written */
			put_n(&o, q, (size_t)(p - q));
			break;
		}
	}
	if (cap > 0)
		d[o.len < cap ? o.len : cap - 1] = '\0';
	if (o.len > INT32_MAX) {
		set_errno(G_EOVERFLOW);
		return -1;
	}
	return (int)o.len;
}

static int g_snprintf(char *d, uint32_t n, const char *fmt, ...)
{
	va_list ap;
	int r;

	va_start(ap, fmt);
	r = g_vsnprintf(d, n, fmt, ap);
	va_end(ap);
	return r;
}

static int g_vsprintf(char *d, const char *fmt, va_list ap)
{
	return g_vsnprintf(d, SIZE_MAX, fmt, ap);
}

static int g_sprintf(char *d, const char *fmt, ...)
{
	va_list ap;
	int r;

	va_start(ap, fmt);
	r = g_vsprintf(d, fmt, ap);
	va_end(ap);
	return r;
}

/* stdio: stdout and stderr go to the log; the random device and
 * /proc/cpuinfo are the files that open */
struct gfile { const char *what; char line[160]; size_t at; };
static struct gfile file_stdin = { "stdin", { 0 }, 0 };
static struct gfile file_stdout = { "stdout", { 0 }, 0 };
static struct gfile file_stderr = { "stderr", { 0 }, 0 };
static struct gfile file_random = { "/dev/urandom", { 0 }, 0 };
/* /proc/cpuinfo's streams, one for each descriptor it can have */
static struct gfile file_cpuinfo[CPUINFO_OPENS];
static struct { int back; bool eof; } cpuinfo_stream[CPUINFO_OPENS];
static struct gfile *g_stdin = &file_stdin;
static struct gfile *g_stdout = &file_stdout;
static struct gfile *g_stderr = &file_stderr;
static pthread_mutex_t out_lock = PTHREAD_MUTEX_INITIALIZER;

static void out_text(struct gfile *f, const char *s, size_t n)
{
	size_t i;

	if (f != &file_stdout && f != &file_stderr)
		return;
	pthread_mutex_lock(&out_lock);
	for (i = 0; i < n; i++) {
		if (s[i] == '\n' || f->at == sizeof(f->line) - 1) {
			f->line[f->at] = '\0';
			cdm_log("cdm: the module's %s: %s", f->what, f->line);
			f->at = 0;
			if (s[i] == '\n')
				continue;
		}
		f->line[f->at++] = s[i];
	}
	pthread_mutex_unlock(&out_lock);
}

static int g_vfprintf(struct gfile *f, const char *fmt, va_list ap)
{
	char buf[512];
	int n = g_vsnprintf(buf, sizeof(buf), fmt, ap);

	if (n > 0)
		out_text(f, buf, (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1);
	return n;
}

static int g_fprintf(struct gfile *f, const char *fmt, ...)
{
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = g_vfprintf(f, fmt, ap);
	va_end(ap);
	return n;
}

static int g_fprintf_chk(struct gfile *f, int flag, const char *fmt, ...)
{
	va_list ap;
	int n;

	(void)flag;
	va_start(ap, fmt);
	n = g_vfprintf(f, fmt, ap);
	va_end(ap);
	return n;
}

static int g_vfprintf_chk(struct gfile *f, int flag, const char *fmt, va_list ap)
{
	(void)flag;
	return g_vfprintf(f, fmt, ap);
}

static int g_printf(const char *fmt, ...)
{
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = g_vfprintf(&file_stdout, fmt, ap);
	va_end(ap);
	return n;
}

static int g_printf_chk(int flag, const char *fmt, ...)
{
	va_list ap;
	int n;

	(void)flag;
	va_start(ap, fmt);
	n = g_vfprintf(&file_stdout, fmt, ap);
	va_end(ap);
	return n;
}

static int g_fputs(const char *s, struct gfile *f) { out_text(f, s, strlen(s)); return 0; }
static int g_puts(const char *s) { out_text(&file_stdout, s, strlen(s)); out_text(&file_stdout, "\n", 1); return 0; }
static int g_fputc(int c, struct gfile *f) { char ch = (char)c; out_text(f, &ch, 1); return c; }
static int g_putchar(int c) { return g_fputc(c, &file_stdout); }
static int g_fflush(struct gfile *f) { (void)f; return 0; }

static uint32_t g_fwrite(const void *p, uint32_t size, uint32_t n, struct gfile *f)
{
	out_text(f, p, (size_t)size * n);
	return n;
}

/* a stream's place among /proc/cpuinfo's, or -1 for any other stream */
static int cpuinfo_stream_of(const struct gfile *f)
{
	int i;

	for (i = 0; i < CPUINFO_OPENS; i++)
		if (f == &file_cpuinfo[i])
			return i;
	return -1;
}

static uint32_t cpuinfo_stream_read(int i, void *p, uint32_t n)
{
	uint8_t *d = p;
	uint32_t got = 0;
	int32_t r;

	if (n == 0)
		return 0;
	if (cpuinfo_stream[i].back >= 0) {
		d[got++] = (uint8_t)cpuinfo_stream[i].back;
		cpuinfo_stream[i].back = -1;
	}
	if (got < n) {
		r = cpuinfo_read(FD_CPUINFO + i, d + got, n - got);
		if (r > 0)
			got += (uint32_t)r;
	}
	if (got < n)
		cpuinfo_stream[i].eof = true;
	return got;
}

static struct gfile *g_fopen(const char *path, const char *mode)
{
	if (strcmp(path, "/proc/cpuinfo") == 0) {
		int fd = cpuinfo_open(mode[0] == 'r' &&
				      strchr(mode, '+') == NULL ? 0 : 2);

		if (fd < 0)
			return NULL;
		file_cpuinfo[fd - FD_CPUINFO].what = "/proc/cpuinfo";
		cpuinfo_stream[fd - FD_CPUINFO].back = -1;
		cpuinfo_stream[fd - FD_CPUINFO].eof = false;
		return &file_cpuinfo[fd - FD_CPUINFO];
	}
	if (strcmp(path, "/dev/urandom") == 0 && mode[0] == 'r')
		return &file_random;
	refused("fopen %s (%s)", path, mode);
	set_errno(G_ENOENT);
	return NULL;
}

static uint32_t g_fread(void *p, uint32_t size, uint32_t n, struct gfile *f)
{
	int i = cpuinfo_stream_of(f);

	if (f == &file_random && random_fill(p, (size_t)size * n))
		return n;
	if (i >= 0 && size != 0 && n <= UINT32_MAX / size)
		return cpuinfo_stream_read(i, p, size * n) / size;
	return 0;
}

static int g_fclose(struct gfile *f)
{
	int i = cpuinfo_stream_of(f);

	return i >= 0 ? g_close(FD_CPUINFO + i) : 0;
}

static int g_feof(struct gfile *f)
{
	int i = cpuinfo_stream_of(f);

	return i >= 0 && cpuinfo_stream[i].eof;
}

static int g_ferror(struct gfile *f) { (void)f; return 0; }

static int g_setvbuf(struct gfile *f, char *b, int m, uint32_t s) { (void)f; (void)b; (void)m; (void)s; return 0; }
static int g_fileno(struct gfile *f)
{
	int i = cpuinfo_stream_of(f);

	if (i >= 0)
		return FD_CPUINFO + i;
	return f == &file_random ? FD_RANDOM : f == &file_stderr ? 2 : 1;
}

/* the fortified forms, their sizes checked as glibc checks them */
static void *g_memcpy_chk(void *d, const void *s, uint32_t n, uint32_t dn)
{
	if (n > dn)
		die("__memcpy_chk: %u bytes into %u", (unsigned int)n, (unsigned int)dn);
	return memcpy(d, s, n);
}

static void *g_memmove_chk(void *d, const void *s, uint32_t n, uint32_t dn)
{
	if (n > dn)
		die("__memmove_chk: %u bytes into %u", (unsigned int)n, (unsigned int)dn);
	return memmove(d, s, n);
}

static void *g_memset_chk(void *d, int c, uint32_t n, uint32_t dn)
{
	if (n > dn)
		die("__memset_chk: %u bytes into %u", (unsigned int)n, (unsigned int)dn);
	return memset(d, c, n);
}

static char *g_strcpy_chk(char *d, const char *s, uint32_t dn)
{
	if (strlen(s) >= dn)
		die("__strcpy_chk: overflow");
	return strcpy(d, s);
}

static char *g_strcat_chk(char *d, const char *s, uint32_t dn)
{
	if (strlen(d) + strlen(s) >= dn)
		die("__strcat_chk: overflow");
	return strcat(d, s);
}

static char *g_strncpy_chk(char *d, const char *s, uint32_t n, uint32_t dn)
{
	if (n > dn)
		die("__strncpy_chk: overflow");
	return strncpy(d, s, n);
}

static int g_vsnprintf_chk(char *s, uint32_t n, int flag, uint32_t sn,
			   const char *fmt, va_list ap)
{
	(void)flag;
	if (n > sn)
		die("__vsnprintf_chk: %u bytes into %u", (unsigned int)n, (unsigned int)sn);
	return g_vsnprintf(s, n, fmt, ap);
}

static int g_snprintf_chk(char *s, uint32_t n, int flag, uint32_t sn,
			  const char *fmt, ...)
{
	va_list ap;
	int r;

	va_start(ap, fmt);
	r = g_vsnprintf_chk(s, n, flag, sn, fmt, ap);
	va_end(ap);
	return r;
}

static int g_vsprintf_chk(char *s, int flag, uint32_t sn, const char *fmt,
			  va_list ap)
{
	/* 0xffffffff for a buffer whose size the compiler could not see */
	int r = g_vsnprintf(s, sn, fmt, ap);

	(void)flag;
	if (r >= 0 && (uint32_t)r >= sn)
		die("__vsprintf_chk: %d bytes into %u", r, (unsigned int)sn);
	return r;
}

static int g_sprintf_chk(char *s, int flag, uint32_t sn, const char *fmt, ...)
{
	va_list ap;
	int r;

	va_start(ap, fmt);
	r = g_vsprintf_chk(s, flag, sn, fmt, ap);
	va_end(ap);
	return r;
}

static int32_t g_read_chk(int fd, void *buf, uint32_t n, uint32_t bn)
{
	if (n > bn)
		die("__read_chk: overflow");
	return g_read(fd, buf, n);
}

static void g_chk_fail(void)
{
	die("the module found a buffer overflow (__chk_fail)");
}

static void g_stack_chk_fail(void)
{
	die("the module's stack check failed (__stack_chk_fail)");
}

static void g_abort(void)
{
	die("the module called abort()");
}

static void g_assert_fail(const char *what, const char *file, uint32_t line,
			  const char *fn)
{
	die("the module's assertion %s failed at %s:%u (%s)", what, file,
	    (unsigned int)line, fn ? fn : "");
}

static void g_exit(int code)
{
	die("the module called exit(%d)", code);
}

static void g_cxa_pure_virtual(void)
{
	die("the module called a pure virtual function");
}

/* ---- atexit ---- */
#define ATEXIT_MAX 256
static struct { void (*fn)(void *); void *arg; } exits[ATEXIT_MAX];
static unsigned int n_exits;
static pthread_mutex_t exit_lock = PTHREAD_MUTEX_INITIALIZER;

static int g_cxa_atexit(void (*fn)(void *), void *arg, void *dso)
{
	(void)dso;
	pthread_mutex_lock(&exit_lock);
	if (n_exits < ATEXIT_MAX) {
		exits[n_exits].fn = fn;
		exits[n_exits].arg = arg;
		n_exits++;
	}
	pthread_mutex_unlock(&exit_lock);
	return 0;
}

static int g_aeabi_atexit(void *arg, void (*fn)(void *), void *dso)
{
	return g_cxa_atexit(fn, arg, dso);
}

static void call_plain(void *fn)
{
	((void (*)(void))fn)();
}

static int g_atexit(void (*fn)(void))
{
	pthread_mutex_lock(&exit_lock);
	if (n_exits < ATEXIT_MAX) {
		exits[n_exits].fn = call_plain;
		exits[n_exits].arg = (void *)fn;
		n_exits++;
	}
	pthread_mutex_unlock(&exit_lock);
	return 0;
}

static void g_cxa_finalize(void *dso)
{
	(void)dso;
}

static int g_cxa_thread_atexit_impl(void (*fn)(void *), void *arg, void *dso)
{
	(void)fn;
	(void)arg;
	(void)dso;
	return 0;
}

void glibc_shim_run_atexit(void)
{
	while (n_exits > 0) {
		n_exits--;
		exits[n_exits].fn(exits[n_exits].arg);
	}
}

/* C++ static locals' guards: a byte that says done */
static int g_cxa_guard_acquire(int32_t *g)
{
	if (__atomic_load_n((uint8_t *)g, __ATOMIC_ACQUIRE))
		return 0;
	pthread_once(&once_lock_once, once_lock_make);
	pthread_mutex_lock(&once_lock);
	if (*(uint8_t *)g) {
		pthread_mutex_unlock(&once_lock);
		return 0;
	}
	return 1;
}

static void g_cxa_guard_release(int32_t *g)
{
	__atomic_store_n((uint8_t *)g, 1, __ATOMIC_RELEASE);
	pthread_mutex_unlock(&once_lock);
}

static void g_cxa_guard_abort(int32_t *g)
{
	(void)g;
	pthread_mutex_unlock(&once_lock);
}

/* ---- the run-time ABI's memory functions ---- */
static void g_aeabi_memcpy(void *d, const void *s, uint32_t n) { memcpy(d, s, n); }
static void g_aeabi_memmove(void *d, const void *s, uint32_t n) { memmove(d, s, n); }
static void g_aeabi_memset(void *d, uint32_t n, int c) { memset(d, c, n); }
static void g_aeabi_memclr(void *d, uint32_t n) { memset(d, 0, n); }

/* ---- the system, as it is ---- */
#define HWCAP_ARM (2u | 4u | 16u | 64u | 128u | 4096u | 8192u | 32768u | (1u << 19))

static uint32_t g_getauxval(uint32_t type)
{
	switch (type) {
	case 16: return HWCAP_ARM;	/* AT_HWCAP */
	case 26: return 0;		/* AT_HWCAP2: no ARMv8 crypto */
	case 6: return 4096;		/* AT_PAGESZ */
	default:
		refused("getauxval %u", (unsigned int)type);
		return 0;
	}
}

static int32_t g_sysconf(int32_t name)
{
	switch (name) {
	case 30: return 4096;		/* _SC_PAGESIZE */
	case 83: case 84: return 3;	/* processors configured, online */
	case 2: return 100;		/* _SC_CLK_TCK */
	default:
		refused("sysconf %d", (int)name);
		set_errno(G_EINVAL);
		return -1;
	}
}

static int g_getpagesize(void) { return 4096; }
static int g_get_nprocs(void) { return 3; }

/* struct utsname: six fields of 65 bytes */
static int g_uname(char *u)
{
	static const char *f[6] = { "PlayStation Vita", "vita", "3.73",
				    "VitaSurf", "armv7l", "" };
	unsigned int i;

	memset(u, 0, 6 * 65);
	for (i = 0; i < 6; i++)
		snprintf(u + i * 65, 65, "%s", f[i]);
	cdm_log("cdm: the module asked what system this is");
	return 0;
}

static char *g_getenv(const char *name)
{
	cdm_log("cdm: the module asked for the environment variable %s, "
		"which is not set", name);
	return NULL;
}

static char *g_secure_getenv(const char *name) { return g_getenv(name); }
static int g_setenv(const char *n, const char *v, int o) { (void)n; (void)v; (void)o; return 0; }

static uint32_t g_getuid(void) { return 0; }

static int g_sched_getaffinity(int32_t pid, uint32_t size, uint8_t *mask)
{
	(void)pid;
	if (size == 0) {
		set_errno(G_EINVAL);
		return -1;
	}
	memset(mask, 0, size);
	mask[0] = 7;	/* the application's three cores */
	return 0;
}

static int g_prctl(int32_t op, ...)
{
	if (op == 15)	/* PR_SET_NAME */
		return 0;
	refused("prctl %d", (int)op);
	set_errno(G_EINVAL);
	return -1;
}

static int g_getrlimit(int32_t res, uint32_t *lim)
{
	refused("getrlimit %d", (int)res);
	lim[0] = lim[1] = 0xffffffffu;	/* RLIM_INFINITY */
	return 0;
}

static int g_getrlimit64(int32_t res, uint64_t *lim)
{
	refused("getrlimit64 %d", (int)res);
	lim[0] = lim[1] = UINT64_MAX;
	return 0;
}

static int g_isatty(int fd) { (void)fd; set_errno(G_ENOTTY); return 0; }

/* signals: there are none to have */
static int g_sigemptyset(void *s) { memset(s, 0, 128); return 0; }
static int g_sigfillset(void *s) { memset(s, 0xff, 128); return 0; }
static int g_sigaddset(void *s, int n) { (void)s; (void)n; return 0; }
static int g_sigdelset(void *s, int n) { (void)s; (void)n; return 0; }

static int g_sigaction(int n, const void *act, void *old)
{
	(void)act;
	if (old != NULL)
		memset(old, 0, 140);
	cdm_log("cdm: the module set a handler for signal %d, which never "
		"comes here", n);
	return 0;
}

static int g_sigprocmask(int how, const void *s, void *old)
{
	(void)how;
	(void)s;
	if (old != NULL)
		memset(old, 0, 128);
	return 0;
}

static int g_raise(int sig)
{
	die("the module raised signal %d", sig);
}

/* dl*: the module, and the functions here */
static char dl_main;

static void *g_dlopen(const char *name, int flags)
{
	(void)flags;
	if (name == NULL)
		return &dl_main;
	refused("dlopen %s", name);
	return NULL;
}

static void *g_dlsym(void *h, const char *name)
{
	void *p = glibc_shim_resolve(name, NULL);

	(void)h;
	cdm_log("cdm: the module looked up %s: %s", name, p ? "had" : "not had");
	return p;
}

static char *g_dlerror(void) { return NULL; }
static int g_dlclose(void *h) { (void)h; return 0; }

struct g_dl_info { const char *fname; void *fbase; const char *sname; void *saddr; };

static int g_dladdr(const void *addr, struct g_dl_info *info)
{
	uintptr_t ex;
	int n;

	if (!elf_find_exidx((uintptr_t)addr, &ex, &n))
		return 0;
	memset(info, 0, sizeof(*info));
	info->fname = "libwidevinecdm.so";
	return 1;
}

/* struct dl_phdr_info, 40 bytes on 32-bit ARM */
struct g_phdr_info {
	uint32_t addr;
	const char *name;
	const void *phdr;
	uint16_t phnum;
	uint16_t pad;
	uint64_t adds, subs;	/* at 16 and 24 */
	uint32_t tls_modid;
	void *tls_data;
};
typedef char g_phdr_info_is_40[sizeof(struct g_phdr_info) == 40 ||
			       sizeof(void *) != 4 ? 1 : -1];

struct phdr_walk { int (*cb)(struct g_phdr_info *, uint32_t, void *); void *data; };

static int phdr_one(uintptr_t base, const char *name, const void *phdr,
		    int phnum, void *ctx)
{
	struct phdr_walk *w = ctx;
	struct g_phdr_info info;

	memset(&info, 0, sizeof(info));
	info.addr = (uint32_t)base;
	info.name = name;
	info.phdr = phdr;
	info.phnum = (uint16_t)phnum;
	info.adds = 1;
	return w->cb(&info, sizeof(info), w->data);
}

static int g_dl_iterate_phdr(int (*cb)(struct g_phdr_info *, uint32_t, void *),
			     void *data)
{
	struct phdr_walk w = { cb, data };

	return elf_iterate_phdr(phdr_one, &w);
}

static uintptr_t g_gnu_unwind_find_exidx(uintptr_t pc, int *count)
{
	uintptr_t ex = 0;

	if (!elf_find_exidx(pc, &ex, count)) {
		*count = 0;
		return 0;
	}
	return ex;
}

/* __tls_get_addr: { module, offset } */
static void *g_tls_get_addr(const uint32_t *ti)
{
	void *p = elf_tls_get(ti[0], ti[1]);

	if (p == NULL)
		die("a thread-local variable of module %u is not had",
		    (unsigned int)ti[0]);
	return p;
}

/* ---- ctype tables, as glibc's macros read them ---- */
static uint16_t ctype_b[384];
static int32_t ctype_lower[384], ctype_upper[384];
static const uint16_t *ctype_b_ptr = ctype_b + 128;
static const int32_t *ctype_lower_ptr = ctype_lower + 128;
static const int32_t *ctype_upper_ptr = ctype_upper + 128;
static pthread_once_t ctype_once = PTHREAD_ONCE_INIT;

#define GBIT(b) ((b) < 8 ? (uint16_t)((1u << (b)) << 8) : (uint16_t)((1u << (b)) >> 8))

static void ctype_make(void)
{
	int c;

	for (c = -128; c < 256; c++) {
		uint16_t f = 0;
		int u = c & 255;

		if (c >= 0 && c < 128) {
			if (isupper(u)) f |= GBIT(0);
			if (islower(u)) f |= GBIT(1);
			if (isalpha(u)) f |= GBIT(2);
			if (isdigit(u)) f |= GBIT(3);
			if (isxdigit(u)) f |= GBIT(4);
			if (isspace(u)) f |= GBIT(5);
			if (isprint(u)) f |= GBIT(6);
			if (isgraph(u)) f |= GBIT(7);
			if (u == ' ' || u == '\t') f |= GBIT(8);
			if (iscntrl(u)) f |= GBIT(9);
			if (ispunct(u)) f |= GBIT(10);
			if (isalnum(u)) f |= GBIT(11);
		}
		ctype_b[c + 128] = f;
		ctype_lower[c + 128] = c >= 'A' && c <= 'Z' ? c + 32 : c;
		ctype_upper[c + 128] = c >= 'a' && c <= 'z' ? c - 32 : c;
	}
}

static const uint16_t **g_ctype_b_loc(void) { pthread_once(&ctype_once, ctype_make); return &ctype_b_ptr; }
static const int32_t **g_ctype_tolower_loc(void) { pthread_once(&ctype_once, ctype_make); return &ctype_lower_ptr; }
static const int32_t **g_ctype_toupper_loc(void) { pthread_once(&ctype_once, ctype_make); return &ctype_upper_ptr; }

/* ---- the C locale, the one this system has ----
 * glibc's locale_t points at a struct __locale_struct, and libstdc++'s
 * ctype<char> reads its ctype tables from it; a locale is made only for
 * "C" and "POSIX" (and "" and "C.UTF-8", what an empty environment and a
 * newer glibc's default come to, as ASCII here), any other name refused
 * as glibc refuses a locale it does not have. */
struct g_locale {
	const void *locales[13];
	const uint16_t *ctype_b;
	const int32_t *ctype_tolower, *ctype_toupper;
	const char *names[13];
};
#define G_LC_GLOBAL_LOCALE ((struct g_locale *)-1)
static const uint32_t locale_data_blank[64];
static struct g_locale c_locale;
static pthread_once_t c_locale_once = PTHREAD_ONCE_INIT;
static pthread_key_t uselocale_key;

static void c_locale_make(void)
{
	int i;

	/* the ctype tables are made first (the_c_locale) */
	for (i = 0; i < 13; i++) {
		c_locale.locales[i] = locale_data_blank;
		c_locale.names[i] = "C";
	}
	c_locale.ctype_b = ctype_b_ptr;
	c_locale.ctype_tolower = ctype_lower_ptr;
	c_locale.ctype_toupper = ctype_upper_ptr;
	pthread_key_create(&uselocale_key, NULL);
}

static struct g_locale *the_c_locale(void)
{
	pthread_once(&ctype_once, ctype_make);
	pthread_once(&c_locale_once, c_locale_make);
	return &c_locale;
}

static bool locale_name_is_c(const char *name)
{
	return name[0] == '\0' || strcmp(name, "C") == 0 ||
		strcmp(name, "POSIX") == 0 || strncmp(name, "C.", 2) == 0;
}

static struct g_locale *g_newlocale(int mask, const char *name,
				    struct g_locale *base)
{
	(void)mask;
	(void)base;
	if (name == NULL) {
		set_errno(G_EINVAL);
		return NULL;
	}
	if (!locale_name_is_c(name)) {
		refused("the locale %s (only C is here)", name);
		set_errno(G_ENOENT);
		return NULL;
	}
	return the_c_locale();
}

static void g_freelocale(struct g_locale *l)
{
	(void)l;
}

static struct g_locale *g_duplocale(struct g_locale *l)
{
	(void)l;
	return the_c_locale();
}

static struct g_locale *g_uselocale(struct g_locale *l)
{
	struct g_locale *was;

	the_c_locale();
	was = pthread_getspecific(uselocale_key);
	if (was == NULL)
		was = G_LC_GLOBAL_LOCALE;
	if (l != NULL)
		pthread_setspecific(uselocale_key,
				    l == G_LC_GLOBAL_LOCALE ? NULL : l);
	return was;
}

static char *g_setlocale(int category, const char *name)
{
	static char c_name[] = "C";

	(void)category;
	if (name == NULL || locale_name_is_c(name))
		return c_name;
	refused("the locale %s (only C is here)", name);
	return NULL;
}

/* glibc's struct lconv */
struct g_lconv {
	char *decimal_point, *thousands_sep, *grouping, *int_curr_symbol,
		*currency_symbol, *mon_decimal_point, *mon_thousands_sep,
		*mon_grouping, *positive_sign, *negative_sign;
	char frac[14];
};

static struct g_lconv *g_localeconv(void)
{
	static char dot[] = ".", none[] = "";
	static struct g_lconv lc = {
		dot, none, none, none, none, none, none, none, none, none,
		{ 127, 127, 127, 127, 127, 127, 127, 127,
		  127, 127, 127, 127, 127, 127 }
	};
	return &lc;
}

/* nl_langinfo's items: the category in the high half, glibc's numbers */
static const char *langinfo_c(uint32_t item)
{
	static const char *const day[] = { "Sunday", "Monday", "Tuesday",
		"Wednesday", "Thursday", "Friday", "Saturday" };
	static const char *const mon[] = { "January", "February", "March",
		"April", "May", "June", "July", "August", "September",
		"October", "November", "December" };
	static char abday[7][4], abmon[12][4];
	uint32_t cat = item >> 16, i = item & 0xffff;
	int k;

	if (abday[0][0] == 0) {
		for (k = 0; k < 7; k++)
			memcpy(abday[k], day[k], 3);
		for (k = 0; k < 12; k++)
			memcpy(abmon[k], mon[k], 3);
	}
	switch (cat) {
	case 0:	/* LC_CTYPE */
		return i == 14 ? "ANSI_X3.4-1968" : "";
	case 1:	/* LC_NUMERIC: RADIXCHAR, THOUSEP, GROUPING */
		return i == 0 ? "." : "";
	case 2:	/* LC_TIME */
		if (i < 7) return abday[i];
		if (i < 14) return day[i - 7];
		if (i < 26) return abmon[i - 14];
		if (i < 38) return mon[i - 26];
		switch (i) {
		case 38: return "AM";
		case 39: return "PM";
		case 40: return "%a %b %e %H:%M:%S %Y";
		case 41: return "%m/%d/%y";
		case 42: return "%H:%M:%S";
		case 43: return "%I:%M:%S %p";
		default: return "";
		}
	case 4:	/* LC_MONETARY: the strings, then the CHAR_MAX values */
		return i >= 7 && i <= 20 ? "\177" : "";
	case 5:	/* LC_MESSAGES */
		switch (i) {
		case 0: return "^[yY]";
		case 1: return "^[nN]";
		default: return "";
		}
	default:
		return "";
	}
}

static const char *g_nl_langinfo(uint32_t item) { return langinfo_c(item); }
static const char *g_nl_langinfo_l(uint32_t item, struct g_locale *l)
{
	(void)l;
	return langinfo_c(item);
}

static int g_strcoll_l(const char *a, const char *b, struct g_locale *l)
{
	(void)l;
	return strcmp(a, b);
}

static size_t g_strxfrm(char *d, const char *s, size_t n)
{
	size_t len = strlen(s);

	if (n > 0) {
		size_t k = len < n - 1 ? len : n - 1;

		memcpy(d, s, k);
		d[k] = '\0';
	}
	return len;
}

static size_t g_strxfrm_l(char *d, const char *s, size_t n, struct g_locale *l)
{
	(void)l;
	return g_strxfrm(d, s, n);
}

static double g_strtod_l(const char *s, char **e, struct g_locale *l) { (void)l; return strtod(s, e); }
static float g_strtof_l(const char *s, char **e, struct g_locale *l) { (void)l; return strtof(s, e); }
/* long double is a double on 32-bit ARM */
static double g_strtold(const char *s, char **e) { return strtod(s, e); }

static size_t g_strftime_l(char *d, size_t n, const char *f,
			   const struct tm *t, struct g_locale *l)
{
	(void)l;
	return strftime(d, n, f, t);
}

/* ---- wide characters: glibc's wchar_t is 32 bits, the C locale ASCII ---- */
typedef uint32_t g_wchar;
#define G_WEOF 0xffffffffu

static size_t g_wcslen(const g_wchar *s) { size_t n = 0; while (s[n]) n++; return n; }

static int g_wcscmp(const g_wchar *a, const g_wchar *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a < *b ? -1 : *a > *b;
}

static int g_wcscoll_l(const g_wchar *a, const g_wchar *b, struct g_locale *l) { (void)l; return g_wcscmp(a, b); }

static size_t g_wcsxfrm_l(g_wchar *d, const g_wchar *s, size_t n, struct g_locale *l)
{
	size_t len = g_wcslen(s);

	(void)l;
	if (n > 0) {
		size_t k = len < n - 1 ? len : n - 1;

		memcpy(d, s, k * sizeof(g_wchar));
		d[k] = 0;
	}
	return len;
}

static g_wchar *g_wmemchr(const g_wchar *s, g_wchar c, size_t n)
{
	for (; n; n--, s++)
		if (*s == c)
			return (g_wchar *)s;
	return NULL;
}

static int g_wmemcmp(const g_wchar *a, const g_wchar *b, size_t n)
{
	for (; n; n--, a++, b++)
		if (*a != *b)
			return *a < *b ? -1 : 1;
	return 0;
}

static g_wchar *g_wmemcpy(g_wchar *d, const g_wchar *s, size_t n) { memcpy(d, s, n * sizeof(g_wchar)); return d; }
static g_wchar *g_wmemmove(g_wchar *d, const g_wchar *s, size_t n) { memmove(d, s, n * sizeof(g_wchar)); return d; }

static g_wchar *g_wmemset(g_wchar *d, g_wchar c, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		d[i] = c;
	return d;
}

static g_wchar *g_wmemcpy_chk(g_wchar *d, const g_wchar *s, size_t n, size_t dn)
{
	if (n > dn)
		g_chk_fail();
	return g_wmemcpy(d, s, n);
}

static g_wchar *g_wmemset_chk(g_wchar *d, g_wchar c, size_t n, size_t dn)
{
	if (n > dn)
		g_chk_fail();
	return g_wmemset(d, c, n);
}

static uint32_t g_btowc(int c) { return c >= 0 && c < 128 ? (uint32_t)c : G_WEOF; }
static int g_wctob(uint32_t c) { return c < 128 ? (int)c : -1; }
static size_t g_mb_cur_max(void) { return 1; }

static uint32_t g_towupper_l(uint32_t c, struct g_locale *l) { (void)l; return c >= 'a' && c <= 'z' ? c - 32 : c; }
static uint32_t g_towlower_l(uint32_t c, struct g_locale *l) { (void)l; return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* wctype: a class's name to a number iswctype takes back (glibc's is a
   table's address, which libstdc++ only keeps and hands back) */
static const char *const wclass[] = { "alnum", "alpha", "blank", "cntrl",
	"digit", "graph", "lower", "print", "punct", "space", "upper", "xdigit" };

static unsigned long g_wctype_l(const char *name, struct g_locale *l)
{
	unsigned long i;

	(void)l;
	for (i = 0; i < sizeof(wclass) / sizeof(wclass[0]); i++)
		if (strcmp(name, wclass[i]) == 0)
			return i + 1;
	return 0;
}

static int g_iswctype_l(uint32_t c, unsigned long t, struct g_locale *l)
{
	int u = (int)c;

	(void)l;
	if (c >= 128)
		return 0;
	switch (t) {
	case 1: return isalnum(u) != 0;
	case 2: return isalpha(u) != 0;
	case 3: return u == ' ' || u == '\t';
	case 4: return iscntrl(u) != 0;
	case 5: return isdigit(u) != 0;
	case 6: return isgraph(u) != 0;
	case 7: return islower(u) != 0;
	case 8: return isprint(u) != 0;
	case 9: return ispunct(u) != 0;
	case 10: return isspace(u) != 0;
	case 11: return isupper(u) != 0;
	case 12: return isxdigit(u) != 0;
	default: return 0;
	}
}

/* multibyte conversion in the C locale: a byte is a character, past 127
   none (EILSEQ), as glibc's ASCII C locale has it */
static size_t g_mbrtowc(g_wchar *pwc, const char *s, size_t n, void *ps)
{
	unsigned char c;

	(void)ps;
	if (s == NULL)
		return 0;
	if (n == 0)
		return (size_t)-2;
	c = (unsigned char)*s;
	if (c >= 128) {
		set_errno(G_EILSEQ);
		return (size_t)-1;
	}
	if (pwc != NULL)
		*pwc = c;
	return c != 0;
}

static size_t g_mbrlen(const char *s, size_t n, void *ps) { return g_mbrtowc(NULL, s, n, ps); }

static size_t g_wcrtomb(char *s, g_wchar wc, void *ps)
{
	(void)ps;
	if (s == NULL)
		return 1;
	if (wc >= 128) {
		set_errno(G_EILSEQ);
		return (size_t)-1;
	}
	*s = (char)wc;
	return 1;
}

static size_t g_mbsnrtowcs(g_wchar *d, const char **src, size_t nms,
			   size_t len, void *ps)
{
	const unsigned char *s = (const unsigned char *)*src;
	size_t k = 0;

	(void)ps;
	while (nms > 0 && (d == NULL || k < len)) {
		if (*s >= 128) {
			if (d != NULL)
				*src = (const char *)s;
			set_errno(G_EILSEQ);
			return (size_t)-1;
		}
		if (d != NULL)
			d[k] = *s;
		if (*s == 0) {
			if (d != NULL)
				*src = NULL;
			return k;
		}
		k++;
		s++;
		nms--;
	}
	if (d != NULL)
		*src = (const char *)s;
	return k;
}

static size_t g_mbsrtowcs(g_wchar *d, const char **src, size_t len, void *ps)
{
	return g_mbsnrtowcs(d, src, (size_t)-1, len, ps);
}

static size_t g_mbsnrtowcs_chk(g_wchar *d, const char **src, size_t nms,
			       size_t len, void *ps, size_t dn)
{
	if (d != NULL && len > dn)
		g_chk_fail();
	return g_mbsnrtowcs(d, src, nms, len, ps);
}

static size_t g_mbsrtowcs_chk(g_wchar *d, const char **src, size_t len,
			      void *ps, size_t dn)
{
	if (d != NULL && len > dn)
		g_chk_fail();
	return g_mbsrtowcs(d, src, len, ps);
}

static size_t g_wcsnrtombs(char *d, const g_wchar **src, size_t nwc,
			   size_t len, void *ps)
{
	const g_wchar *s = *src;
	size_t k = 0;

	(void)ps;
	while (nwc > 0 && (d == NULL || k < len)) {
		if (*s >= 128) {
			if (d != NULL)
				*src = s;
			set_errno(G_EILSEQ);
			return (size_t)-1;
		}
		if (d != NULL)
			d[k] = (char)*s;
		if (*s == 0) {
			if (d != NULL)
				*src = NULL;
			return k;
		}
		k++;
		s++;
		nwc--;
	}
	if (d != NULL)
		*src = s;
	return k;
}

static size_t g_wcsrtombs(char *d, const g_wchar **src, size_t len, void *ps)
{
	return g_wcsnrtombs(d, src, (size_t)-1, len, ps);
}

/* wcsftime: strftime's text widened, which is ASCII in this locale */
static size_t g_wcsftime_l(g_wchar *d, size_t n, const g_wchar *f,
			   const struct tm *t, struct g_locale *l)
{
	char fmt[256], out[512];
	size_t i, k;

	(void)l;
	for (i = 0; f[i] && i < sizeof(fmt) - 1; i++)
		fmt[i] = f[i] < 128 ? (char)f[i] : '?';
	fmt[i] = '\0';
	k = strftime(out, sizeof(out), fmt, t);
	if (k == 0 || k >= n)
		return 0;
	for (i = 0; i < k; i++)
		d[i] = (unsigned char)out[i];
	d[k] = 0;
	return k;
}

/* ---- messages and character sets: no catalogues, no conversions ---- */
static const char *g_gettext(const char *m) { return m; }
static const char *g_dgettext(const char *d, const char *m) { (void)d; return m; }
static const char *g_dcgettext(const char *d, const char *m, int c) { (void)d; (void)c; return m; }
static const char *g_bindtextdomain(const char *d, const char *dir) { (void)d; return dir ? dir : "/usr/share/locale"; }
static const char *g_bind_textdomain_codeset(const char *d, const char *cs) { (void)d; return cs; }

static void *g_iconv_open(const char *to, const char *from)
{
	refused("a character set conversion from %s to %s", from, to);
	set_errno(G_EINVAL);
	return (void *)-1;
}

static size_t g_iconv(void *cd, char **in, size_t *inl, char **out, size_t *outl)
{
	(void)cd; (void)in; (void)inl; (void)out; (void)outl;
	set_errno(G_EBADF);
	return (size_t)-1;
}

static int g_iconv_close(void *cd) { (void)cd; return 0; }

static uint32_t g_arc4random(void)
{
	uint32_t v = 0;

	if (!random_fill(&v, sizeof(v)))
		die("no random numbers for arc4random");
	return v;
}

static void g_arc4random_buf(void *p, size_t n)
{
	if (!random_fill(p, n))
		die("no random numbers for arc4random_buf");
}

/* ---- libgcc's run-time helpers, which return in registers of their own,
   so only libgcc's own will do; this binary links them ---- */
extern void __aeabi_uidiv(void), __aeabi_uidivmod(void), __aeabi_idiv(void),
	__aeabi_idivmod(void), __aeabi_uldivmod(void), __aeabi_ldivmod(void),
	__udivsi3(void), __divsi3(void);

/* ---- semaphores: 16 bytes, this system's counter in the first word ---- */
struct gsem { pthread_mutex_t m; pthread_cond_t c; uint32_t v; };

static struct gsem *gsem_of(void *g)
{
	struct gsem *p;

	memcpy(&p, g, sizeof(p));
	if (p == NULL)
		die("a semaphore used before sem_init");
	return p;
}

static int g_sem_init(void *g, int pshared, uint32_t value)
{
	struct gsem *p = malloc(sizeof(*p));

	(void)pshared;
	if (p == NULL) {
		set_errno(G_ENOMEM);
		return -1;
	}
	pthread_mutex_init(&p->m, NULL);
	pthread_cond_init(&p->c, NULL);
	p->v = value;
	memset(g, 0, 16);
	memcpy(g, &p, sizeof(p));
	return 0;
}

static int g_sem_destroy(void *g)
{
	struct gsem *p;

	memcpy(&p, g, sizeof(p));
	if (p != NULL) {
		pthread_cond_destroy(&p->c);
		pthread_mutex_destroy(&p->m);
		free(p);
	}
	memset(g, 0, 16);
	return 0;
}

static int g_sem_wait(void *g)
{
	struct gsem *p = gsem_of(g);

	pthread_mutex_lock(&p->m);
	while (p->v == 0)
		pthread_cond_wait(&p->c, &p->m);
	p->v--;
	pthread_mutex_unlock(&p->m);
	return 0;
}

static int g_sem_trywait(void *g)
{
	struct gsem *p = gsem_of(g);
	int r = 0;

	pthread_mutex_lock(&p->m);
	if (p->v == 0)
		r = -1;
	else
		p->v--;
	pthread_mutex_unlock(&p->m);
	if (r != 0)
		set_errno(G_EAGAIN);
	return r;
}

static int g_sem_post(void *g)
{
	struct gsem *p = gsem_of(g);

	pthread_mutex_lock(&p->m);
	p->v++;
	pthread_cond_signal(&p->c);
	pthread_mutex_unlock(&p->m);
	return 0;
}

/* ---- the rest of what a module asks of glibc ---- */
static int g_fcntl(int fd, int cmd, ...)
{
	/* F_GETFD, F_SETFD, F_GETFL, F_SETFL: nothing to say or change */
	if (cmd >= 1 && cmd <= 4)
		return 0;
	refused("fcntl %d on descriptor %d", cmd, fd);
	set_errno(G_EINVAL);
	return -1;
}

static int32_t g_pread64(int fd, void *buf, uint32_t n, int64_t off)
{
	if (fd == FD_RANDOM)
		return g_getrandom(buf, n, 0);
	if (vproc_is_virtual_fd(fd)) {
		if (off < 0 || off > INT32_MAX) {
			set_errno(G_EINVAL);
			return -1;
		}
		return (int32_t)vproc_pread(fd, buf, n, (off_t)off);
	}
	return cpuinfo_pread(fd, buf, n, off);
}

static int g_getc(struct gfile *f)
{
	int i = cpuinfo_stream_of(f);
	uint8_t c;

	return i >= 0 && cpuinfo_stream_read(i, &c, 1) == 1 ? c : -1;
}

/* one character back, as C promises */
static int g_ungetc(int c, struct gfile *f)
{
	int i = cpuinfo_stream_of(f);

	if (i < 0 || c == -1 || cpuinfo_stream[i].back >= 0)
		return -1;
	cpuinfo_stream[i].back = (uint8_t)c;
	cpuinfo_stream[i].eof = false;
	return (uint8_t)c;
}

static char *g_fgets(char *buf, int n, struct gfile *f)
{
	int at = 0, c;

	if (n <= 0)
		return NULL;
	while (at < n - 1 && (c = g_getc(f)) != -1) {
		buf[at++] = (char)c;
		if (c == '\n')
			break;
	}
	if (at == 0 && n > 1)
		return NULL;
	buf[at] = '\0';
	return buf;
}

static char *g_fgets_chk(char *buf, uint32_t size, int n, struct gfile *f)
{
	if (n > 0 && (uint32_t)n > size)
		die("__fgets_chk: %d bytes into %u", n, (unsigned int)size);
	return g_fgets(buf, n, f);
}

static void g_perror(const char *s)
{
	int e = *g___errno_location();

	cdm_log("cdm: the module's perror: %s%serror %d", s ? s : "",
		s && *s ? ": " : "", e);
}

static int g_vasprintf_chk(char **out, int flag, const char *fmt, va_list ap)
{
	va_list again;
	int n;

	(void)flag;
	va_copy(again, ap);
	n = g_vsnprintf(NULL, 0, fmt, ap);
	if (n < 0 || (*out = malloc((size_t)n + 1)) == NULL) {
		va_end(again);
		*out = NULL;
		return -1;
	}
	g_vsnprintf(*out, (size_t)n + 1, fmt, again);
	va_end(again);
	return n;
}

static void *g_catopen(const char *name, int flag)
{
	(void)name;
	(void)flag;
	set_errno(G_ENOENT);
	return (void *)-1;
}

static const char *g_catgets(void *cat, int set, int num, const char *def)
{
	(void)cat; (void)set; (void)num;
	return def;
}

static int g_catclose(void *cat) { (void)cat; return 0; }

static int g_mbtowc(g_wchar *pwc, const char *s, size_t n)
{
	size_t r;

	if (s == NULL)
		return 0;
	r = g_mbrtowc(pwc, s, n, NULL);
	return r == (size_t)-1 || r == (size_t)-2 ? -1 : (int)r;
}

static long long g_strtoll_l(const char *s, char **e, int b, struct g_locale *l) { (void)l; return strtoll(s, e, b); }
static unsigned long long g_strtoull_l(const char *s, char **e, int b, struct g_locale *l) { (void)l; return strtoull(s, e, b); }
static int g_backtrace(void **buf, int n) { (void)buf; (void)n; return 0; }

/* no fork here, so nothing a fork would run */
static int g_register_atfork(void (*pre)(void), void (*parent)(void),
			     void (*child)(void), void *dso)
{
	(void)pre; (void)parent; (void)child; (void)dso;
	return 0;
}

static void g_longjmp_chk(jmp_buf env, int val)
{
	longjmp(env, val);
}

static int g_ioctl(int fd, unsigned long req, ...)
{
	refused("ioctl 0x%lx on descriptor %d", req, fd);
	set_errno(G_ENOTTY);
	return -1;
}

static int g_isoc99_sscanf(const char *s, const char *fmt, ...)
{
	va_list ap;
	int r;

	va_start(ap, fmt);
	r = vsscanf(s, fmt, ap);
	va_end(ap);
	return r;
}

static char *g_strerror(int e)
{
	static char buf[32];

	snprintf(buf, sizeof(buf), "error %d", e);
	return buf;
}

/* glibc's strerror_r gives the text; __xpg_strerror_r is POSIX's */
static char *g_strerror_r(int e, char *buf, uint32_t n)
{
	snprintf(buf, n, "error %d", e);
	return buf;
}

static int g_xpg_strerror_r(int e, char *buf, uint32_t n)
{
	g_strerror_r(e, buf, n);
	return 0;
}

/* data the module may import */
static uint32_t g_stack_chk_guard;
static char g_single_threaded;
static char *g_environ_list[1];
static char **g_environ = g_environ_list;
static char g_progname_text[] = "vitasurf";
static char *g_progname = g_progname_text;
static pthread_once_t guard_once = PTHREAD_ONCE_INIT;

static void guard_make(void)
{
	if (!random_fill(&g_stack_chk_guard, sizeof(g_stack_chk_guard)))
		g_stack_chk_guard = 0x5a17c0deu;
	g_stack_chk_guard &= ~0xffu;	/* a zero byte, as glibc's has */
}

/* ---- the table ---- */
struct entry { const char *name; void *addr; };

#define F(n, f) { n, (void *)(uintptr_t)(f) }
#define SAME(f) { #f, (void *)(uintptr_t)(f) }

static const struct entry table[] = {
	/* memory */
	SAME(malloc), SAME(calloc), SAME(realloc), SAME(free),
	F("posix_memalign", g_posix_memalign), F("memalign", g_memalign),
	F("aligned_alloc", g_memalign), F("valloc", g_valloc),
	SAME(malloc_usable_size),
	F("_Znwj", g_new), F("_Znaj", g_new),
	F("_ZnwjRKSt9nothrow_t", g_new_nothrow), F("_ZnajRKSt9nothrow_t", g_new_nothrow),
	F("_ZnwjSt11align_val_t", g_new_aligned), F("_ZnajSt11align_val_t", g_new_aligned),
	F("_ZdlPv", g_delete), F("_ZdaPv", g_delete),
	F("_ZdlPvj", g_delete_sized), F("_ZdaPvj", g_delete_sized),
	F("_ZdlPvRKSt9nothrow_t", g_delete), F("_ZdaPvRKSt9nothrow_t", g_delete),
	F("_ZdlPvSt11align_val_t", g_delete), F("_ZdaPvSt11align_val_t", g_delete),
	F("_ZdlPvjSt11align_val_t", g_delete), F("_ZdaPvjSt11align_val_t", g_delete),
	F("mmap", g_mmap), F("mmap64", g_mmap), F("munmap", g_munmap),
	F("mprotect", g_mprotect), F("madvise", g_madvise),
	/* strings */
	SAME(memcpy), SAME(memmove), SAME(memset), SAME(memcmp), SAME(memchr),
	SAME(strlen), SAME(strnlen), SAME(strcmp), SAME(strncmp), SAME(strcpy),
	SAME(strncpy), SAME(strcat), SAME(strncat), SAME(strchr), SAME(strrchr),
	SAME(strstr), SAME(strdup), SAME(strndup), SAME(strcasecmp),
	SAME(strncasecmp), SAME(strspn), SAME(strcspn), SAME(strpbrk),
	SAME(strtok_r), SAME(strtol), SAME(strtoul), SAME(strtoll), SAME(strtoull),
	SAME(strtod), SAME(strtof), SAME(atoi), SAME(atol), SAME(bsearch), SAME(qsort),
	F("__isoc23_strtol", strtol), F("__isoc23_strtoul", strtoul),
	F("__isoc23_strtoll", strtoll), F("__isoc23_strtoull", strtoull),
	SAME(toupper), SAME(tolower), SAME(isalpha), SAME(isdigit), SAME(isspace),
	SAME(isalnum), SAME(isxdigit), SAME(isupper), SAME(islower), SAME(isprint),
	F("strerror", g_strerror), F("strerror_r", g_strerror_r),
	F("__xpg_strerror_r", g_xpg_strerror_r),
	F("__ctype_b_loc", g_ctype_b_loc), F("__ctype_tolower_loc", g_ctype_tolower_loc),
	F("__ctype_toupper_loc", g_ctype_toupper_loc),
	/* the C locale */
	F("newlocale", g_newlocale), F("__newlocale", g_newlocale),
	F("freelocale", g_freelocale), F("__freelocale", g_freelocale),
	F("duplocale", g_duplocale), F("__duplocale", g_duplocale),
	F("uselocale", g_uselocale), F("__uselocale", g_uselocale),
	F("setlocale", g_setlocale), F("localeconv", g_localeconv),
	F("nl_langinfo", g_nl_langinfo), F("nl_langinfo_l", g_nl_langinfo_l),
	F("__nl_langinfo_l", g_nl_langinfo_l),
	SAME(strcoll), F("strcoll_l", g_strcoll_l), F("__strcoll_l", g_strcoll_l),
	F("strxfrm", g_strxfrm), F("strxfrm_l", g_strxfrm_l),
	F("__strxfrm_l", g_strxfrm_l),
	F("strtod_l", g_strtod_l), F("__strtod_l", g_strtod_l),
	F("strtof_l", g_strtof_l), F("__strtof_l", g_strtof_l),
	F("strtold", g_strtold), F("strtold_l", g_strtod_l),
	F("__strtold_l", g_strtod_l),
	SAME(strftime), F("strftime_l", g_strftime_l),
	F("__strftime_l", g_strftime_l),
	F("wcsftime_l", g_wcsftime_l), F("__wcsftime_l", g_wcsftime_l),
	/* wide characters */
	F("wcslen", g_wcslen), F("wcscmp", g_wcscmp),
	F("wcscoll_l", g_wcscoll_l), F("__wcscoll_l", g_wcscoll_l),
	F("wcsxfrm_l", g_wcsxfrm_l), F("__wcsxfrm_l", g_wcsxfrm_l),
	F("wmemchr", g_wmemchr), F("wmemcmp", g_wmemcmp),
	F("wmemcpy", g_wmemcpy), F("wmemmove", g_wmemmove),
	F("wmemset", g_wmemset), F("__wmemcpy_chk", g_wmemcpy_chk),
	F("__wmemset_chk", g_wmemset_chk),
	F("btowc", g_btowc), F("wctob", g_wctob),
	F("__ctype_get_mb_cur_max", g_mb_cur_max),
	F("towupper_l", g_towupper_l), F("__towupper_l", g_towupper_l),
	F("towlower_l", g_towlower_l), F("__towlower_l", g_towlower_l),
	F("wctype_l", g_wctype_l), F("__wctype_l", g_wctype_l),
	F("iswctype_l", g_iswctype_l), F("__iswctype_l", g_iswctype_l),
	F("mbrtowc", g_mbrtowc), F("mbrlen", g_mbrlen), F("wcrtomb", g_wcrtomb),
	F("mbsrtowcs", g_mbsrtowcs), F("mbsnrtowcs", g_mbsnrtowcs),
	F("__mbsrtowcs_chk", g_mbsrtowcs_chk),
	F("__mbsnrtowcs_chk", g_mbsnrtowcs_chk),
	F("wcsrtombs", g_wcsrtombs), F("wcsnrtombs", g_wcsnrtombs),
	/* messages, character sets, random numbers, devices */
	F("gettext", g_gettext), F("dgettext", g_dgettext),
	F("dcgettext", g_dcgettext), F("bindtextdomain", g_bindtextdomain),
	F("bind_textdomain_codeset", g_bind_textdomain_codeset),
	F("iconv_open", g_iconv_open), F("iconv", g_iconv),
	F("iconv_close", g_iconv_close),
	F("arc4random", g_arc4random), F("arc4random_buf", g_arc4random_buf),
	F("ioctl", g_ioctl), F("__ioctl_time64", g_ioctl),
	/* libgcc's helpers, glibc's allocator names, and the rest */
	F("__aeabi_uidiv", __aeabi_uidiv), F("__aeabi_uidivmod", __aeabi_uidivmod),
	F("__aeabi_idiv", __aeabi_idiv), F("__aeabi_idivmod", __aeabi_idivmod),
	F("__aeabi_uldivmod", __aeabi_uldivmod),
	F("__aeabi_ldivmod", __aeabi_ldivmod),
	F("__udivsi3", __udivsi3), F("__divsi3", __divsi3),
	F("__libc_malloc", malloc), F("__libc_calloc", calloc),
	F("__libc_realloc", realloc), F("__libc_free", free),
	F("__libc_memalign", g_memalign),
	F("bcmp", memcmp), SAME(rand),
	F("sem_init", g_sem_init), F("sem_destroy", g_sem_destroy),
	F("sem_wait", g_sem_wait), F("sem_trywait", g_sem_trywait),
	F("sem_post", g_sem_post),
	F("fcntl", g_fcntl), F("fcntl64", g_fcntl), F("__fcntl", g_fcntl),
	F("pread", g_pread64), F("pread64", g_pread64), F("__close", g_close),
	F("getc", g_getc), F("_IO_getc", g_getc), F("ungetc", g_ungetc),
	F("fgetc", g_getc), F("fgets", g_fgets), F("feof", g_feof),
	F("ferror", g_ferror),
	F("__fgets_chk", g_fgets_chk), F("perror", g_perror),
	F("__vasprintf_chk", g_vasprintf_chk),
	F("catopen", g_catopen), F("catgets", g_catgets),
	F("catclose", g_catclose), F("mbtowc", g_mbtowc),
	F("strtoll_l", g_strtoll_l), F("__strtoll_l", g_strtoll_l),
	F("strtoull_l", g_strtoull_l), F("__strtoull_l", g_strtoull_l),
	F("backtrace", g_backtrace),
	F("__register_atfork", g_register_atfork),
	/* setjmp must be the routine itself, which keeps its caller's frame */
	F("_setjmp", (setjmp)), F("setjmp", (setjmp)),
	F("__longjmp_chk", g_longjmp_chk), F("longjmp", g_longjmp_chk),
	F("snprintf", g_snprintf), F("vsnprintf", g_vsnprintf),
	F("sprintf", g_sprintf), F("vsprintf", g_vsprintf),
	SAME(sscanf), SAME(vsscanf),
	F("__isoc99_sscanf", g_isoc99_sscanf), F("__isoc99_vsscanf", vsscanf),
	F("__isoc23_sscanf", g_isoc99_sscanf),
	F("__memcpy_chk", g_memcpy_chk), F("__memmove_chk", g_memmove_chk),
	F("__memset_chk", g_memset_chk), F("__strcpy_chk", g_strcpy_chk),
	F("__strcat_chk", g_strcat_chk), F("__strncpy_chk", g_strncpy_chk),
	F("__snprintf_chk", g_snprintf_chk), F("__vsnprintf_chk", g_vsnprintf_chk),
	F("__sprintf_chk", g_sprintf_chk), F("__vsprintf_chk", g_vsprintf_chk),
	F("__read_chk", g_read_chk), F("__chk_fail", g_chk_fail),
	F("__fortify_fail", g_chk_fail),
	F("__aeabi_memcpy", g_aeabi_memcpy), F("__aeabi_memcpy4", g_aeabi_memcpy),
	F("__aeabi_memcpy8", g_aeabi_memcpy), F("__aeabi_memmove", g_aeabi_memmove),
	F("__aeabi_memmove4", g_aeabi_memmove), F("__aeabi_memmove8", g_aeabi_memmove),
	F("__aeabi_memset", g_aeabi_memset), F("__aeabi_memset4", g_aeabi_memset),
	F("__aeabi_memset8", g_aeabi_memset), F("__aeabi_memclr", g_aeabi_memclr),
	F("__aeabi_memclr4", g_aeabi_memclr), F("__aeabi_memclr8", g_aeabi_memclr),
	/* maths, the same hard-float ABI */
	SAME(sqrt), SAME(pow), SAME(exp), SAME(log), SAME(log10), SAME(log2),
	SAME(floor), SAME(ceil), SAME(fabs), SAME(fmod), SAME(round), SAME(trunc),
	SAME(sin), SAME(cos), SAME(tan), SAME(atan), SAME(atan2), SAME(lround),
	SAME(floorf), SAME(ceilf), SAME(sqrtf), SAME(powf), SAME(roundf),
	SAME(ldexp), SAME(frexp), SAME(modf),
	/* stdio */
	F("stdin", &g_stdin), F("stdout", &g_stdout), F("stderr", &g_stderr),
	F("fprintf", g_fprintf), F("vfprintf", g_vfprintf), F("printf", g_printf),
	F("__fprintf_chk", g_fprintf_chk), F("__vfprintf_chk", g_vfprintf_chk),
	F("__printf_chk", g_printf_chk),
	F("fputs", g_fputs), F("puts", g_puts), F("fputc", g_fputc),
	F("putc", g_fputc), F("putchar", g_putchar), F("fflush", g_fflush),
	F("fwrite", g_fwrite), F("fopen", g_fopen), F("fopen64", g_fopen),
	F("fread", g_fread), F("fclose", g_fclose), F("setvbuf", g_setvbuf),
	F("fileno", g_fileno),
	/* files */
	F("open", g_open), F("open64", g_open), F("openat", g_openat),
	F("__open_2", g_open), F("__open64_2", g_open),
	F("read", g_read), F("write", g_write), F("close", g_close),
	F("lseek", g_lseek), F("lseek64", g_lseek64),
	F("access", g_access), F("stat", g_stat), F("stat64", g_stat64),
	F("fstat", g_fstat), F("fstat64", g_fstat64), F("__xstat", g_xstat),
	F("__xstat64", g_xstat64), F("__fxstat", g_fxstat), F("__fxstat64", g_fxstat64),
	F("isatty", g_isatty),
	/* time */
	F("clock_gettime", g_clock_gettime), F("__clock_gettime64", g_clock_gettime64),
	F("clock_getres", g_clock_getres), F("gettimeofday", g_gettimeofday),
	F("time", g_time), F("__time64", g_time64), F("clock", g_clock),
	F("gmtime_r", g_gmtime_r), F("gmtime", g_gmtime), F("localtime_r", g_gmtime_r),
	F("__gmtime64_r", g_gmtime64_r), F("__localtime64_r", g_gmtime64_r),
	F("timegm", g_timegm), F("mktime", g_timegm),
	F("nanosleep", g_nanosleep), F("usleep", g_usleep), F("sleep", g_sleep),
	F("sched_yield", g_sched_yield),
	/* randomness */
	F("getrandom", g_getrandom), F("getentropy", g_getentropy),
	/* threads */
	F("pthread_create", g_pthread_create), F("pthread_join", g_pthread_join),
	F("pthread_detach", g_pthread_detach), F("pthread_self", g_pthread_self),
	F("pthread_equal", g_pthread_equal), F("pthread_exit", g_pthread_exit),
	F("pthread_setname_np", g_pthread_setname_np),
	F("pthread_attr_init", g_pthread_attr_init),
	F("pthread_attr_destroy", g_pthread_attr_destroy),
	F("pthread_attr_setstacksize", g_pthread_attr_setstacksize),
	F("pthread_attr_getstacksize", g_pthread_attr_getstacksize),
	F("pthread_attr_setdetachstate", g_pthread_attr_setdetachstate),
	F("pthread_attr_setschedpolicy", g_pthread_attr_ignore),
	F("pthread_attr_setinheritsched", g_pthread_attr_ignore),
	F("pthread_attr_setguardsize", g_pthread_attr_ignore),
	F("pthread_mutexattr_init", g_pthread_mutexattr_init),
	F("pthread_mutexattr_destroy", g_pthread_mutexattr_destroy),
	F("pthread_mutexattr_settype", g_pthread_mutexattr_settype),
	F("pthread_mutex_init", g_pthread_mutex_init),
	F("pthread_mutex_destroy", g_pthread_mutex_destroy),
	F("pthread_mutex_lock", g_pthread_mutex_lock),
	F("pthread_mutex_unlock", g_pthread_mutex_unlock),
	F("pthread_mutex_trylock", g_pthread_mutex_trylock),
	F("pthread_condattr_init", g_pthread_condattr_init),
	F("pthread_condattr_destroy", g_pthread_condattr_destroy),
	F("pthread_condattr_setclock", g_pthread_condattr_setclock),
	F("pthread_cond_init", g_pthread_cond_init),
	F("pthread_cond_destroy", g_pthread_cond_destroy),
	F("pthread_cond_wait", g_pthread_cond_wait),
	F("pthread_cond_timedwait", g_pthread_cond_timedwait),
	F("__pthread_cond_timedwait64", g_pthread_cond_timedwait64),
	F("pthread_cond_signal", g_pthread_cond_signal),
	F("pthread_cond_broadcast", g_pthread_cond_broadcast),
	F("pthread_rwlock_init", g_pthread_rwlock_init),
	F("pthread_rwlock_destroy", g_pthread_rwlock_destroy),
	F("pthread_rwlock_rdlock", g_pthread_rwlock_rdlock),
	F("pthread_rwlock_wrlock", g_pthread_rwlock_wrlock),
	F("pthread_rwlock_unlock", g_pthread_rwlock_unlock),
	F("pthread_rwlock_tryrdlock", g_pthread_rwlock_tryrdlock),
	F("pthread_rwlock_trywrlock", g_pthread_rwlock_trywrlock),
	F("pthread_once", g_pthread_once),
	F("pthread_key_create", g_pthread_key_create),
	F("pthread_key_delete", g_pthread_key_delete),
	F("pthread_getspecific", g_pthread_getspecific),
	F("pthread_setspecific", g_pthread_setspecific),
	F("__errno_location", g___errno_location),
	F("syscall", g_syscall), F("gettid", g_gettid), F("getpid", g_getpid),
	F("getppid", g_getpid),
	/* the process, and how it ends */
	F("abort", g_abort), F("__assert_fail", g_assert_fail),
	F("__stack_chk_fail", g_stack_chk_fail), F("exit", g_exit),
	F("_exit", g_exit), F("__cxa_pure_virtual", g_cxa_pure_virtual),
	F("__cxa_deleted_virtual", g_cxa_pure_virtual),
	F("atexit", g_atexit), F("__cxa_atexit", g_cxa_atexit),
	F("__aeabi_atexit", g_aeabi_atexit), F("__cxa_finalize", g_cxa_finalize),
	F("__cxa_thread_atexit_impl", g_cxa_thread_atexit_impl),
	F("__cxa_guard_acquire", g_cxa_guard_acquire),
	F("__cxa_guard_release", g_cxa_guard_release),
	F("__cxa_guard_abort", g_cxa_guard_abort),
	/* the system */
	F("getauxval", g_getauxval), F("__getauxval", g_getauxval),
	F("sysconf", g_sysconf), F("getpagesize", g_getpagesize),
	F("get_nprocs", g_get_nprocs), F("get_nprocs_conf", g_get_nprocs),
	F("uname", g_uname), F("getenv", g_getenv), F("secure_getenv", g_secure_getenv),
	F("setenv", g_setenv), F("getuid", g_getuid), F("geteuid", g_getuid),
	F("getgid", g_getuid), F("getegid", g_getuid),
	F("sched_getaffinity", g_sched_getaffinity), F("prctl", g_prctl),
	F("getrlimit", g_getrlimit), F("getrlimit64", g_getrlimit64),
	F("sigemptyset", g_sigemptyset), F("sigfillset", g_sigfillset),
	F("sigaddset", g_sigaddset), F("sigdelset", g_sigdelset),
	F("sigaction", g_sigaction), F("sigprocmask", g_sigprocmask),
	F("pthread_sigmask", g_sigprocmask), F("raise", g_raise),
	F("dlopen", g_dlopen), F("dlsym", g_dlsym), F("dlerror", g_dlerror),
	F("dlclose", g_dlclose), F("dladdr", g_dladdr),
	F("dl_iterate_phdr", g_dl_iterate_phdr),
	F("__gnu_Unwind_Find_exidx", g_gnu_unwind_find_exidx),
	F("__tls_get_addr", g_tls_get_addr),
	/* data */
	F("__stack_chk_guard", &g_stack_chk_guard),
	F("__libc_single_threaded", &g_single_threaded),
	F("environ", &g_environ), F("__environ", &g_environ),
	F("__progname", &g_progname), F("program_invocation_short_name", &g_progname),
	F("program_invocation_name", &g_progname),
};

void *glibc_shim_resolve(const char *name, void *ctx)
{
	size_t i;

	(void)ctx;
	pthread_once(&guard_once, guard_make);
	for (i = 0; i < sizeof(table) / sizeof(table[0]); i++)
		if (strcmp(table[i].name, name) == 0)
			return table[i].addr;
	return NULL;
}
