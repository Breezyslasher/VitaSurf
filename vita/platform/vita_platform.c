/*
 * VitaSurf platform layer: paths, logging and system initialisation.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/cpu.h>
#include <psp2/power.h>
#include <psp2/rtc.h>
#include <psp2/sysmodule.h>
#include <psp2/system_param.h>

/* After the SCE headers: <sys/stat.h> defines st_ctime as a macro, which
 * would otherwise mangle the SceIoStat field of the same name. */
#include <errno.h>
#include <iconv.h>
#include <malloc.h>
#include <reent.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>

#include "utils/nsoption.h"
#include "vita_cdm.h"
#include "content/content_factory.h"
#include "netsurf/content_type.h"

#include <mbedtls/error.h>
#include <mbedtls/ssl.h>
#include <mbedtls/ssl_ciphersuites.h>
#include <mbedtls/version.h>
#include <mbedtls/x509_crt.h>

#include "vita_platform.h"
#include "vita_remote.h"

/* Where vita_log() writes. stderr once it is redirected, else a plain file. */
static FILE *logf = NULL;
static SceUInt64 start_time_us = 0;

/*
 * The log was unbuffered and flushed every line, and on this machine a
 * write to the memory card costs about nine milliseconds. vita_log()
 * made three stdio calls per line -- the timestamp, the body, the
 * newline -- so a line cost three of those. Measured on the device:
 * eight self tests that between them do microseconds of real work were
 * 19 to 34 ms apart, a median of 26, essentially all of it writing.
 * At that rate nothing can log and still hold a frame rate.
 *
 * So: one write per line into a real buffer, and out to the card a few
 * times a second. What a crash would otherwise lose is covered by
 * vita_log_flush(), which the fault handler and the exit path call.
 */
#define LOG_BUF_BYTES      (16 * 1024)
#define LOG_FLUSH_EVERY_US 250000

static char log_buf[LOG_BUF_BYTES];
static SceUInt64 last_flush_us;

/* nothing is logged of a private session: a line may name an address */
static volatile bool log_private;

/* exported interface documented in vita_platform.h */
void vita_log_private(bool on)
{
	log_private = on;
}

/* whether each line goes to the card as it is said */
static bool log_sync;

/* exported interface documented in vita_platform.h */
void vita_log_sync(bool on)
{
	log_sync = on;
}

void vita_log(const char *fmt, ...)
{
	char line[1024];
	va_list ap;
	SceUInt64 now = sceKernelGetProcessTimeWide();
	unsigned int ms = (unsigned int)((now - start_time_us) / 1000);
	int n;

	if (logf == NULL || log_private) {
		return;
	}

	n = snprintf(line, sizeof(line), "[%6u.%03u] ", ms / 1000, ms % 1000);
	if (n < 0 || n >= (int) sizeof(line)) {
		return;
	}
	va_start(ap, fmt);
	{
		int m = vsnprintf(line + n, sizeof(line) - (size_t) n, fmt, ap);

		if (m > 0) {
			n += m;
		}
	}
	va_end(ap);
	if (n > (int) sizeof(line) - 2) {
		n = (int) sizeof(line) - 2;	/* truncated; still a line */
	}
	line[n++] = '\n';
	fwrite(line, 1, (size_t) n, logf);

	if (log_sync || now - last_flush_us >= LOG_FLUSH_EVERY_US) {
		fflush(logf);
		last_flush_us = now;
	}
}

/* exported interface documented in vita_platform.h */
unsigned long long vita_now_us(void)
{
	return (unsigned long long) sceKernelGetProcessTimeWide();
}

/* exported interface documented in vita_platform.h */
void vita_log_flush(void)
{
	if (logf != NULL) {
		fflush(logf);
		last_flush_us = sceKernelGetProcessTimeWide();
	}
}

/* exported interface documented in vita_platform.h */
void vita_options_floor(void)
{
	/*
	 * Two fetches per host was set to keep memory down, before there
	 * was anything to measure it against. It is far too few for a page
	 * that loads its code in pieces: GitHub asks for thirteen chunks
	 * at once and a bundler gives up on one after about two seconds,
	 * which two at a time cannot meet. Six matches what a browser
	 * uses, and the fetchers themselves are small next to the
	 * documents they fetch.
	 */
	if (nsoption_int(max_fetchers_per_host) < 6) {
		nsoption_set_int(max_fetchers_per_host, 6);
	}
	/*
	 * Twelve in all was a dozen hosts' worth of a news page's fetches:
	 * nytimes.com asks fifteen hosts for 414 things, and 346 of them
	 * waited for one of the twelve, three minutes between them, the
	 * longest 4.4 s, for answers that are mostly the network's wait for
	 * a first byte. Browsers run far more at once.
	 */
	if (nsoption_int(max_fetchers) < 24) {
		nsoption_set_int(max_fetchers, 24);
	}
	/*
	 * The memory cache, of which NetSurf gives a quarter to decoded
	 * images. A settings file saved from the menu kept the 4 MB it was
	 * written with, which left 1 MB of images: a poster scrolled out of
	 * view and back was decoded again. The heap peaks near 84 MB of
	 * 176 MB on the heaviest pages, so 24 MB is room it already has.
	 */
	if (nsoption_int(memory_cache_size) < 24 * 1024 * 1024) {
		nsoption_set_int(memory_cache_size, 24 * 1024 * 1024);
	}
	/*
	 * One window, whatever Choices says: a link with target="_blank",
	 * or naming a window no frame has, opens in the window it was
	 * followed in (browser_window_find_target), as a script's click
	 * does (followLink). NetSurf made a second browser window for it,
	 * mapped over the first, and the page left in the first went on
	 * running unseen: W3Schools' tutorial, left for its Tryit editor in
	 * build 804's log, ran its ad frames and rebuilt its 14,000-node
	 * layout three times behind it, could not be gone back to, and was
	 * still being drawn when the browser crashed in its redraw.
	 */
	nsoption_set_bool(target_blank, false);
	vita_log("options: %d fetchers, %d per host, memory cache %d MB, "
		 "CSS animations %s at %d frames a second",
		 nsoption_int(max_fetchers),
		 nsoption_int(max_fetchers_per_host),
		 nsoption_int(memory_cache_size) / (1024 * 1024),
		 nsoption_bool(css_animations) ? "on" : "off",
		 nsoption_int(css_animation_fps));
}

/*
 * Which image formats this build can actually decode.
 *
 * The answer is not a compile-time constant here: the WebP and JPEG XL
 * handlers are built only if pkg-config finds libwebp and libjxl in the
 * toolchain, and the flags that decide it belong to NetSurf's build, not
 * to this file's. So ask the content factory, which knows what actually
 * registered, and log it once at startup. A page that arrives as a grey
 * box is then one line away from an explanation.
 */
