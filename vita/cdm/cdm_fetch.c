/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * Getting the Widevine module from a Chrome OS recovery image (VitaSurf);
 * see cdm_fetch.h.
 *
 * The image is a disk: a GPT whose partition ROOT-A is the root
 * filesystem, ext2. Unpacked it is some 2.2 GB, which the card would
 * hold only at a cost and the zip can only be read forwards, so it is
 * read as a stream, a ring of the last 4 MB kept, and a read behind that
 * unpacks again from the start, as InputStream Helper's does. To keep
 * those passes few: the first pass keeps every inode table of the
 * filesystem in a file and looks for the module's directory entry by its
 * name (checked as a directory entry is laid out); the module's inode is
 * then read from that file, its indirect blocks or extent nodes in a pass
 * or two in the order they lie, and its blocks in one more. What comes
 * out must be a 32-bit ARM shared object, the one kind the Vita can run.
 */

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <curl/curl.h>
#include <mbedtls/sha1.h>
#include <mbedtls/version.h>
#if MBEDTLS_VERSION_MAJOR < 3
/* mbedTLS 2's names for what 3 calls these */
#define mbedtls_sha1_starts mbedtls_sha1_starts_ret
#define mbedtls_sha1_update mbedtls_sha1_update_ret
#define mbedtls_sha1_finish mbedtls_sha1_finish_ret
#endif
#include <zlib.h>

#ifdef __vita__
#include <psp2/appmgr.h>
#include <psp2/kernel/threadmgr.h>
#include "vita_dns.h"
#endif

#include "cdm_fetch.h"
#include "cdm_log.h"

#define MODULE_NAME "libwidevinecdm.so"
#define LIST_MAX (8u << 20)
#define RING (4u << 20)
#define CANDIDATES 8
#define RETRIES 8

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct cdm_fetch_status status;
static bool running, cancel;
/* the download holds no module this can use: no reason to keep it */
static bool image_useless;
/* something here went wrong (memory, the card), which says nothing about the
 * download: it was checked against the list's SHA-1, and is kept */
static bool local_trouble;
static char dir[200], list_url[512], ca_bundle[256], boards[96];

/* src into dst, cut to fit */
static void put(char *dst, size_t n, const char *src)
{
	size_t k = strlen(src);

	if (k >= n)
		k = n - 1;
	memcpy(dst, src, k);
	dst[k] = '\0';
}

/* ---- status ---- */
static void set_phase(enum cdm_fetch_phase p, uint64_t done, uint64_t total)
{
	pthread_mutex_lock(&lock);
	status.phase = p;
	status.done = done;
	status.total = total;
	pthread_mutex_unlock(&lock);
}

static void set_done(uint64_t done)
{
	pthread_mutex_lock(&lock);
	status.done = done;
	pthread_mutex_unlock(&lock);
}

static bool cancelled(void)
{
	return __atomic_load_n(&cancel, __ATOMIC_ACQUIRE);
}

