/*
 * VitaSurf platform layer: paths, logging and system initialisation.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#ifndef VITASURF_PLATFORM_H
#define VITASURF_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

/* Screen geometry. The front touch panel reports 1920x1088 and is halved. */
#ifndef VITASURF_BUILD_ID
#define VITASURF_BUILD_ID "local"
#endif
#ifndef VITASURF_BUILD_SHA
#define VITASURF_BUILD_SHA "unknown"
#endif

#define VITASURF_SCREEN_WIDTH  960
#define VITASURF_SCREEN_HEIGHT 544

/*
 * Paths. app0: is read-only; everything writable lives under ux0:.
 *
 * The drive:path form without a slash after the colon is what the SCE I/O
 * functions expect and what the working Vita apps use. NetSurf itself is
 * compiled with drive-less resource paths (/resources), which VitaSDK
 * newlib resolves against the current drive, app0:. Keep every other Vita
 * path here so no other file needs to know about drive prefixes.
 */
#define VITASURF_RES_DIR      "app0:resources"
#define VITASURF_DATA_DIR     "ux0:data/VitaSurf"
#define VITASURF_LOG_PATH     VITASURF_DATA_DIR "/log.txt"
#define VITASURF_STDOUT_PATH  VITASURF_DATA_DIR "/stdout.txt"
#define VITASURF_CRASH_PATH   VITASURF_DATA_DIR "/crash.txt"
#define VITASURF_VERBOSE_FLAG VITASURF_DATA_DIR "/verbose"
/* drop a file of this name beside it to have each page's boxes logged */
#define VITASURF_LAYOUT_FLAG VITASURF_DATA_DIR "/dumplayout"
/* drop a file of this name to keep image decoding on the main thread */
#define VITASURF_NO_DECODE_THREAD_FLAG VITASURF_DATA_DIR "/nodecodethread"
#define VITASURF_NO_PUMP_FLAG VITASURF_DATA_DIR "/nopump"
#define VITASURF_NO_NET_THREAD_FLAG VITASURF_DATA_DIR "/nonetthread"
/* video drawn by the CPU into the page, as before the GPU drew it */
#define VITASURF_NO_GPU_VIDEO_FLAG VITASURF_DATA_DIR "/nogpuvideo"
/* drop a file of this name to leave sockets' receive buffers as SceNet
   makes them */
#define VITASURF_NO_RCVBUF_FLAG VITASURF_DATA_DIR "/norcvbuf"
/* drop a file of this name to have every request logged as it ends, as
   a browser's network panel lists them */
#define VITASURF_NETLOG_FLAG VITASURF_DATA_DIR "/netlog"
/* a file of this name has the browser take commands from remote.cmd
   (vita/input/vita_remote.c) */
/* a file of this name turns off the ad and tracking blocklist */
#define VITASURF_NO_ADBLOCK_FLAG VITASURF_DATA_DIR "/noadblock"
#define VITASURF_NO_LOGINS_FLAG  VITASURF_DATA_DIR "/nologins"
/* there: hot script functions are made machine code (qjs_jit.c) */
#define VITASURF_JIT_FLAG        VITASURF_DATA_DIR "/jit"
#define VITASURF_REMOTE_FLAG VITASURF_DATA_DIR "/remote"
#define VITASURF_REMOTE_CMD VITASURF_DATA_DIR "/remote.cmd"
/* a file of this name has the browser try a content decryption module the
   user has put in cdm/ as it starts (vita/cdm/vita_cdm.c) */
#define VITASURF_CDM_TEST_FLAG VITASURF_DATA_DIR "/cdmtest"
/* a file of this name has that test write every call the module makes into
   VitaSurf, and what each returned, to cdm/trace.txt (vita/cdm/cdm_trace.c) */