/* libjpeg-turbo's, present only when it was built with SIMD */
extern unsigned int jpeg_simd_cpu_support(void) __attribute__((weak));

void vita_log_image_decoders(void)
{
	static const struct {
		const char *mime;
		const char *name;
	} types[] = {
		{ "image/png",		"png" },
		{ "image/jpeg",		"jpeg" },
		{ "image/gif",		"gif" },
		{ "image/bmp",		"bmp" },
		{ "image/x-icon",	"ico" },
		{ "image/svg+xml",	"svg" },
		{ "image/webp",		"webp" },
		{ "image/avif",		"avif" },
		{ "image/jxl",		"jxl" },
	};
	char have[256];
	char missing[256];
	unsigned int nhave = 0;
	unsigned int nmissing = 0;
	unsigned int i;

	have[0] = '\0';
	missing[0] = '\0';

	for (i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
		lwc_string *mime;
		content_type type = CONTENT_NONE;

		if (lwc_intern_string(types[i].mime, strlen(types[i].mime),
				      &mime) != lwc_error_ok) {
			continue;
		}
		type = content_factory_type_from_mime_type(mime);
		lwc_string_unref(mime);

		if (type != CONTENT_NONE) {
			snprintf(have + strlen(have),
				 sizeof(have) - strlen(have),
				 "%s%s", nhave++ ? " " : "", types[i].name);
		} else {
			snprintf(missing + strlen(missing),
				 sizeof(missing) - strlen(missing),
				 "%s%s", nmissing++ ? " " : "", types[i].name);
		}
	}

	vita_log("image decoders: %s", nhave ? have : "none");
	if (nmissing > 0) {
		vita_log("image decoders missing: %s", missing);
	}
	/*
	 * Whether libjpeg-turbo decodes with NEON (VitaSurf). Only a build
	 * with its SIMD extensions has this function, and vdpm's has none,
	 * so the reference is weak: it is NULL when JPEGs go through the
	 * plain C paths, which is the thing to know when reading decode
	 * times from a log. 0x10 is libjpeg-turbo's JSIMD_NEON.
	 */
	if (jpeg_simd_cpu_support == NULL) {
		vita_log("image decoders: libjpeg has no SIMD extensions; JPEGs "
			 "decode in plain C");
	} else {
		unsigned int simd = jpeg_simd_cpu_support();

		vita_log("image decoders: libjpeg SIMD flags 0x%x, NEON %s",
			 simd, (simd & 0x10u) ? "on" : "off");
	}
}

/*
 * A check of newlib's free lists (VitaSurf). Build 930 crashed inside
 * newlib's free(), walking the large bin a chunk was being filed in and
 * finding a free chunk whose forward link was 0: something had written
 * into a block after freeing it, and the crash came only when malloc
 * next read that block, with nothing to say what wrote it or when. This
 * walks every bin under malloc's lock (the network and compile threads
 * allocate too) and checks each free chunk against what dlmalloc keeps:
 * inside the heap and aligned, a size that fits, a back link to the one
 * before it, and the chunk after it marking it free and recording its
 * size. It runs about once a second from the main loop, at each page
 * load and around the frees of a runtime, and on the first damage it
 * logs the chunk, the test it failed and its first bytes, with when the
 * lists were last sound, then stops checking. Reads go through
 * integers, as nothing here may be cast from a byte pointer to a chunk
 * (the build's -Werror=cast-align).
 */
extern void *__malloc_av_[];
extern char *__malloc_sbrk_base;
extern void __malloc_lock(struct _reent *);
extern void __malloc_unlock(struct _reent *);

#define HC_BINS 128
#define HC_MAX_STEPS 400000u

static bool hc_broken;
static unsigned int hc_checks;
static unsigned long long hc_last_ok_us;
static const char *hc_last_ok_what = "startup";

static inline uint32_t hc_rd(uintptr_t a)
{
	return *(const volatile uint32_t *)a;
}

int vita_heap_check(const char *what)
{
	uintptr_t lo, hi, top, bin, p, prev, nx, bad = 0;
	uint32_t sz = 0, dump[16];
	unsigned int i, n = 0, steps = 0, bad_bin = 0, k;
	const char *why = NULL;
	bool have_dump = false;
	unsigned long long now;

	if (hc_broken)
		return -1;
	__malloc_lock(_REENT);
	lo = (uintptr_t)__malloc_sbrk_base;
	top = (uintptr_t)__malloc_av_[2];
	if (lo == 0 || lo == (uintptr_t)-1 || top < lo || (top & 7) != 0) {
		__malloc_unlock(_REENT);
		return 0;
	}
	hi = top + (hc_rd(top + 4) & ~3u);
	for (i = 1; i < HC_BINS && why == NULL; i++) {
		bin = (uintptr_t)&__malloc_av_[2 * i + 2] - 8;
		prev = bin;
		p = hc_rd(bin + 8);
		while (p != bin) {
			if (++steps > HC_MAX_STEPS)
				goto done;
			if (p < lo || p + 16 > hi || (p & 7) != 0) {
				why = "a forward link outside the heap";
				bad = prev;
				break;
			}
			sz = hc_rd(p + 4) & ~3u;
			if (sz < 16 || sz > hi - p) {
				why = "a size that does not fit the heap";
				bad = p;
				break;
			}
			if (hc_rd(p + 12) != prev) {
				why = "a back link to another chunk than the one "
				      "before it";
				bad = p;
				break;
			}
			nx = p + sz;
			if (nx + 8 <= hi) {
				if ((hc_rd(nx + 4) & 1) != 0) {
					why = "a chunk after it that marks it in use";
					bad = p;
					break;
				}
				if (hc_rd(nx) != sz) {
					why = "a chunk after it that records "
					      "another size for it";
					bad = p;
					break;
				}
			}
			n++;
			prev = p;
			p = hc_rd(p + 8);
		}
		if (why != NULL)
			bad_bin = i;
	}
	if (why != NULL && bad >= lo && bad + sizeof(dump) <= hi) {
		for (k = 0; k < 16; k++)
			dump[k] = hc_rd(bad + 4 * k);
		have_dump = true;
	}
done:
	__malloc_unlock(_REENT);
	hc_checks++;
	now = (unsigned long long)sceKernelGetProcessTimeWide();
	if (why == NULL) {
		hc_last_ok_us = now;
		hc_last_ok_what = what;
		return (int)n;
	}
	hc_broken = true;
	vita_log("heap: newlib's free lists are damaged (%s): bin %u, chunk "
		 "0x%08x, %s; size field 0x%08x; they were sound %u ms before, "
		 "at the check %s; %u checks so far",
		 what, bad_bin, (unsigned int)bad, why,
		 have_dump ? (unsigned int)dump[1] : 0u,
		 (unsigned int)((now - hc_last_ok_us) / 1000),
		 hc_last_ok_what, hc_checks);
	if (have_dump) {
		char line[16 * 9 + 1];
		char text[64 + 1];

		for (k = 0; k < 16; k++)
			snprintf(line + 9 * k, sizeof(line) - 9 * k, "%08x ",
				 (unsigned int)dump[k]);
		for (k = 0; k < 64; k++) {
			unsigned char c = ((const unsigned char *)dump)[k];
			text[k] = (c >= 32 && c < 127) ? (char)c : '.';
		}
		text[64] = '\0';
		vita_log("heap: that chunk begins %s", line);
		vita_log("heap: as text %s", text);
	}
	return -1;
}