static bool fail(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static bool fail(const char *fmt, ...)
{
	va_list ap;

	pthread_mutex_lock(&lock);
	va_start(ap, fmt);
	vsnprintf(status.why, sizeof(status.why), fmt, ap);
	va_end(ap);
	status.phase = cancelled() ? CDM_FETCH_CANCELLED : CDM_FETCH_FAILED;
	pthread_mutex_unlock(&lock);
	cdm_log("cdm: getting the module %s: %s",
		cancelled() ? "was stopped" : "failed", status.why);
	return false;
}

/* fail() for what is this end's doing, not the image's */
#define fail_here(...) (local_trouble = true, fail(__VA_ARGS__))

void cdm_fetch_get_status(struct cdm_fetch_status *out)
{
	pthread_mutex_lock(&lock);
	*out = status;
	pthread_mutex_unlock(&lock);
}

bool cdm_fetch_running(void)
{
	return __atomic_load_n(&running, __ATOMIC_ACQUIRE);
}

void cdm_fetch_cancel(void)
{
	__atomic_store_n(&cancel, true, __ATOMIC_RELEASE);
}

static void path_in(char *out, size_t n, const char *name)
{
	snprintf(out, n, "%s/%s", dir, name);
}

static unsigned int mb(uint64_t b)
{
	return (unsigned int)(b >> 20);
}

/* ---- HTTP ---- */
#ifdef __vita__
/* the host's address, looked up here: curl never looks one up itself */
static bool resolve_for(CURL *c, const char *url, struct curl_slist **res)
{
	char host[128];
	const char *p = strstr(url, "://"), *e;
	struct vita_dns_result r;
	char entry[200];
	const unsigned char *a = (const unsigned char *)&r.addr;
	int port = strncmp(url, "https", 5) == 0 ? 443 : 80;

	if (p == NULL)
		return false;
	p += 3;
	e = p + strcspn(p, ":/?#");
	if ((size_t)(e - p) >= sizeof(host))
		return false;
	memcpy(host, p, (size_t)(e - p));
	host[e - p] = '\0';
	if (*e == ':')
		port = atoi(e + 1);
	vita_dns_lookup(host, &r);
	if (r.status != VITA_DNS_OK) {
		cdm_log("cdm: %s could not be looked up (status %d)", host,
			r.status);
		return false;
	}
	/* the address is in network order: its bytes as they lie */
	snprintf(entry, sizeof(entry), "%s:%d:%u.%u.%u.%u", host, port,
		 a[0], a[1], a[2], a[3]);
	curl_slist_free_all(*res);
	*res = curl_slist_append(NULL, entry);
	curl_easy_setopt(c, CURLOPT_RESOLVE, *res);
	return true;
}
#endif

static int on_progress(void *p, curl_off_t dt, curl_off_t dn, curl_off_t ut,
		       curl_off_t un)
{
	(void)p; (void)dt; (void)dn; (void)ut; (void)un;
	return cancelled() ? 1 : 0;
}

struct sink {
	FILE *f;		/* a file, or */
	const char *path;	/* (its name) */
	char *mem;		/* memory */
	size_t len, cap;
	uint64_t got, base;	/* bytes written, and where they began */
	uint64_t limit;		/* the most the file is to be, or 0 */
	bool progress;
	/* the answer under way */
	CURL *c;
	bool begun;		/* its first bytes were looked at */
	bool drop;		/* a redirect's or an error's page */
	uint64_t range_at;	/* where Content-Range says it begins */
	const char *why;	/* why its bytes were refused */
	bool local;		/* they were, by the card */
};

/* where a 206 begins: "Content-Range: bytes A-B/TOTAL" */
static size_t on_header(char *d, size_t sz, size_t n, void *p)
{
	struct sink *s = p;
	size_t len = sz * n;
	char line[80];
	size_t k = len < sizeof(line) - 1 ? len : sizeof(line) - 1;

	memcpy(line, d, k);
	line[k] = '\0';
	if (strncasecmp(line, "Content-Range:", 14) == 0) {
		const char *v = line + 14;

		v += strspn(v, " \t");
		if (strncasecmp(v, "bytes", 5) == 0) {
			v += 5;
			v += strspn(v, " \t");
			s->range_at = strtoull(v, NULL, 10);
		}
	}
	return len;
}

/*
 * What an answer's first bytes are for. A redirect's or an error's page is
 * read and dropped: it had gone into the file, and the image after it. A
 * server that does not know ranges sends the whole file again, which then
 * takes the place of what there was.
 */
static bool answer_begins(struct sink *s)
{
	long code = 0;

	s->begun = true;
	curl_easy_getinfo(s->c, CURLINFO_RESPONSE_CODE, &code);
	s->drop = code != 200 && code != 206;
	if (s->drop || s->f == NULL || s->base == 0)
		return true;
	if (code == 206) {
		if (s->range_at != s->base) {
			s->why = "the server sent another part than was asked "
				"for";
			return false;
		}
		return true;
	}
	cdm_log("cdm: the server sends the whole image, not the rest of it; "
		"taking it from the start");
	s->f = freopen(s->path, "wb", s->f);
	if (s->f == NULL) {
		s->why = "the download could not be written";
		s->local = true;
		return false;
	}
	setvbuf(s->f, NULL, _IOFBF, 1u << 20);
	s->base = 0;
	s->got = 0;
	return true;
}

static size_t on_data(char *d, size_t sz, size_t n, void *p)
{
	struct sink *s = p;
	size_t len = sz * n;

	if (!s->begun && !answer_begins(s))
		return 0;
	if (s->drop)
		return len;
	if (s->limit != 0 && s->base + s->got + len > s->limit) {
		s->why = "the server sent more than the list says there is";
		return 0;
	}
	if (s->path != NULL) {
		if (fwrite(d, 1, len, s->f) != len) {
			s->why = "the download could not be written: the card "
				"may be full";
			s->local = true;
			return 0;
		}
	} else {
		if (s->len + len > s->cap)
			return 0;
		memcpy(s->mem + s->len, d, len);
		s->len += len;
	}
	s->got += len;
	if (s->progress)
		set_done(s->base + s->got);
	return len;
}

/*
 * A GET, following up to five redirects itself (each host looked up
 * here), from byte `from` where that is not 0.
 *
 * \return the final status, or 0 when nothing was had
 */
static long http_get(const char *url, struct sink *s, uint64_t from,
		     char *err, size_t errlen)
{
	char where[1024];
	long code = 0;
	int hop;

	put(where, sizeof(where), url);
	for (hop = 0; hop < 6; hop++) {
		CURL *c = curl_easy_init();
		struct curl_slist *res = NULL;
		CURLcode rc;
		char *loc = NULL;

		if (c == NULL) {
			snprintf(err, errlen, "no curl handle");
			return 0;
		}
		curl_easy_setopt(c, CURLOPT_URL, where);
		curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
		curl_easy_setopt(c, CURLOPT_WRITEDATA, s);
		curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_header);
		curl_easy_setopt(c, CURLOPT_HEADERDATA, s);
		s->c = c;
		s->begun = s->drop = false;
		s->range_at = 0;
		curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
		curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 20L);
		/* a stall, not a slow line, ends a transfer */
		curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 512L);
		curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 60L);
		curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
		curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, on_progress);
		curl_easy_setopt(c, CURLOPT_USERAGENT, "VitaSurf");
		if (ca_bundle[0])
			curl_easy_setopt(c, CURLOPT_CAINFO, ca_bundle);
		if (from > 0) {
			/* not CURLOPT_RESUME_FROM: curl then refuses a server
			 * that sends the whole file, before its first byte */
			char range[24];
			size_t k = sizeof(range) - 1;
			uint64_t at = from;

			/* by hand: the Vita's printf prints 64 bits wrong */
			range[k] = '\0';
			range[--k] = '-';
			do
				range[--k] = (char)('0' + (int)(at % 10));
			while ((at /= 10) != 0);
			curl_easy_setopt(c, CURLOPT_RANGE, range + k);
		}
#ifdef __vita__
		if (!resolve_for(c, where, &res)) {
			curl_easy_cleanup(c);
			snprintf(err, errlen, "the host could not be looked up");
			return 0;
		}
#endif
		rc = curl_easy_perform(c);
		curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
		if (rc == CURLE_OK && code >= 300 && code < 400 &&
		    curl_easy_getinfo(c, CURLINFO_REDIRECT_URL, &loc) == CURLE_OK &&
		    loc != NULL) {
			put(where, sizeof(where), loc);
			curl_easy_cleanup(c);
			curl_slist_free_all(res);
			continue;
		}
		if (rc != CURLE_OK)
			snprintf(err, errlen, "%s", s->why ? s->why :
				 curl_easy_strerror(rc));
		curl_easy_cleanup(c);
		curl_slist_free_all(res);
		return rc == CURLE_OK ? code : (code ? -code : 0);
	}
	snprintf(err, errlen, "too many redirects");
	return 0;
}

/* ---- Google's list ---- */
struct image {
	char file[128], url[512], sha1[48], version[24], board[16];
	uint64_t zipsize;
};

/* a string value at p (after its opening quote); its end in *end */
static void json_string(const char *p, char *out, size_t n, const char **end)
{
	size_t k = 0;

	while (*p && *p != '"') {
		char ch = *p++;

		if (ch == '\\' && *p)
			ch = *p++;
		if (k + 1 < n)
			out[k++] = ch;
	}
	out[k] = '\0';
	*end = *p ? p + 1 : p;
}