#define VITASURF_CDM_TRACE_FLAG VITASURF_DATA_DIR "/cdmtrace"
#define VITASURF_CDM_DIR VITASURF_DATA_DIR "/cdm"
#define VITASURF_CDM_TRACE VITASURF_CDM_DIR "/trace.txt"
#define VITASURF_CDM_MODULE VITASURF_CDM_DIR "/libwidevinecdm.so"
#define VITASURF_CA_BUNDLE    VITASURF_RES_DIR "/cacert.pem"
/* Intl.NumberFormat's locale data, from scripts/gen-intl-numbers.mjs */
#define VITASURF_INTL_PAK     VITASURF_RES_DIR "/intl.pak"

/* Persistence (phase 5): everything the user accumulates lives here. */
#define VITASURF_USER_CHOICES VITASURF_DATA_DIR "/Choices"

/**
 * Raise options that are too low to work, after both Choices files.
 *
 * A Choices file written by an earlier build is read after the bundled
 * one, so a value corrected in the bundle never reaches a device that
 * has been used. These are the ones where the old value stops a page
 * working rather than merely tuning it.
 */
void vita_options_floor(void);
#define VITASURF_URLS_PATH    VITASURF_DATA_DIR "/URLs"
#define VITASURF_COOKIES_PATH VITASURF_DATA_DIR "/Cookies"
#define VITASURF_BOOKMARKS_PATH VITASURF_DATA_DIR "/Bookmarks"
/* saved logins and form entries, encrypted (vita_logins.c); its test has
   its own */
#ifndef VITASURF_LOGINS_PATH
#define VITASURF_LOGINS_PATH    VITASURF_DATA_DIR "/logins"
#endif
#define VITASURF_BOOKMARKS_PAGE VITASURF_DATA_DIR "/bookmarks.html"
#define VITASURF_HISTORY_PAGE   VITASURF_DATA_DIR "/history.html"
/* Compiled JavaScript, kept between runs. See bc_load() in vita/js/qjs.c. */
#define VITASURF_JSCACHE_DIR    VITASURF_DATA_DIR "/jscache"
/* What sites store: localStorage and IndexedDB, one file per origin. */
#define VITASURF_STORAGE_DIR    VITASURF_DATA_DIR "/storage"
/* NetSurf's disc cache: fetched pages, scripts and images, kept across
 * runs. It costs memory card space rather than heap, which is the one
 * thing this machine has plenty of. */
#define VITASURF_DISCCACHE_DIR  VITASURF_DATA_DIR "/cache"
/* Turned off from the menu, and remembered here, so a raw load can be
 * timed against a cached one without reinstalling anything. */
#define VITASURF_NOCACHE_FLAG   VITASURF_DATA_DIR "/nocache"
#define VITASURF_DOWNLOADS_DIR  VITASURF_DATA_DIR "/downloads"
#define VITASURF_DOWNLOADS_PAGE VITASURF_DATA_DIR "/downloads.html"
/* The Log screen: the last page load's waterfall, and the log's tail. */
#define VITASURF_LOG_PAGE       VITASURF_DATA_DIR "/log.html"
/* The site test (vita/input/vita_sitetest.c): its list and its results. */
#define VITASURF_SITETEST_LIST  VITASURF_DATA_DIR "/sitetest.txt"
#define VITASURF_SITETEST_PAGE  VITASURF_DATA_DIR "/sitetest.html"
/* holds the URL of a FlareSolverr server, e.g. http://192.168.1.20:8191/v1 */
#define VITASURF_FLARESOLVERR_PATH VITASURF_DATA_DIR "/flaresolverr"
/* The same files as file: URLs NetSurf can open (the Vita file table maps
 * /ux0:/... back to ux0:/...). */
#define VITASURF_BOOKMARKS_URL "file:///ux0:/data/VitaSurf/bookmarks.html"
#define VITASURF_HISTORY_URL   "file:///ux0:/data/VitaSurf/history.html"
#define VITASURF_DOWNLOADS_URL "file:///ux0:/data/VitaSurf/downloads.html"
#define VITASURF_LOG_URL       "file:///ux0:/data/VitaSurf/log.html"
#define VITASURF_SITETEST_URL  "file:///ux0:/data/VitaSurf/sitetest.html"