void vita_heap_check_tick(void)
{
	static unsigned long long last_us;
	unsigned long long now = (unsigned long long)sceKernelGetProcessTimeWide();

	vita_cdm_tick();
	if (now - last_us < 1000000ULL)
		return;
	last_us = now;
	vita_remote_tick();
	(void)vita_heap_check("in the main loop");
}

/* what the heap had taken from the system and what of that was in use,
 * when its free lists could last be walked */
static unsigned int hc_arena_kb, hc_used_kb;

/*
 * mallinfo(), or false once the free lists are damaged: it walks them, so it
 * would follow the bad link the check found.
 */
static bool heap_info(struct mallinfo *mi)
{
	if (hc_broken)
		return false;
	*mi = mallinfo();
	hc_arena_kb = (unsigned int)mi->arena / 1024;
	hc_used_kb = (unsigned int)mi->uordblks / 1024;
	return true;
}

unsigned int vita_heap_free_kb(void)
{
	struct mallinfo mi;
	unsigned int size_kb = vita_heap_size_kb();
	unsigned int used_kb;

	(void)heap_info(&mi);
	used_kb = hc_used_kb;

	return used_kb < size_kb ? size_kb - used_kb : 0;
}

/*
 * Raise the clocks to their maximum (VitaSurf). Script, layout and CSS
 * are CPU bound, and an app runs at 333 MHz unless it asks for 444. The
 * request was never checked, so say what the clocks are, and ask again
 * when they are lower: at startup, after a resume, and at every page
 * load, which logs them.
 */
static void set_clocks(const char *what)
{
	int arm = scePowerGetArmClockFrequency();
	int bus = scePowerGetBusClockFrequency();

	if (arm >= 444 && bus >= 222)
		return;
	scePowerSetArmClockFrequency(444);
	scePowerSetBusClockFrequency(222);
	scePowerSetGpuClockFrequency(222);
	scePowerSetGpuXbarClockFrequency(166);
	vita_log("cpu (%s): ARM was %d MHz and bus %d MHz, now %d and %d",
		 what, arm, bus, scePowerGetArmClockFrequency(),
		 scePowerGetBusClockFrequency());
}

void vita_log_memory(const char *what)
{
	SceKernelFreeMemorySizeInfo info;
	struct mallinfo mi;

	vita_log("cpu (%s): ARM %d MHz, bus %d MHz", what,
		 scePowerGetArmClockFrequency(),
		 scePowerGetBusClockFrequency());
	set_clocks(what);

	memset(&info, 0, sizeof(info));
	info.size = sizeof(info);
	if (sceKernelGetFreeMemorySize(&info) < 0) {
		vita_log("memory (%s): sceKernelGetFreeMemorySize failed", what);
		return;
	}

	/*
	 * The newlib heap is one block taken at startup, so the kernel's
	 * free figure never moves; mallinfo() shows what is used inside it.
	 * Its free lists are looked at first, as mallinfo() walks them and
	 * would fault on what the check reports (vita_heap_check).
	 */
	{
		int chunks = vita_heap_check(what);

		if (chunks >= 0)
			vita_log("heap (%s): newlib's free lists are sound, "
				 "%d free chunks", what, chunks);
	}
	if (!heap_info(&mi)) {
		/* the figures the system has are as good as before, and a
		 * page's load is what a log after the damage is read for */
		vita_log("memory (%s): the heap's free lists are damaged; it "
			 "had %u KB of %u KB in use when last sound, free user "
			 "%u KB, cdram %u KB, phycont %u KB", what, hc_used_kb,
			 hc_arena_kb, (unsigned int)info.size_user / 1024,
			 (unsigned int)info.size_cdram / 1024,
			 (unsigned int)info.size_phycont / 1024);
		return;
	}
	vita_log("memory (%s): heap used %u KB of %u KB, free user %u KB, cdram %u KB, phycont %u KB",
		 what,
		 (unsigned int)mi.uordblks / 1024,
		 (unsigned int)mi.arena / 1024,
		 (unsigned int)info.size_user / 1024,
		 (unsigned int)info.size_cdram / 1024,
		 (unsigned int)info.size_phycont / 1024);

	/*
	 * What a small allocation costs right now (VitaSurf).
	 *
	 * setAttribute costs 1.13 ms a call on a GitHub load and 0.011 ms
	 * on a host doing the same work with the same MutationObserver
	 * registered -- a hundredfold, where the machines are twelve to
	 * twenty apart on everything else. Each call allocates several
	 * times over, and newlib's malloc is one best-fit free list where
	 * glibc has tcache and fastbins, so a list this long would make
	 * every small allocation walk it. That is the same shape as the
	 * kilobyte-at-a-time fread: fine on the host, pathological here.
	 *
	 * So measure it instead of arguing about it. A thousand small
	 * blocks are taken and freed in an order that leaves the list as
	 * it was found, and the count of free chunks says how long the
	 * list is. Both are printed beside the heap size, so a log shows
	 * whether the cost climbs with the heap.
	 */
	{
		enum { MALLOC_PROBE_N = 1000 };
		static void *probe[MALLOC_PROBE_N];
		uint64_t t0, t_alloc, t_free;
		unsigned i;

		t0 = sceKernelGetProcessTimeWide();
		for (i = 0; i < MALLOC_PROBE_N; i++) {
			/* the sizes a dom_string, a JSString and a wrapper
			 * actually ask for */
			probe[i] = malloc(24 + (i % 5) * 16);
		}
		t_alloc = sceKernelGetProcessTimeWide() - t0;

		t0 = sceKernelGetProcessTimeWide();
		for (i = 0; i < MALLOC_PROBE_N; i++) {
			free(probe[i]);
			probe[i] = NULL;
		}
		t_free = sceKernelGetProcessTimeWide() - t0;

		vita_log("memory (%s): 1000 small blocks took %u us to "
			 "allocate and %u us to free, with %u free chunks "
			 "holding %u KB",
			 what, (unsigned int)t_alloc, (unsigned int)t_free,
			 (unsigned int)mi.ordblks,
			 (unsigned int)mi.fordblks / 1024);
	}
}