/* each object of the list's top-level array, its flat fields read */
static const char *json_next_image(const char *p, struct image *im)
{
	int depth = 0;

	memset(im, 0, sizeof(*im));
	while (*p && *p != '{')
		p++;
	if (!*p)
		return NULL;
	for (; *p; p++) {
		if (*p == '{' || *p == '[') {
			depth++;
		} else if (*p == '}' || *p == ']') {
			if (--depth == 0)
				return p + 1;
		} else if (*p == '"' && depth == 1) {
			char key[32], val[512];
			const char *e;

			json_string(p + 1, key, sizeof(key), &e);
			while (*e == ' ' || *e == '\t' || *e == '\n' || *e == '\r')
				e++;
			if (*e != ':') {
				p = e - 1;
				continue;
			}
			e++;
			while (*e == ' ' || *e == '\t' || *e == '\n' || *e == '\r')
				e++;
			if (*e == '"') {
				json_string(e + 1, val, sizeof(val), &e);
			} else {
				size_t k = 0;

				while (*e && *e != ',' && *e != '}' && *e != ']' &&
				       k + 1 < sizeof(val))
					val[k++] = *e++;
				val[k] = '\0';
			}
			if (strcmp(key, "file") == 0)
				put(im->file, sizeof(im->file), val);
			else if (strcmp(key, "url") == 0)
				put(im->url, sizeof(im->url), val);
			else if (strcmp(key, "sha1") == 0)
				put(im->sha1, sizeof(im->sha1), val);
			else if (strcmp(key, "version") == 0)
				put(im->version, sizeof(im->version), val);
			else if (strcmp(key, "zipfilesize") == 0)
				im->zipsize = strtoull(val, NULL, 10);
			p = e - 1;
		}
	}
	return NULL;
}

static int version_cmp(const char *a, const char *b)
{
	while (*a || *b) {
		unsigned long x = strtoul(a, (char **)&a, 10);
		unsigned long y = strtoul(b, (char **)&b, 10);

		if (x != y)
			return x < y ? -1 : 1;
		if (*a == '.')
			a++;
		if (*b == '.')
			b++;
		if (!*a && !*b)
			break;
		if (!*a || !*b)
			return *a ? 1 : -1;
	}
	return 0;
}

static bool board_wanted(const char *board)
{
	char list[96];
	char *tok, *save = NULL;

	put(list, sizeof(list), boards);
	for (tok = strtok_r(list, ",", &save); tok; tok = strtok_r(NULL, ",", &save))
		if (strcmp(tok, board) == 0)
			return true;
	return false;
}

/* the newest image of a wanted board, and of those the smallest, as
 * InputStream Helper chooses */
static bool choose_image(struct image *best)
{
	struct sink s;
	char err[128] = "";
	const char *p;
	struct image im;
	bool have = false;
	long code;

	memset(&s, 0, sizeof(s));
	s.mem = malloc(LIST_MAX + 1);
	s.cap = LIST_MAX;
	if (s.mem == NULL)
		return fail_here("no memory for the list");
	set_phase(CDM_FETCH_LIST, 0, 0);
	cdm_log("cdm: reading Google's list of Chrome OS recovery images");
	code = http_get(list_url, &s, 0, err, sizeof(err));
	if (code != 200) {
		free(s.mem);
		return fail("the list of images could not be read (%s, %ld)",
			    code ? "status" : err, code);
	}
	s.mem[s.len] = '\0';
	for (p = s.mem; p && (p = json_next_image(p, &im)) != NULL;) {
		char parts[128], *tok, *save = NULL;
		int i;

		put(parts, sizeof(parts), im.file);
		tok = strtok_r(parts, "_", &save);
		for (i = 0; tok && i < 2; i++)
			tok = strtok_r(NULL, "_", &save);
		if (tok == NULL || !board_wanted(tok) || !im.url[0] ||
		    !im.zipsize)
			continue;
		put(im.board, sizeof(im.board), tok);
		if (!have || version_cmp(im.version, best->version) > 0 ||
		    (version_cmp(im.version, best->version) == 0 &&
		     im.zipsize < best->zipsize)) {
			*best = im;
			have = true;
		}
	}
	free(s.mem);
	if (!have)
		return fail("Google's list has no image of a 32-bit ARM "
			    "Chromebook (%s)", boards);
	cdm_log("cdm: the image chosen: %s, Chrome OS %s, %u MB", best->board,
		best->version, mb(best->zipsize));
	pthread_mutex_lock(&lock);
	put(status.board, sizeof(status.board), best->board);
	put(status.version, sizeof(status.version), best->version);
	pthread_mutex_unlock(&lock);
	return true;
}

/* ---- the download ---- */
static uint64_t file_size(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 ? (uint64_t)st.st_size : 0;
}

/* false where it was stopped or the file could not all be read */
static bool sha1_of(const char *path, uint64_t size, char hex[41])
{
	mbedtls_sha1_context ctx;
	unsigned char digest[20];
	unsigned char *buf = malloc(1u << 20);
	FILE *f = fopen(path, "rb");
	uint64_t done = 0;
	int i;

	if (buf == NULL || f == NULL) {
		free(buf);
		if (f)
			fclose(f);
		return false;
	}
	set_phase(CDM_FETCH_VERIFY, 0, size);
	mbedtls_sha1_init(&ctx);
	mbedtls_sha1_starts(&ctx);
	for (;;) {
		size_t n = fread(buf, 1, 1u << 20, f);

		if (n == 0)
			break;
		mbedtls_sha1_update(&ctx, buf, n);
		done += n;
		set_done(done);
		if (cancelled())
			break;
	}
	mbedtls_sha1_finish(&ctx, digest);
	mbedtls_sha1_free(&ctx);
	fclose(f);
	free(buf);
	for (i = 0; i < 20; i++)
		snprintf(hex + 2 * i, 3, "%02x", digest[i]);
	return !cancelled() && done == size;
}