/**
 * Initialise the platform: create the data directory, open the log,
 * redirect stderr and stdout into it, raise the clocks and initialise
 * SceAppUtil. Logs a self-test of the path and clock assumptions NetSurf
 * relies on.
 *
 * \return 0 on success, negative if the log could not be opened.
 */
int vita_platform_init(void);

/** Whether the console confirms with Circle and cancels with Cross. */
bool vita_confirm_is_circle(void);

/** Those buttons' names on this console, for the browser's own text. */
#define VITA_CONFIRM_NAME (vita_confirm_is_circle() ? "Circle" : "Cross")
#define VITA_CANCEL_NAME  (vita_confirm_is_circle() ? "Cross" : "Circle")

/** Tear down what vita_platform_init() set up and flush the log. */
void vita_platform_fini(void);

/**
 * Append a line to the log with a millisecond timestamp and flush it, so
 * the line survives a crash or a LiveArea kill.
 *
 * Never use %zu or other 64-bit format specifiers: this is a 32-bit target.
 */
void vita_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/** Log nothing while a private session is on. */
void vita_log_private(bool on);

/**
 * Push what has been logged out to the memory card.
 *
 * The log is buffered, because a write to the card costs about nine
 * milliseconds and logging every line straight through left nothing
 * for the frame. Anything that is about to stop the program calls
 * this, so what it logged on the way down is on the card.
 */
void vita_log_flush(void);

/**
 * Have each line of vita_log on the card as it is said, for finding what
 * stops the program with no crash dump; slow.
 */
void vita_log_sync(bool on);

/**
 * Log where the last run faulted, if it left word, and have a fault in this
 * one written down, if kubridge is there to give it to us.
 */
void vita_crash_init(void);

/**
 * Leave faults to the system: a thread with no stack left has none for the
 * handler to run on either.
 */
void vita_crash_leave(void);

/** Microseconds since the process started, for measuring a frame. */
unsigned long long vita_now_us(void);

/**
 * Whether Circle was pressed to stop the running script, clearing the
 * request. The surface's busy overlay (vita/surface/vita.c) sets it from
 * its own thread while the page has not given the screen back; the
 * script engine's interrupt check asks here.
 */
bool vita_busy_take_cancel(void);

/**
 * The script binding running now, by its C function name, or NULL when
 * none is (VitaSurf). Set on entry to every binding in vita/js/qjs.c and
 * cleared whenever script runs; the busy overlay reads it from its own
 * thread to say what a stall was spent in. Defined in the surface.
 */
extern const char *volatile vita_c_where;
/* What NetSurf or the script runner is doing when no binding is named:
 * layout, box building, a style sheet, drawing, script, promise jobs
 * (VitaSurf). Defined in NetSurf's utils/utils.c. */
extern const char *volatile vitasurf_phase __attribute__((weak));

/** Log free user, CDRAM and physically contiguous memory. */
void vita_log_memory(const char *what);

/**
 * Check newlib's free lists (VitaSurf): the free chunks they hold, or -1
 * once damage has been found and logged, after which it looks no more.
 * vita_heap_check_tick() runs it about once a second.
 */
int vita_heap_check(const char *what);
void vita_heap_check_tick(void);

/**
 * KB left in the newlib heap (VitaSurf). The heap is one block taken at
 * startup, so this is what every allocation still has to share: a new
 * JavaScript realm is refused when it is low rather than left half made.
 */
unsigned int vita_heap_free_kb(void);

/*
 * The newlib heap's size, and the user memory that was free when it was
 * taken (vita_heap.c): the heap is sized from that at startup, so a log
 * shows what the system gave and whether extended memory was granted.
 */