int vita_platform_poll_resume(void)
{
	SceAppMgrSystemEvent ev;
	int resumed = 0;

	/* drain the queue; several events can be pending after a long sleep */
	while (sceAppMgrReceiveSystemEvent(&ev) >= 0) {
		if (ev.systemEvent == SCE_APPMGR_SYSTEMEVENT_ON_RESUME) {
			resumed = 1;
		}
	}
	if (resumed)
		set_clocks("resume");
	return resumed;
}

#define VITA_FILE_BUF (128 * 1024)

FILE *vita_fopen_buffered(const char *path, const char *mode)
{
	FILE *f = fopen(path, mode);

	/* before any other call on the stream, or it has no effect */
	if (f != NULL)
		setvbuf(f, NULL, _IOFBF, VITA_FILE_BUF);
	return f;
}

int vita_read_file(const char *path, char **data, size_t *len)
{
	FILE *f = vita_fopen_buffered(path, "rb");
	long size;
	char *buf;

	if (f == NULL) {
		return -1;
	}
	if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 ||
	    fseek(f, 0, SEEK_SET) != 0) {
		fclose(f);
		return -1;
	}
	buf = malloc((size_t)size + 1);
	if (buf == NULL) {
		fclose(f);
		return -1;
	}
	if (fread(buf, 1, (size_t)size, f) != (size_t)size) {
		free(buf);
		fclose(f);
		return -1;
	}
	fclose(f);
	buf[size] = '\0';
	*data = buf;
	*len = (size_t)size;
	return 0;
}

/**
 * Whether a flag file of this name is present.
 *
 * Either with or without a .txt on the end, and through the SCE call
 * or the C library, since which of them sees a file the user dropped
 * on the memory card from a PC depends on how it got there.
 */
static int vita_flag_present(const char *name)
{
	char with_txt[256];
	const char *names[2];
	SceIoStat st;
	unsigned int i;

	snprintf(with_txt, sizeof(with_txt), "%s.txt", name);
	names[0] = name;
	names[1] = with_txt;

	for (i = 0; i < 2; i++) {
		FILE *f;

		if (sceIoGetstat(names[i], &st) >= 0) {
			return 1;
		}
		f = fopen(names[i], "r");
		if (f != NULL) {
			fclose(f);
			return 1;
		}
	}
	return 0;
}


/*
 * The flag files, read once and kept (VitaSurf). Each had been looked for
 * where it was used, some at every call (a stat of the memory card each
 * time), and the only way to change one was to make or delete the file
 * from a PC; the Start menu's Settings now does it.
 */
static const char *const flag_paths[VITA_FLAG_COUNT] = {
	VITASURF_VERBOSE_FLAG,
	VITASURF_LAYOUT_FLAG,
	VITASURF_NO_DECODE_THREAD_FLAG,
	VITASURF_NO_PUMP_FLAG,
	VITASURF_NO_NET_THREAD_FLAG,
	VITASURF_NO_GPU_VIDEO_FLAG,
	VITASURF_NO_RCVBUF_FLAG,
	VITASURF_NETLOG_FLAG,
	VITASURF_NOCACHE_FLAG,
	VITASURF_CDM_TEST_FLAG,
	VITASURF_CDM_TRACE_FLAG,
	VITASURF_REMOTE_FLAG,
	VITASURF_NO_ADBLOCK_FLAG,
	VITASURF_NO_LOGINS_FLAG,
	VITASURF_JIT_FLAG,
};
static signed char flag_start[VITA_FLAG_COUNT];
static signed char flag_now[VITA_FLAG_COUNT];
static bool flags_read;

static void flags_read_all(void)
{
	unsigned int i;

	if (flags_read)
		return;
	flags_read = true;
	for (i = 0; i < VITA_FLAG_COUNT; i++) {
		flag_start[i] = vita_flag_present(flag_paths[i]) ? 1 : 0;
		flag_now[i] = flag_start[i];
	}
}

/* exported interface documented in vita_platform.h */
bool vita_flag_saved(enum vita_flag flag)
{
	if ((unsigned int)flag >= VITA_FLAG_COUNT)
		return false;
	flags_read_all();
	return flag_now[flag] != 0;
}

/* exported interface documented in vita_platform.h */
bool vita_flag_at_start(enum vita_flag flag)
{
	if ((unsigned int)flag >= VITA_FLAG_COUNT)
		return false;
	flags_read_all();
	return flag_start[flag] != 0;
}

/* exported interface documented in vita_platform.h */
void vita_flag_save(enum vita_flag flag, bool on)
{
	const char *path;
	char with_txt[256];

	if ((unsigned int)flag >= VITA_FLAG_COUNT)
		return;
	flags_read_all();
	path = flag_paths[flag];
	snprintf(with_txt, sizeof(with_txt), "%s.txt", path);
	if (on) {
		FILE *f = fopen(path, "wb");

		if (f != NULL)
			fclose(f);
		else
			vita_log("settings: could not make %s", path);
	} else {
		remove(path);
		remove(with_txt);
	}
	flag_now[flag] = on ? 1 : 0;
	vita_log("settings: %s %s", path, on ? "made" : "removed");
}

bool vita_adblock_wanted(void)
{
	return !vita_flag_at_start(VITA_FLAG_NO_ADBLOCK);
}

int vita_verbose_requested(void)
{
	return vita_flag_at_start(VITA_FLAG_VERBOSE);
}


/*
 * The caches, and the switch that turns them off.
 *
 * Read once at startup and kept here, because llcache asks for every
 * single retrieval and a stat per fetch is a waste. The flag file is
 * what makes the choice survive a restart, so a raw load and a cached
 * one can be timed against each other without reinstalling.
 */
/*
 * The system language, as the languages a browser on this device says
 * it reads: Accept-Language and navigator.languages, and so the default
 * locale of Intl. A tag with a region, then the bare language, as a
 * browser set to it sends.
 */
static const char *const system_languages[] = {
	"ja-JP,ja", "en-US,en", "fr-FR,fr", "es-ES,es", "de-DE,de",
	"it-IT,it", "nl-NL,nl", "pt-PT,pt", "ru-RU,ru", "ko-KR,ko",
	"zh-TW,zh", "zh-CN,zh", "fi-FI,fi", "sv-SE,sv", "da-DK,da",
	"nb-NO,nb", "pl-PL,pl", "pt-BR,pt", "en-GB,en", "tr-TR,tr",
};
static const char *languages = "en-US,en";

const char *vitasurf_languages(void)
{
	return languages;
}

/* Called from NetSurf's fetch code (utils/utils.h): the pages the browser
 * writes for its own menus, and the bundled ones such as the start page,
 * where following a link is the user's own navigation. */