static bool download(const struct image *im, const char *zip)
{
	char part[320], marker[300], err[128] = "", hex[41];
	uint64_t have;
	FILE *mf;
	int tries;

	snprintf(part, sizeof(part), "%s.part", zip);
	path_in(marker, sizeof(marker), "recovery.sha1");
	/* a download of this image already finished, or under way */
	mf = fopen(marker, "rb");
	if (mf != NULL) {
		char was[48] = "";

		if (fgets(was, sizeof(was), mf) == NULL)
			was[0] = '\0';
		fclose(mf);
		was[strcspn(was, "\r\n")] = '\0';
		if (strcmp(was, im->sha1) != 0) {
			remove(zip);
			remove(part);
		}
	}
	mf = fopen(marker, "wb");
	if (mf != NULL) {
		fprintf(mf, "%s\n", im->sha1);
		fclose(mf);
	}
	if (file_size(zip) == im->zipsize) {
		cdm_log("cdm: the image was downloaded before");
		return true;
	}
	/* more than the image: not a part of it */
	if (file_size(part) > im->zipsize)
		remove(part);
#ifdef __vita__
	{
		uint64_t max = 0, free_b = 0, need;

		need = im->zipsize - file_size(part) + (100u << 20);
		if (sceAppMgrGetDevInfo("ux0:", &max, &free_b) >= 0 &&
		    free_b < need)
			return fail("ux0: has %u MB free and the image needs %u "
				    "MB more", mb(free_b), mb(need));
	}
#endif
	for (tries = 0; tries < RETRIES; tries++) {
		struct sink s;
		long code;
		FILE *f;

		if (cancelled())
			return fail("stopped while downloading");
		have = file_size(part);
		if (have == im->zipsize)
			break;
		f = fopen(part, have ? "ab" : "wb");
		if (f == NULL)
			return fail_here("%s could not be written", part);
		setvbuf(f, NULL, _IOFBF, 1u << 20);
		memset(&s, 0, sizeof(s));
		s.f = f;
		s.path = part;
		s.limit = im->zipsize;
		s.base = have;
		s.progress = true;
		set_phase(CDM_FETCH_DOWNLOAD, have, im->zipsize);
		cdm_log("cdm: downloading the image from %u MB of %u MB",
			mb(have), mb(im->zipsize));
		err[0] = '\0';
		code = http_get(im->url, &s, have, err, sizeof(err));
		if (s.f != NULL && fclose(s.f) != 0 && !s.local) {
			snprintf(err, sizeof(err), "%s", "the download could "
				 "not be written: the card may be full");
			s.local = true;
		}
		if (s.local)
			return fail_here("%s", err);
		if (code == 416) {
			remove(part);
			continue;
		}
		if (code != 200 && code != 206) {
			cdm_log("cdm: the download stopped at %u MB (%s, status "
				"%ld); trying again", mb(s.base + s.got),
				err[0] ? err : "-", code < 0 ? -code : code);
#ifdef __vita__
			sceKernelDelayThread(3000000);
#else
			sleep(1);
#endif
			continue;
		}
		if (file_size(part) == im->zipsize)
			break;
	}
	if (file_size(part) != im->zipsize)
		return fail("the download did not complete after %d tries; "
			    "asking again resumes it", RETRIES);
	if (!sha1_of(part, im->zipsize, hex))
		return cancelled() ? fail("stopped while checking the image") :
			fail_here("the download could not be read to check it");
	if (strcmp(hex, im->sha1) != 0) {
		remove(part);
		return fail("the image's SHA-1 is %.12s..., not the list's "
			    "%.12s...; it was deleted", hex, im->sha1);
	}
	remove(zip);
	if (rename(part, zip) != 0)
		return fail_here("the image could not be renamed");
	cdm_log("cdm: the image is downloaded and its SHA-1 is the list's");
	return true;
}

/* ---- reading the image inside the zip, as a stream ---- */
struct img {
	FILE *f;
	long data_off;
	uint64_t comp, size;	/* compressed and full sizes */
	z_stream z;
	bool zinit;
	unsigned char *in, *ring;
	uint64_t pos;		/* bytes unpacked so far */
	unsigned int passes;
};

static uint16_t le16(const unsigned char *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const unsigned char *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
		(uint32_t)p[3] << 24;
}
static uint64_t le64(const unsigned char *p)
{
	return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32;
}

/* the one member of the zip: where its data starts, and its sizes */
static bool zip_open(struct img *im, const char *path)
{
	unsigned char *tail;
	long size, at, tail_len;
	unsigned char cd[46], lh[30];
	uint64_t local;
	int i;

	im->f = fopen(path, "rb");
	if (im->f == NULL)
		return fail_here("the image could not be opened");
	fseek(im->f, 0, SEEK_END);
	size = ftell(im->f);
	if (size < 22)
		return fail("the zip is too short");
	tail_len = size < 70000 ? size : 70000;
	tail = malloc((size_t)tail_len);
	if (tail == NULL)
		return fail_here("no memory to read the zip");
	fseek(im->f, size - tail_len, SEEK_SET);
	if (fread(tail, 1, (size_t)tail_len, im->f) != (size_t)tail_len) {
		free(tail);
		return fail_here("the zip's end could not be read");
	}
	for (i = (int)tail_len - 22; i >= 0; i--)
		if (le32(tail + i) == 0x06054b50u)
			break;
	if (i < 0) {
		free(tail);
		return fail("the zip has no end record");
	}
	at = (long)le32(tail + i + 16);
	free(tail);
	fseek(im->f, at, SEEK_SET);
	if (fread(cd, 1, 46, im->f) != 46 || le32(cd) != 0x02014b50u)
		return fail("the zip's directory could not be read");
	im->comp = le32(cd + 20);
	im->size = le32(cd + 24);
	local = le32(cd + 42);
	if (le16(cd + 10) != 8)
		return fail("the image is not deflated (method %u)", le16(cd + 10));
	/* zip64: the sizes in the extra field */
	if (im->comp == 0xffffffffu || im->size == 0xffffffffu) {
		unsigned int nlen = le16(cd + 28), xlen = le16(cd + 30), k;
		unsigned char *x = malloc(nlen + xlen);

		if (x == NULL || fread(x, 1, nlen + xlen, im->f) != nlen + xlen) {
			free(x);
			return fail("the zip's extra field could not be read");
		}
		for (k = nlen; k + 4 <= nlen + xlen;) {
			unsigned int id = le16(x + k), len = le16(x + k + 2);
			unsigned int o = k + 4;

			unsigned int e = o + len < nlen + xlen ? o + len :
				nlen + xlen;

			if (id == 1) {
				if (im->size == 0xffffffffu && o + 8 <= e) {
					im->size = le64(x + o);
					o += 8;
				}
				if (im->comp == 0xffffffffu && o + 8 <= e) {
					im->comp = le64(x + o);
					o += 8;
				}
				if (local == 0xffffffffu && o + 8 <= e)
					local = le64(x + o);
			}
			k += 4 + len;
		}
		free(x);
	}
	fseek(im->f, (long)local, SEEK_SET);
	if (fread(lh, 1, 30, im->f) != 30 || le32(lh) != 0x04034b50u)
		return fail("the zip's member could not be read");
	im->data_off = (long)local + 30 + le16(lh + 26) + le16(lh + 28);
	im->in = malloc(1u << 18);
	im->ring = malloc(RING);
	if (im->in == NULL || im->ring == NULL)
		return fail_here("no memory to unpack the image");
	cdm_log("cdm: the image is %u MB unpacked", mb(im->size));
	return true;
}