unsigned int vita_heap_size_kb(void);
unsigned int vita_heap_free_at_start_kb(void);
/** How much of the heap malloc has taken; from any thread, and locks nothing. */
unsigned int vita_heap_taken_kb(void);

/*
 * Memory for a content decryption module (vita_heap.c). The module runs
 * from blocks that are no part of the heap, and once the heap has taken
 * what is free at startup there is too little left for them, so while the
 * module test is on a block the module's span and a megabyte more is set
 * aside before the heap is taken: its memory, and a stretch of addresses
 * the loader lays the module out in (vita/cdm/elf_arm.c).
 * vita_heap_cdm_take() hands that block over once: its id, or 0 when none
 * is left. vita_heap_cdm_info() says what was set aside (0 KB for none),
 * and *error why not: 0 when none was asked for, -1 when the module could
 * not be read, else the kernel's error.
 */
int vita_heap_cdm_take(void **base, unsigned int *size);
void vita_heap_cdm_info(unsigned int *kb, int *error);

/**
 * Log which image formats registered a content handler. Call after
 * netsurf_init(), which is what registers them.
 */
void vita_log_image_decoders(void);

/**
 * Bring up SceNet and SceNetCtl (vita_net.c). Must run before NetSurf
 * initialises libcurl. Returns 0 on success; failure leaves the browser
 * usable for local pages only.
 */
int vita_net_init(void);

/** Log the connection state and address. */
void vita_net_log_state(void);

/** Shut networking down. */
void vita_net_fini(void);

/**
 * Read a whole file into a malloc()ed buffer with a trailing NUL that is
 * not counted in len. Returns 0 on success, -1 on failure.
 */
int vita_read_file(const char *path, char **data, size_t *len);

/**
 * fopen() with a buffer big enough to move a file in a few calls
 * (VitaSurf). newlib's stdio never asks the system for more than the
 * FILE's buffer holds, a kilobyte unless given one, and each request to
 * the memory card costs about a quarter of a millisecond: a 1 MB
 * localStorage file took 292 ms to read that way.
 */
FILE *vita_fopen_buffered(const char *path, const char *mode);

/**
 * The CA bundle parsed once and shared by every TLS connection (VitaSurf).
 *
 * libcurl's mbedTLS backend parses whatever CA bundle it is given inside
 * every connect, and the 121 certificates of ours take about 170 ms to
 * parse on the Vita: each HTTPS connection paid that before its
 * handshake began. The fetcher now gives libcurl a single certificate,
 * which costs nothing to parse, and puts this chain in its place from
 * CURLOPT_SSL_CTX_FUNCTION, which runs after libcurl has set its own.
 *
 * \param path       the bundle to share; loaded on the first call
 * \param first_pem  updated to the bundle's first certificate, PEM with
 *                   its NUL, for CURLOPT_CAINFO_BLOB
 * \param first_len  its length, the NUL included
 * \return 1 when the chain is ready, 0 when the bundle could not be
 *         read or parsed, or is not the one already loaded
 */
int vita_tls_ca_shared(const char *path, const char **first_pem,
		       size_t *first_len);

/**
 * Put the shared chain into an mbedtls_ssl_config, as the trust anchors
 * the peer's certificate is verified against.
 */
void vita_tls_ca_attach(void *mbedtls_ssl_config);

/**
 * Offer TLS 1.3's ChaCha20-Poly1305 and AES-128-GCM and not its other
 * suites, the TLS 1.2 ones as mbedTLS lists them (VitaSurf).
 *
 * The Vita's Cortex-A9 has no AES instructions, and in mbedTLS's C
 * ChaCha20-Poly1305 runs about 2.7 times as fast as AES-GCM: at Vita
 * speed AES-GCM holds an HTTPS download to a few MB/s on a link that
 * gives 12. mbedTLS offers ChaCha20 first, but a server built on
 * OpenSSL takes its own order, AES-256-GCM first, then ChaCha20; left
 * out of the offer, AES-256 cannot be chosen and ChaCha20 is. Every
 * TLS 1.3 server has AES-128-GCM. A server that refuses the offer
 * anyway gets mbedTLS's whole list on a second try (the fetcher keeps
 * which hosts need it).
 */