bool vitasurf_browser_page(const char *url)
{
	static const char *const pages[] = {
		VITASURF_BOOKMARKS_URL, VITASURF_HISTORY_URL,
		VITASURF_DOWNLOADS_URL, VITASURF_LOG_URL,
		VITASURF_SITETEST_URL
	};
	size_t i, n;

	if (url == NULL) {
		return false;
	}
	if (strncmp(url, "file:///resources/", 18) == 0) {
		return true;
	}
	for (i = 0; i < sizeof pages / sizeof pages[0]; i++) {
		n = strlen(pages[i]);
		if (strncmp(url, pages[i], n) == 0 &&
		    (url[n] == '\0' || url[n] == '?' || url[n] == '#')) {
			return true;
		}
	}
	return false;
}

static void set_system_language(int lang)
{
	if (lang >= 0 && lang < (int)(sizeof system_languages /
				      sizeof system_languages[0])) {
		languages = system_languages[lang];
	}
	vita_log("languages: %s (system language %d)", languages, lang);
}

bool vitasurf_cache_disabled(void)
{
	return vita_flag_saved(VITA_FLAG_NOCACHE);
}

void vitasurf_set_cache_disabled(bool off)
{
	vita_flag_save(VITA_FLAG_NOCACHE, off);
	vita_log("cache: %s", off ? "off, every fetch goes to the network"
				  : "on");
}


int vita_layout_dump_requested(void)
{
	return vita_flag_saved(VITA_FLAG_DUMP_LAYOUT);
}

/* exported interface documented in vita_platform.h */
bool vita_decode_thread_wanted(void)
{
	return !vita_flag_at_start(VITA_FLAG_NO_DECODE_THREAD);
}

/* exported interface documented in vita_platform.h */
bool vita_gpu_video_wanted(void)
{
	static int wanted = -1;

	if (wanted < 0) {
		wanted = vita_flag_at_start(VITA_FLAG_NO_GPU_VIDEO) ? 0 : 1;
		vita_log("media: video is drawn by the %s",
			 wanted ? "GPU over the page" :
			 "CPU into the page (nogpuvideo)");
	}
	return wanted != 0;
}

/* exported interface documented in vita_platform.h */
bool vita_netlog_wanted(void)
{
	return vita_flag_saved(VITA_FLAG_NETLOG);
}

/* exported interface documented in vita_platform.h */
bool vita_net_thread_wanted(void)
{
	static int wanted = -1;

	if (wanted < 0) {
		wanted = vita_flag_at_start(VITA_FLAG_NO_NET_THREAD) ? 0 : 1;
		if (!wanted)
			vita_log("network: curl stays on the main thread "
				 "(nonetthread)");
	}
	return wanted != 0;
}

/* exported interface documented in vita_platform.h */
bool vita_curl_pump_wanted(void)
{
	static int logged = -1;
	int wanted = vita_flag_saved(VITA_FLAG_NO_PUMP) ? 0 : 1;

	if (logged != wanted) {
		logged = wanted;
		vita_log("network: transfers %s kept moving while a script "
			 "runs", wanted ? "are" : "are not (nopump)");
	}
	return wanted != 0;
}

/*
 * A TCP connection carries no more than its receive buffer each round
 * trip (VitaSurf). In build 841's log YouTube's 10.7 MB script took
 * 31.5 s to arrive, about 340 KB/s, while the browser sat idle waiting
 * for it, which is what a window of some 32 KB gives over a round trip
 * of 100 ms. Whether SceNet's own buffer is that small, and whether a
 * larger one helps, is for the next log: the first socket says what it
 * had and what it was given. The buffer is a limit, filled only while
 * the browser has not read what came, from SceNet's pool
 * (NET_POOL_SIZE in vita_net.c).
 */
#define VITA_SOCKET_RCVBUF (128 * 1024)

/* exported interface documented in vita_platform.h */
void vita_socket_tune(int fd)
{
	static bool logged;
	int had = -1, got = -1, want = VITA_SOCKET_RCVBUF;
	int wanted = vita_flag_saved(VITA_FLAG_NO_RCVBUF) ? 0 : 1;
	socklen_t len;

	len = sizeof(had);
	if (getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &had, &len) != 0)
		had = -1;
	if (wanted && had >= 0 && had < want)
		setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &want, sizeof(want));
	if (!logged) {
		logged = true;
		len = sizeof(got);
		if (getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &got, &len) != 0)
			got = -1;
		vita_log("network: a socket's receive buffer was %d bytes and "
			 "is %d%s", had, got,
			 wanted ? "" : " (norcvbuf)");
	}
}

/*
 * The decode threads' places (VitaSurf). The main thread runs NetSurf
 * on the first core. The first decoder is on the second core, the second
 * on the third with the busy overlay, which sleeps but for a check every
 * 50 ms and outranks it when it wakes. Below the main thread's priority,
 * so that if the system puts one beside it the page still wins, and
 * below curl's thread (+5), whose data is what they decode, but above
 * the compile threads (+10, precompile.c), which share those cores and
 * run a script's compile and its second pass for a second or more: at
 * their priority a JPEG of 855x1368 took 518 to 1440 ms and 320x180
 * ones 70 to 97 ms on build 975's site test, and a page's load waits for
 * its pictures' conversions, where a compile is mostly ahead of its
 * script's turn.
 */
#define DECODE_THREAD_PRIORITY (0x10000100 + 8)

/* exported interface documented in vita_platform.h */
void vita_decode_thread_started(int index)
{
	SceUID self = sceKernelGetThreadId();

	sceKernelChangeThreadCpuAffinityMask(self, index == 0 ?
					     SCE_KERNEL_CPU_MASK_USER_1 :
					     SCE_KERNEL_CPU_MASK_USER_2);
	sceKernelChangeThreadPriority(self, DECODE_THREAD_PRIORITY);
}

/** Log the contents of the data directory so flag files can be checked. */
static void log_data_dir(void)
{
	SceUID dfd = sceIoDopen(VITASURF_DATA_DIR);
	SceIoDirent ent;
	int count = 0;

	if (dfd < 0) {
		vita_log("sceIoDopen(%s) failed: 0x%08x", VITASURF_DATA_DIR,
			 (unsigned int)dfd);
		return;
	}
	memset(&ent, 0, sizeof(ent));
	while (sceIoDread(dfd, &ent) > 0 && count < 32) {
		vita_log("data dir: '%s' %s %u bytes", ent.d_name,
			 SCE_S_ISDIR(ent.d_stat.st_mode) ? "dir" : "file",
			 (unsigned int)ent.d_stat.st_size);
		memset(&ent, 0, sizeof(ent));
		count++;
	}
	sceIoDclose(dfd);
}

/**
 * libparserutils converts every page to UTF-8 through iconv, and NetSurf's
 * utils/utf8.c does the same for form data and text/plain. Log which
 * conversions the C library actually offers.
 */