static bool img_restart(struct img *im)
{
	if (im->zinit)
		inflateEnd(&im->z);
	memset(&im->z, 0, sizeof(im->z));
	if (inflateInit2(&im->z, -MAX_WBITS) != Z_OK) {
		local_trouble = true;
		return false;
	}
	im->zinit = true;
	fseek(im->f, im->data_off, SEEK_SET);
	im->pos = 0;
	im->passes++;
	pthread_mutex_lock(&lock);
	status.pass = im->passes;
	pthread_mutex_unlock(&lock);
	if (im->passes > 1)
		cdm_log("cdm: unpacking the image again from its start (pass %u)",
			im->passes);
	return true;
}

/* unpack up to `want` more bytes into the ring; false at the end or on an
 * error */
static bool img_produce(struct img *im, size_t want)
{
	size_t at = (size_t)(im->pos % RING), room = RING - at;
	int r;

	if (room > want)
		room = want;
	im->z.next_out = im->ring + at;
	im->z.avail_out = (uInt)room;
	while (im->z.avail_out > 0) {
		if (im->z.avail_in == 0) {
			size_t n = fread(im->in, 1, 1u << 18, im->f);

			if (n == 0) {
				/* the card, not the image: it was whole */
				local_trouble |= ferror(im->f) != 0;
				break;
			}
			im->z.next_in = im->in;
			im->z.avail_in = (uInt)n;
		}
		r = inflate(&im->z, Z_NO_FLUSH);
		if (r == Z_STREAM_END)
			break;
		if (r != Z_OK) {
			local_trouble |= r == Z_MEM_ERROR;
			return false;
		}
	}
	room -= im->z.avail_out;
	im->pos += room;
	return room > 0;
}

/* bytes [off, off+len) of the image, len no more than the ring */
static bool img_read(struct img *im, uint64_t off, void *dst, size_t len)
{
	uint64_t kept = im->pos < RING ? im->pos : RING;

	if (!im->zinit || off < im->pos - kept)
		if (!img_restart(im))
			return false;
	while (im->pos < off + len) {
		if (cancelled() || !img_produce(im, (size_t)(off + len - im->pos) +
						 (1u << 20)))
			return false;
		set_done(im->pos);
	}
	{
		size_t a = (size_t)(off % RING), first = RING - a;

		if (first > len)
			first = len;
		memcpy(dst, im->ring + a, first);
		memcpy((unsigned char *)dst + first, im->ring, len - first);
	}
	return true;
}

/* ---- the filesystem ---- */
struct fs {
	struct img *im;
	uint64_t part, part_end;
	uint32_t bs, inodes, ipg, isz, groups, first_ino;
	uint32_t *itable;	/* each group's inode table, a block number */
	bool extents;
	FILE *inodes_file;	/* every inode table, kept by the first pass */
	char inodes_path[300];
	uint32_t cand[CANDIDATES];
	unsigned int ncand;
	unsigned char scan_tail[64];
	size_t scan_tail_len;
	uint64_t scan_tail_at;
};

static bool fs_open(struct fs *fs)
{
	unsigned char b[512], sb[1024], name[72];
	uint64_t entries;
	uint32_t n, esz, i, gd_block, k;

	if (!img_read(fs->im, 512, b, 512) || memcmp(b, "EFI PART", 8) != 0)
		return fail("the image has no GPT");
	entries = le64(b + 72) * 512;
	n = le32(b + 80);
	esz = le32(b + 84);
	if (esz != 128 || n > 256)
		return fail("the image's partition table is not as expected");
	for (i = 0; i < n; i++) {
		unsigned char e[128];

		if (!img_read(fs->im, entries + (uint64_t)i * esz, e, esz))
			return fail("the partition table could not be read");
		for (k = 0; k < 36; k++)
			name[k] = e[56 + 2 * k];
		name[36] = '\0';
		if (strcmp((char *)name, "ROOT-A") == 0) {
			fs->part = le64(e + 32) * 512;
			fs->part_end = (le64(e + 40) + 1) * 512;
			break;
		}
	}
	if (fs->part == 0)
		return fail("the image has no ROOT-A partition");
	if (!img_read(fs->im, fs->part + 1024, sb, 1024) || le16(sb + 56) != 0xef53)
		return fail("ROOT-A is not an ext2 filesystem");
	fs->inodes = le32(sb);
	fs->bs = le32(sb + 24) <= 6 ? 1024u << le32(sb + 24) : 0;
	fs->ipg = le32(sb + 40);
	fs->isz = le32(sb + 76) == 0 ? 128 : le16(sb + 88);
	fs->first_ino = le32(sb + 76) == 0 ? 11 : le32(sb + 84);
	fs->extents = (le32(sb + 96) & 0x40u) != 0;
	if (le32(sb + 96) & 0x80u)
		return fail("ROOT-A uses 64-bit block numbers, which this does "
			    "not read");
	if (fs->bs < 1024 || fs->bs > 65536 || fs->ipg == 0 || fs->isz < 128)
		return fail("ROOT-A's superblock is not as expected");
	fs->groups = fs->inodes / fs->ipg + (fs->inodes % fs->ipg != 0);
	if (fs->groups == 0 || fs->groups > 65536)
		return fail("ROOT-A's superblock is not as expected");
	fs->itable = calloc(fs->groups, sizeof(uint32_t));
	if (fs->itable == NULL)
		return fail_here("no memory for the filesystem");
	gd_block = fs->bs == 1024 ? 2 : 1;
	for (i = 0; i < fs->groups; i++) {
		unsigned char gd[32];

		if (!img_read(fs->im, fs->part + (uint64_t)gd_block * fs->bs +
			      (uint64_t)i * 32, gd, 32))
			return fail("ROOT-A's group descriptors could not be read");
		fs->itable[i] = le32(gd + 8);
	}
	cdm_log("cdm: ROOT-A is %u MB of %u-byte blocks, %u inodes in %u groups%s",
		mb(fs->part_end - fs->part), (unsigned int)fs->bs,
		(unsigned int)fs->inodes, (unsigned int)fs->groups,
		fs->extents ? ", with extents" : "");
	return true;
}