void vita_tls_lean_suites(void *mbedtls_ssl_config);

/**
 * Which cipher a TLS connection agreed (ssl, an mbedtls_ssl_context): 0 for
 * ChaCha20-Poly1305, 1 for AES, 2 for anything else; for the page
 * summary, which counts how many still end on AES (see
 * vita_tls_lean_suites()).
 */
int vita_tls_cipher_kind(const void *ssl);

/** True when the user created the verbose flag file in the data directory. */
int vita_verbose_requested(void);

/** Whether ad and tracking hosts are blocked (Settings, default on). */
bool vita_adblock_wanted(void);

/**
 * Whether the layout dump flag file is present.
 *
 * A page that comes out wrong on the device cannot be opened in a
 * debugger, so with this flag the boxes of each page it loads are
 * written to the log and can be read later.
 *
 * \return non-zero if the flag file is there
 */
int vita_layout_dump_requested(void);

/**
 * Whether images should be decoded on a thread of their own: yes unless
 * the nodecodethread flag file is there, so the two can be timed
 * against each other on the device without a rebuild.
 */
bool vita_decode_thread_wanted(void);

/**
 * Whether transfers are kept moving while a script runs (VitaSurf; see
 * fetch_curl_pump): yes unless the nopump flag file is there, read once,
 * so a page can be timed with and without on the device.
 */
bool vita_curl_pump_wanted(void);

/**
 * Whether curl runs on a thread of its own (VitaSurf; see
 * fetch_curl_net_main): yes unless the nonetthread flag file is there.
 * Asked as a fetch begins with no other in progress, so a page can be timed
 * both ways on the device.
 */
bool vita_net_thread_wanted(void);

/**
 * The switches kept as flag files in the data directory (VitaSurf), which
 * the Start menu's Settings turns on and off. The files are read once, at
 * startup, and all but one of the switches follow vita_flag_saved() from
 * then on. The module test runs as the browser starts, in memory set aside
 * before the heap is taken: this run's is vita_flag_at_start().
 */
enum vita_flag {
	VITA_FLAG_VERBOSE,		/**< verbose: a detailed log */
	VITA_FLAG_DUMP_LAYOUT,		/**< dumplayout: each page's boxes */
	VITA_FLAG_NO_DECODE_THREAD,	/**< nodecodethread */
	VITA_FLAG_NO_PUMP,		/**< nopump */
	VITA_FLAG_NO_NET_THREAD,	/**< nonetthread */
	VITA_FLAG_NO_GPU_VIDEO,		/**< nogpuvideo */
	VITA_FLAG_NO_RCVBUF,		/**< norcvbuf */
	VITA_FLAG_NETLOG,		/**< netlog: every request logged */
	VITA_FLAG_NOCACHE,		/**< nocache: the caches off */
	VITA_FLAG_CDM_TEST,		/**< cdmtest: try the user's CDM */
	VITA_FLAG_CDM_TRACE,		/**< cdmtrace: trace its calls */
	VITA_FLAG_REMOTE,		/**< remote: take commands from a file */
	VITA_FLAG_NO_ADBLOCK,		/**< noadblock: load ad/tracking hosts */
	VITA_FLAG_NO_LOGINS,		/**< nologins: keep no logins or entries */
	VITA_FLAG_JIT,			/**< jit: hot script made machine code */
	VITA_FLAG_COUNT
};

/** Whether a flag file is there now (as last saved). */
bool vita_flag_saved(enum vita_flag flag);

/** Whether a flag file was there when this run first looked. */
bool vita_flag_at_start(enum vita_flag flag);

/** Make or remove a flag file, and log it. */
void vita_flag_save(enum vita_flag flag, bool on);