static void log_iconv_selftest(void)
{
	static const char *const from[] = {
		"UTF-8", "utf-8", "ISO-8859-1", "WINDOWS-1252", "UTF-16",
		"UTF-16BE", "UTF-16LE", "US-ASCII",
	};
	unsigned int i;

	for (i = 0; i < sizeof(from) / sizeof(from[0]); i++) {
		iconv_t cd = iconv_open("UTF-8", from[i]);

		if (cd == (iconv_t)-1) {
			vita_log("selftest: iconv_open(UTF-8 <- %s) failed, errno %d",
				 from[i], errno);
			continue;
		}
		{
			char in[] = "Vita";
			char out[16];
			char *inp = in;
			char *outp = out;
			size_t inleft = 4;
			size_t outleft = sizeof(out);
			size_t r = iconv(cd, &inp, &inleft, &outp, &outleft);

			vita_log("selftest: iconv_open(UTF-8 <- %s) ok, convert %s (%u bytes out)",
				 from[i], r == (size_t)-1 ? "failed" : "ok",
				 (unsigned int)(sizeof(out) - outleft));
		}
		iconv_close(cd);
	}
}

/* The shared CA chain; see vita_tls_ca_shared() */
static mbedtls_x509_crt ca_chain;
static int ca_state;		/* 0 not tried, 1 ready, -1 failed */
static int ca_rejected;		/* certificates the parse skipped */
static char *ca_path;
static char *ca_first;
static size_t ca_first_len;

static void ca_load(const char *path)
{
	char *pem = NULL;
	size_t len = 0;
	unsigned long long t0 = vita_now_us();
	const char *b, *e;
	int ret;

	ca_state = -1;
	ca_path = strdup(path);
	if (ca_path == NULL || vita_read_file(path, &pem, &len) != 0) {
		vita_log("tls: cannot read the CA bundle %s", path);
		return;
	}
	mbedtls_x509_crt_init(&ca_chain);
	/* PEM input must include the terminating NUL, which vita_read_file adds */
	ret = mbedtls_x509_crt_parse(&ca_chain, (const unsigned char *)pem,
				     len + 1);
	if (ret < 0) {
		char buf[128];

		mbedtls_strerror(ret, buf, sizeof(buf));
		vita_log("tls: the CA bundle did not parse: -0x%04x %s",
			 (unsigned int)-ret, buf);
		mbedtls_x509_crt_free(&ca_chain);
		free(pem);
		return;
	}
	ca_rejected = ret;

	/* the first certificate as it stands, for libcurl to parse */
	b = strstr(pem, "-----BEGIN CERTIFICATE-----");
	e = (b != NULL) ? strstr(b, "-----END CERTIFICATE-----") : NULL;
	if (e != NULL) {
		size_t n = (size_t)(e - b) + strlen("-----END CERTIFICATE-----");

		ca_first = malloc(n + 2);
		if (ca_first != NULL) {
			memcpy(ca_first, b, n);
			ca_first[n] = '\n';
			ca_first[n + 1] = '\0';
			ca_first_len = n + 2;
		}
	}
	free(pem);
	if (ca_first == NULL) {
		mbedtls_x509_crt_free(&ca_chain);
		return;
	}
	ca_state = 1;
	vita_log("tls: CA bundle parsed once in %u ms; every connection "
		 "shares it",
		 (unsigned int)((vita_now_us() - t0) / 1000));
}

int vita_tls_ca_shared(const char *path, const char **first_pem,
		       size_t *first_len)
{
	if (path == NULL)
		return 0;
	if (ca_state == 0)
		ca_load(path);
	if (ca_state != 1 || strcmp(path, ca_path) != 0)
		return 0;
	*first_pem = ca_first;
	*first_len = ca_first_len;
	return 1;
}

void vita_tls_ca_attach(void *mbedtls_ssl_config)
{
	if (ca_state == 1 && mbedtls_ssl_config != NULL)
		mbedtls_ssl_conf_ca_chain(
			(struct mbedtls_ssl_config *)mbedtls_ssl_config,
			&ca_chain, NULL);
}

/*
 * The suites offered by default (VitaSurf): TLS 1.3's ChaCha20-Poly1305
 * and AES-128-GCM, then mbedTLS's TLS 1.2 list as it is. See
 * vita_tls_lean_suites().
 */
static int tls_lean[256];
static int tls_lean_state;	/* 0 not built, 1 built, -1 left alone */

static void tls_lean_build(void)
{
	const int *all = mbedtls_ssl_list_ciphersuites();
	int n = 0, j;
	bool chacha = false, aes128 = false;

	tls_lean_state = -1;
	for (j = 0; all[j] != 0; j++) {
		if (all[j] == MBEDTLS_TLS1_3_CHACHA20_POLY1305_SHA256)
			chacha = true;
		if (all[j] == MBEDTLS_TLS1_3_AES_128_GCM_SHA256)
			aes128 = true;
	}
	/* both, or the list stays mbedTLS's own */
	if (!chacha || !aes128)
		return;
	tls_lean[n++] = MBEDTLS_TLS1_3_CHACHA20_POLY1305_SHA256;
	tls_lean[n++] = MBEDTLS_TLS1_3_AES_128_GCM_SHA256;
	for (j = 0; all[j] != 0; j++) {
		/* TLS 1.3's suites are 0x1301 to 0x1305 */
		if (all[j] >= 0x1301 && all[j] <= 0x1305)
			continue;
		if (n >= (int)(sizeof(tls_lean) / sizeof(tls_lean[0])) - 1)
			return;
		tls_lean[n++] = all[j];
	}
	tls_lean[n] = 0;
	tls_lean_state = 1;
}

/* exported interface documented in vita_platform.h */
void vita_tls_lean_suites(void *mbedtls_ssl_config)
{
	if (tls_lean_state == 0)
		tls_lean_build();
	if (tls_lean_state == 1 && mbedtls_ssl_config != NULL)
		mbedtls_ssl_conf_ciphersuites(
			(struct mbedtls_ssl_config *)mbedtls_ssl_config,
			tls_lean);
}

/* exported interface documented in vita_platform.h */
int vita_tls_cipher_kind(const void *ssl)
{
	const mbedtls_ssl_ciphersuite_t *cs;
	const char *name;

	if (ssl == NULL)
		return 2;
	cs = mbedtls_ssl_ciphersuite_from_id(
		mbedtls_ssl_get_ciphersuite_id_from_ssl(
			(const mbedtls_ssl_context *)ssl));
	name = (cs != NULL) ? mbedtls_ssl_ciphersuite_get_name(cs) : NULL;
	if (name != NULL && strstr(name, "CHACHA20") != NULL)
		return 0;
	if (name != NULL && strstr(name, "AES") != NULL)
		return 1;
	return 2;
}

/**
 * Log what mbedTLS made of the bundled CA file, which is the chain every
 * connection shares, so a TLS failure can be traced to the bundle or the
 * library.
 */