/* the first pass: keep the inode tables, look for the module's entry */
static void scan_entry(struct fs *fs, const unsigned char *d, size_t n,
		       uint64_t at)
{
	static const char *names[2] = { MODULE_NAME, MODULE_NAME "#new" };
	unsigned int w;

	for (w = 0; w < 2; w++) {
		size_t nl = strlen(names[w]);
		const unsigned char *p = d, *end = d + n;

		while (p + nl <= end &&
		       (p = memchr(p, 'l', (size_t)(end - p - nl + 1))) != NULL) {
			size_t i = (size_t)(p - d);

			if (memcmp(p, names[w], nl) == 0 && i >= 8) {
				const unsigned char *e = p - 8;
				uint32_t ino = le32(e);
				uint16_t rec = le16(e + 4);

				if (e[6] == nl && (e[7] == 1 || e[7] == 0) &&
				    ino >= fs->first_ino && ino <= fs->inodes &&
				    rec >= 8 + nl && rec % 4 == 0 && rec <= fs->bs &&
				    at + i >= fs->part && fs->ncand < CANDIDATES) {
					unsigned int k;
					bool seen = false;

					for (k = 0; k < fs->ncand; k++)
						seen |= fs->cand[k] == ino;
					if (!seen) {
						fs->cand[fs->ncand++] = ino;
						cdm_log("cdm: a directory entry %s, "
							"inode %u", names[w],
							(unsigned int)ino);
					}
				}
			}
			p++;
		}
	}
}

static bool first_pass(struct fs *fs)
{
	uint64_t pos, end = fs->part_end;
	unsigned char *buf = malloc(1u << 20);
	uint64_t table_bytes = (uint64_t)fs->ipg * fs->isz;
	uint32_t g = 0;

	path_in(fs->inodes_path, sizeof(fs->inodes_path), "inodes.tmp");
	fs->inodes_file = fopen(fs->inodes_path, "w+b");
	if (buf == NULL || fs->inodes_file == NULL) {
		free(buf);
		return fail_here("the inode tables could not be kept");
	}
	setvbuf(fs->inodes_file, NULL, _IOFBF, 1u << 18);
	cdm_log("cdm: the first pass over ROOT-A: its inode tables (%u MB) "
		"and the module's directory entry",
		mb(table_bytes * fs->groups));
	for (pos = fs->part; pos < end;) {
		size_t n = (size_t)(end - pos < (1u << 20) ? end - pos : (1u << 20));
		unsigned char *scan;
		size_t scan_n;

		if (!img_read(fs->im, pos, buf, n)) {
			free(buf);
			if (cancelled())
				return fail("stopped while unpacking");
			return fail("the image could not be unpacked");
		}
		/* the inode tables that lie in what came */
		while (g < fs->groups) {
			uint64_t ts = fs->part + (uint64_t)fs->itable[g] * fs->bs;
			uint64_t te = ts + table_bytes, a, b;

			if (ts >= pos + n)
				break;
			a = ts > pos ? ts : pos;
			b = te < pos + n ? te : pos + n;
			if (b > a) {
				if (fseek(fs->inodes_file, (long)((uint64_t)g *
				      table_bytes + (a - ts)), SEEK_SET) != 0 ||
				    fwrite(buf + (a - pos), 1, (size_t)(b - a),
				       fs->inodes_file) != (size_t)(b - a)) {
					free(buf);
					return fail_here("the inode tables could "
						"not be written: the card may "
						"be full");
				}
			}
			if (te <= pos + n)
				g++;
			else
				break;
		}
		/* the entry, with what ended the last piece before it */
		scan_n = fs->scan_tail_len + n;
		scan = malloc(scan_n);
		if (scan == NULL) {
			free(buf);
			return fail_here("no memory to look through the image");
		}
		memcpy(scan, fs->scan_tail, fs->scan_tail_len);
		memcpy(scan + fs->scan_tail_len, buf, n);
		scan_entry(fs, scan, scan_n, pos - fs->scan_tail_len);
		free(scan);
		fs->scan_tail_len = n < sizeof(fs->scan_tail) ? n : sizeof(fs->scan_tail);
		memcpy(fs->scan_tail, buf + n - fs->scan_tail_len, fs->scan_tail_len);
		pos += n;
	}
	free(buf);
	if (fflush(fs->inodes_file) != 0)
		return fail_here("the inode tables could not be written: the "
				 "card may be full");
	if (g < fs->groups)
		cdm_log("cdm: %u inode tables lay outside ROOT-A's blocks",
			(unsigned int)(fs->groups - g));
	if (fs->ncand == 0)
		return fail("the image has no %s", MODULE_NAME);
	return true;
}

static bool inode_get(struct fs *fs, uint32_t ino, unsigned char *out)
{
	uint64_t at = (uint64_t)(ino - 1) / fs->ipg * fs->ipg * fs->isz +
		(uint64_t)((ino - 1) % fs->ipg) * fs->isz;

	fseek(fs->inodes_file, (long)at, SEEK_SET);
	return fread(out, 1, 128, fs->inodes_file) == 128;
}

/* ---- the file's blocks ---- */
struct want {
	uint64_t disk;		/* the block's number */
	uint64_t fileblk;	/* for data: its place in the file */
	int kind;		/* 0 data, 1-3 indirect of that depth, 4 an
				   extent node */
};

struct wants {
	struct want *w;
	size_t n, cap;
};