/**
 * Whether every request is logged as it ends (VitaSurf; see
 * fetch_curl_netlog): only when the netlog flag file is there, read once,
 * as a browser's network panel or net-export is opened by the user.
 */
bool vita_netlog_wanted(void);

/** Whether video is drawn by the GPU over the page (no nogpuvideo flag). */
bool vita_gpu_video_wanted(void);

/**
 * Give a fetch's socket, just made and not yet connected, a receive
 * buffer of 128 KB where SceNet's own is smaller (VitaSurf), unless the
 * norcvbuf flag file is there. The first socket logs what it had and
 * what it was given.
 */
void vita_socket_tune(int fd);

/**
 * Called on each decode thread as it starts: the first goes on the
 * second core, the second on the third, both a little below the main
 * thread's priority. It must not log; the log is the main thread's.
 *
 * \param index Which decode thread, from 0.
 */
void vita_decode_thread_started(int index);

/**
 * Whether every fetch should ignore the caches.
 *
 * NetSurf reads this for each retrieval, so it takes effect on the next
 * page rather than the next run.
 */
bool vitasurf_cache_disabled(void);

/**
 * Put UTF-8 text on the console's clipboard as well (vita_clipboard.c),
 * when the system clipboard module could be loaded.
 */
void vita_clipboard_set(const char *text, size_t length);

/* The system language's tags, best first: "fr-FR,fr" (utils/utils.h) */
const char *vitasurf_languages(void);

/** Turn the caches off or on, and remember which across runs. */
void vitasurf_set_cache_disabled(bool off);

/**
 * The main thread's stack size in bytes, as the kernel reports it, or 0
 * before it has been measured. Not what was requested: --gc-sections can
 * drop the request and leave the runtime's own default behind, so
 * anything sized against the stack must use this.
 */
extern unsigned int vita_main_stack_bytes;

/**
 * NetSurf file operation table with Vita path translation (vita_file.c).
 * Installed into the framebuffer frontend's netsurf_table by
 * patches/0002-netsurf-vita-gui-hooks.patch.
 */
struct gui_file_table;
extern struct gui_file_table *vita_file_table;

/** A place the file browser (about:files) starts from. */
struct vita_file_root {
	const char *path;  /**< a folder, ending in a slash: "ux0:/" */
	const char *label; /**< what is there */
};

/**
 * The places the file browser lists first (vita_file.c): VitaSurf's own
 * folders, then each storage device that can be read now.
 *
 * 
eturn How many were written to roots, at most max.
 */
int vita_file_roots(struct vita_file_root *roots, int max);

/** NetSurf download table (vita_download.c): saves to the downloads dir. */
struct gui_download_table;
extern struct gui_download_table *vita_download_table;

/**
 * Poll the system event queue (vita_platform.c). Returns 1 once after the
 * application resumed from suspend, 0 otherwise. Cheap enough to call a
 * few times a second.
 */
int vita_platform_poll_resume(void);

struct nsurl;

/*
 * FlareSolverr client (vita_flaresolverr.c). The endpoint is NULL unless
 * the user created the flaresolverr file. vita_flaresolverr_start() asks
 * the server, on a thread of its own, to pass the Cloudflare check for
 * url; one request runs at a time. vita_flaresolverr_poll() is called from
 * the main thread until it stops answering RUNNING: PASSED means the
 * cookies and user agent have been stored. With either result it hands
 * back the URL asked for, which the caller unrefs.
 */
enum vita_flaresolverr_state {
	VITA_FLARESOLVERR_IDLE,
	VITA_FLARESOLVERR_RUNNING,
	VITA_FLARESOLVERR_PASSED,
	VITA_FLARESOLVERR_FAILED
};
const char *vita_flaresolverr_endpoint(void);
bool vita_flaresolverr_start(struct nsurl *url);
enum vita_flaresolverr_state vita_flaresolverr_poll(struct nsurl **url);

#endif