static void log_tls_selftest(void)
{
	const mbedtls_x509_crt *c;
	const char *first;
	size_t first_len;
	char version[16];
	char buf[160];
	int count = 0;

	mbedtls_version_get_string(version);
	if (!vita_tls_ca_shared(VITASURF_CA_BUNDLE, &first, &first_len)) {
		vita_log("selftest: mbedTLS %s could not load the CA bundle",
			 version);
	} else {
		for (c = &ca_chain; c != NULL && c->version != 0; c = c->next) {
			count++;
		}
		vita_log("selftest: mbedTLS %s parsed %d certificates from the bundle (%d rejected)",
			 version, count, ca_rejected);
		buf[0] = '\0';
		mbedtls_x509_dn_gets(buf, sizeof(buf), &ca_chain.subject);
		vita_log("selftest: first certificate: %s", buf);
	}
	/*
	 * What the TLS build can speak (VitaSurf). A server that wants
	 * something missing here fails the handshake as cURL error 35
	 * with nothing else said: Home Assistant behind its own HTTPS did.
	 */
	vita_log("selftest: TLS 1.3 %s, 1.2 %s; records in %d / out %d bytes; "
		 "x25519 %s, P-384 %s, SHA-384 %s, RSA-PSS %s, "
		 "ChaCha20 %s, GCM %s",
#if defined(MBEDTLS_SSL_PROTO_TLS1_3)
		 "yes",
#else
		 "no",
#endif
#if defined(MBEDTLS_SSL_PROTO_TLS1_2)
		 "yes",
#else
		 "no",
#endif
		 (int)MBEDTLS_SSL_IN_CONTENT_LEN, (int)MBEDTLS_SSL_OUT_CONTENT_LEN,
#if defined(MBEDTLS_ECP_DP_CURVE25519_ENABLED)
		 "yes",
#else
		 "no",
#endif
#if defined(MBEDTLS_ECP_DP_SECP384R1_ENABLED)
		 "yes",
#else
		 "no",
#endif
#if defined(MBEDTLS_SHA384_C)
		 "yes",
#else
		 "no",
#endif
#if defined(MBEDTLS_PKCS1_V21)
		 "yes",
#else
		 "no",
#endif
#if defined(MBEDTLS_CHACHAPOLY_C)
		 "yes",
#else
		 "no",
#endif
#if defined(MBEDTLS_GCM_C)
		 "yes"
#else
		 "no"
#endif
		 );
}

/**
 * Log whether the assumptions the NetSurf build relies on hold: drive-less
 * paths resolve to app0:, the resources are readable, and the clocks the
 * scheduler and libnsutils use advance.
 */
static void log_selftest(void)
{
	static const char *const paths[] = {
		"/resources/Messages",
		"app0:resources/Messages",
		"app0:/resources/Messages",
		"/resources/vitasurf.html",
		VITASURF_DATA_DIR,
	};
	char cwd[256];
	struct stat st;
	struct timeval tv;
	struct timespec ts;
	unsigned int i;
	FILE *f;

	cwd[0] = '\0';
	if (getcwd(cwd, sizeof(cwd)) == NULL) {
		strcpy(cwd, "(getcwd failed)");
	}
	vita_log("selftest: cwd is '%s'", cwd);

	for (i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		if (stat(paths[i], &st) == 0) {
			vita_log("selftest: stat '%s' ok, %s, %lu bytes",
				 paths[i],
				 S_ISDIR(st.st_mode) ? "directory" : "file",
				 (unsigned long)st.st_size);
		} else {
			vita_log("selftest: stat '%s' failed", paths[i]);
		}
	}

	f = fopen("/resources/vitasurf.html", "rb");
	if (f != NULL) {
		char buf[64];
		size_t n = fread(buf, 1, sizeof(buf) - 1, f);

		buf[n] = '\0';
		fclose(f);
		vita_log("selftest: fopen '/resources/vitasurf.html' ok, read %u bytes: %.20s",
			 (unsigned int)n, buf);
	} else {
		vita_log("selftest: fopen '/resources/vitasurf.html' failed");
	}

	if (gettimeofday(&tv, NULL) == 0) {
		vita_log("selftest: gettimeofday %lu.%06lu",
			 (unsigned long)tv.tv_sec, (unsigned long)tv.tv_usec);
	} else {
		vita_log("selftest: gettimeofday failed");
	}

	if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
		vita_log("selftest: clock_gettime(MONOTONIC) %lu.%09lu",
			 (unsigned long)ts.tv_sec, (unsigned long)ts.tv_nsec);
	} else {
		vita_log("selftest: clock_gettime(MONOTONIC) failed");
	}

	log_iconv_selftest();
	log_tls_selftest();
}

static bool confirm_is_circle;

bool vita_confirm_is_circle(void)
{
	return confirm_is_circle;
}

#define LOGS_KEPT   2	/* besides the run being logged */
#define LOG_STARTED "started "
#define LOG_NAME    "log-%04d-%02d-%02d_%02d-%02d-%02d.txt"
#define LOG_NAME_LEN 27

/*
 * Set the last run's log aside under the time that run started, and drop
 * all but the newest of those, so that what a run or two ago said can still
 * be read after a crash. By taron-sys.
 */
static void keep_old_logs(void)
{
	char head[256], name[96], oldest[LOG_NAME_LEN + 1];
	int year, month, day, hour, minute, second;
	FILE *f = fopen(VITASURF_LOG_PATH, "r");
	int tries;

	if (f != NULL) {
		size_t n = fread(head, 1, sizeof(head) - 1, f);
		const char *at;

		head[n] = '\0';
		fclose(f);
		at = strstr(head, LOG_STARTED);
		if (at == NULL || sscanf(at + strlen(LOG_STARTED),
				"%d-%d-%d %d:%d:%d", &year, &month, &day,
				&hour, &minute, &second) != 6) {
			/* one from before it said: when it was last written */
			SceIoStat st;

			memset(&st, 0, sizeof(st));
			sceIoGetstat(VITASURF_LOG_PATH, &st);
			year = st.st_mtime.year;
			month = st.st_mtime.month;
			day = st.st_mtime.day;
			hour = st.st_mtime.hour;
			minute = st.st_mtime.minute;
			second = st.st_mtime.second;
		}
		snprintf(name, sizeof(name), VITASURF_DATA_DIR "/" LOG_NAME,
			 year, month, day, hour, minute, second);
		sceIoRemove(name);
		sceIoRename(VITASURF_LOG_PATH, name);
	}

	/* a run adds one, so more than a few to drop is a folder that is not
	 * letting go of them */
	for (tries = 0; tries < 8; tries++) {
		SceIoDirent entry;
		int kept = 0;
		SceUID dir = sceIoDopen(VITASURF_DATA_DIR);

		if (dir < 0) {
			return;
		}
		memset(&entry, 0, sizeof(entry));
		while (sceIoDread(dir, &entry) > 0) {
			/* the names sort as their times do */
			if (strncmp(entry.d_name, "log-", 4) == 0 &&
			    strlen(entry.d_name) == LOG_NAME_LEN &&
			    (kept++ == 0 || strcmp(entry.d_name, oldest) < 0)) {
				memcpy(oldest, entry.d_name, sizeof(oldest));
			}
			memset(&entry, 0, sizeof(entry));
		}
		sceIoDclose(dir);
		if (kept <= LOGS_KEPT) {
			return;
		}
		snprintf(name, sizeof(name), VITASURF_DATA_DIR "/%s", oldest);
		if (sceIoRemove(name) < 0) {
			return;
		}
	}
}