static bool want_add(struct wants *ws, uint64_t disk, uint64_t fileblk, int kind)
{
	if (ws->n == ws->cap) {
		size_t cap = ws->cap ? ws->cap * 2 : 256;
		struct want *w = realloc(ws->w, cap * sizeof(*w));

		if (w == NULL) {
			local_trouble = true;
			return false;
		}
		ws->w = w;
		ws->cap = cap;
	}
	ws->w[ws->n].disk = disk;
	ws->w[ws->n].fileblk = fileblk;
	ws->w[ws->n].kind = kind;
	ws->n++;
	return true;
}

/* an extent node's entries: leaves are data, indexes more nodes */
static bool extent_node(struct wants *next, struct wants *data,
			const unsigned char *n, size_t room, uint64_t nblocks)
{
	unsigned int entries, depth, i;

	if (le16(n) != 0xf30a)
		return false;
	entries = le16(n + 2);
	depth = le16(n + 6);
	if (12 + (size_t)entries * 12 > room)
		return false;
	for (i = 0; i < entries; i++) {
		const unsigned char *e = n + 12 + i * 12;

		if (depth == 0) {
			uint32_t lblk = le32(e);
			unsigned int len = le16(e + 4), k;
			uint64_t start = (uint64_t)le16(e + 6) << 32 | le32(e + 8);

			if (len > 32768)
				len = 0;	/* an unwritten extent reads as 0 */
			for (k = 0; k < len && lblk + k < nblocks; k++)
				if (!want_add(data, start + k, lblk + k, 0))
					return false;
		} else {
			uint64_t child = (uint64_t)le16(e + 8) << 32 | le32(e + 4);

			if (!want_add(next, child, 0, 4))
				return false;
		}
	}
	return true;
}

/* Take a file out of the image: false where it is not the module, or, with
 * local_trouble set, where it could not all be written. */
static bool extract(struct fs *fs, uint32_t ino, const char *out_path,
		    bool *arm32)
{
	unsigned char inode[128], *blk;
	uint32_t mode, flags;
	uint64_t size, nblocks;
	struct wants meta = { NULL, 0, 0 }, data = { NULL, 0, 0 };
	uint32_t per = fs->bs / 4;
	FILE *out;
	size_t i;
	bool ok = false, failed = false;

	*arm32 = false;
	if (!inode_get(fs, ino, inode)) {
		local_trouble |= ferror(fs->inodes_file) != 0;
		return false;
	}
	mode = le16(inode);
	size = le32(inode + 4) | (uint64_t)le32(inode + 108) << 32;
	flags = le32(inode + 32);
	if ((mode & 0xf000u) != 0x8000u || size < 4096 || size > (64u << 20)) {
		cdm_log("cdm: inode %u is not the module (mode 0%o, %u bytes)",
			(unsigned int)ino, (unsigned int)mode,
			(unsigned int)size);
		return false;
	}
	nblocks = (size + fs->bs - 1) / fs->bs;
	cdm_log("cdm: inode %u: a file of %u KB", (unsigned int)ino,
		(unsigned int)(size >> 10));
	if (flags & 0x80000u) {
		if (!extent_node(&meta, &data, inode + 40, 60, nblocks))
			goto done;
	} else {
		for (i = 0; i < 12 && i < nblocks; i++)
			if (le32(inode + 40 + 4 * i) &&
			    !want_add(&data, le32(inode + 40 + 4 * i), i, 0))
				goto done;
		if ((nblocks > 12 && le32(inode + 88) &&
		     !want_add(&meta, le32(inode + 88), 12, 1)) ||
		    (nblocks > 12 + per && le32(inode + 92) &&
		     !want_add(&meta, le32(inode + 92), 12 + per, 2)) ||
		    (nblocks > 12 + per + (uint64_t)per * per &&
		     le32(inode + 96) && !want_add(&meta, le32(inode + 96),
				 12 + per + (uint64_t)per * per, 3)))
			goto done;
	}
	blk = malloc(fs->bs);
	if (blk == NULL) {
		local_trouble = true;
		goto done;
	}
	out = fopen(out_path, "w+b");
	if (out == NULL) {
		local_trouble = true;
		goto done_blk;
	}
	/* a hole reads as zeros: the file is its size from the start */
	if (fseek(out, (long)size - 1, SEEK_SET) != 0 || fputc(0, out) == EOF ||
	    fflush(out) != 0) {
		local_trouble = true;
		fclose(out);
		goto done_blk;
	}
	/*
	 * Every block still wanted, data, indirect or an extent node, taken
	 * in the order they lie from where the last one was: an indirect
	 * block lies before the blocks it maps, so what it adds is mostly
	 * ahead and read in the same sweep, and only what lies behind waits
	 * for another, which unpacks from the start.
	 */
	for (i = 0; i < meta.n; i++)
		failed |= !want_add(&data, meta.w[i].disk, meta.w[i].fileblk,
				    meta.w[i].kind);
	{
		uint64_t cur = 0;
		/* a tree of blocks that leads back into itself has no end */
		uint64_t left = 4 * nblocks + 1024;

		while (data.n > 0 && !failed) {
			size_t best = (size_t)-1, j;
			struct want m;
			uint32_t k;

			for (j = 0; j < data.n; j++)
				if (data.w[j].disk >= cur && (best == (size_t)-1 ||
				    data.w[j].disk < data.w[best].disk))
					best = j;
			if (best == (size_t)-1) {
				cur = 0;
				continue;
			}
			if (left-- == 0) {
				failed = true;
				break;
			}
			m = data.w[best];
			data.w[best] = data.w[--data.n];
			cur = m.disk;
			if (!img_read(fs->im, fs->part + m.disk * fs->bs, blk, fs->bs)) {
				failed = true;
				break;
			}
			if (m.kind == 0) {
				uint64_t off = m.fileblk * fs->bs;
				size_t n = (size_t)(size - off < fs->bs ? size - off : fs->bs);

				if (fseek(out, (long)off, SEEK_SET) != 0 ||
				    fwrite(blk, 1, n, out) != n)
					failed = local_trouble = true;
				continue;
			}
			if (m.kind == 4) {
				if (!extent_node(&data, &data, blk, fs->bs, nblocks))
					failed = true;
				continue;
			}
			for (k = 0; k < per; k++) {
				uint32_t b = le32(blk + 4 * k);
				uint64_t span = m.kind == 1 ? 1 : m.kind == 2 ?
					per : (uint64_t)per * per;
				uint64_t fb = m.fileblk + k * span;

				if (b != 0 && fb < nblocks &&
				    !want_add(&data, b, fb, m.kind - 1))
					failed = true;
			}
		}
	}
	if (!failed) {
		unsigned char h[20];

		fseek(out, 0, SEEK_SET);
		if (fread(h, 1, 20, out) == 20 && memcmp(h, "\177ELF", 4) == 0) {
			*arm32 = h[4] == 1 && le16(h + 18) == 40;
			cdm_log("cdm: it is an ELF file, %s-bit, machine %u",
				h[4] == 1 ? "32" : "64", le16(h + 18));
		}
		ok = true;
	}
	/* all of it on the card, or it is no module */
	if (ferror(out) != 0)
		ok = false;
	if (fclose(out) != 0 || (ok && file_size(out_path) != size))
		ok = false;
	if (!ok && !failed)
		local_trouble = true;
done_blk:
	free(blk);
done:
	free(meta.w);
	free(data.w);
	return ok;
}