int vita_platform_init(void)
{
	SceAppUtilInitParam init_param;
	SceAppUtilBootParam boot_param;
	SceCommonDialogConfigParam dialog_config;
	/* 0 is Circle: a read that fails must not swap the buttons */
	int lang = 0, enter = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
	SceDateTime now;
	int mkdir_ret;
	int ret;

	start_time_us = sceKernelGetProcessTimeWide();

	/* Writable data directory. 0x80010011 is "already exists". */
	mkdir_ret = sceIoMkdir(VITASURF_DATA_DIR, 0777);
	/*
	 * Made here rather than on first use: the JavaScript glue is built
	 * for the native test harness too and has no Sce calls in it, so it
	 * only ever opens files inside this directory. If the directory is
	 * missing the cache misses, which costs speed and nothing else.
	 */
	sceIoMkdir(VITASURF_JSCACHE_DIR, 0777);
	sceIoMkdir(VITASURF_STORAGE_DIR, 0777);
	sceIoMkdir(VITASURF_DISCCACHE_DIR, 0777);

	/*
	 * Open the log with a plain fopen first so vita_log() works even if
	 * the stderr redirection below fails. NetSurf logs to stderr, so
	 * stderr is then pointed at the same file, unbuffered, and vita_log()
	 * switches to it to keep the two in order.
	 */
	keep_old_logs();
	logf = fopen(VITASURF_LOG_PATH, "w");
	if (logf == NULL) {
		return -1;
	}
	setvbuf(logf, log_buf, _IOFBF, sizeof(log_buf));
	vita_log("VitaSurf starting, build %s (%s), JavaScript engine %s",
		 VITASURF_BUILD_ID, VITASURF_BUILD_SHA, VITASURF_JS_ENGINE);
	/* the times on the lines count from here */
	memset(&now, 0, sizeof(now));
	sceRtcGetCurrentClockLocalTime(&now);
	vita_log(LOG_STARTED "%04d-%02d-%02d %02d:%02d:%02d", now.year,
		 now.month, now.day, now.hour, now.minute, now.second);
	if (mkdir_ret < 0 && mkdir_ret != (int)0x80010011) {
		vita_log("sceIoMkdir(%s) returned 0x%08x", VITASURF_DATA_DIR,
			 (unsigned int)mkdir_ret);
	}

	fclose(logf);
	logf = NULL;
	if (freopen(VITASURF_LOG_PATH, "a", stderr) != NULL) {
		setvbuf(stderr, log_buf, _IOFBF, sizeof(log_buf));
		logf = stderr;
		vita_log("stderr redirected to the log");
	} else {
		logf = fopen(VITASURF_LOG_PATH, "a");
		if (logf != NULL) {
			setvbuf(logf, log_buf, _IOFBF, sizeof(log_buf));
		}
		vita_log("freopen(stderr) failed; NetSurf messages are lost");
	}
	if (freopen(VITASURF_STDOUT_PATH, "w", stdout) != NULL) {
		setvbuf(stdout, NULL, _IOLBF, 0);
	}
	vita_crash_init();

	memset(&init_param, 0, sizeof(init_param));
	memset(&boot_param, 0, sizeof(boot_param));
	ret = sceAppUtilInit(&init_param, &boot_param);
	if (ret < 0) {
		vita_log("sceAppUtilInit failed: 0x%08x", (unsigned int)ret);
	}

	/*
	 * Common dialogs (the IME for URL entry) must be configured before
	 * one is shown; the other Vita apps load the IME module too.
	 */
	ret = sceSysmoduleLoadModule(SCE_SYSMODULE_IME);
	if (ret < 0) {
		vita_log("sceSysmoduleLoadModule(IME) failed: 0x%08x",
			 (unsigned int)ret);
	}
	sceCommonDialogConfigParamInit(&dialog_config);
	sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &lang);
	sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &enter);
	dialog_config.language = (SceSystemParamLang)lang;
	set_system_language(lang);
	dialog_config.enterButtonAssign = (SceSystemParamEnterButtonAssign)enter;
	confirm_is_circle = enter == SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE;
	vita_log("buttons: %s confirms", confirm_is_circle ? "Circle" : "Cross");
	ret = sceCommonDialogSetConfigParam(&dialog_config);
	if (ret < 0) {
		vita_log("sceCommonDialogSetConfigParam failed: 0x%08x",
			 (unsigned int)ret);
	}

	/* Layout and CSS are CPU bound; run at the maximum clocks. */
	set_clocks("startup");

	/* Networking must be up before NetSurf registers the curl fetcher. */
	vita_net_init();

	log_selftest();
	log_data_dir();
	vita_log("verbose flag file %s: %s", VITASURF_VERBOSE_FLAG,
		 vita_verbose_requested() ? "present" : "absent");
	if (vita_netlog_wanted())
		vita_log("network: every request is logged as it ends "
			 "(netlog)");
	vita_log("layout dump flag file %s: %s (the Start menu dumps "
		 "a page's layout without it)", VITASURF_LAYOUT_FLAG,
		 vita_layout_dump_requested() ? "present" : "absent");
	/*
	 * Say so plainly. A build 362 log was read as a cache-off run
	 * when the caches had in fact been on the whole time, and the
	 * only way to tell was to notice that scripts came back from the
	 * card. The state is on every log from here.
	 */
	vita_log("cache: %s (Start menu, Settings, Network)",
		 vitasurf_cache_disabled() ?
		 "off, every fetch goes to the network and no page's "
		 "script is compiled from the card (the browser's own "
		 "still is)" :
		 "on, fetches and compiled scripts are kept under "
		 VITASURF_DATA_DIR);
	vita_log_memory("startup");
	vita_cdm_startup();

	return logf != NULL ? 0 : -1;
}

void vita_platform_fini(void)
{
	vita_log_memory("shutdown");
	vita_net_fini();
	vita_log("VitaSurf exiting");
	vita_log_flush();
	fflush(stderr);
	fflush(stdout);
	sceAppUtilShutdown();
}