static bool unpack(const struct image *imd, const char *zip)
{
	struct img im;
	struct fs fs;
	char out[300], tmp[300], old[300], src[300];
	unsigned int k;
	bool got = false, arm32;

	memset(&im, 0, sizeof(im));
	memset(&fs, 0, sizeof(fs));
	fs.im = &im;
	if (!zip_open(&im, zip))
		goto done;
	set_phase(CDM_FETCH_UNPACK, 0, im.size);
	if (!fs_open(&fs)) {
		image_useless = !cancelled() && !local_trouble;
		goto done;
	}
	if (!first_pass(&fs)) {
		image_useless = !cancelled() && !local_trouble &&
			fs.ncand == 0;
		goto done;
	}
	path_in(tmp, sizeof(tmp), MODULE_NAME ".new");
	for (k = 0; k < fs.ncand && !got; k++) {
		if (!extract(&fs, fs.cand[k], tmp, &arm32)) {
			if (cancelled() || local_trouble)
				break;
			continue;
		}
		if (!arm32) {
			cdm_log("cdm: that one is not a 32-bit ARM module");
			continue;
		}
		got = true;
	}
	if (!got) {
		remove(tmp);
		if (cancelled())
			fail("stopped while unpacking");
		else if (local_trouble)
			fail("the module could not be written: the card may be "
			     "full. The image is kept");
		else {
			fail("the image has no 32-bit ARM %s", MODULE_NAME);
			image_useless = true;
		}
		goto done;
	}
	/* the one there was stays until the new one has its name */
	path_in(out, sizeof(out), MODULE_NAME);
	path_in(old, sizeof(old), MODULE_NAME ".old");
	remove(old);
	rename(out, old);
	if (rename(tmp, out) != 0) {
		rename(old, out);
		remove(tmp);
		got = false;
		fail_here("the module could not be put in place. The image is "
			  "kept");
		goto done;
	}
	remove(old);
	path_in(src, sizeof(src), "source.txt");
	{
		FILE *f = fopen(src, "w");

		if (f != NULL) {
			fprintf(f, "Google's Widevine module, from the Chrome OS "
				"recovery image %s (%s, %s)\n", imd->file,
				imd->board, imd->version);
			fclose(f);
		}
	}
	cdm_log("cdm: the module is at %s (%u KB), from %s's Chrome OS %s, "
		"in %u passes over the image", out,
		(unsigned int)(file_size(out) >> 10), imd->board, imd->version,
		im.passes);
	pthread_mutex_lock(&lock);
	status.phase = CDM_FETCH_DONE;
	snprintf(status.why, sizeof(status.why), "%u KB, from %s's Chrome OS %s",
		 (unsigned int)(file_size(out) >> 10), imd->board, imd->version);
	pthread_mutex_unlock(&lock);
done:
	if (fs.inodes_file) {
		fclose(fs.inodes_file);
		remove(fs.inodes_path);
	}
	free(fs.itable);
	if (im.zinit)
		inflateEnd(&im.z);
	if (im.f)
		fclose(im.f);
	free(im.in);
	free(im.ring);
	return got;
}

static void *fetch_main(void *arg)
{
	struct image im;
	char zip[300], marker[300];

	(void)arg;
	mkdir(dir, 0777);
	if (choose_image(&im)) {
		path_in(zip, sizeof(zip), "recovery.zip");
		image_useless = false;
		local_trouble = false;
		if (download(&im, zip) &&
		    (unpack(&im, zip) || image_useless)) {
			/* the module is out, or there is none to get: the
			 * image goes */
			remove(zip);
			path_in(marker, sizeof(marker), "recovery.sha1");
			remove(marker);
			cdm_log("cdm: the image was deleted");
		}
	}
	__atomic_store_n(&running, false, __ATOMIC_RELEASE);
	return NULL;
}

bool cdm_fetch_start(const struct cdm_fetch_config *c)
{
	pthread_t t;
	pthread_attr_t at;
	int r;

	if (cdm_fetch_running())
		return false;
	snprintf(dir, sizeof(dir), "%s", c->dir);
	snprintf(list_url, sizeof(list_url), "%s", c->list_url);
	snprintf(ca_bundle, sizeof(ca_bundle), "%s", c->ca_bundle ? c->ca_bundle : "");
	snprintf(boards, sizeof(boards), "%s", c->boards ? c->boards :
		 "bob,kevin,scarlet");
	pthread_mutex_lock(&lock);
	memset(&status, 0, sizeof(status));
	status.phase = CDM_FETCH_LIST;
	pthread_mutex_unlock(&lock);
	__atomic_store_n(&cancel, false, __ATOMIC_RELEASE);
	__atomic_store_n(&running, true, __ATOMIC_RELEASE);
	pthread_attr_init(&at);
	pthread_attr_setstacksize(&at, 512u << 10);
	r = pthread_create(&t, &at, fetch_main, NULL);
	pthread_attr_destroy(&at);
	if (r != 0) {
		__atomic_store_n(&running, false, __ATOMIC_RELEASE);
		return false;
	}
	pthread_detach(t);
	return true;
}
